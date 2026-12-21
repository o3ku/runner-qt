#pragma once
// Hidden perf instrumentation (v0.17.0): feed/paint/overview
// timings + per-pane memory estimate, appended to
// <AppData>/perf.log (%APPDATA%\syrr\RunnerQt\perf.log on
// Windows). Off by default; enable with env RUNNER_QT_PERF=1
// (0/false/off forces off) or Settings -> 关于 -> 性能日志
// (QSettings perf/enabled). Env wins over the setting.
//
// Zero overhead when off: callers check enabled() (one cached
// bool) before starting any timer or formatting any string, the
// summary timer is never started, and TerminalWidget skips its
// feed/paint timing entirely. The log is capped: at kCapBytes it
// rotates to perf.log.1 (replacing the previous backup), so the
// pair stays under ~2 MiB.
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSettings>
#include <QStandardPaths>
#include <QString>
#include <optional>

namespace perf_log {

inline constexpr qint64 kCapBytes = 1024 * 1024; // 1 MiB, + .1 backup

inline bool &enabledRef() {
    static bool enabled = false;
    return enabled;
}
inline bool enabled() { return enabledRef(); }
inline void setEnabled(bool on) { enabledRef() = on; }

// RUNNER_QT_PERF value -> tri-state: nullopt = unset/unrecognized
// (fall through to the setting).
inline std::optional<bool> parseEnvValue(const QString &value) {
    const QString v = value.trimmed().toLower();
    if (v == "1" || v == "true" || v == "on" || v == "yes")
        return true;
    if (v == "0" || v == "false" || v == "off" || v == "no")
        return false;
    return std::nullopt;
}
inline bool resolveEnabled(std::optional<bool> env, bool setting) {
    return env.value_or(setting);
}
inline std::optional<bool> envOverride() {
    return parseEnvValue(
        QString::fromUtf8(qgetenv("RUNNER_QT_PERF")));
}
inline bool settingEnabled() {
    return QSettings().value("perf/enabled", false).toBool();
}
// Call once after QApplication org/app names are set.
inline void init() {
    setEnabled(resolveEnabled(envOverride(), settingEnabled()));
}

inline QString logPath() {
    const QString dir = QStandardPaths::writableLocation(
        QStandardPaths::AppDataLocation);
    return dir.isEmpty() ? QString() : dir + "/perf.log";
}

// Append one timestamped line, rotating first when the file is at
// or over the cap. Split out with explicit path/cap for tests.
inline bool appendCapped(const QString &path, const QString &line,
                         qint64 capBytes) {
    if (path.isEmpty()) return false;
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile file(path);
    if (file.exists() && file.size() >= capBytes) {
        QFile::remove(path + ".1");
        QFile::rename(path, path + ".1");
    }
    if (!file.open(QIODevice::Append | QIODevice::Text)) return false;
    file.write(QDateTime::currentDateTime()
                   .toString(Qt::ISODateWithMs)
                   .toUtf8());
    file.write(" ");
    file.write(line.toUtf8());
    if (!line.endsWith('\n')) file.write("\n");
    return true;
}

// No-op (and no formatting cost at call sites that guard with
// enabled()) when instrumentation is off.
inline void write(const QString &line) {
    if (!enabled()) return;
    appendCapped(logPath(), line, kCapBytes);
}

} // namespace perf_log
