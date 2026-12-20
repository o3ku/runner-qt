// Titlebar chat tabs: status dot + chat name + node name + close,
// in a horizontally scrolling strip. The + / settings / caption
// buttons live outside this widget and never move. Dragging a tab
// shows an insertion line and reorders on release; middle-click
// closes; right-click asks the owner for a context menu.
#pragma once

#include <QColor>
#include <QFontMetrics>
#include <QHBoxLayout>
#include <QMouseEvent>
#include <QPainter>
#include <QScrollArea>
#include <QScrollBar>
#include <QToolTip>
#include <QVector>
#include <QWheelEvent>
#include <QWidget>
#include <functional>
#include <vector>

#include "title_tabs_logic.h"

struct TitleTabInfo {
    QString title;   // chat name
    QString node;    // node name, smallFont grey after the title
    QString tooltip;
    QColor color;    // status dot
    bool active = false;
    bool bold = false; // unread / needsYou
};

class TitleTabBar : public QWidget {
    Q_OBJECT
public:
    std::function<void(int)> activated;
    std::function<void(int)> closeRequested;
    std::function<void(int, int)> moved; // from, to
    std::function<void(int, const QPoint &)> contextMenu;

    explicit TitleTabBar(QWidget *parent = nullptr) : QWidget(parent) {
        setObjectName("titleTabBar");
        auto *layout = new QHBoxLayout(this);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->setSpacing(0);
        scroll_ = new QScrollArea(this);
        scroll_->setObjectName("titleTabScroll");
        scroll_->setFrameShape(QFrame::NoFrame);
        scroll_->setWidgetResizable(false);
        scroll_->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
        scroll_->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        scroll_->viewport()->setObjectName("titleTabViewport");
        content_ = new QWidget(scroll_);
        content_->setObjectName("titleTabContent");
        contentLayout_ = new QHBoxLayout(content_);
        contentLayout_->setContentsMargins(0, 0, 0, 0);
        contentLayout_->setSpacing(0);
        scroll_->setWidget(content_);
        layout->addWidget(scroll_);
        // Thin overlay scrollbar: reserve no layout height, the
        // strip is exactly titlebar height.
        scroll_->horizontalScrollBar()->setStyleSheet(
            "QScrollBar:horizontal { height: 3px; background: transparent; }"
            "QScrollBar::handle:horizontal { background: #b9bcc6;"
            " border-radius: 0; min-width: 32px; }"
            "QScrollBar::add-line:horizontal,"
            "QScrollBar::sub-line:horizontal { width: 0; }");
        indicator_ = new QWidget(content_);
        indicator_->setObjectName("titleTabIndicator");
        indicator_->setStyleSheet("background: #00a66a;");
        indicator_->setFixedWidth(2);
        indicator_->hide();
    }

    // True when `pos` (this widget's coordinates) is over an
    // actual tab item. The empty remainder of the strip is
    // titlebar drag area, not client area: the strip stretches
    // across most of the titlebar, so treating all of it as
    // client made the window undraggable.
    bool isOverTab(const QPoint &pos) const {
        for (auto *item : items_) {
            QPoint topLeft = item->mapTo(const_cast<TitleTabBar *>(this),
                                         QPoint(0, 0));
            if (QRect(topLeft, item->size()).contains(pos)) return true;
        }
        return false;
    }

