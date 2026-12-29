#pragma once

// Pure session-state transition detection for Windows notifications,
// kept free of Qt so it can be unit-tested (tests/notify_logic_test.cpp)
// The UI feeds it every state it already receives
// via overview/status events; no extra hub requests are made.
//
// Rules:
// - First sight of a session only sets the baseline (no replay of
//   states that already existed at startup / reconnect).
// - Repeated reports of the same state (overview + status events both
//   carry it) never re-notify: only a change from the last observed
//   state counts.
// - Completed: working/starting -> idle, or unread rising while idle
//   (new output the user has not seen).
// - NeedsYou / Error: entering that status from any other status.
// - A suppressed observation (session currently open in the active
//   window, matching iOS clearing unread on open) still updates the
//   baseline, so it does not fire later when the user switches away.
// - Sessions that vanish are forgotten; if they reappear they are a
//   fresh baseline, not a transition.
#include <map>
#include <set>
#include <string>

namespace notify_logic {

enum class Kind { None, Completed, NeedsYou, Error };

struct SessionState {
    std::string status; // idle | starting | working | needsYou |
                        // error | stopped (unknown values pass through)
    bool unread = false;
    bool operator==(const SessionState &o) const {
        return status == o.status && unread == o.unread;
    }
};

// Classify one transition. Priority when several match at once:
// Error > NeedsYou > Completed (one notification per transition).
inline Kind classify(const SessionState &prev, const SessionState &next) {
    if (prev == next) return Kind::None;
    if (next.status == "error" && prev.status != "error")
        return Kind::Error;
    if (next.status == "needsYou" && prev.status != "needsYou")
        return Kind::NeedsYou;
    const bool wasBusy = prev.status == "working" || prev.status == "starting";
    if (wasBusy && next.status == "idle") return Kind::Completed;
    if (!prev.unread && next.unread && next.status == "idle")
        return Kind::Completed;
    return Kind::None;
}

// Taskbar attention follows enabled notifications. The caller supplies
// window state: flashing an already-active window is noise (the orange
// tab is visible), while minimized/background/hidden windows get a
// limited OS taskbar flash. Windows' own foreground-attention default
// (ForegroundFlashCount) is 7 flashes, then the button stays
// highlighted; FLASHW_TIMERNOFG would flash forever until foreground,
// bypassing that system behaviour, so we flash a bounded count instead.
inline constexpr unsigned kTaskbarFlashCount = 7;
inline bool shouldFlashTaskbar(Kind kind, bool enabled,
                               bool windowVisible,
                               bool windowActive,
                               bool windowMinimized) {
    if (!enabled || kind == Kind::None) return false;
    return !windowVisible || windowMinimized || !windowActive;
}

class Tracker {
public:
    // Observe the latest state of one session. Returns the
    // notification to show, or None for baseline / duplicate /
    // suppressed / non-notifiable transitions. Always records the
    // state as the new baseline; it never touches the cooldown.
    // Cooldown per session+kind (allowNotification): status/unread
    // can flap on overview ticks (working<->idle, unread cleared
    // then set again), re-firing the same toast every few seconds
    // while unseen (boss 2026-12-26: same message flashing ~6s).
    // One toast per session+kind per cooldown window; a
    // different kind (error after completed) still fires.
    static constexpr long long kCooldownMs = 120000;

    Kind observe(const std::string &host, const std::string &session,
                 const SessionState &next, bool suppress = false) {
        std::string key = host + '\x1f' + session;
        // A busy report from the host identity that delivered
        // the last notification ends that episode, so the next
        // completion is a new one. A busy report under another
        // identity (the same machine via hub-self "HP" vs
        // "local", lagging behind) must not end it: that is
        // exactly the flap that re-fired the same completion
        // minutes later (boss 2026-12-29).
        if (next.status == "working" || next.status == "starting") {
            for (auto it = notifiedEpisode_.begin();
                 it != notifiedEpisode_.end();) {
                if (it->second == host &&
                    it->first.rfind(session + '\x1f', 0) == 0)
                    it = notifiedEpisode_.erase(it);
                else
                    ++it;
            }
        }
        auto it = states_.find(key);
        if (it == states_.end()) {
            states_.emplace(key, next);
            return Kind::None; // baseline on first sight
        }
        Kind kind = classify(it->second, next);
        it->second = next;
        if (suppress || kind == Kind::None) return Kind::None;
        // One toast per episode+kind across identities: the
        // duplicate path classifying the same transition again
        // (even after the cooldown) is not a new episode.
        if (notifiedEpisode_.count(
                session + '\x1f' + std::to_string(int(kind))))
            return Kind::None;
        return kind;
    }

    // Called only after global and per-kind notification settings
    // allow the event. Disabled or suppressed transitions still
    // update the state baseline without consuming cooldown.
    bool allowNotification(const std::string &host,
                           const std::string &session,
                           Kind kind, long long nowMs) {
        if (kind == Kind::None) return false;
        // Cooldown is keyed by session+kind only, not host:
        // session ids are globally unique, and the same
        // session reported under two identities (local vs
        // hub-self node name) must share one cooldown even
        // when canonicalisation has not recognised the
        // duplicate yet (nodes event still in flight).
        std::string key = session + '\x1f' +
                          std::to_string(int(kind));
        auto it = lastNotified_.find(key);
        if (it != lastNotified_.end() &&
            nowMs - it->second < kCooldownMs)
            return false;
        lastNotified_[key] = nowMs;
        notifiedEpisode_[key] = host;
        // Prune stale cooldown entries so the map stays
        // bounded now that retainOnly no longer erases them.
        for (auto e = lastNotified_.begin();
             e != lastNotified_.end();) {
            if (e->first != key &&
                nowMs - e->second >= kCooldownMs)
                e = lastNotified_.erase(e);
            else
                ++e;
        }
        return true;
    }

    // Forget sessions of `host` that are no longer present (overview
    // replaced the host's list), so a reappearing session baselines
    // instead of replaying.
    void retainOnly(const std::string &host,
                    const std::set<std::string> &sessions) {
        const std::string prefix = host + '\x1f';
        // Cooldown and episode entries survive a session
        // vanishing from one overview: a momentary drop
        // (reconnect, archive race) followed by reappearance
        // must not reset them and re-fire the same toast.
        // Stale cooldown entries are pruned in
        // allowNotification; an episode ends on the next
        // busy report from the delivering identity, and
        // session ids are not reused.
        (void)host;
        for (auto it = states_.begin(); it != states_.end();) {
            if (it->first.rfind(prefix, 0) == 0 &&
                sessions.count(it->first.substr(prefix.size())) == 0)
                it = states_.erase(it);
            else
                ++it;
        }
    }

private:
    std::map<std::string, SessionState> states_;
    // session US kind -> last delivered toast time (cooldown,
    // identity-independent).
    std::map<std::string, long long> lastNotified_;
    // session US kind -> host identity that delivered it;
    // cleared by a busy report from that same identity.
    std::map<std::string, std::string> notifiedEpisode_;
};

} // namespace notify_logic
