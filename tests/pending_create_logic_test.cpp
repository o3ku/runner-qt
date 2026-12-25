// #4: split-create binding. A cancelled/failed split create
// must never claim a later ordinary create; results consume
// only their own host+kind entry, in submission order.
#include "pending_create_logic.h"

#include <cstdio>

static int failures = 0;
#define CHECK(cond)                                                        \
    do {                                                                   \
        if (!(cond)) {                                                     \
            std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #cond);     \
            ++failures;                                                    \
        }                                                                  \
    } while (0)

using pending_create::Entry;
using pending_create::Queue;

static Entry entry(const char *host, const char *kind, bool split,
                   long long expiry = 30000) {
    Entry e;
    e.host = host;
    e.kind = kind;
    e.split = split;
    e.orientation = 1;
    e.targetTabId = split ? 7 : 0;
    e.expiryMs = expiry;
    return e;
}

int main() {
    // Cancelled pairing: nothing was submitted, so nothing is
    // queued; the later ordinary create keeps its own entry.
    {
        Queue q;
        q.push(entry("hp", "startShell", false), 0);
        auto got = q.take("hp", "startShell", 1000);
        CHECK(got && !got->split);
    }
    // Split create fails (error consumes its entry), then an
    // ordinary create on another node is not stolen.
    {
        Queue q;
        q.push(entry("dell", "startShell", true), 0);
        auto failed = q.take("dell", "startShell", 500);
        CHECK(failed && failed->split);
        q.push(entry("hp", "startChat", false), 600);
        auto got = q.take("hp", "startChat", 700);
        CHECK(got && !got->split);
        CHECK(q.entries.empty());
    }
    // Cross-node results cannot cross-claim, even out of order.
    {
        Queue q;
        q.push(entry("dell", "startChat", true), 0);
        q.push(entry("hp", "startChat", false), 10);
        auto hp = q.take("hp", "startChat", 20);
        CHECK(hp && !hp->split);
        auto dell = q.take("dell", "startChat", 30);
        CHECK(dell && dell->split && dell->targetTabId == 7);
    }
    // Same host+kind: FIFO, split first stays split.
    {
        Queue q;
        q.push(entry("hp", "startShell", true), 0);
        q.push(entry("hp", "startShell", false), 10);
        CHECK(q.take("hp", "startShell", 20)->split);
        CHECK(!q.take("hp", "startShell", 30)->split);
    }
    // Kind separation: a shell result does not consume a chat.
    {
        Queue q;
        q.push(entry("hp", "startChat", true), 0);
        CHECK(!q.take("hp", "startShell", 10));
        CHECK(q.take("hp", "startChat", 20)->split);
    }
    // Expiry: late result opens as ordinary (no entry).
    {
        Queue q;
        q.push(entry("hp", "startShell", true, 30000), 0);
        CHECK(!q.take("hp", "startShell", 30001));
        CHECK(q.entries.empty());
    }
    // Unarchive restore binds the same way.
    {
        Queue q;
        q.push(entry("local", "unarchive", true), 0);
        auto got = q.take("local", "unarchive", 100);
        CHECK(got && got->split);
    }
    std::printf(failures ? "%d failures\n" : "all ok\n", failures);
    return failures ? 1 : 0;
}