    void setTabs(const QVector<TitleTabInfo> &tabs) {
        bool sameShape = tabs.size() == items_.size();
        if (sameShape) {
            for (int i = 0; i < tabs.size(); ++i) {
                if (items_[i]->info().title != tabs[i].title ||
                    items_[i]->info().node != tabs[i].node) {
                    sameShape = false;
                    break;
                }
            }
        }
        if (!sameShape) rebuild(tabs);
        else
            for (int i = 0; i < tabs.size(); ++i)
                items_[i]->setInfo(tabs[i]);
        int active = -1;
        for (int i = 0; i < tabs.size(); ++i)
            if (tabs[i].active) active = i;
        if (active >= 0 && active != lastActive_) {
            lastActive_ = active;
            // After layout settles, scroll the active tab in.
            QMetaObject::invokeMethod(this, [this, active] {
                if (active < items_.size())
                    scroll_->ensureWidgetVisible(items_[active], 24, 0);
            }, Qt::QueuedConnection);
        }
        if (active < 0) lastActive_ = -1;
    }

protected:
    void wheelEvent(QWheelEvent *event) override {
        // Vertical wheel scrolls the tab strip horizontally.
        int delta = event->angleDelta().y() != 0
                        ? event->angleDelta().y()
                        : event->angleDelta().x();
        auto *bar = scroll_->horizontalScrollBar();
        bar->setValue(bar->value() - delta / 2);
        event->accept();
    }
    void resizeEvent(QResizeEvent *event) override {
        QWidget::resizeEvent(event);
        content_->setFixedHeight(height());
    }

private:
    class Item : public QWidget {
    public:
        Item(TitleTabBar *bar, int index, const TitleTabInfo &info)
            : QWidget(bar->content_), bar_(bar), index_(index),
              info_(info) {
            setMouseTracking(true);
            setToolTip(info.tooltip);
            // Explicit height: a plain QWidget's sizeHint is
            // (-1,-1), so the scroll content's sizeHint height
            // was 0 and the strip could collapse on Windows
            // before the first resizeEvent fixed it up.
            setFixedHeight(38);
            applyWidth();
        }
        QSize sizeHint() const override { return {width(), 38}; }
        const TitleTabInfo &info() const { return info_; }
        void setIndex(int i) { index_ = i; }
        void setInfo(const TitleTabInfo &info) {
            info_ = info;
            setToolTip(info.tooltip);
            applyWidth();
            update();
        }

    protected:
        void paintEvent(QPaintEvent *) override {
            QPainter p(this);
            QRect r = rect();
            if (info_.active) {
                // Terminal background + accent top line.
                p.fillRect(r, QColor(0xfa, 0xf4, 0xed));
                p.fillRect(QRect(r.left(), r.top(), r.width(), 2),
                           QColor(0x00, 0xa6, 0x6a));
            } else if (hover_) {
                p.fillRect(r, QColor(0xec, 0xed, 0xf1));
            }
            p.fillRect(QRect(r.right(), r.top() + 7, 1, r.height() - 14),
                       QColor(0xd9, 0xdb, 0xe1));
            // Status dot.
            p.setPen(Qt::NoPen);
            p.setBrush(info_.color);
            p.drawEllipse(QPoint(15, r.center().y()), 4, 4);
            int x = 26;
            int closeW = 24;
            QFont f = font();
            f.setBold(info_.bold || info_.active);
            p.setFont(f);
            QFontMetrics fm(f);
            QFont smallFont = font();
            smallFont.setPointSizeF(smallFont.pointSizeF() * 0.85);
            QFontMetrics sfm(smallFont);
            int nodeW = info_.node.isEmpty()
                            ? 0
                            : sfm.horizontalAdvance(info_.node) + 6;
            int titleW = qMax(0, r.width() - x - nodeW - closeW - 4);
            p.setPen(info_.active || info_.bold
                         ? QColor(0x1c, 0x1d, 0x22)
                         : QColor(0x3c, 0x3e, 0x47));
            p.drawText(QRect(x, r.top(), titleW, r.height()),
                       Qt::AlignVCenter | Qt::AlignLeft,
                       fm.elidedText(info_.title, Qt::ElideRight,
                                     titleW));
            if (!info_.node.isEmpty()) {
                p.setFont(smallFont);
                p.setPen(QColor(0x8a, 0x8d, 0x99));
                int nx = x + qMin(fm.horizontalAdvance(info_.title),
                                  titleW) + 6;
                p.drawText(QRect(nx, r.top(), nodeW, r.height()),
                           Qt::AlignVCenter | Qt::AlignLeft,
                           info_.node);
            }
            // Close × (always visible, brighter on hover).
            QRect close = closeRect();
            if (closeHover_)
                p.fillRect(close, QColor(0xe8, 0x11, 0x23));
            p.setPen(closeHover_ ? Qt::white
                                 : QColor(0x8a, 0x8d, 0x99));
            QFont cf = font();
            cf.setPointSize(11);
            p.setFont(cf);
            p.drawText(close, Qt::AlignCenter, QStringLiteral("×"));
        }
        void enterEvent(QEnterEvent *) override {
            hover_ = true;
            update();
        }
        void leaveEvent(QEvent *) override {
            hover_ = false;
            closeHover_ = false;
            update();
        }
        void mouseMoveEvent(QMouseEvent *event) override {
            bool ch = closeRect().contains(event->pos());
            if (ch != closeHover_) {
                closeHover_ = ch;
                update();
            }
            if (pressing_ && !dragging_ &&
                (event->pos() - pressPos_).manhattanLength() > 6)
                dragging_ = true;
            if (dragging_)
                bar_->dragMoved(index_, mapTo(bar_->content_,
                                              event->pos()).x());
        }
        void mousePressEvent(QMouseEvent *event) override {
            if (event->button() == Qt::MiddleButton) {
                if (bar_->closeRequested) bar_->closeRequested(index_);
                return;
            }
            if (event->button() == Qt::RightButton) {
                if (bar_->contextMenu)
                    bar_->contextMenu(index_,
                                      event->globalPosition().toPoint());
                return;
            }
            if (event->button() != Qt::LeftButton) return;
            if (closeRect().contains(event->pos())) {
                if (bar_->closeRequested) bar_->closeRequested(index_);
                return;
            }
            pressing_ = true;
            dragging_ = false;
            pressPos_ = event->pos();
            if (bar_->activated) bar_->activated(index_);
        }
        void mouseReleaseEvent(QMouseEvent *event) override {
            if (event->button() != Qt::LeftButton) return;
            if (dragging_)
                bar_->dragEnded(index_, mapTo(bar_->content_,
                                              event->pos()).x());
            pressing_ = false;
            dragging_ = false;
        }

