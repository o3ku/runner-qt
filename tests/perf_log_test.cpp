// Perf instrumentation toggle + capped log rotation (QtCore).
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <cstdio>
#include "perf_log.h"

static int failures = 0;
#define CHECK(cond)                                                     \
    do {                                                                \
        if (!(cond)) {                                                  \
            std::printf("FAIL %d: %s\n", __LINE__, #cond);              \
            ++failures;                                                 \
        }                                                               \
    } while (0)

int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    using namespace perf_log;

    // Env parsing: explicit on/off, anything else falls through.
    CHECK(parseEnvValue("1") == true);
    CHECK(parseEnvValue(" true ") == true);
    CHECK(parseEnvValue("ON") == true);
    CHECK(parseEnvValue("0") == false);
    CHECK(parseEnvValue("off") == false);
    CHECK(!parseEnvValue("").has_value());
    CHECK(!parseEnvValue("maybe").has_value());
    // Env wins over the setting in both directions.
    CHECK(resolveEnabled(true, false));
    CHECK(!resolveEnabled(false, true));
    CHECK(resolveEnabled(std::nullopt, true));
    CHECK(!resolveEnabled(std::nullopt, false));

    // Default off: write() is a no-op.
    setEnabled(false);
    CHECK(!enabled());

    QTemporaryDir dir;
    CHECK(dir.isValid());
    const QString path = dir.path() + "/sub/perf.log";
    const qint64 cap = 200;
    CHECK(appendCapped(path, "first", cap));
    CHECK(QFile::exists(path));
    // Grow the file past the cap; the next append rotates to .1
    // and starts a fresh file containing only the new line.
    {
        QFile big(path);
        CHECK(big.open(QIODevice::Append));
        big.write(QByteArray(int(cap), 'x'));
    }
    CHECK(QFile(path).size() >= cap);
    CHECK(appendCapped(path, "after-rotate", cap));
    CHECK(QFile::exists(path + ".1"));
    QFile fresh(path);
    CHECK(fresh.open(QIODevice::ReadOnly));
    const QString content = QString::fromUtf8(fresh.readAll());
    CHECK(content.contains("after-rotate"));
    CHECK(!content.contains("first"));
    CHECK(fresh.size() < cap);
    // A second rotation replaces the backup, never grows a chain.
    {
        QFile big(path);
        CHECK(big.open(QIODevice::Append));
        big.write(QByteArray(int(cap), 'y'));
    }
    CHECK(appendCapped(path, "rotate-again", cap));
    CHECK(!QFile::exists(path + ".2"));

    std::printf(failures ? "%d failures\n" : "all ok\n", failures);
    return failures ? 1 : 0;
}
