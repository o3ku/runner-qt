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

    if (failures) std::printf("%d failures\n", failures);
    return failures ? 1 : 0;
}
