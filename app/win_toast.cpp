#include "win_toast.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QStandardPaths>

QString win_toast::toastXml(const QString &title, const QString &body,
                            const QString &launch, bool sound) {
    auto esc = [](QString s) {
        return s.replace('&', "&amp;").replace('<', "&lt;")
            .replace('>', "&gt;").replace('"', "&quot;");
    };
    QString xml = "<toast launch=\"" + esc(launch) +
                  "\"><visual><binding template=\"ToastGeneric\">"
                  "<text>" + esc(title) + "</text>"
                  "<text>" + esc(body) + "</text>"
                  "</binding></visual>";
    if (!sound) xml += "<audio silent=\"true\"/>";
    xml += "</toast>";
    return xml;
}

#ifndef Q_OS_WIN
bool win_toast::ensureIdentity(QString *) { return false; }
void win_toast::setProcessAumid() {}
bool win_toast::identityInstalled(QString *) { return false; }
bool win_toast::show(const QString &, const QString &, const QString &,
                     bool, std::function<void()>) {
    return false;
}
#else

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <objbase.h>
#include <propkey.h>
#include <propsys.h>
#include <shlobj.h>
#include <shobjidl.h>

#include <atomic>
#include <memory>
#include <mutex>
#include <vector>

// combase / shell32 entry points not in the default import set we
// link; declared here, linked via CMake (runtimeobject.lib;
// there is no combase.lib in the SDK)

extern "C" {
HRESULT WINAPI WindowsCreateString(const WCHAR *, UINT32, void **);
HRESULT WINAPI WindowsDeleteString(void *);
HRESULT WINAPI RoActivateInstance(void *, void **);
HRESULT WINAPI RoGetActivationFactory(void *, const GUID &, void **);
HRESULT WINAPI RoInitialize(int);
void WINAPI RoUninitialize();
HRESULT WINAPI SetCurrentProcessExplicitAppUserModelID(const WCHAR *);
}

namespace {

// ---- tiny COM helpers -------------------------------------------------
struct ComPtr {
    void *p = nullptr;
    ~ComPtr() { reset(); }
    void reset() {
        if (p) {
            auto *vt = *reinterpret_cast<void ***>(p);
            reinterpret_cast<ULONG(WINAPI *)(void *)>(vt[2])(p);
            p = nullptr;
        }
    }
    void *get() const { return p; }
    void **put() { reset(); return &p; }
    explicit operator bool() const { return p != nullptr; }
};

void **vtable(void *obj) { return *reinterpret_cast<void ***>(obj); }

HRESULT queryInterface(void *obj, const GUID &iid, void **out) {
    using Fn = HRESULT(WINAPI *)(void *, const GUID &, void **);
    return reinterpret_cast<Fn>(vtable(obj)[0])(obj, iid, out);
}

struct HString {
    void *h = nullptr;
    explicit HString(const QString &s) {
        std::wstring w = s.toStdWString();
        WindowsCreateString(w.c_str(), UINT32(w.size()), &h);
    }
    ~HString() { if (h) WindowsDeleteString(h); }
};

// WinRT interface IIDs (stable ABI constants).
const GUID IID_IXmlDocumentIO = {0x6CD0E74E, 0xEE65, 0x4489,
    {0x9E, 0xBF, 0xCA, 0x43, 0xE8, 0x7B, 0xA6, 0x37}};
const GUID IID_IToastNotificationFactory = {0x04124B20, 0x82C6, 0x4229,
    {0xB1, 0x09, 0xFD, 0x9E, 0xD4, 0x66, 0x2B, 0x53}};
const GUID IID_IToastNotificationManagerStatics = {0x50AC103F, 0xD235, 0x4598,
    {0xBB, 0xEF, 0x98, 0xFE, 0x4D, 0x1A, 0x3A, 0xD4}};
const GUID IID_IToastNotification = {0x997E2675, 0x059E, 0x4E60,
    {0x8B, 0x06, 0x17, 0x60, 0x91, 0x7C, 0x8B, 0x80}};
// IInspectable occupies slots 0..5; interface methods follow in
// MIDL declaration order:
//   IXmlDocumentIO::LoadXml @6
//   IToastNotificationFactory::CreateToastNotification @6
//   IToastNotificationManagerStatics::CreateToastNotifier @6,
//     CreateToastNotifierWithId @7 (unpackaged must use this one)
//   IToastNotifier::Show @6
//   IToastNotification::add_Activated @6

// Activated event handler: ITypedEventHandler<ToastNotification,
// IInspectable> is a parameterized interface; the runtime QIs the
// handler for that IID, so QueryInterface accepts any IID and
// returns this object (vtable: IUnknown + Invoke). The callback
// runs on a WinRT thread; the caller marshals to the GUI thread.
struct ActivatedHandler {
    void **vt;
    std::atomic<long> refs{1};
    std::function<void()> cb;
    static HRESULT WINAPI qi(void *self, const GUID &, void **out) {
        if (!out) return E_POINTER;
        *out = self;
        reinterpret_cast<ActivatedHandler *>(self)->refs++;
        return S_OK;
    }
    static ULONG WINAPI addRef(void *self) {
        return ULONG(++reinterpret_cast<ActivatedHandler *>(self)->refs);
    }
    static ULONG WINAPI release(void *self) {
        auto *h = reinterpret_cast<ActivatedHandler *>(self);
        long n = --h->refs;
        if (n == 0) delete h;
        return ULONG(n);
    }
    static HRESULT WINAPI invoke(void *self, void *, void *) {
        auto *h = reinterpret_cast<ActivatedHandler *>(self);
        if (h->cb) h->cb();
        return S_OK;
    }
    static void **vtablePtr() {
        static void *table[] = {reinterpret_cast<void *>(&qi),
                                reinterpret_cast<void *>(&addRef),
                                reinterpret_cast<void *>(&release),
                                reinterpret_cast<void *>(&invoke)};
        return table;
    }
};

// Toasts whose Activated handler must stay alive until clicked or
// dismissed. Kept (bounded) for the process lifetime; each entry
// holds the notification + handler refs.
struct LiveToast {
    ComPtr notification;
    ActivatedHandler *handler = nullptr; // one ref held here
    ~LiveToast() {
        if (handler) ActivatedHandler::release(handler);
    }
};
std::mutex g_liveMutex;
std::vector<std::unique_ptr<LiveToast>> g_live;

QString shortcutPath() {
    QString programs = QStandardPaths::writableLocation(
        QStandardPaths::ApplicationsLocation);
    if (programs.isEmpty()) return QString();
    return QDir(programs).filePath("RunnerQt.lnk");
}

} // namespace

