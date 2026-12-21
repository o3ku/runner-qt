// Unread latch: background attach / overview refresh must not
// clear a tab's unread; only actual viewing does.
#include <cstdio>
#include "unread_logic.h"

static int failures = 0;
#define CHECK(cond)                                                     \
    do {                                                                \
        if (!(cond)) {                                                  \
            std::printf("FAIL %d: %s\n", __LINE__, #cond);              \
            ++failures;                                                 \
        }                                                               \
    } while (0)

int main() {
    using namespace unread_logic;
    // Viewed requires current tab + visible + active + restored.
    CHECK(viewed(true, true, true, false));
    CHECK(!viewed(false, true, true, false)); // background tab
    CHECK(!viewed(true, true, false, false)); // window inactive
    CHECK(!viewed(true, false, true, false)); // hidden
    CHECK(!viewed(true, true, true, true));   // minimized

    // New message in background tab: unread sticks.
    CHECK(merge(false, true, false));
    // Overview refresh after background attach reports server
    // unread cleared: local latch keeps orange/bold.
    CHECK(merge(true, false, false));
    CHECK(merge(true, true, false));
    CHECK(!merge(false, false, false));
    // Actually viewing clears, whatever the server says.
    CHECK(!merge(true, true, true));
    CHECK(!merge(true, false, true));

    // markViewed only on viewing with something to clear.
    CHECK(shouldMarkViewed(true, true));
    CHECK(!shouldMarkViewed(true, false));
    CHECK(!shouldMarkViewed(false, true));

    std::printf(failures ? "%d failures\n" : "all ok\n", failures);
    return failures ? 1 : 0;
}
