#pragma once
// IME diagnostic log: <AppData>/ime.log, capped with one rotated
// backup (pair stays under ~256 KiB). Transitions only --
// composition start/commit/cancel, suspend/resume, focus,
// geometry re-query, reset -- never per-feed/per-paint, so it
// can stay always-on and a boss drift report can be matched
// against the exact state sequence. No composed text is logged
// (lengths only).
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QStandardPaths>
#include <QString>

namespace ime_log {

inline constexpr qint64 kCapBytes = 128 * 1024;

inline QString logPath() {
    const QString dir = QStandardPaths::writableLocation(
        QStandardPaths::AppDataLocation);
    return dir.isEmpty() ? QString() : dir + "/ime.log";
}

inline bool appendCapped(const QString &path, const QString &line,
                         qint64 capBytes) {
    if (path.isEmpty()) return false;
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile file(path);
    if (file.exists() && file.size() >= capBytes) {
        QFile::remove(path + ".1");
        QFile::rename(path, path + ".1");
    }
    if (!file.open(QIODevice::Append | QIODevice::Text))
        return false;
    file.write(QDateTime::currentDateTime()
                   .toString(Qt::ISODateWithMs)
                   .toUtf8());
    file.write(" ");
    file.write(line.toUtf8());
    if (!line.endsWith('\n')) file.write("\n");
    return true;
}

inline void write(const QString &line) {
    appendCapped(logPath(), line, kCapBytes);
}

} // namespace ime_log
