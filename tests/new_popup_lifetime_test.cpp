// Regression guard: titlebar + -> local node + -> cmd crashed
// (all nodes, PowerShell too). showNewPopup parented its stack
// QMenu to the picker frame (WA_DeleteOnClose); the action
// handler closed the picker, deleting the menu and its actions
// while menu.exec() was still on the stack (double-free,
// reproduced offscreen with the old pattern). Fix: menu
// parented to the main window and the create action deferred
// past exec() unwinding. This guard fails if either regresses;
// the widget simulation itself hangs under Windows offscreen,
// so it is not run in CI.
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>

static int failures = 0;
#define CHECK(cond)                                                     \
    do {                                                                \
        if (!(cond)) {                                                  \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);  \
            ++failures;                                                 \
        }                                                               \
    } while (0)

int main() {
    std::ifstream in(std::string(RQ_SOURCE_DIR) + "/app/main.cpp");
    CHECK(in.good());
    std::ostringstream ss;
    ss << in.rdbuf();
    const std::string code = ss.str();
    const auto fn = code.find("void showNewPopup");
    CHECK(fn != std::string::npos);
    const std::string body = code.substr(fn, 4000);
    CHECK(body.find("QMenu menu(this);") != std::string::npos);
    CHECK(body.find("QMenu menu(picker_") == std::string::npos);
    CHECK(body.find("QTimer::singleShot(0, this, [this, fn]") !=
          std::string::npos);
    if (failures == 0)
        std::printf("new_popup_lifetime_test: all checks passed\n");
    return failures == 0 ? 0 : 1;
}
