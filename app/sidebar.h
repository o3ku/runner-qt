// Left sidebar model/view: nodes -> sessions, incremental updates.
// The model diffs each incoming snapshot against current state and
// emits only insert/remove/move/dataChanged for actual changes, so
// expansion, selection and scroll position survive refreshes.
#pragma once

#include <QAbstractItemModel>
#include <QIcon>
#include <QMouseEvent>
#include <QPainter>
#include <QStyledItemDelegate>
#include <QTreeView>
#include <QVector>
#include <algorithm>
#include <functional>

inline QIcon runnerIcon(const char *name) {
    return QIcon(QStringLiteral(":/icons/") + QLatin1String(name));
}
// Tint an SVG icon to a status color (icons are stroke paths;
// recolor by painting alpha mask).
inline QPixmap tintedPixmap(const char *name, const QColor &color, int size = 16) {
    QPixmap src = runnerIcon(name).pixmap(size, size);
    QPixmap out(src.size());
    out.fill(Qt::transparent);
    QPainter p(&out);
    p.drawPixmap(0, 0, src);
    p.setCompositionMode(QPainter::CompositionMode_SourceIn);
    p.fillRect(out.rect(), color);
    return out;
}
// iOS status scheme.
inline QColor statusColor(const QString &status, bool unread, bool flashOn) {
    if (status == "error") return QColor(0xd3, 0x2f, 0x2f);
    if (status == "needsYou" || unread) return QColor(0xe0, 0x7b, 0x00);
    if (status == "working") return QColor(0x00, 0xa6, 0x6a);
    if (status == "starting")
        return flashOn ? QColor(0x00, 0xa6, 0x6a) : QColor(0xc3, 0xc6, 0xcf);
    if (status == "stopped") return QColor(0xc3, 0xc6, 0xcf);
    return QColor(0x8a, 0x8d, 0x99); // idle
}

struct ChatInfo {
    QString host, session, tab, title, status, kind, runtime, cwd, project;
    QString branch, commit, checkoutTop;
    bool unread = false;
    bool isShell() const { return kind == "shell"; }
    bool operator==(const ChatInfo &o) const {
        return host == o.host && session == o.session && tab == o.tab &&
               title == o.title && status == o.status && kind == o.kind &&
               runtime == o.runtime && cwd == o.cwd && project == o.project &&
               branch == o.branch && commit == o.commit &&
               checkoutTop == o.checkoutTop && unread == o.unread;
    }
    bool operator!=(const ChatInfo &o) const { return !(*this == o); }
};

struct SidebarNode {
    quint64 uid = 0; // stable identity for child indexes
    QString id, name;
    bool online = false, isSelf = false, paired = false;
    // Current connection route: "lan" | "tailscale" | "relay" | ""
    // (not connected), plus the direct endpoint when direct.
    QString route, routeEndpoint;
    QVector<ChatInfo> sessions; // status priority order (see sessionsOf)
    bool sameHeader(const SidebarNode &o) const {
        return id == o.id && name == o.name && online == o.online &&
               isSelf == o.isSelf && paired == o.paired &&
               route == o.route && routeEndpoint == o.routeEndpoint;
    }
};

// Short route tag painted after the node name; empty when offline.
inline QString routeShortLabel(const QString &route) {
    if (route == "lan" || route == "tailscale")
        return QStringLiteral("直连");
    if (route == "relay") return QStringLiteral("中继");
    return {};
}
// Node-row tooltip spelling the route out.
inline QString routeTooltip(const QString &route, const QString &endpoint) {
    if (route == "lan")
        return QStringLiteral("局域网直连 ") + endpoint;
    if (route == "tailscale")
        return QStringLiteral("Tailscale 直连 ") + endpoint;
    if (route == "relay") return QStringLiteral("经 hub 中继");
    return {};
}

class SidebarModel : public QAbstractItemModel {
    Q_OBJECT
public:
    enum Role {
        NodeIdRole = Qt::UserRole + 1,
        KindRole,    // "node" | "chat"
        SessionRole,
    };
    explicit SidebarModel(QObject *parent = nullptr)
        : QAbstractItemModel(parent) {}

