// Incremental overview diff (v0.20.0): identical ticks diff to
// nothing (the skip path), added/removed/changed/order are
// classified per session, and mission/archived equality is
// content-deep (ask prompt/choices, forkable) so a visible
// change can never be skipped.
#include <QApplication>
#include <QtPlugin>
#if defined(RQ_HAVE_OFFSCREEN_PLUGIN) && defined(_WIN32)
Q_IMPORT_PLUGIN(QOffscreenIntegrationPlugin)
#endif
#include <cstdio>
#include "overview_diff.h"

static int failures = 0;
#define CHECK(cond)                                                     \
    do {                                                                \
        if (!(cond)) {                                                  \
            std::printf("FAIL %d: %s\n", __LINE__, #cond);              \
            ++failures;                                                 \
        }                                                               \
    } while (0)

static ChatInfo chat(const char *session, const char *status = "idle") {
    ChatInfo c;
    c.host = "h1";
    c.session = session;
    c.title = session;
    c.status = status;
    c.kind = "chat";
    return c;
}

int main(int argc, char **argv) {
    QApplication app(argc, argv);
    using namespace overview_diff;

    // Identical overview: no work downstream.
    QVector<ChatInfo> prev = {chat("a"), chat("b", "working")};
    ChatsDiff same = diffChats(prev, prev);
    CHECK(!same.any());
    CHECK(!same.touches("a") && !same.touches("b"));

    // First overview (prev empty): everything added.
    ChatsDiff first = diffChats({}, prev);
    CHECK(first.added.size() == 2 && first.removed.isEmpty());
    CHECK(first.touches("a"));

    // Added / removed / changed in one tick.
    QVector<ChatInfo> next = {chat("b", "idle"), chat("c")};
    ChatsDiff d = diffChats(prev, next);
    CHECK(d.added == QSet<QString>{"c"});
    CHECK(d.removed == QSet<QString>{"a"});
    CHECK(d.changed == QSet<QString>{"b"});
    CHECK(d.touches("b") && d.touches("c") && !d.touches("a"));
    CHECK(d.any());

    // Every visible field counts as a change (spot-check the
    // ones the old operator== missed / downstream reads).
    for (int field = 0; field < 6; ++field) {
        QVector<ChatInfo> mutated = prev;
        switch (field) {
        case 0: mutated[0].unread = true; break;
        case 1: mutated[0].title = "renamed"; break;
        case 2: mutated[0].cwd = "/tmp"; break;
        case 3: mutated[0].forkable = false; break;
        case 4: mutated[0].missionId = "m1"; break;
        case 5: mutated[0].branch = "main"; break;
        }
        CHECK(diffChats(prev, mutated).changed.contains("a"));
    }

    // Pure reshuffle: orderChanged, no per-session touches.
    QVector<ChatInfo> shuffled = {prev[1], prev[0]};
    ChatsDiff order = diffChats(prev, shuffled);
    CHECK(order.orderChanged && order.any());
    CHECK(order.added.isEmpty() && order.changed.isEmpty());

    // Missions: ask content is part of equality.
    MissionInfo m;
    m.host = "h1"; m.id = "m1"; m.title = "M";
    AskInfo ask;
    ask.question = "q"; ask.from = "lead"; ask.prompt = "pick";
    ask.choices = {"x", "y"};
    m.asks = {ask};
    m.memberSessions = {"a"};
    CHECK(missionsEqual({m}, {m}));
    MissionInfo m2 = m;
    m2.asks[0].prompt = "pick again";
    CHECK(!missionsEqual({m}, {m2}));
    MissionInfo m3 = m;
    m3.asks[0].choices = {"x", "z"};
    CHECK(!missionsEqual({m}, {m3}));
    MissionInfo m4 = m;
    m4.memberSessions = {"a", "b"};
    CHECK(!missionsEqual({m}, {m4}));

    // Archived: whole-list equality.
    QVector<ChatInfo> arch = {chat("z", "stopped")};
    arch[0].archived = true;
    CHECK(archivedEqual(arch, arch));
    QVector<ChatInfo> arch2 = arch;
    arch2[0].title = "other";
    CHECK(!archivedEqual(arch, arch2));
    CHECK(!archivedEqual(arch, {}));

    if (failures == 0) std::printf("overview-diff ok\n");
    return failures ? 1 : 0;
}
