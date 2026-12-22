#pragma once
// Create-flow diagnostic log + crash handler (v0.23.7).
//
// Boss report: creating a session (titlebar + -> node + ->
// cmd/PowerShell/agent, any node) crashed the app, and the
// v0.23.6 menu-parent fix did not stop it. Root cause found by
// offscreen reproduction: the deferred create (singleShot(0))
// is pumped by QMenu::exec()'s nested event loop, so the
// picker (WA_DeleteOnClose) was destroyed while the picker
// list's clicked() emission was still on the stack below
// exec() -- use-after-free on return into QListView.
//
// This header is the safety net for the next unknown: every
// step of every create flow is appended (flushed per line) to
// <AppData>/create.log, capped with one rotated backup like
// ime.log, and an unhandled-exception filter writes a Windows
// minidump next to it plus a crash line naming the exception
// code/address. If it ever crashes again, the last create.log
// line says exactly which step died and the .dmp has the stack.
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QStandardPaths>
#include <QString>
#include <exception>

#ifdef Q_OS_WIN
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <dbghelp.h>
#endif

namespace create_log {

inline constexpr qint64 kCapBytes = 128 * 1024;

inline QString logPath() {
    const QString dir = QStandardPaths::writableLocation(
        QStandardPaths::AppDataLocation);
    return dir.isEmpty() ? QString() : dir + "/create.log";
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
    file.flush();
    return true;
}

inline void write(const QString &line) {
    appendCapped(logPath(), line, kCapBytes);
}

#ifdef Q_OS_WIN
// Precomputed at install time so the exception filter does as
// little allocation as possible on a possibly-corrupt heap.
inline wchar_t g_dumpDir[MAX_PATH] = {};
inline wchar_t g_logPathW[MAX_PATH] = {};

inline LONG WINAPI unhandledFilter(EXCEPTION_POINTERS *info) {
    const DWORD code =
        info && info->ExceptionRecord
            ? info->ExceptionRecord->ExceptionCode
            : 0;
    void *addr = info && info->ExceptionRecord
                     ? info->ExceptionRecord->ExceptionAddress
                     : nullptr;
    SYSTEMTIME st;
    GetLocalTime(&st);
    wchar_t dumpPath[MAX_PATH] = {};
    wsprintfW(dumpPath, L"%s\\crash-%04d%02d%02d-%02d%02d%02d.dmp",
              g_dumpDir, st.wYear, st.wMonth, st.wDay, st.wHour,
              st.wMinute, st.wSecond);
    bool dumped = false;
    HANDLE file = CreateFileW(dumpPath, GENERIC_WRITE, 0, nullptr,
                              CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL,
                              nullptr);
    if (file != INVALID_HANDLE_VALUE) {
        MINIDUMP_EXCEPTION_INFORMATION mei;
        mei.ThreadId = GetCurrentThreadId();
        mei.ExceptionPointers = info;
        mei.ClientPointers = FALSE;
        dumped = MiniDumpWriteDump(
                     GetCurrentProcess(), GetCurrentProcessId(),
                     file,
                     static_cast<MINIDUMP_TYPE>(
                         MiniDumpWithThreadInfo |
                         MiniDumpWithUnloadedModules),
                     info ? &mei : nullptr, nullptr, nullptr) != FALSE;
        CloseHandle(file);
    }
    // Append the crash line with plain Win32 IO (no Qt, no heap
    // beyond the stack buffers above).
    HANDLE log = CreateFileW(g_logPathW, FILE_APPEND_DATA,
                             FILE_SHARE_READ, nullptr, OPEN_ALWAYS,
                             FILE_ATTRIBUTE_NORMAL, nullptr);
    if (log != INVALID_HANDLE_VALUE) {
        char buf[1024];
        int n = wsprintfA(
            buf,
            "CRASH exception=0x%08lx addr=%p dump=%ls written=%d\r\n",
            static_cast<unsigned long>(code), addr, dumpPath,
            dumped ? 1 : 0);
        DWORD written = 0;
        if (n > 0)
            WriteFile(log, buf, static_cast<DWORD>(n), &written,
                      nullptr);
        CloseHandle(log);
    }
    return EXCEPTION_EXECUTE_HANDLER;
}
#endif

// Install once, after QApplication + organization/application
// names are set (AppDataLocation depends on them). Also logs
// std::terminate (uncaught C++ exception / abort in Qt code).
inline void installCrashHandler() {
#ifdef Q_OS_WIN
    const QString dir = QStandardPaths::writableLocation(
        QStandardPaths::AppDataLocation);
    if (!dir.isEmpty()) {
        QDir().mkpath(dir);
        const QString nativeDir = QDir::toNativeSeparators(dir);
        nativeDir.toWCharArray(g_dumpDir);
        QDir::toNativeSeparators(logPath()).toWCharArray(g_logPathW);
        SetUnhandledExceptionFilter(&unhandledFilter);
    }
#endif
    std::set_terminate([] {
        write(QStringLiteral("CRASH std::terminate"));
        std::abort();
    });
}

} // namespace create_log
