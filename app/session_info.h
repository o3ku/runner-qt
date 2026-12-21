// Shared session/node data + icon/status helpers for the minimal
// layout (titlebar tabs, + picker, command palette).
#pragma once

#include <QColor>
#include <QFile>
#include <QIcon>
#include <QPainter>
#include <QPixmap>
#include <QString>
#include <QSvgRenderer>

inline QIcon runnerIcon(const char *name) {
    return QIcon(QStringLiteral(":/icons/") + QLatin1String(name));
}
// Tint an SVG icon to a status color (icons are stroke paths;
// recolor by painting alpha mask). strokeWidth > 0 re-renders the
// SVG with a thicker stroke (picker icons carry status by colour
// alone, no backing chip, so the stroke itself must read).
inline QPixmap tintedPixmap(const char *name, const QColor &color,
                            int size = 16, qreal strokeWidth = 0) {
    QPixmap src(size, size);
    src.fill(Qt::transparent);
    bool rendered = false;
    if (strokeWidth > 0) {
        QFile f(QStringLiteral(":/icons/") + QLatin1String(name));
        if (f.open(QIODevice::ReadOnly)) {
            QString svg = QString::fromUtf8(f.readAll());
            svg.replace(QStringLiteral("stroke-width=\"2\""),
                        QStringLiteral("stroke-width=\"%1\"")
                            .arg(strokeWidth));
            QSvgRenderer renderer(svg.toUtf8());
            if (renderer.isValid()) {
                QPainter rp(&src);
                renderer.render(&rp, QRectF(0, 0, size, size));
                rendered = true;
            }
        }
    }
    if (!rendered)
        src = runnerIcon(name).pixmap(size, size);
    QPixmap out(src.size());
    out.fill(Qt::transparent);
    QPainter p(&out);
    p.drawPixmap(0, 0, src);
    p.setCompositionMode(QPainter::CompositionMode_SourceIn);
    p.fillRect(out.rect(), color);
    return out;
}
// iOS status scheme.
inline QColor statusColor(const QString &status, bool unread,
                          bool flashOn) {
    if (status == "error") return QColor(0xd3, 0x2f, 0x2f);
    if (status == "needsYou" || unread) return QColor(0xe0, 0x7b, 0x00);
    if (status == "working") return QColor(0x00, 0xa6, 0x6a);
    if (status == "starting")
        return flashOn ? QColor(0x00, 0xa6, 0x6a)
                       : QColor(0xc3, 0xc6, 0xcf);
    if (status == "stopped") return QColor(0xc3, 0xc6, 0xcf);
    return QColor(0x8a, 0x8d, 0x99); // idle
}

struct ChatInfo {
    QString host, session, tab, title, status, kind, runtime, cwd,
        project;
    QString branch, commit, checkoutTop;
    bool unread = false;
    bool isShell() const { return kind == "shell"; }
    bool operator==(const ChatInfo &o) const {
        return host == o.host && session == o.session &&
               tab == o.tab && title == o.title &&
               status == o.status && kind == o.kind &&
               runtime == o.runtime && cwd == o.cwd &&
               project == o.project && branch == o.branch &&
               commit == o.commit && checkoutTop == o.checkoutTop &&
               unread == o.unread;
    }
    bool operator!=(const ChatInfo &o) const { return !(*this == o); }
};

// Short route tag shown after the node name in the + picker;
// empty when not connected.
inline QString routeShortLabel(const QString &route) {
    if (route == "lan" || route == "tailscale")
        return QStringLiteral("直连");
    if (route == "relay") return QStringLiteral("中继");
    if (route == "local") return QStringLiteral("本地进程");
    return {};
}
// Tooltip spelling the route out (picker node row, tab tooltip).
inline QString routeTooltip(const QString &route,
                            const QString &endpoint) {
    if (route == "lan")
        return QStringLiteral("局域网直连 ") + endpoint;
    if (route == "tailscale")
        return QStringLiteral("Tailscale 直连 ") + endpoint;
    if (route == "relay") return QStringLiteral("经 hub 中继");
    if (route == "local")
        return QStringLiteral("本地 Runner 进程（命名管道）");
    return {};
}
