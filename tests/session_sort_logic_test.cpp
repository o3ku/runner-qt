#include "session_sort_logic.h"

#include <cstdio>
#include <string>
#include <vector>
#include <algorithm>

static int failures = 0;
#define CHECK(cond)                                                        \
    do {                                                                   \
        if (!(cond)) {                                                     \
            std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #cond);     \
            ++failures;                                                    \
        }                                                                  \
    } while (0)

using session_sort_logic::statusRank;
using session_sort_logic::SwitchKey;
using session_sort_logic::switchLess;

int main() {
    CHECK(statusRank("needsYou", false) == 0);
    CHECK(statusRank("idle", true) == 0);      // unread floats up
    CHECK(statusRank("working", true) == 0);
    CHECK(statusRank("working", false) == 1);
    CHECK(statusRank("starting", false) == 1);
    CHECK(statusRank("idle", false) == 2);
    CHECK(statusRank("whatever", false) == 2);
    CHECK(statusRank("error", false) == 3);
    CHECK(statusRank("stopped", false) == 4);
    CHECK(statusRank("stopped", true) == 4);   // stopped stays last
    CHECK(statusRank("error", true) == 3);

    // Overall order across kinds: a needsYou terminal outranks a
    // working agent; stopped sinks below idle.
    struct Row { std::string status; bool unread; bool shell; };
    std::vector<Row> rows = {
        {"stopped", false, false}, {"idle", false, true},
        {"working", false, false}, {"needsYou", false, true},
        {"idle", true, false},     {"error", false, false},
    };
    std::stable_sort(rows.begin(), rows.end(), [](const Row &a, const Row &b) {
        int ra = statusRank(a.status, a.unread);
        int rb = statusRank(b.status, b.unread);
        if (ra != rb) return ra < rb;
        return a.shell < b.shell; // agents before terminals on ties
    });
    CHECK(rows[0].status == "idle" && rows[0].unread && !rows[0].shell);
    CHECK(rows[1].status == "needsYou" && rows[1].shell);
    CHECK(rows[2].status == "working");
    CHECK(rows[3].status == "idle" && !rows[3].unread);
    CHECK(rows[4].status == "error");
    CHECK(rows[5].status == "stopped");

    // Switcher: opened first by recent use (even a stopped open
    // session beats a needsYou unopened one), then unopened by
    // status, node order, agents before terminals.
    std::vector<SwitchKey> sw = {
        {false, 0, 0, 0, false},   // unopened needsYou, node 0
        {true, 2, 4, 1, false},    // open, 3rd recent, stopped
        {false, 0, 1, 0, true},    // unopened working terminal
        {true, 0, 2, 0, false},    // open, most recent
        {false, 0, 1, 0, false},   // unopened working agent
        {true, 1, 1, 0, true},     // open, 2nd recent
        {false, 0, 0, 1, false},   // unopened needsYou, node 1
    };
    std::stable_sort(sw.begin(), sw.end(), switchLess);
    CHECK(sw[0].open && sw[0].recentRank == 0);
    CHECK(sw[1].open && sw[1].recentRank == 1);
    CHECK(sw[2].open && sw[2].recentRank == 2);
    CHECK(!sw[3].open && sw[3].status == 0 && sw[3].nodeRank == 0);
    CHECK(!sw[4].open && sw[4].status == 0 && sw[4].nodeRank == 1);
    CHECK(!sw[5].open && sw[5].status == 1 && !sw[5].shell);
    CHECK(!sw[6].open && sw[6].status == 1 && sw[6].shell);

    if (failures) std::printf("%d failures\n", failures);
    return failures ? 1 : 0;
}
