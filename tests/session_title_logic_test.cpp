// Session title precedence (v0.23.0): manual > agent > fallback;
// clearing the manual title returns to following the agent.
#include <cstdio>

#include "session_title_logic.h"

using namespace session_title_logic;

static int failures = 0;
#define CHECK(cond)                                                     \
    do {                                                                \
        if (!(cond)) {                                                  \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);  \
            ++failures;                                                 \
        }                                                               \
    } while (0)

int main() {
    // Following: agent title shows, updates flow through.
    CHECK(resolveTitle("", "agent title", "s123") == "agent title");
    CHECK(resolveTitle("", "new agent title", "s123") ==
          "new agent title");
    // Manual override sticks over agent updates.
    CHECK(resolveTitle("my name", "agent title", "s123") == "my name");
    CHECK(resolveTitle("my name", "changed", "s123") == "my name");
    // Clearing returns to following.
    CHECK(resolveTitle(manualFromRenameInput(""), "agent", "s") ==
          "agent");
    CHECK(resolveTitle(manualFromRenameInput("   "), "agent", "s") ==
          "agent");
    // Rename input is trimmed; whitespace-only is a clear.
    CHECK(manualFromRenameInput("  hello  ") == "hello");
    CHECK(manualFromRenameInput("\t\n").empty());
    CHECK(hasManualTitle("x") && !hasManualTitle("  "));
    // Fallbacks: no manual, no agent.
    CHECK(resolveTitle("", "", "s123") == "s123");
    CHECK(resolveTitle(" ", " ", "s123") == "s123");
    // Agent title trimmed for display.
    CHECK(resolveTitle("", "  agent  ", "s") == "agent");
    if (failures == 0)
        std::printf("session_title_logic_test: all checks passed\n");
    return failures == 0 ? 0 : 1;
}
