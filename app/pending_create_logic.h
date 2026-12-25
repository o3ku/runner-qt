#pragma once
// Submitted create/restore requests awaiting their result
// (#4). A split-picker creation used to set a window-level
// "next result goes to split" flag before the request was
// even submitted: cancelling pairing (or any create failure)
// left the flag armed, and the next ordinary creation within
// 30 s was stolen into the split. Now an entry is queued only
// when the request is actually sent, bound to its host, kind
// and target tab; results/errors consume the oldest matching
// entry, so a cancelled/failed split create can never claim
// a later ordinary create, and cross-node results cannot
// cross-claim. Pure logic, unit-tested.
#include <optional>
#include <string>
#include <vector>

namespace pending_create {

struct Entry {
    std::string host;
    std::string kind; // startChat | startShell | unarchive
    bool split = false;
    int orientation = 0; // Qt::Orientation when split
    int targetTabId = 0; // tab the split was requested from
    long long expiryMs = 0;
};

struct Queue {
    std::vector<Entry> entries;

    void push(Entry entry, long long nowMs) {
        prune(nowMs);
        entries.push_back(std::move(entry));
    }

    // Consume the oldest entry for this host+kind. Expired
    // entries are dropped first, so a result arriving after
    // the window opens as an ordinary tab. No match (fork,
    // or a create submitted before this queue existed)
    // returns nullopt: caller opens normally.
    std::optional<Entry> take(const std::string &host,
                              const std::string &kind,
                              long long nowMs) {
        prune(nowMs);
        for (auto it = entries.begin(); it != entries.end(); ++it) {
            if (it->host == host && it->kind == kind) {
                Entry entry = *it;
                entries.erase(it);
                return entry;
            }
        }
        return std::nullopt;
    }

    void prune(long long nowMs) {
        std::vector<Entry> kept;
        for (auto &entry : entries)
            if (nowMs < entry.expiryMs) kept.push_back(entry);
        entries = std::move(kept);
    }
};

} // namespace pending_create
