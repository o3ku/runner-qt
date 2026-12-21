#pragma once
// Windows toast notifications for the unpackaged single exe.
//
// Identity: a Start Menu shortcut (RunnerQt.lnk) carrying
// System.AppUserModel.ID = kAppUserModelId, created on first run
// (and repaired from Settings -> 关于 if deleted / the exe moved),
// plus SetCurrentProcessExplicitAppUserModelID. That shortcut is
// the ONLY shell state we write: no registry keys, no COM activator
// registration. Toasts therefore land in Action Center under
// "RunnerQt" and clicking one while the app runs fires the WinRT
// Activated event, which foregrounds the window and opens the
// session. If the app has exited, an Action Center click launches
// the exe through the shortcut (no session argument survives that
// path without a registered COM activator -- documented limit).
//
// Implementation: raw WinRT COM (RoActivateInstance /
// RoGetActivationFactory + vtable slots) against combase, so the
// static Qt/MSVC build needs no C++/WinRT headers or extra DLLs.
// Every step reports its HRESULT; any failure returns false and the
// caller falls back to the tray balloon.
#include <QString>
#include <functional>

namespace win_toast {

inline const char *appUserModelId() { return "syrr.RunnerQt"; }

// Create/repair the Start Menu shortcut + set the process AUMID.
// Idempotent; safe to call on every startup. Returns true when the
// shortcut exists with the right target afterwards (non-Windows:
// false). *shortcutPath, if given, receives the .lnk path.
bool ensureIdentity(QString *shortcutPath = nullptr);

// Cheap half of ensureIdentity: set the process AUMID only (no
// shortcut file IO / COM). Startup calls this so taskbar
// grouping is right from the first window; the shortcut itself
// is ensured lazily before the first toast (v0.20.0 startup).
void setProcessAumid();

// True when the shortcut currently exists (Settings status line).
bool identityInstalled(QString *shortcutPath = nullptr);

// Show one toast. `launch` is carried in the toast XML launch
// attribute ("host<US>session") for diagnostics; the click itself
// is delivered through onActivated (in-process Activated event).
// `sound=false` adds <audio silent="true"/>. Returns false on any
// WinRT failure (caller falls back to tray balloon).
bool show(const QString &title, const QString &body, const QString &launch,
          bool sound, std::function<void()> onActivated);

// XML for one toast (pure; unit-tested on every platform).
QString toastXml(const QString &title, const QString &body,
                 const QString &launch, bool sound);

} // namespace win_toast
