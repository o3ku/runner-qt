// Logic test for app/path_detect.h — path detection + quoting.
#include <QCoreApplication>
#include <cstdio>
#include "path_detect.h"
using namespace pathdetect;
static int failures = 0;
#define CHECK(cond) do { if (!(cond)) { \
    std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
    ++failures; } } while (0)
int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    auto m = findPaths("see C:\\work\\src\\main.cpp:123:45 end");
    CHECK(m.size() == 1 && m[0].path == "C:\\work\\src\\main.cpp");
    CHECK(m[0].kind == Kind::Windows && m[0].isAbsolute());
    CHECK(m[0].start == 4);
    m = findPaths("open D:/a/b.txt, then");
    CHECK(m.size() == 1 && m[0].path == "D:/a/b.txt");
    m = findPaths("share \\\\srv\\share\\dir\\f.txt ok");
    CHECK(m.size() == 1 && m[0].kind == Kind::Unc);
    CHECK(m[0].path == "\\\\srv\\share\\dir\\f.txt");
    m = findPaths("edit /home/user/project/main.rs:9 please");
    CHECK(m.size() == 1 && m[0].path == "/home/user/project/main.rs");
    CHECK(m[0].kind == Kind::Unix);
    m = findPaths("cat ~/notes/todo.md");
    CHECK(m.size() == 1 && m[0].kind == Kind::Home);
    m = findPaths("in app/terminal.cpp and ./scripts/run.sh done");
    CHECK(m.size() == 2 && m[0].path == "app/terminal.cpp");
    CHECK(m[1].path == "./scripts/run.sh");
    m = findPaths("path ../up/file.txt here");
    CHECK(m.size() == 1 && m[0].path == "../up/file.txt");
    // Quoted path with spaces.
    m = findPaths("run \"C:\\Program Files\\App\\app.exe\" now");
    CHECK(m.size() == 1 &&
          m[0].path == "C:\\Program Files\\App\\app.exe");
    m = findPaths("run '/home/u/my dir/f.txt' now");
    CHECK(m.size() == 1 && m[0].path == "/home/u/my dir/f.txt");
    // Prose / non-paths.
    CHECK(findPaths("and/or either 1/2 done").isEmpty());
    CHECK(findPaths("version 1.2.3 released").isEmpty());
    CHECK(findPaths("no paths here").isEmpty());
    CHECK(findPaths("run /help for info").isEmpty());
    // Trailing punctuation / brackets trimmed.
    m = findPaths("(see src/main.cpp).");
    CHECK(m.size() == 1 && m[0].path == "src/main.cpp");
    // pathAt hit/miss.
    const QString row = "x /a/b.txt y";
    CHECK(pathAt(row, 4).path == "/a/b.txt");
    CHECK(pathAt(row, 0).start < 0);
    // Quoting.
    CHECK(quotePath("C:\\work\\a.txt", Shell::PowerShell) ==
          "C:\\work\\a.txt");
    CHECK(quotePath("C:\\Program Files\\a.txt", Shell::PowerShell) ==
          "'C:\\Program Files\\a.txt'");
    CHECK(quotePath("C:\\it's\\a.txt", Shell::PowerShell) ==
          "'C:\\it''s\\a.txt'");
    CHECK(quotePath("C:\\Program Files\\a.txt", Shell::Cmd) ==
          "\"C:\\Program Files\\a.txt\"");
    CHECK(quotePath("/home/u/a.txt", Shell::Posix) == "/home/u/a.txt");
    CHECK(quotePath("/home/u/my dir/a.txt", Shell::Posix) ==
          "'/home/u/my dir/a.txt'");
    CHECK(quotePath("/home/u/it's.txt", Shell::Posix) ==
          "'/home/u/it'\\''s.txt'");
    CHECK(quotePaths({"/a/b.txt", "/c d/e.txt"}, Shell::Posix) ==
          "/a/b.txt '/c d/e.txt'");
    // Shell guessing.
    CHECK(guessShell("PowerShell", "shell", true, "C:\\work") ==
          Shell::PowerShell);
    CHECK(guessShell("cmd", "shell", true, "") == Shell::Cmd);
    CHECK(guessShell("cmd (custom)", "shell", true, "C:\\x") == Shell::Cmd);
    CHECK(guessShell("bash", "shell", true, "/home/u") == Shell::Posix);
    CHECK(guessShell("pi", "pi", false, "C:\\work") == Shell::Unknown);
    CHECK(guessShell("shell", "shell", true, "C:\\work") ==
          Shell::PowerShell);
    CHECK(guessShell("shell", "shell", true, "/home/u") == Shell::Posix);
    if (!failures) std::printf("path_detect_test: all checks passed\n");
    return failures ? 1 : 0;
}
