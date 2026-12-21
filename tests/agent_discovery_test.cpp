// Agent discovery: catalog mirrors official Runtime order/commands;
// PATH search honours dir order and PATHEXT candidates.
#include "agent_discovery.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <cstdio>

static int failures = 0;
#define CHECK(cond)                                                        \
    do {                                                                   \
        if (!(cond)) {                                                     \
            std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #cond);     \
            ++failures;                                                    \
        }                                                                  \
    } while (0)

static void touch(const QString &path) {
    QFile f(path);
    f.open(QIODevice::WriteOnly);
    f.write("x");
}

int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    auto cat = agent_discovery::catalog();
    CHECK(cat.size() == 10);
    CHECK(cat[0].runtime == "claude-code" && cat[0].command == "claude");
    CHECK(cat[1].runtime == "codex" && cat[1].command == "codex");
    CHECK(cat[3].runtime == "pi" && cat[3].command == "pi");
    CHECK(cat[9].runtime == "omp" && cat[9].command == "omp");
    // No duplicate runtimes/commands.
    QSet<QString> seen;
    for (const auto &spec : cat) {
        CHECK(!seen.contains(spec.runtime));
        seen.insert(spec.runtime);
    }

    QTemporaryDir a, b;
    CHECK(a.isValid() && b.isValid());
    touch(QDir(b.path()).filePath("pi"));
    touch(QDir(a.path()).filePath("codex.cmd"));
    touch(QDir(b.path()).filePath("codex.exe"));
    // Dir order wins; bare name found without extensions.
    CHECK(agent_discovery::findInDirs("pi", {a.path(), b.path()}, {}) ==
          QDir(b.path()).filePath("pi"));
    // PATHEXT candidates: .cmd in earlier dir beats .exe later.
    CHECK(agent_discovery::findInDirs("codex", {a.path(), b.path()},
                                      {".EXE", ".CMD"}) ==
          QDir(a.path()).filePath("codex.cmd"));
    // Extension order within one dir.
    touch(QDir(a.path()).filePath("codex.exe"));
    CHECK(agent_discovery::findInDirs("codex", {a.path()},
                                      {".EXE", ".CMD"}) ==
          QDir(a.path()).filePath("codex.exe"));
    CHECK(agent_discovery::findInDirs("nope", {a.path(), b.path()},
                                      {".EXE"})
              .isEmpty());
    CHECK(agent_discovery::candidateNames("claude", {"EXE", ".bat"}) ==
          QStringList({"claude", "claude.exe", "claude.bat"}));

    std::printf(failures ? "%d failures\n" : "all ok\n", failures);
    return failures ? 1 : 0;
}