    private:
        QRect closeRect() const {
            return QRect(width() - 26, (height() - 20) / 2, 20, 20);
        }
        void applyWidth() {
            QFont f = font();
            f.setBold(true);
            QFontMetrics fm(f);
            QFont smallFont = font();
            smallFont.setPointSizeF(smallFont.pointSizeF() * 0.85);
            int content = 26 + fm.horizontalAdvance(info_.title) +
                          (info_.node.isEmpty()
                               ? 0
                               : QFontMetrics(smallFont).horizontalAdvance(
                                         info_.node) + 6) +
                          28;
            setFixedWidth(title_tabs_logic::tabWidth(content));
        }
        TitleTabBar *bar_;
        int index_;
        TitleTabInfo info_;
        bool hover_ = false, closeHover_ = false;
        bool pressing_ = false, dragging_ = false;
        QPoint pressPos_;
    };

    void rebuild(const QVector<TitleTabInfo> &tabs) {
        while (contentLayout_->count() > 0)
            delete contentLayout_->takeAt(0);
        for (auto *item : items_) item->deleteLater();
        items_.clear();
        for (int i = 0; i < tabs.size(); ++i) {
            auto *item = new Item(this, i, tabs[i]);
            items_.append(item);
            contentLayout_->addWidget(item);
        }
        contentLayout_->addStretch();
        content_->adjustSize();
        // Pin to the strip height explicitly; height() here can
        // still be the pre-layout default when tabs are restored
        // before the window is shown.
        content_->setFixedHeight(38);
        content_->resize(content_->sizeHint().width(), 38);
    }
    int dropTarget(int x) {
        std::vector<int> lefts, rights;
        for (auto *item : items_) {
            lefts.push_back(item->x());
            rights.push_back(item->x() + item->width());
        }
        return title_tabs_logic::dropIndex(lefts, rights, x);
    }
    void dragMoved(int from, int x) {
        int to = dropTarget(x);
        if (to < 0 || items_.isEmpty()) return;
        int ix = to <= from ? items_[to]->x()
                            : items_[to]->x() + items_[to]->width() - 2;
        indicator_->setGeometry(ix, 0, 2, height());
        indicator_->show();
        indicator_->raise();
    }
    void dragEnded(int from, int x) {
        indicator_->hide();
        int to = dropTarget(x);
        if (to >= 0 && to != from && moved) moved(from, to);
    }

    QScrollArea *scroll_ = nullptr;
    QWidget *content_ = nullptr;
    QHBoxLayout *contentLayout_ = nullptr;
    QWidget *indicator_ = nullptr;
    QVector<Item *> items_;
    int lastActive_ = -1;
};
