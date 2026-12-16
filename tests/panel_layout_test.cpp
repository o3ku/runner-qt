// Logic test for app/panel_layout.h — regression coverage for
// "hide a side panel and it can never be reopened".
#include <cstdio>

#include "panel_layout.h"

using namespace panel_layout;

static int failures = 0;
#define CHECK(cond)                                                     \
    do {                                                                \
        if (!(cond)) {                                                  \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++failures;                                                 \
        }                                                               \
    } while (0)

int main() {
    // Remembered 0 (persisted while hidden) must not reopen at 0.
    CHECK(saneWidth(0, kDefaultLeftWidth) == kDefaultLeftWidth);
    CHECK(saneWidth(50, kDefaultRightWidth) == kDefaultRightWidth);
    CHECK(saneWidth(320, kDefaultLeftWidth) == 320);

    // Both visible, remembered widths honored.
    Sizes s = compute(1340, true, 300, true, 260);
    CHECK(s.left == 300 && s.right == 260 && s.center == 780);

    // Reopen after hide with zeroed memory: sane minimum restored.
    s = compute(1340, true, 0, false, 0);
    CHECK(s.left >= kMinPanelWidth && s.right == 0);
    s = compute(1340, false, 0, true, 0);
    CHECK(s.right >= kMinPanelWidth && s.left == 0);

    // Hide both, reopen one at a time (the old code overwrote the
    // shared remembered sizes, zeroing the other panel).
    s = compute(1340, false, 300, false, 260);
    CHECK(s.left == 0 && s.right == 0 && s.center == 1340);
    s = compute(1340, true, 300, false, 260);
    CHECK(s.left == 300 && s.right == 0);
    s = compute(1340, true, 300, true, 260);
    CHECK(s.left == 300 && s.right == 260);

    // Narrow window: sides shrink but stay >= minimum, center >= min.
    s = compute(700, true, 300, true, 260);
    CHECK(s.left >= kMinPanelWidth && s.right >= kMinPanelWidth);
    CHECK(s.center >= kMinCenterWidth);
    CHECK(s.left + s.center + s.right == 700);

    // Unknown total (before first layout): still sane.
    s = compute(0, true, 0, true, 0);
    CHECK(s.left >= kMinPanelWidth && s.right >= kMinPanelWidth);

    if (failures == 0) std::printf("panel_layout_test: all checks passed\n");
    return failures == 0 ? 0 : 1;
}
