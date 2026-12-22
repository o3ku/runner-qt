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

    if (failures == 0) std::printf("title_tabs_logic_test: all ok\n");
    return failures ? 1 : 0;
}
