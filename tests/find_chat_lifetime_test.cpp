// Regression: findChat/findArchived/findMission returned
// addresses into a temporary QVector (QMap::value() copies),
// so every caller read freed memory. Boss crashes through
// v0.23.12: heap corruption on rapid Alt+1/2/3/4 tab switch,
// then AV in guessShell reading cwd[1] through attachPane
// (crash-20261224-130747.dmp, QString data ptr 0x40004).
// Fix: findInHostMap (session_info.h) points into map storage.
//
// This test churns the heap hard between lookup and use --
// under ASAN the old pattern aborts deterministically; the
// source guard keeps the pattern out of main.cpp for good.
#include <QCoreApplication>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "session_info.h"

static int failures = 0;
#define CHECK(cond)                                                     \
    do {                                                                \
        if (!(cond)) {                                                  \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);  \
            ++failures;                                                 \
        }                                                               \
    } while (0)

int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);

    QMap<QString, QVector<ChatInfo>> chats;
    for (int h = 0; h < 4; ++h) {
        QVector<ChatInfo> v;
        for (int i = 0; i < 16; ++i) {
            ChatInfo c;
            c.host = QStringLiteral("host%1").arg(h);
            c.session = QStringLiteral("session-%1-%2").arg(h).arg(i);
            c.title = QStringLiteral("title %1 %2").arg(h).arg(i);
            c.cwd = QStringLiteral("C:\\work\\proj%1").arg(i);
            c.kind = i % 2 ? QStringLiteral("shell")
                           : QStringLiteral("chat");
            c.runtime = QStringLiteral("pi");
            v.append(c);
        }
        chats.insert(QStringLiteral("host%1").arg(h), v);
    }

    for (int round = 0; round < 200; ++round) {
        const ChatInfo *chat = findInHostMap(
            chats, QStringLiteral("host2"), [](const ChatInfo &c) {
                return c.session == QStringLiteral("session-2-7");
            });
        CHECK(chat != nullptr);
        // Heap churn: reuse any freed block many times over.
        std::vector<QString> churn;
        for (int i = 0; i < 512; ++i)
            churn.push_back(QString(64, QChar('A' + i % 26)) +
                            QString::number(i));
        CHECK(chat->title == QStringLiteral("title 2 7"));
        CHECK(chat->cwd == QStringLiteral("C:\\work\\proj7"));
        CHECK(chat->cwd.size() > 2 && chat->cwd[1] == ':');
        CHECK(chat->kind == QStringLiteral("shell"));
    }
    CHECK(findInHostMap(chats, QStringLiteral("nope"),
                        [](const ChatInfo &) { return true; }) ==
          nullptr);
    CHECK(findInHostMap(chats, QStringLiteral("host1"),
                        [](const ChatInfo &c) {
                            return c.session == QStringLiteral("nope");
                        }) == nullptr);

    // Source guard: the dangling pattern must not return.
    std::string code;
    for (const char *f : {"/app/main.cpp", "/app/main_window.h", "/app/settings.cpp",
        "/app/picker.cpp", "/app/palette.cpp", "/app/tabs.cpp"}) {
        std::ifstream in(std::string(RQ_SOURCE_DIR) + f);
        std::ostringstream ss;
        ss << in.rdbuf();
        code += ss.str();
    }
    CHECK(!code.empty());
    CHECK(code.find("chatsByHost_.value(host))") ==
          std::string::npos);
    CHECK(code.find("archivedByHost_.value(host))") ==
          std::string::npos);
    CHECK(code.find("missionsByHost_.value(host))") ==
          std::string::npos);
    CHECK(code.find("findInHostMap(chatsByHost_") !=
          std::string::npos);

    std::printf(failures ? "%d failures\n" : "all ok\n", failures);
    return failures ? 1 : 0;
}
