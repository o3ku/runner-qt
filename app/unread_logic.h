#pragma once
// Unread latch for open tabs: a tab's orange/bold unread state
// survives overview refreshes and background attach; it clears
// only when the pane is actually viewed here (its tab is current
// in a visible, active, non-minimized window). Server-side unread
// may clear earlier (another client viewed it, or historically
// our own background attach sent markViewed) — that must not
// silently drop the tab indicator before the user looks at it.
namespace unread_logic {

// Is this pane being viewed right now?
inline bool viewed(bool paneInCurrentTab, bool windowVisible,
                   bool windowActive, bool windowMinimized) {
    return paneInCurrentTab && windowVisible && windowActive &&
           !windowMinimized;
}

// Merge a server/overview unread flag into the tab's local state.
inline bool merge(bool localUnread, bool serverUnread, bool isViewed) {
    if (isViewed) return false;
    return localUnread || serverUnread;
}

// Send markViewed only on actual viewing, and only when there is
// something to clear (avoids spamming the host on every tick).
inline bool shouldMarkViewed(bool unread, bool isViewed) {
    return unread && isViewed;
}

} // namespace unread_logic
