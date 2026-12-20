#pragma once

// Pure logic for ordering sessions under one sidebar node, kept
// free of Qt so it can be unit-tested
// (tests/session_sort_logic_test.cpp). Overall status priority
// (matching the iOS client): needsYou/unread first, then
// working/starting, then idle, error and stopped last. Kind
// (agent before terminal) and title only break ties inside one
// status group, so rows stay put across refreshes unless their
// status actually changes.
#include <string>

namespace session_sort_logic {

inline int statusRank(const std::string &status, bool unread) {
    if (status == "needsYou") return 0;
    if (unread && status != "stopped" && status != "error") return 0;
    if (status == "working" || status == "starting") return 1;
    if (status == "error") return 3;
    if (status == "stopped") return 4;
    return 2; // idle and anything unknown
}

} // namespace session_sort_logic
