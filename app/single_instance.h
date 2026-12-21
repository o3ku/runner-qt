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
// Failure policy: single-instance is a convenience, never a
// startup blocker. If neither waking nor listening works (pipe
// ACL, another user's instance, stale socket), the caller
// proceeds as a normal instance without the guard.
#pragma once

#include <QCryptographicHash>
#include <QDir>
#include <QLocalServer>
#include <QLocalSocket>
#include <QObject>
#include <QString>
#include <utility>

class SingleInstance : public QObject {
    Q_OBJECT
public:
    explicit SingleInstance(QString name, QObject *parent = nullptr)
        : QObject(parent), name_(std::move(name)) {}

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
    bool tryWakeExisting(int timeoutMs = 400) {
        QLocalSocket socket;
        socket.connectToServer(name_);
        if (!socket.waitForConnected(timeoutMs)) return false;
        socket.write("wake\n");
        socket.flush();
        socket.waitForBytesWritten(timeoutMs);
        socket.disconnectFromServer();
        return true;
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
    bool listen(bool removeStale = false) {
        server_ = new QLocalServer(this);
        server_->setSocketOptions(QLocalServer::UserAccessOption);
        connect(server_, &QLocalServer::newConnection, this,
                [this] { onConnection(); });
        if (server_->listen(name_)) return true;
        if (removeStale) {
            QLocalServer::removeServer(name_);
            if (server_->listen(name_)) return true;
        }
        delete server_;
        server_ = nullptr;
        return false;
    }

    bool isPrimary() const { return server_ != nullptr; }

signals:
    void wakeRequested();

private:
    void onConnection() {
        while (QLocalSocket *socket = server_->nextPendingConnection()) {
            // The payload is fixed ("wake\n"); drain whatever
            // arrived so the client never blocks, then wake.
            // A connection with no data yet still counts: the
            // only client is our own second launch.
            socket->readAll();
            connect(socket, &QLocalSocket::readyRead, socket,
                    [socket] { socket->readAll(); });
            connect(socket, &QLocalSocket::disconnected, socket,
                    &QObject::deleteLater);
            emit wakeRequested();
        }
    }

    QString name_;
    QLocalServer *server_ = nullptr;
};