bool win_toast::identityInstalled(QString *pathOut) {
    QString path = shortcutPath();
    if (pathOut) *pathOut = path;
    return !path.isEmpty() && QFileInfo::exists(path);
}

void win_toast::setProcessAumid() {
    std::wstring aumid = QString::fromLatin1(appUserModelId()).toStdWString();
    SetCurrentProcessExplicitAppUserModelID(aumid.c_str());
}

bool win_toast::ensureIdentity(QString *pathOut) {
    const QString path = shortcutPath();
    if (pathOut) *pathOut = path;
    std::wstring aumid = QString::fromLatin1(appUserModelId()).toStdWString();
    SetCurrentProcessExplicitAppUserModelID(aumid.c_str());
    if (path.isEmpty()) return false;
    const QString exe = QCoreApplication::applicationFilePath();

    // Skip the rewrite when the shortcut already targets this exe
    // (the common startup path: no file churn, no shell refresh).
    bool needsWrite = true;
    if (QFileInfo::exists(path)) {
        ComPtr link;
        if (SUCCEEDED(CoCreateInstance(CLSID_ShellLink, nullptr,
                                       CLSCTX_INPROC_SERVER,
                                       IID_IShellLinkW, link.put()))) {
            ComPtr persist;
            if (SUCCEEDED(queryInterface(link.get(), IID_IPersistFile,
                                         persist.put()))) {
                auto *pf = static_cast<IPersistFile *>(persist.get());
                if (SUCCEEDED(pf->Load(path.toStdWString().c_str(),
                                       STGM_READ))) {
                    WCHAR target[MAX_PATH] = {};
                    auto *sl = static_cast<IShellLinkW *>(link.get());
                    if (SUCCEEDED(sl->GetPath(target, MAX_PATH, nullptr, 0)) &&
                        QString::fromWCharArray(target).compare(
                            QDir::toNativeSeparators(exe),
                            Qt::CaseInsensitive) == 0)
                        needsWrite = false;
                }
            }
        }
    }
    if (!needsWrite) return true;

    QDir().mkpath(QFileInfo(path).absolutePath());
    ComPtr link;
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr,
                                CLSCTX_INPROC_SERVER, IID_IShellLinkW,
                                link.put())))
        return false;
    auto *sl = static_cast<IShellLinkW *>(link.get());
    sl->SetPath(QDir::toNativeSeparators(exe).toStdWString().c_str());
    sl->SetWorkingDirectory(
        QDir::toNativeSeparators(QFileInfo(exe).absolutePath())
            .toStdWString().c_str());
    sl->SetDescription(L"RunnerQt");
    sl->SetIconLocation(
        QDir::toNativeSeparators(exe).toStdWString().c_str(), 0);

    ComPtr store;
    if (FAILED(queryInterface(link.get(), IID_IPropertyStore,
                              store.put())))
        return false;
    PROPVARIANT pv;
    PropVariantInit(&pv);
    pv.vt = VT_LPWSTR;
    pv.pwszVal = const_cast<WCHAR *>(aumid.c_str());
    HRESULT hr = static_cast<IPropertyStore *>(store.get())
                     ->SetValue(PKEY_AppUserModel_ID, pv);
    // pv borrows aumid's buffer; do not PropVariantClear it.
    if (FAILED(hr)) return false;
    if (FAILED(static_cast<IPropertyStore *>(store.get())->Commit()))
        return false;

    ComPtr persist;
    if (FAILED(queryInterface(link.get(), IID_IPersistFile, persist.put())))
        return false;
    return SUCCEEDED(static_cast<IPersistFile *>(persist.get())
                         ->Save(path.toStdWString().c_str(), TRUE));
}