    // Diff-apply a full snapshot (already ordered by caller).
    void sync(QVector<SidebarNode> next) {
        syncRows(QModelIndex(), nodes_, next,
                 [](const SidebarNode &n) { return n.id; },
                 [this](int row, SidebarNode &cur, const SidebarNode &inc) {
                     bool headerChanged = !cur.sameHeader(inc);
                     cur.name = inc.name;
                     cur.online = inc.online;
                     cur.isSelf = inc.isSelf;
                     cur.paired = inc.paired;
                     cur.route = inc.route;
                     cur.routeEndpoint = inc.routeEndpoint;
                     if (headerChanged) {
                         QModelIndex idx = index(row, 0);
                         emit dataChanged(idx, idx);
                     }
                     syncSessions(row, cur.sessions, inc.sessions);
                 });
    }

    // Flash "starting" icons: repaint only those rows.
    void setFlash(bool on) {
        if (flashOn_ == on) return;
        flashOn_ = on;
        for (int r = 0; r < nodes_.size(); ++r)
            for (int s = 0; s < nodes_[r].sessions.size(); ++s)
                if (nodes_[r].sessions[s].status == "starting") {
                    QModelIndex idx = index(s, 0, index(r, 0));
                    emit dataChanged(idx, idx);
                }
    }
    bool flashOn() const { return flashOn_; }

    const SidebarNode *nodeAt(const QModelIndex &idx) const {
        if (!idx.isValid() || idx.parent().isValid() ||
            idx.row() >= nodes_.size())
            return nullptr;
        return &nodes_[idx.row()];
    }
    const ChatInfo *chatAt(const QModelIndex &idx) const {
        if (!idx.isValid() || idx.internalId() == 0) return nullptr;
        for (const auto &n : nodes_)
            if (n.uid == idx.internalId()) {
                if (idx.row() >= n.sessions.size()) return nullptr;
                return &n.sessions[idx.row()];
            }
        return nullptr;
    }
    QModelIndex indexForNode(const QString &host) const {
        for (int r = 0; r < nodes_.size(); ++r)
            if (nodes_[r].id == host) return index(r, 0);
        return {};
    }
    QModelIndex indexForSession(const QString &host,
                                const QString &session) const {
        for (int r = 0; r < nodes_.size(); ++r) {
            if (nodes_[r].id != host) continue;
            for (int s = 0; s < nodes_[r].sessions.size(); ++s)
                if (nodes_[r].sessions[s].session == session)
                    return index(s, 0, index(r, 0));
        }
        return {};
    }

    QModelIndex index(int row, int column,
                      const QModelIndex &parent = {}) const override {
        if (column != 0 || row < 0) return {};
        if (!parent.isValid()) {
            if (row >= nodes_.size()) return {};
            return createIndex(row, column, quintptr(0));
        }
        if (parent.parent().isValid()) return {};
        int r = parent.row();
        if (r >= nodes_.size() || row >= nodes_[r].sessions.size())
            return {};
        return createIndex(row, column, quintptr(nodes_[r].uid));
    }
    QModelIndex parent(const QModelIndex &idx) const override {
        if (!idx.isValid() || idx.internalId() == 0) return {};
        for (int r = 0; r < nodes_.size(); ++r)
            if (nodes_[r].uid == idx.internalId())
                return createIndex(r, 0, quintptr(0));
        return {};
    }
    int rowCount(const QModelIndex &parent = {}) const override {
        if (!parent.isValid()) return int(nodes_.size());
        if (parent.parent().isValid()) return 0;
        int r = parent.row();
        return r < nodes_.size() ? int(nodes_[r].sessions.size()) : 0;
    }
    int columnCount(const QModelIndex & = {}) const override { return 1; }
    QVariant data(const QModelIndex &idx, int role) const override {
        if (const SidebarNode *n = nodeAt(idx)) {
            if (role == NodeIdRole) return n->id;
            if (role == KindRole) return QStringLiteral("node");
            if (role == Qt::DisplayRole) return n->name;
            if (role == Qt::ToolTipRole) {
                QString tip = routeTooltip(n->route, n->routeEndpoint);
                if (!tip.isEmpty()) return tip;
            }
        } else if (const ChatInfo *c = chatAt(idx)) {
            if (role == NodeIdRole) return c->host;
            if (role == KindRole) return QStringLiteral("chat");
            if (role == SessionRole) return c->session;
            if (role == Qt::DisplayRole) return c->title;
        }
        return {};
    }
    Qt::ItemFlags flags(const QModelIndex &idx) const override {
        return idx.isValid() ? Qt::ItemIsEnabled | Qt::ItemIsSelectable
                             : Qt::NoItemFlags;
    }

private:
    QVector<SidebarNode> nodes_;
    quint64 nextUid_ = 1;
    bool flashOn_ = true;

