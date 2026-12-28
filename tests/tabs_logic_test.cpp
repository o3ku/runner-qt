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

    // Recently-closed stack: dedup across entries, split
    // halves, cap, restorable filter.
    {
        std::vector<ClosedTab> stack;
        ClosedTab a; a.index = 0;
        a.panes = {{"h", "s1", "one", "idle", false, false}};
        ClosedTab split; split.vertical = true; split.focused = 1;
        split.index = 2; split.sizes = {300, 500};
        split.panes = {{"h", "s2", "two", "working", false, true},
                       {"h2", "s3", "three", "idle", true, false}};
        pushClosedTab(stack, a);
        pushClosedTab(stack, split);
        CHECK(stack.size() == 2);
        CHECK(stack.back().panes.size() == 2 &&
              stack.back().vertical && stack.back().focused == 1);
        // Reopen s2 by hand, close it again alone: the older
        // split entry keeps only s3, no duplicate s2 anywhere.
        ClosedTab again; again.index = 1;
        again.panes = {{"h", "s2", "two", "idle", false, false}};
        pushClosedTab(stack, again);
        CHECK(stack.size() == 3);
        CHECK(stack[1].panes.size() == 1 &&
              stack[1].panes[0].session == "s3" &&
              !stack[1].vertical);
        CHECK(stack.back().panes[0].session == "s2");
        // Restorable: already-open panes filtered out.
        auto rest = restorablePanes(stack[1], {{"h2", "s3"}});
        CHECK(rest.empty());
        rest = restorablePanes(stack.back(), {{"h", "other"}});
        CHECK(rest.size() == 1);
        // Empty tab never recorded; cap drops oldest.
        pushClosedTab(stack, ClosedTab{});
        CHECK(stack.size() == 3);
        for (int i = 0; i < kMaxClosedTabs + 5; ++i) {
            ClosedTab t;
            t.panes = {{"h", "x" + std::to_string(i), "", "idle",
                        false, false}};
            pushClosedTab(stack, t);
        }
        CHECK(int(stack.size()) == kMaxClosedTabs);
        CHECK(stack.back().panes[0].session ==
              "x" + std::to_string(kMaxClosedTabs + 4));
    }

    if (failures == 0) std::printf("tabs_logic_test: all checks passed\n");
    return failures == 0 ? 0 : 1;
}
