// Logic test for app/tabs_logic.h — tab cycling, close-neighbour
// choice, and persisted-layout sanitizing (duplicates, caps, empty
// panes, out-of-range focus).
#include <cstdio>

#include "tabs_logic.h"

using namespace tabs_logic;

static int failures = 0;
#define CHECK(cond)                                                     \
    do {                                                                \
        if (!(cond)) {                                                  \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++failures;                                                 \
        }                                                               \
    } while (0)

int main() {
    // Cycling wraps both ways; no tabs -> -1.
    CHECK(cycleIndex(0, 3, 1) == 1);
    CHECK(cycleIndex(2, 3, 1) == 0);
    CHECK(cycleIndex(0, 3, -1) == 2);
    CHECK(cycleIndex(1, 3, -1) == 0);
    CHECK(cycleIndex(0, 1, 1) == 0);
    CHECK(cycleIndex(-1, 0, 1) == -1);
    CHECK(cycleIndex(5, 3, 1) == 0);

    // Closing picks the right neighbour, else the new last tab.
    CHECK(neighborAfterClose(0, 3) == 0);
    CHECK(neighborAfterClose(1, 3) == 1);
    CHECK(neighborAfterClose(2, 3) == 1);
    CHECK(neighborAfterClose(0, 1) == -1);

    CHECK(clampIndex(0, 2) == 0);
    CHECK(clampIndex(9, 2) == 1);
    CHECK(clampIndex(-3, 2) == 0);
    CHECK(clampIndex(0, 0) == -1);

    // Sanitize: duplicates across tabs dropped (first wins), empty
    // panes/tabs dropped, panes capped at 2, focus clamped.
    std::vector<TabLayout> tabs = {
        {false, 5, {{"h1", "s1"}, {"h1", "s2"}, {"h1", "s3"}}},
        {true, 0, {{"h1", "s1"}, {"h2", "s9"}}},   // s1 dup -> single
        {false, 0, {{"", "sx"}, {"h3", ""}}},      // empty -> dropped
        {true, 1, {{"h2", "s7"}, {"h2", "s8"}}},   // split kept
    };
    auto clean = sanitize(tabs);
    CHECK(clean.size() == 3);
    CHECK(clean[0].panes.size() == 2 && clean[0].focused == 1);
    CHECK(clean[1].panes.size() == 1 && !clean[1].vertical);
    CHECK(clean[1].panes[0].session == "s9");
    CHECK(clean[2].panes.size() == 2 && clean[2].vertical &&
          clean[2].focused == 1);

    // Tab count capped.
    std::vector<TabLayout> many;
    for (int i = 0; i < kMaxTabs + 5; ++i)
        many.push_back({false, 0, {{"h", "s" + std::to_string(i)}}});
    CHECK(int(sanitize(many).size()) == kMaxTabs);

    // Status priority: attention first.
    CHECK(statusPriority("error", false) > statusPriority("needsYou", false));
    CHECK(statusPriority("idle", true) == statusPriority("needsYou", false));
    CHECK(statusPriority("working", false) > statusPriority("idle", false));
    CHECK(statusPriority("idle", false) > statusPriority("stopped", false));

    // Close confirmation: running agent / live shell only.
    CHECK(needsCloseConfirm("working", false));
    CHECK(needsCloseConfirm("starting", false));
    CHECK(needsCloseConfirm("needsYou", false));
    CHECK(!needsCloseConfirm("idle", false));
    CHECK(!needsCloseConfirm("stopped", false));
    CHECK(!needsCloseConfirm("error", false));
    CHECK(needsCloseConfirm("idle", true));
    CHECK(!needsCloseConfirm("stopped", true));
    CHECK(!needsCloseConfirm("error", true));

    if (failures == 0) std::printf("tabs_logic_test: all checks passed\n");
    return failures == 0 ? 0 : 1;
}
