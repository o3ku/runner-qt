// Single-instance wake (v0.20.0): a second launch wakes the
// primary and exits; after the primary goes away a new launch
// can take over; a stale socket from a crashed instance is
// cleared only via listen(removeStale).
#include <QCoreApplication>
#include <QThread>
#include <QLocalServer>
#include <cstdio>
#include "single_instance.h"

static int failures = 0;
#define CHECK(cond)                                                     \
    do {                                                                \
        if (!(cond)) {                                                  \
            std::printf("FAIL %d: %s\n", __LINE__, #cond);              \
            ++failures;                                                 \
        }                                                               \
    } while (0)

int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    const QString name =
        QStringLiteral("syrr.RunnerQt.test.%1")
            .arg(QCoreApplication::applicationPid());
    QLocalServer::removeServer(name);

    // No primary yet: wake fails, listen succeeds.
    {
        SingleInstance probe(name);
        CHECK(!probe.tryWakeExisting(100));
    }
    int wakes = 0;
    QString lastPayload = "unset";
    {
        SingleInstance primary(name);
        QObject::connect(&primary, &SingleInstance::wakeRequested,
                         [&wakes, &lastPayload](const QString &payload) {
                             ++wakes;
                             lastPayload = payload;
                         });
        CHECK(primary.listen() == SingleInstance::ListenResult::Primary);
        CHECK(primary.isPrimary());

        // Second launch: wakes the primary instead of duplicating.
        SingleInstance second(name);
        CHECK(second.tryWakeExisting(400, false, "host%1Fsession"));
        for (int i = 0; i < 50 && wakes < 1; ++i) {
            QCoreApplication::processEvents();
            QThread::msleep(10);
        }
        CHECK(wakes == 1);
        std::printf("payload=[%s]\n", qPrintable(lastPayload));
        CHECK(lastPayload == "host%1Fsession");

        // A second primary cannot also listen on the name, and
        // listen() without removeStale must not unlink the live
        // primary (update-restart path).
        SingleInstance rival(name);
#ifdef Q_OS_WIN
        // Named mutex: rival is told a primary already exists.
        CHECK(rival.listen() ==
              SingleInstance::ListenResult::AlreadyPrimary);
#else
        CHECK(rival.listen() !=
              SingleInstance::ListenResult::Primary);
#endif
        CHECK(!rival.isPrimary());
        SingleInstance third(name);
        CHECK(third.tryWakeExisting());
        for (int i = 0; i < 50 && wakes < 2; ++i) {
            QCoreApplication::processEvents();
            QThread::msleep(10);
        }
        CHECK(wakes == 2);
        CHECK(lastPayload.isEmpty());
    }
    // Primary gone: takeover works (stale-socket cleanup path).
    {
        SingleInstance next(name);
        CHECK(!next.tryWakeExisting(100));
        CHECK(next.listen(true) == SingleInstance::ListenResult::Primary);
        CHECK(next.isPrimary());
    }
    QLocalServer::removeServer(name);
    if (failures == 0) std::printf("single-instance ok\n");
    return failures ? 1 : 0;
}
