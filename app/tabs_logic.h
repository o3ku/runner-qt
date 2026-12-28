#pragma once

// Pure tab/split layout math, kept free of Qt widgets so it can be
// unit-tested (tests/tabs_logic_test.cpp). The widget side lives in
// app/main.cpp; persistence is QSettings JSON built from these rules:
// at most kMaxTabs tabs, at most kMaxPanesPerTab panes per tab, one
// pane per (host, session) across the whole window.
#include <string>
#include <utility>
#include <vector>

namespace tabs_logic {

inline constexpr int kMaxTabs = 20;
inline constexpr int kMaxPanesPerTab = 2;

// Ctrl+Tab / Ctrl+Shift+Tab cycling; -1 when there are no tabs.
inline int cycleIndex(int current, int count, int direction) {
    if (count <= 0) return -1;
    if (current < 0 || current >= count) return direction < 0 ? count - 1 : 0;
    int next = (current + direction) % count;
    return next < 0 ? next + count : next;
}

// Which tab becomes active after closing `closed` out of `countBefore`
// tabs: the right neighbour slides into place, else the new last tab.
// -1 when nothing remains.
inline int neighborAfterClose(int closed, int countBefore) {
    int remaining = countBefore - 1;
    if (remaining <= 0) return -1;
    if (closed < 0) return 0;
    return closed < remaining ? closed : remaining - 1;
}

// Clamp a persisted focused-pane / active-tab index into range.
inline int clampIndex(int index, int count) {
    if (count <= 0) return -1;
    if (index < 0) return 0;
    return index >= count ? count - 1 : index;
}

struct PaneRef {
    std::string host;
    std::string session;
    bool operator==(const PaneRef &o) const {
        return host == o.host && session == o.session;
    }
};

struct TabLayout {
    bool vertical = false; // false: side by side, true: stacked
    int focused = 0;
    std::vector<PaneRef> panes;
};

// Sanitize a restored layout: drop empty host/session panes, drop
// duplicate sessions (first occurrence wins), cap panes per tab and
// tab count, drop tabs left empty, clamp focused indices. Sessions
// that no longer exist on their host are pruned later, when that
// host's overview arrives (the host may simply be offline at start).
inline std::vector<TabLayout> sanitize(std::vector<TabLayout> tabs) {
    std::vector<TabLayout> out;
    std::vector<PaneRef> seen;
    for (auto &tab : tabs) {
        if (int(out.size()) >= kMaxTabs) break;
        TabLayout clean;
        clean.vertical = tab.vertical;
        for (const auto &pane : tab.panes) {
            if (pane.host.empty() || pane.session.empty()) continue;
            if (int(clean.panes.size()) >= kMaxPanesPerTab) break;
            bool dup = false;
            for (const auto &s : seen)
                if (s == pane) { dup = true; break; }
            if (dup) continue;
            seen.push_back(pane);
            clean.panes.push_back(pane);
        }
        if (clean.panes.empty()) continue;
        clean.focused = clampIndex(tab.focused, int(clean.panes.size()));
        if (clean.panes.size() == 1) clean.vertical = false;
        out.push_back(std::move(clean));
    }
    return out;
}

// Status priority for a split tab's icon: the pane needing attention
// most wins (error > needsYou/unread > starting > working > idle >
// stopped), mirroring the status colors.
inline int statusPriority(const std::string &status, bool unread) {
    if (status == "error") return 5;
    if (status == "needsYou" || unread) return 4;
    if (status == "starting") return 3;
    if (status == "working") return 2;
    if (status == "stopped") return 0;
    return 1; // idle / unknown
}

// Closing a tab only detaches; the session keeps running on
// its host. Confirm first when a task may be in flight: an
// agent working/starting/waiting on the user, or a live shell
// (its foreground command is not observable, so any live
// shell counts). Idle/stopped/error agents close silently.
inline bool needsCloseConfirm(const std::string &status, bool isShell) {
    if (status == "working" || status == "starting" ||
        status == "needsYou")
        return true;
    return isShell && status != "stopped" && status != "error";
}

}  // namespace tabs_logic
