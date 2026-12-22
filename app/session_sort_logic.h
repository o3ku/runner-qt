#pragma once

// Pure logic for ordering sessions under one picker node, kept
// free of Qt so it can be unit-tested
// (tests/session_sort_logic_test.cpp). Overall status priority
// (matching the iOS client): needsYou/unread first, then
// working/starting, then idle, error and stopped last. Kind
// (agent before terminal) and title only break ties inside one
// status group, so rows stay put across refreshes unless their
// status actually changes.
#include <string>

namespace session_sort_logic {

// Switcher order (Ctrl+Shift+K, palette Chats / root sessions):
// already-open sessions first, most-recently-used first inside
// the group (recentRank 0 = most recent; callers fall back to
// tab order for panes never focused this run); unopened after,
// by statusRank. The + picker keeps plain status order -- its
// job is opening new sessions, not switching.
struct SwitchKey {
    bool open = false;
    int recentRank = 0;  // open group only
    int status = 2;      // statusRank, unopened group only
    int nodeRank = 0;    // unopened tie-break: node order
    bool shell = false;  // unopened tie-break: agents first
};
inline bool switchLess(const SwitchKey &a, const SwitchKey &b) {
    if (a.open != b.open) return a.open;
    if (a.open) return a.recentRank < b.recentRank;
    if (a.status != b.status) return a.status < b.status;
    if (a.nodeRank != b.nodeRank) return a.nodeRank < b.nodeRank;
    return a.shell < b.shell;
}

inline int statusRank(const std::string &status, bool unread) {
    if (status == "needsYou") return 0;
    if (unread && status != "stopped" && status != "error") return 0;
    if (status == "working" || status == "starting") return 1;
    if (status == "error") return 3;
    if (status == "stopped") return 4;
    return 2; // idle and anything unknown
}

} // namespace session_sort_logic
