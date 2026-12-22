// Pure logic for titlebar chat tabs: width clamping and the
// drop-target index while drag-reordering. No Qt dependency.
#pragma once

#include <algorithm>
#include <vector>

namespace title_tabs_logic {

inline constexpr int kMinTabWidth = 132;
inline constexpr int kMaxTabWidth = 232;

// Tab width from measured content (type icon + title + node name
// + close button + padding), clamped so long titles elide instead
// of pushing the fixed + / settings buttons off the titlebar.
inline int tabWidth(int contentWidth) {
    return std::clamp(contentWidth, kMinTabWidth, kMaxTabWidth);
}

// Truncation priority (design A): close button and type icon
// keep fixed slots, the node name elides first and hides
// entirely below 150px tab width, then the title elides; the
// tooltip always carries type/status/node/full title.
inline constexpr int kNodeHideBelowWidth = 150;
inline bool showNode(int tabWidthPx) {
    return tabWidthPx >= kNodeHideBelowWidth;
}

// Separator between two adjacent tabs: shown only when both are
// non-active. The current tab has no separator on either side;
// the 1px slot stays reserved in the tab geometry either way, so
// switching tabs never shifts layout.
inline bool showSeparator(bool leftActive, bool rightActive) {
    return !leftActive && !rightActive;
}

// Index the dragged tab lands at when released at x (content
// coordinates), given each tab's [left, right) span in order.
// Dropping past the last tab's midpoint appends at the end.
inline int dropIndex(const std::vector<int> &lefts,
                     const std::vector<int> &rights, int x) {
    int n = int(lefts.size());
    for (int i = 0; i < n; ++i) {
        int mid = (lefts[i] + rights[i]) / 2;
        if (x < mid) return i;
    }
    return n > 0 ? n - 1 : -1;
}

} // namespace title_tabs_logic
