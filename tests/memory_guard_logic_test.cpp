#include "../app/memory_guard_logic.h"
#include <cassert>
#include <cstdio>
int main() {
    using namespace memory_guard;
    // Backlog shedding: only droppable types, only past cap.
    assert(!shouldDropGuiEvent("output", kMaxPendingGuiEvents - 1));
    assert(shouldDropGuiEvent("output", kMaxPendingGuiEvents));
    assert(shouldDropGuiEvent("overview", 100000));
    assert(!shouldDropGuiEvent("snapshot", 100000));
    assert(!shouldDropGuiEvent("error", 100000));
    assert(!shouldDropGuiEvent("result", 100000));
    // Retry storm bound.
    assert(attachRetryDelayMs(1) == 2000);
    assert(attachRetryDelayMs(kMaxAttachRetries) > 0);
    assert(attachRetryDelayMs(kMaxAttachRetries + 1) == -1);
    // Scrollback bytes bounded both ways.
    assert(scrollbackMaxBytes(1) == 8 * 1024 * 1024);
    assert(scrollbackMaxBytes(10000) == 10000LL * 2048);
    assert(scrollbackMaxBytes(200000) == 128 * 1024 * 1024);
    // Snapshot cap.
    assert(snapshotSizeOk(1));
    assert(snapshotSizeOk(kMaxSnapshotBytes));
    assert(!snapshotSizeOk(kMaxSnapshotBytes + 1));
    assert(!snapshotSizeOk(0));
    std::puts("memory-guard ok");
    return 0;
}