    void syncSessions(int nodeRow, QVector<ChatInfo> &cur,
                      const QVector<ChatInfo> &inc) {
        syncRows(index(nodeRow, 0), cur, inc,
                 [](const ChatInfo &c) { return c.session; },
                 [this, nodeRow](int row, ChatInfo &c, const ChatInfo &n) {
                     if (c != n) {
                         c = n;
                         QModelIndex idx = index(row, 0, index(nodeRow, 0));
                         emit dataChanged(idx, idx);
                     }
                 });
    }

    // Generic keyed diff: remove vanished, move/insert to match
    // incoming order, update survivors in place.
    template <typename T, typename KeyFn, typename UpdateFn>
    void syncRows(const QModelIndex &parent, QVector<T> &cur,
                  const QVector<T> &inc, KeyFn key, UpdateFn update) {
        for (int i = int(cur.size()) - 1; i >= 0; --i) {
            bool kept = std::any_of(inc.begin(), inc.end(), [&](const T &t) {
                return key(t) == key(cur[i]);
            });
            if (!kept) {
                beginRemoveRows(parent, i, i);
                cur.removeAt(i);
                endRemoveRows();
            }
        }
        for (int i = 0; i < inc.size(); ++i) {
            if (i < cur.size() && key(cur[i]) == key(inc[i])) {
                update(i, cur[i], inc[i]);
                continue;
            }
            int found = -1;
            for (int j = i + 1; j < cur.size(); ++j)
                if (key(cur[j]) == key(inc[i])) { found = j; break; }
            if (found >= 0) {
                beginMoveRows(parent, found, found, parent, i);
                cur.move(found, i);
                endMoveRows();
                update(i, cur[i], inc[i]);
            } else {
                beginInsertRows(parent, i, i);
                cur.insert(i, inc[i]);
                if constexpr (std::is_same_v<T, SidebarNode>)
                    cur[i].uid = nextUid_++;
                endInsertRows();
                // New node: sessions arrive with it; no child
                // notifications needed beyond the insert itself.
                if constexpr (std::is_same_v<T, SidebarNode>)
                    update(i, cur[i], inc[i]);
            }
        }
    }
};

// Delegate paints node rows (icon, name, 本机 tag, + button) and
// two-line session rows; + clicks go through editorEvent.
class SidebarDelegate : public QStyledItemDelegate {
    Q_OBJECT
public:
    std::function<void(const QString &host, const QPoint &globalTop)>
        plusClicked;
signals:
    void hoverChanged(const QModelIndex &idx);
public:
    explicit SidebarDelegate(SidebarModel *model, QObject *parent = nullptr)
        : QStyledItemDelegate(parent), model_(model) {}

    static QRect plusRect(const QRect &row) {
        return QRect(row.right() - 28, row.center().y() - 12, 24, 24);
    }

    QSize sizeHint(const QStyleOptionViewItem &option,
                   const QModelIndex &idx) const override {
        return QSize(option.rect.width(),
                     idx.parent().isValid() ? 40 : 30);
    }

