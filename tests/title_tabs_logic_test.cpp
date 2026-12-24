#include "title_tabs_logic.h"

#include <cstdio>

static int failures = 0;
static void check(bool ok, const char *what) {
    if (!ok) {
        std::printf("FAIL: %s\n", what);
        ++failures;
    }
}

int main() {
    using namespace title_tabs_logic;
    check(tabWidth(80) == kMinTabWidth, "short title clamps to min");
    check(tabWidth(180) == 180, "mid title keeps content width");
    check(tabWidth(400) == kMaxTabWidth, "long title clamps to max");

    std::vector<int> lefts{0, 150, 300};
    std::vector<int> rights{150, 300, 450};
    check(dropIndex(lefts, rights, 10) == 0, "drop on first half");
    check(dropIndex(lefts, rights, 100) == 1, "drop past first mid");
    check(dropIndex(lefts, rights, 449) == 2, "drop at end");
    check(dropIndex(lefts, rights, 9999) == 2, "drop beyond end");
    check(dropIndex({}, {}, 10) == -1, "no tabs");

    check(showSeparator(false, false), "separator between idle tabs");
    check(!showSeparator(true, false), "no separator right of current");
    check(!showSeparator(false, true), "no separator left of current");
    check(!showSeparator(true, true), "no separator between actives");

    check(!showNode(132), "node hidden at min width");
    check(!showNode(149), "node hidden below 150");
    check(showNode(150), "node shown at 150");
    check(showNode(232), "node shown at max width");
    check(kMaxTabWidth == kBaseMaxTabWidth + 24,
          "expansion capped at 24px");

    // Long title + long node at expanded width: node slot gets
    // the full expansion (52), title keeps its base-cap space.
    // avail at 256 = 256-28(icon)-24(close)-4 = 200.
    check(nodeSlotWidth(200, 400, 90, 256) == kNodeExpandedReserve,
          "expanded tab earmarks extra for node");
    check(200 - nodeSlotWidth(200, 400, 90, 256) ==
              176 - kNodeBaseReserve,
          "title space unchanged by expansion");
    // Same at base cap: old 28px floor.
    check(nodeSlotWidth(176, 400, 90, 232) == kNodeBaseReserve,
          "base cap keeps old node floor");
    // Short title: node takes its natural width.
    check(nodeSlotWidth(200, 60, 90, 256) == 80,
          "node capped at 40% of avail");
    check(nodeSlotWidth(200, 60, 50, 256) == 50,
          "short node keeps natural width");
    // No node / narrow tab / title would starve.
    check(nodeSlotWidth(200, 60, 0, 256) == 0, "no node no slot");
    check(nodeSlotWidth(80, 400, 90, 132) == 0,
          "node hidden at min width slot");
    check(nodeSlotWidth(50, 400, 90, 160) == 0,
          "node dropped when title unreadable");

    // Fresh tab, short title, node present: width expands to
    // the node-hide threshold so the host label shows.
    check(tabWidthWithNode(120, true) == kNodeHideBelowWidth,
          "node tab expands to show host");
    check(tabWidthWithNode(120, false) == kMinTabWidth,
          "no-node tab keeps min width");
    check(tabWidthWithNode(400, true) == kMaxTabWidth,
          "node tab still clamps to max");

    // Host colour slots: local fixed at 0, remotes stable in
    // 1..7 (never the local slot), same id same slot.
    check(hostColorIndex("local") == 0, "local host colour fixed");
    check(hostColorIndex("host-a") == hostColorIndex("host-a"),
          "host colour stable");
    bool remoteOk = true;
    for (const char *id : {"a", "desktop-1", "server", "x78",
                           "0123456789abcdef", "DESKTOP-XYZ"})
        remoteOk = remoteOk && hostColorIndex(id) >= 1 &&
                   hostColorIndex(id) < kHostColorSlots;
    check(remoteOk, "remote hosts avoid local colour slot");

    if (failures == 0) std::printf("title_tabs_logic_test: all ok\n");
    return failures ? 1 : 0;
}
