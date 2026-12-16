// See window_frame.h for provenance and license (MIT, LingCore).
#include "window_frame.h"

#include <QAbstractButton>
#include <QWidget>

#ifdef Q_OS_WIN
#include <windows.h>
#include <windowsx.h>
#include <commctrl.h>
#include <dwmapi.h>
#endif

struct WindowFrame::Impl {
    QPointer<QWidget> window;
    QPointer<QWidget> titleBar;
    QPointer<QWidget> maximizeButton;
    bool maxHovered = false;
    bool maxPressed = false;
#ifdef Q_OS_WIN
    HWND hwnd = nullptr;
#endif
};

#ifdef Q_OS_WIN
namespace {

bool covers(QWidget *widget, QPoint windowPos) {
    if (!widget || !widget->isVisible()) return false;
    QRect rect(widget->mapTo(widget->window(), QPoint(0, 0)), widget->size());
    return rect.contains(windowPos);
}

LRESULT CALLBACK frameProc(HWND hwnd, UINT message, WPARAM wParam,
                           LPARAM lParam, UINT_PTR, DWORD_PTR data) {
    auto *frame = reinterpret_cast<WindowFrame *>(data);
    auto *impl = frame->impl();
    switch (message) {
    case WM_NCCALCSIZE:
        // Whole frame is client area; maximised, clamp to the work
        // area (the window overhangs by its frame). (WinShun)
        if (wParam && ::IsZoomed(hwnd)) {
            RECT &rect = reinterpret_cast<NCCALCSIZE_PARAMS *>(lParam)->rgrc[0];
            MONITORINFO info{sizeof info};
            const RECT window = rect;
            if (::GetMonitorInfoW(::MonitorFromRect(&window, MONITOR_DEFAULTTONEAREST), &info))
                ::IntersectRect(&rect, &window, &info.rcWork);
        }
        return 0;
    case WM_NCPAINT:
    case 0x00AE: // WM_NCUAHDRAWCAPTION
    case 0x00AF: // WM_NCUAHDRAWFRAME
        return 0; // DWM owns border & shadow; no GDI chrome.
    case WM_NCACTIVATE:
        ::DefSubclassProc(hwnd, message, wParam, static_cast<LPARAM>(-1));
        return ::DefWindowProcW(hwnd, message, wParam, -1);
    case WM_NCHITTEST: {
        POINT point{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
        ::ScreenToClient(hwnd, &point);
        const qreal dpr = impl->window ? impl->window->devicePixelRatioF() : 1.0;
        QPoint pos(int(point.x / dpr), int(point.y / dpr));
        bool onMax = covers(impl->maximizeButton, pos);
        bool onButton = false;
        if (impl->titleBar) {
            for (QWidget *child : impl->titleBar->findChildren<QWidget *>())
                if (qobject_cast<QAbstractButton *>(child) && covers(child, pos))
                    onButton = true;
        }
        if (!::IsZoomed(hwnd)) {
            RECT client{};
            ::GetClientRect(hwnd, &client);
            const UINT dpi = ::GetDpiForWindow(hwnd);
            const int edge = ::GetSystemMetricsForDpi(SM_CXSIZEFRAME, dpi)
                           + ::GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi);
            const bool top = point.y < edge;
            const bool sides = top || !onButton;
            const bool left = sides && point.x < edge;
            const bool right = sides && point.x >= client.right - edge;
            if (top) return left ? HTTOPLEFT : right ? HTTOPRIGHT : HTTOP;
            if (point.y >= client.bottom - edge)
                return left ? HTBOTTOMLEFT : right ? HTBOTTOMRIGHT : HTBOTTOM;
            if (left) return HTLEFT;
            if (right) return HTRIGHT;
        }
        if (onMax) return HTMAXBUTTON;
        if (onButton) return HTCLIENT;
        if (covers(impl->titleBar, pos)) return HTCAPTION;
        return HTCLIENT;
    }
    case WM_NCMOUSEMOVE:
    case WM_NCMOUSELEAVE: {
        bool hovered = message == WM_NCMOUSEMOVE && wParam == HTMAXBUTTON;
        if (hovered != impl->maxHovered) {
            impl->maxHovered = hovered;
            if (!hovered) impl->maxPressed = false;
            emit frame->maximizeStateChanged(impl->maxHovered, impl->maxPressed);
        }
        break;
    }
    case WM_NCLBUTTONDOWN:
        if (wParam == HTMAXBUTTON) {
            impl->maxPressed = true;
            emit frame->maximizeStateChanged(true, true);
            return 0;
        }
        break;
    case WM_NCLBUTTONUP:
        if (wParam == HTMAXBUTTON && impl->maxPressed) {
            impl->maxPressed = false;
            emit frame->maximizeStateChanged(true, false);
            ::PostMessageW(hwnd, WM_SYSCOMMAND,
                           ::IsZoomed(hwnd) ? SC_RESTORE : SC_MAXIMIZE, 0);
            return 0;
        }
        break;
    }
    return ::DefSubclassProc(hwnd, message, wParam, lParam);
}

} // namespace
#endif // Q_OS_WIN

WindowFrame::WindowFrame(QWidget *window, QWidget *titleBar,
                         QWidget *maximizeButton, QObject *parent)
    : QObject(parent), impl_(new Impl) {
    impl_->window = window;
    impl_->titleBar = titleBar;
    impl_->maximizeButton = maximizeButton;
#ifdef Q_OS_WIN
    impl_->hwnd = reinterpret_cast<HWND>(window->winId());
    ::SetWindowSubclass(impl_->hwnd, &frameProc, 0,
                        reinterpret_cast<DWORD_PTR>(this));
    // A normal overlapped window for Windows (snap, animations,
    // window menu); the frame itself is client area (WM_NCCALCSIZE).
    LONG_PTR style = ::GetWindowLongPtrW(impl_->hwnd, GWL_STYLE);
    style = (style & ~WS_POPUP) | WS_OVERLAPPEDWINDOW;
    ::SetWindowLongPtrW(impl_->hwnd, GWL_STYLE, style);
    ::SetWindowPos(impl_->hwnd, nullptr, 0, 0, 0, 0,
                   SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE
                       | SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_NOACTIVATE);
    MARGINS margins = {0, 0, 1, 0};
    DwmExtendFrameIntoClientArea(impl_->hwnd, &margins);
#endif
}

WindowFrame::~WindowFrame() {
#ifdef Q_OS_WIN
    if (impl_->hwnd)
        ::RemoveWindowSubclass(impl_->hwnd, &frameProc, 0);
#endif
    delete impl_;
}