    void paint(QPainter *p, const QStyleOptionViewItem &option,
               const QModelIndex &idx) const override {
        QStyleOptionViewItem opt = option;
        initStyleOption(&opt, idx);
        const QRect r = opt.rect;
        if (opt.state & QStyle::State_Selected)
            p->fillRect(r, QColor(0xd6, 0xd9, 0xe0));
        else if (opt.state & QStyle::State_MouseOver)
            p->fillRect(r, QColor(0xec, 0xee, 0xf2));
        p->save();
        if (const SidebarNode *n = model_->nodeAt(idx)) {
            QColor color = n->isSelf ? QColor(0x00, 0xa6, 0x6a)
                           : n->online ? QColor(0x1c, 0x1d, 0x22)
                                       : QColor(0xc3, 0xc6, 0xcf);
            p->drawPixmap(r.left() + 10, r.center().y() - 8,
                          tintedPixmap(n->isSelf ? "laptop.svg" : "server.svg",
                                       color));
            QFont f = opt.font;
            f.setBold(true);
            p->setFont(f);
            p->setPen(!n->online && !n->isSelf ? QColor(0x9a, 0x9d, 0xaa)
                                               : QColor(0x1c, 0x1d, 0x22));
            int x = r.left() + 32;
            QString routeTag = routeShortLabel(n->route);
            int tagReserve = (n->isSelf ? 34 : 0) +
                             (routeTag.isEmpty() ? 0 : 34);
            QRect textRect(x, r.top(),
                           qMax(0, r.width() - 32 - 32 - tagReserve),
                           r.height());
            p->drawText(textRect, Qt::AlignVCenter | Qt::AlignLeft,
                        p->fontMetrics().elidedText(n->name, Qt::ElideRight,
                                                    textRect.width()));
            int tagX = x + qMin(p->fontMetrics().horizontalAdvance(n->name),
                                textRect.width()) + 6;
            QFont smallFont = opt.font;
            smallFont.setPointSizeF(smallFont.pointSizeF() * 0.85);
            if (n->isSelf) {
                p->setFont(smallFont);
                p->setPen(QColor(0x8a, 0x8d, 0x99));
                p->drawText(QRect(tagX, r.top(), 40, r.height()),
                            Qt::AlignVCenter | Qt::AlignLeft,
                            QStringLiteral("本机"));
                tagX += 28;
            }
            if (!routeTag.isEmpty()) {
                p->setFont(smallFont);
                p->setPen(n->route == "relay" ? QColor(0x8a, 0x8d, 0x99)
                                              : QColor(0x00, 0xa6, 0x6a));
                p->drawText(QRect(tagX, r.top(), 40, r.height()),
                            Qt::AlignVCenter | Qt::AlignLeft, routeTag);
            }
            if (n->online || n->isSelf) {
                QRect plus = plusRect(r);
                bool hover = opt.state & QStyle::State_MouseOver &&
                             plus.contains(hoverPos_);
                if (hover) p->fillRect(plus, QColor(0x00, 0xa6, 0x6a));
                p->setPen(hover ? Qt::white : QColor(0x5f, 0x61, 0x6b));
                QFont pf = opt.font;
                pf.setPointSize(15);
                p->setFont(pf);
                p->drawText(plus, Qt::AlignCenter, QStringLiteral("+"));
            }
        } else if (const ChatInfo *c = model_->chatAt(idx)) {
            p->drawPixmap(r.left() + 28, r.top() + 4,
                          tintedPixmap(c->isShell() ? "terminal.svg" : "bot.svg",
                                       statusColor(c->status, c->unread,
                                                   model_->flashOn())));
            int x = r.left() + 28 + 23;
            QFont f = opt.font;
            if (c->unread || c->status == "needsYou") f.setBold(true);
            p->setFont(f);
            p->setPen(c->status == "stopped" ? QColor(0x8a, 0x8d, 0x99)
                                             : QColor(0x1c, 0x1d, 0x22));
            int w = r.right() - x - 8;
            p->drawText(QRect(x, r.top() + 3, w, 18),
                        Qt::AlignVCenter | Qt::AlignLeft,
                        p->fontMetrics().elidedText(c->title, Qt::ElideRight, w));
            QString sub = c->project;
            if (!c->cwd.isEmpty())
                sub = sub.isEmpty() ? c->cwd : sub + " · " + c->cwd;
            if (!sub.isEmpty()) {
                QFont smallFont = opt.font;
                smallFont.setPointSizeF(smallFont.pointSizeF() * 0.85);
                p->setFont(smallFont);
                p->setPen(QColor(0x8a, 0x8d, 0x99));
                p->drawText(QRect(x, r.top() + 21, w, 16),
                            Qt::AlignVCenter | Qt::AlignLeft,
                            p->fontMetrics().elidedText(sub, Qt::ElideRight, w));
            }
        }
        p->restore();
    }

    bool editorEvent(QEvent *event, QAbstractItemModel *,
                     const QStyleOptionViewItem &option,
                     const QModelIndex &idx) override {
        if (event->type() == QEvent::MouseButtonRelease) {
            auto *me = static_cast<QMouseEvent *>(event);
            const SidebarNode *n = model_->nodeAt(idx);
            if (n && (n->online || n->isSelf) &&
                plusRect(option.rect).contains(me->pos())) {
                if (plusClicked)
                    plusClicked(n->id,
                                me->globalPosition().toPoint() -
                                    QPoint(me->pos().x() - option.rect.left(),
                                           me->pos().y() - option.rect.top()));
                return true;
            }
        }
        if (event->type() == QEvent::MouseMove) {
            bool was = plusRect(option.rect).contains(hoverPos_);
            hoverPos_ = static_cast<QMouseEvent *>(event)->pos();
            if (was != plusRect(option.rect).contains(hoverPos_))
                emit hoverChanged(idx);
        }
        return false;
    }

private:
    SidebarModel *model_;
    QPoint hoverPos_{-1, -1};
};
