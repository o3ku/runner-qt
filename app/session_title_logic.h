#pragma once

// Session title precedence (v0.23.0), pure and unit-tested
// (tests/session_title_logic_test.cpp).
//
// The tab name follows the agent/host-reported session title
// from overview updates. A manual rename is a local override
// (persisted per host+session in QSettings tabs/prefs) that
// sticks until cleared; clearing it (or the "恢复跟随会话
// 标题" menu entry) returns to following the agent title.
// The override is deliberately local-only: sending it to the
// host would overwrite the agent title there, and clearing
// could then never restore following.
#include <string>

namespace session_title_logic {

inline std::string trim(const std::string &s) {
    const char *ws = " \t\r\n";
    size_t begin = s.find_first_not_of(ws);
    if (begin == std::string::npos) return {};
    size_t end = s.find_last_not_of(ws);
    return s.substr(begin, end - begin + 1);
}

// Display title: manual override wins, then the agent title,
// then the caller's fallback (session id prefix etc.).
inline std::string resolveTitle(const std::string &manual,
                                const std::string &agent,
                                const std::string &fallback) {
    std::string m = trim(manual);
    if (!m.empty()) return m;
    std::string a = trim(agent);
    if (!a.empty()) return a;
    return fallback;
}

inline bool hasManualTitle(const std::string &manual) {
    return !trim(manual).empty();
}

// What a rename dialog submission means: empty/whitespace
// clears the override (back to following), anything else is
// the new override (trimmed).
inline std::string manualFromRenameInput(const std::string &input) {
    return trim(input);
}

} // namespace session_title_logic
