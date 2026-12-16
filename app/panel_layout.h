#pragma once

// Pure width math for the left/center/right splitter, kept free of Qt
// widgets so it can be unit-tested (tests/panel_layout_test.cpp).
//
// The invariant that matters: a visible side panel always gets at
// least kMinPanelWidth, no matter what width was remembered or
// persisted. The previous implementation restored a remembered 0
// (saved while the panel was hidden), so the panel came back
// "visible" at width 0 and could never be reopened.
namespace panel_layout {

inline constexpr int kMinPanelWidth = 200;
inline constexpr int kMinCenterWidth = 200;
inline constexpr int kDefaultLeftWidth = 300;
inline constexpr int kDefaultRightWidth = 260;

// A remembered/persisted width is only trusted when it is sane;
// 0 or tiny values (e.g. persisted by the buggy version while the
// panel was hidden) fall back to the default.
inline int saneWidth(int remembered, int fallback) {
    return remembered >= kMinPanelWidth ? remembered : fallback;
}

struct Sizes {
    int left;
    int center;
    int right;
};

// Splitter sizes for the given total width and panel visibility.
// Hidden panels get 0; visible panels get their sane remembered
// width, shrunk only if the window is too narrow to also give the
// center kMinCenterWidth (but never below kMinPanelWidth while the
// total allows it).
inline Sizes compute(int total, bool leftVisible, int leftWidth,
                     bool rightVisible, int rightWidth) {
    int left = leftVisible ? saneWidth(leftWidth, kDefaultLeftWidth) : 0;
    int right = rightVisible ? saneWidth(rightWidth, kDefaultRightWidth) : 0;
    if (total > 0) {
        int overflow = left + right + kMinCenterWidth - total;
        // Shrink the wider side first, down to kMinPanelWidth.
        while (overflow > 0 && (left > kMinPanelWidth || right > kMinPanelWidth)) {
            if (left >= right && left > kMinPanelWidth) {
                --left;
            } else if (right > kMinPanelWidth) {
                --right;
            } else {
                --left;
            }
            --overflow;
        }
    }
    int center = total > 0 ? total - left - right : kMinCenterWidth;
    if (center < 0) center = 0;
    return {left, center, right};
}

}  // namespace panel_layout
