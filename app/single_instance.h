// Single-instance wake (v0.20.0): a second launch must focus the
// existing window instead of opening a duplicate (which would
// also double-enroll / fight over the same sessions). Transport
// is QLocalServer/QLocalSocket -- a named pipe on Windows, a unix
// socket elsewhere -- so no new Qt module is pulled in (Network
// is already linked for the updater).
//
// Protocol is one line, "wake\n"; the primary emits
// wakeRequested() and the caller foregrounds its window (the
// enrollment-gate policy lives in main.cpp, not here).
//
// Windows note: named pipes allow multiple server instances,
// so QLocalServer::listen alone does NOT enforce uniqueness
// there (verified in CI: a second listen on the same name
// succeeds). Primary ownership is therefore claimed with a
// named mutex on Windows; the pipe is only the wake transport.
// On unix the socket file already enforces uniqueness.
//
// Failure policy: single-instance is a convenience, never a
// startup blocker. If neither waking nor listening works (pipe
// ACL, another user's instance, stale socket), the caller
// proceeds as a normal instance without the guard.
#pragma once

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QLocalServer>
#include <QLocalSocket>
#include <QElapsedTimer>
#include <QObject>
#include <QString>
#include <QThread>
#include <memory>
#include <utility>
#ifdef Q_OS_WIN
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

class SingleInstance : public QObject {
    Q_OBJECT
public:
    explicit SingleInstance(QString name, QObject *parent = nullptr)
        : QObject(parent), name_(std::move(name)) {}
    ~SingleInstance() override {
#ifdef Q_OS_WIN
        if (mutex_) CloseHandle(static_cast<HANDLE>(mutex_));
#endif
    }

    // Default per-user name: same user + same home directory =>
    // same pipe; a different user on the same machine gets their
    // own instance (the pipe is also UserAccessOption below).
    static QString defaultName() {
        const QByteArray hash = QCryptographicHash::hash(
            QDir::homePath().toUtf8(), QCryptographicHash::Sha256);
        return QStringLiteral("syrr.RunnerQt.single.") +
               QString::fromLatin1(hash.toHex().left(12));
    }

    // True when a primary instance answered and was asked to
    // wake: the caller should exit without building a window.
    // retry: keep trying until timeoutMs. Only for when a
    // primary is known to exist (mutex owned) but its pipe may
    // not be listening yet. The first-launch probe must NOT
    // retry: no primary is the common case and retrying added
    // a measured 440 ms to every cold start (CI perf log).
    // payload: optional one-line message for the primary
    // (toast activation "host<US>session", percent-encoded so
    // it stays one line); empty = plain wake.
    bool tryWakeExisting(int timeoutMs = 400, bool retry = false,
                         const QString &payload = QString()) {
        QElapsedTimer deadline;
        deadline.start();
        for (;;) {
            QLocalSocket socket;
            socket.connectToServer(name_);
            if (socket.waitForConnected(100)) {
                socket.write(("wake " + payload + "\n").toUtf8());
                socket.flush();
                socket.waitForBytesWritten(timeoutMs);
                // Wait for the primary's ack: disconnecting
                // immediately can discard the payload in the
                // Windows named pipe before the primary reads
                // it (CI v0.23.30, payload arrived empty).
                // Process events while waiting: in tests the
                // primary shares this thread, and a plain
                // waitForReadyRead would starve its event loop
                // until the ack timed out.
                QElapsedTimer ackDeadline;
                ackDeadline.start();
                while (ackDeadline.elapsed() < timeoutMs &&
                       socket.bytesAvailable() == 0) {
                    socket.waitForReadyRead(10);
                    QCoreApplication::processEvents();
                }
                socket.disconnectFromServer();
                return true;
            }
            if (!retry || deadline.elapsed() >= timeoutMs)
                return false;
            QThread::msleep(50);
        }
    }

    // Become the primary. Removes a stale socket file left by a
    // crashed instance (unix; on Windows the pipe dies with the
    // process) -- only after tryWakeExisting() has failed, so a
    // live primary is never unlinked. One retry covers the race
    // where two launches start together and the loser of the
    // listen race should wake the winner instead: the caller
    // re-runs tryWakeExisting() when this returns false.
    // removeStale: unlink a crashed instance's socket file.
    // Only safe after tryWakeExisting() failed (no live primary
    // answered); the update-restart path must NOT remove, or it
    // would unlink the still-running old instance and both
    // would believe they are primary.
    enum class ListenResult { Primary, AlreadyPrimary, Failed };
    ListenResult listen(bool removeStale = false) {
#ifdef Q_OS_WIN
        if (!mutex_) {
            const std::wstring mutexName =
                (QStringLiteral("Local\\") + name_).toStdWString();
            HANDLE handle = CreateMutexW(nullptr, FALSE,
                                         mutexName.c_str());
            if (!handle) return ListenResult::Failed;
            if (GetLastError() == ERROR_ALREADY_EXISTS) {
                CloseHandle(handle);
                return ListenResult::AlreadyPrimary;
            }
            mutex_ = handle;
        }
#endif
        server_ = new QLocalServer(this);
        server_->setSocketOptions(QLocalServer::UserAccessOption);
        connect(server_, &QLocalServer::newConnection, this,
                [this] { onConnection(); });
        if (server_->listen(name_)) return ListenResult::Primary;
        if (removeStale) {
            QLocalServer::removeServer(name_);
            if (server_->listen(name_))
                return ListenResult::Primary;
        }
        delete server_;
        server_ = nullptr;
#ifdef Q_OS_WIN
        if (mutex_) {
            CloseHandle(static_cast<HANDLE>(mutex_));
            mutex_ = nullptr;
        }
#endif
        // Unix: listen failure with a live socket means another
        // primary; the caller distinguishes via a wake attempt.
        return ListenResult::Failed;
    }

    bool isPrimary() const { return server_ != nullptr; }

signals:
    void wakeRequested(const QString &payload);

private:
    void onConnection() {
        while (QLocalSocket *socket = server_->nextPendingConnection()) {
            // One line: "wake [payload]\n". Emit once, ack,
            // and close; a connection with no data still counts
            // as a plain wake on disconnect.
            auto buffer =
                std::make_shared<QByteArray>(socket->readAll());
            auto emitted = std::make_shared<bool>(false);
            auto finish = [this, socket, buffer, emitted] {
                if (*emitted) return;
                *emitted = true;
                QString line = QString::fromUtf8(*buffer).trimmed();
                socket->write("ok\n");
                socket->flush();
                socket->disconnectFromServer();
                socket->deleteLater();
                emit wakeRequested(line.startsWith("wake ")
                                       ? line.mid(5).trimmed()
                                       : QString());
            };
            // Emit as soon as the line lands: on Windows the
            // disconnect can race ahead of readyRead delivery
            // and the payload was lost (CI v0.23.30).
            if (buffer->contains('\n')) { finish(); continue; }
            connect(socket, &QLocalSocket::readyRead, socket,
                    [socket, buffer, finish] {
                        buffer->append(socket->readAll());
                        if (buffer->contains('\n')) finish();
                    });
            connect(socket, &QLocalSocket::disconnected, this,
                    [socket, buffer, finish] {
                        buffer->append(socket->readAll());
                        finish();
                    });
        }
    }

    QString name_;
    QLocalServer *server_ = nullptr;
    void *mutex_ = nullptr; // Windows HANDLE, primary claim
};
