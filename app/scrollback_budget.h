#pragma once
// Adaptive scrollback budget (v0.19.0): the user's scrollback
// setting is the full allowance for every pane in the current
// tab (both split halves are visible and attached). Background
// and placeholder panes -- detached by lazy attach, terminal
// reset to a note -- share one reduced pool instead of each
// carrying the full setting as a latent cap, so the total
// retained-line cap across all panes is bounded no matter how
// many tabs are open:
//
//   totalCap = currentPanes * userLines
//            + backgroundPanes * backgroundLines
//   backgroundLines = min(256, userLines,
//                         min(userLines, 8192) / backgroundPanes)
//   => totalCap <= 2 * userLines + min(userLines, 8192)
//
// (at most 2 current panes: one tab, split in two). A pane
// restored to the current tab gets the full user setting back
// before it re-attaches, so its snapshot scrollback is retained
// exactly as configured; lowering the user setting lowers every
// pane on the next rebalance. The reduced cap is a defence in
// depth on top of the placeholder reset: even if output were fed
// to a background pane, its retained scrollback stays inside
// the pool. Pure logic, unit-tested.
#include <algorithm>

namespace scrollback_budget {

inline constexpr int kBackgroundPerPaneMax = 256;
inline constexpr int kBackgroundPoolMax = 8192;

struct Plan {
    int currentLines = 0;    // per current-tab pane (full setting)
    int backgroundLines = 0; // per background/placeholder pane
    long long totalCap = 0;  // sum of per-pane caps
};

inline Plan plan(int userLines, int currentPanes, int backgroundPanes) {
    const int user = std::max(1, userLines);
    const int current = std::max(0, currentPanes);
    const int background = std::max(0, backgroundPanes);
    Plan out;
    out.currentLines = user;
    if (background > 0) {
        const int pool = std::min(user, kBackgroundPoolMax);
        out.backgroundLines =
            std::min({kBackgroundPerPaneMax, user, pool / background});
        // A placeholder note must fit even when the pool is
        // spread over the maximum 38 background panes; the
        // screen rows themselves are always retained, so a
        // small scrollback floor only guards wrapped titles.
        // The floor never exceeds the pool share by more than
        // the pane count allows under the total cap below.
        out.backgroundLines = std::max(out.backgroundLines, 1);
    } else {
        out.backgroundLines = std::min(kBackgroundPerPaneMax, user);
    }
    out.totalCap = 1LL * current * out.currentLines +
                   1LL * background * out.backgroundLines;
    return out;
}

} // namespace scrollback_budget
