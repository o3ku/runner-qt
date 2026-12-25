#pragma once
// Memory guard (60G local-load incident): every queue/buffer on
// the snapshot path is bounded. Core threads emit events faster
// than the GUI can decode snapshots; an unbounded Qt queued-
// connection backlog (each event a base64 JSON copy) plus an
// attach-retry storm re-requesting full snapshots is how a
// stuck load grows without limit. Pure logic, unit-tested.
#include <cstdint>
#include <string>

namespace memory_guard {

// Hard caps shared by core buffers and the Qt snapshot path.
inline constexpr int64_t kMaxSnapshotBytes = 64 * 1024 * 1024;
inline constexpr int64_t kMaxOutputChunkBytes = 16 * 1024 * 1024;
// GUI event backlog: past this, droppable events (output /
// overview / status -- a later one supersedes) are shed instead
// of queued. Snapshot/result/error always pass: dropping them
// wedges attach state, and attach retries are capped below.
inline constexpr int kMaxPendingGuiEvents = 256;
// Snapshot restore/attach failures retry with backoff, then
// stop and surface the error instead of storming full
// snapshots at the daemon forever.
inline constexpr int kMaxAttachRetries = 3;

inline bool shouldDropGuiEvent(const std::string &type,
                               int pendingEvents) {
    if (pendingEvents < kMaxPendingGuiEvents) return false;
    return type == "output" || type == "overview" ||
           type == "status" || type == "resized";
}

// Delay before attach retry #n (1-based): 2s, 5s, 15s; -1 = give up.
inline int64_t attachRetryDelayMs(int retryNumber) {
    switch (retryNumber) {
    case 1: return 2000;
    case 2: return 5000;
    case 3: return 15000;
    default: return -1;
    }
}

// Scrollback byte budget for a pane: line cap alone is not a
// memory cap (wide lines / image pages). ~2 KiB per retained
// line, floored so small budgets still hold a screenful and
// capped so 200k lines cannot claim unbounded RAM per pane.
inline int64_t scrollbackMaxBytes(int effectiveLines) {
    int64_t bytes = int64_t(effectiveLines) * 2048;
    if (bytes < 8 * 1024 * 1024) bytes = 8 * 1024 * 1024;
    if (bytes > 128 * 1024 * 1024) bytes = 128 * 1024 * 1024;
    return bytes;
}

inline bool snapshotSizeOk(int64_t bytes) {
    return bytes > 0 && bytes <= kMaxSnapshotBytes;
}

} // namespace memory_guard