bool win_toast::show(const QString &title, const QString &body,
                     const QString &launch, bool sound,
                     std::function<void()> onActivated) {
    // GUI thread is STA (Qt/OleInitialize); S_FALSE = already
    // initialized in this apartment, which is fine.
    HRESULT initHr = RoInitialize(0 /* RO_INIT_SINGLETHREADED */);
    if (FAILED(initHr) && initHr != RPC_E_CHANGED_MODE) return false;
    const bool ownApartment = initHr == S_OK;
    auto finish = [ownApartment](bool ok) {
        if (ownApartment) RoUninitialize();
        return ok;
    };

    // XmlDocument + LoadXml
    ComPtr xmlDoc;
    {
        HString cls("Windows.Data.Xml.Dom.XmlDocument");
        if (!cls.h || FAILED(RoActivateInstance(cls.h, xmlDoc.put())))
            return finish(false);
    }
    ComPtr xmlIO;
    if (FAILED(queryInterface(xmlDoc.get(), IID_IXmlDocumentIO,
                              xmlIO.put())))
        return finish(false);
    {
        HString xml(toastXml(title, body, launch, sound));
        using Fn = HRESULT(WINAPI *)(void *, void *);
        if (!xml.h || FAILED(reinterpret_cast<Fn>(vtable(xmlIO.get())[6])(
                          xmlIO.get(), xml.h)))
            return finish(false);
    }

    // ToastNotification via its factory (takes the XmlDocument)
    ComPtr toastFactory, toast;
    {
        HString cls("Windows.UI.Notifications.ToastNotification");
        if (!cls.h || FAILED(RoGetActivationFactory(
                          cls.h, IID_IToastNotificationFactory,
                          toastFactory.put())))
            return finish(false);
    }
    {
        using Fn = HRESULT(WINAPI *)(void *, void *, void **);
        if (FAILED(reinterpret_cast<Fn>(vtable(toastFactory.get())[6])(
                toastFactory.get(), xmlDoc.get(), toast.put())))
            return finish(false);
    }

    // Click activation (in-process). Best effort: a toast without
    // the handler still shows and lands in Action Center.
    auto live = std::make_unique<LiveToast>();
    if (onActivated) {
        ComPtr toastIface;
        if (SUCCEEDED(queryInterface(toast.get(), IID_IToastNotification,
                                     toastIface.put()))) {
            auto *handler = new ActivatedHandler();
            handler->vt = ActivatedHandler::vtablePtr();
            handler->cb = std::move(onActivated);
            struct Token { int64_t value; } token{};
            using Fn = HRESULT(WINAPI *)(void *, void *, Token *);
            HRESULT hr = reinterpret_cast<Fn>(vtable(toastIface.get())[6])(
                toastIface.get(), handler, &token);
            if (SUCCEEDED(hr)) {
                live->handler = handler; // our initial ref
            } else {
                ActivatedHandler::release(handler);
            }
        }
    }

    // Notifier for our AUMID + Show
    ComPtr mgrFactory, notifier;
    {
        HString cls("Windows.UI.Notifications.ToastNotificationManager");
        if (!cls.h || FAILED(RoGetActivationFactory(
                          cls.h, IID_IToastNotificationManagerStatics,
                          mgrFactory.put())))
            return finish(false);
    }
    {
        HString aumid(QString::fromLatin1(appUserModelId()));
        using Fn = HRESULT(WINAPI *)(void *, void *, void **);
        // Slot 7 = CreateToastNotifierWithId (slot 6 is the
        // parameterless packaged-only overload).
        if (!aumid.h ||
            FAILED(reinterpret_cast<Fn>(vtable(mgrFactory.get())[7])(
                mgrFactory.get(), aumid.h, notifier.put())))
            return finish(false);
    }
    {
        using Fn = HRESULT(WINAPI *)(void *, void *);
        if (FAILED(reinterpret_cast<Fn>(vtable(notifier.get())[6])(
                notifier.get(), toast.get())))
            return finish(false);
    }

    // Keep notification + handler alive for a later click.
    live->notification.p = toast.p;
    toast.p = nullptr;
    {
        std::lock_guard<std::mutex> lock(g_liveMutex);
        g_live.push_back(std::move(live));
        if (g_live.size() > 32)
            g_live.erase(g_live.begin(),
                         g_live.begin() + (g_live.size() - 32));
    }
    return finish(true);
}
#endif // Q_OS_WIN
