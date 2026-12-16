// Runner Qt client prototype: left nodes+chats, center terminal,
// right session info. Rust core speaks the companion protocol;
// this UI only exchanges JSON with it.
#include <QAction>
#include <QApplication>
#include <QCloseEvent>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFontComboBox>
#include <QFormLayout>
#include <QSettings>
#include <QSpinBox>
#include <QInputDialog>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QMainWindow>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QSplitter>
#include <QStatusBar>
#include <QTimer>
#include <QAbstractButton>
#include <QTreeWidget>
#include <QUrl>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QMouseEvent>
#include <QToolButton>
#include <QWindow>
#ifdef Q_OS_WIN
#include <windows.h>
#include <dwmapi.h>
#endif

#include "runner_qt_core.h"
#include "panel_layout.h"
#include "terminal.h"
#include "window_frame.h"

// Light theme after upstream Runner Light (theme.rs RUNNER_LIGHT):
// bg #f2f3f5, panel #f8f8fa, sidebar #e2e4e9, line #d9dbe1,
// fg #1c1d22, fg2 #5f616b, accent #00a66a. Square corners throughout.
static const char *kLightStyle = R"(
QMainWindow, QWidget { background: #f2f3f5; color: #1c1d22; }
#titleBar { background: #f8f8fa; border-bottom: 1px solid #d9dbe1; }
#titleBar QLabel { color: #5f616b; font-weight: 600; }
#titleBar QToolButton { background: transparent; border: none; border-radius: 0;
                        padding: 4px 10px; color: #1c1d22; }
#titleBar QToolButton:hover { background: #ecedf1; }
#titleBar QToolButton:checked { background: #e2e4e9; color: #1c1d22; }
#captionButton { background: transparent; border: none; border-radius: 0;
                 color: #5f616b; padding: 0; }
#captionButton:hover, #captionButton[hovered="true"] { background: #ecedf1; color: #1c1d22; }
#captionButton[pressed="true"] { background: #d6d9e0; }
#closeButton { background: transparent; border: none; border-radius: 0;
               color: #5f616b; padding: 0; }
#closeButton:hover { background: #e53935; color: #ffffff; }
QStatusBar { background: #f8f8fa; border-top: 1px solid #d9dbe1; color: #5f616b; }
QStatusBar::item { border: none; }
QTreeWidget { background: #e2e4e9; border: none; outline: none;
              selection-background-color: #d6d9e0; selection-color: #1c1d22; }
QTreeWidget::item { padding: 3px 4px; border: none; }
QTreeWidget::item:hover { background: #eceef2; }
QTreeWidget::item:selected { background: #d6d9e0; color: #1c1d22; }
QTreeWidget::branch { background: #e2e4e9; }
QSplitter::handle { background: #d9dbe1; }
QSplitter::handle:horizontal { width: 1px; }
QPushButton { background: #ffffff; border: 1px solid #c6c9d1; border-radius: 0;
              padding: 5px 14px; color: #1c1d22; }
QPushButton:hover { background: #ecedf1; }
QPushButton:pressed { background: #d6d9e0; }
QMenu { background: #f8f8fa; border: 1px solid #cdd0d7; color: #1c1d22; }
QMenu::item { padding: 5px 24px 5px 12px; }
QMenu::item:selected { background: #d6d9e0; }
QLineEdit, QSpinBox, QComboBox { background: #ffffff; border: 1px solid #c6c9d1;
              border-radius: 0; padding: 3px 6px; color: #1c1d22; }
QDialog, QMessageBox { background: #f8f8fa; }
QLabel { background: transparent; }
QScrollBar:vertical { background: transparent; width: 8px; margin: 0; }
QScrollBar:horizontal { background: transparent; height: 8px; margin: 0; }
QScrollBar::handle:horizontal { background: #c6c9d1; border-radius: 0; min-width: 24px; }
QScrollBar::add-line:horizontal, QScrollBar::sub-line:horizontal { width: 0; }
QScrollBar::handle:vertical { background: #c6c9d1; border-radius: 0; min-height: 24px; }
QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height: 0; }
)";

static void sendCommand(const QJsonObject &cmd) {
    QByteArray json = QJsonDocument(cmd).toJson(QJsonDocument::Compact);
    rq_command(json.constData());
}

static QColor statusColor(const QString &status, bool unread, bool flashOn) {
    if (status == "error") return QColor(0xe5, 0x39, 0x35);
    if (status == "needsYou" || unread) return QColor(0xfb, 0x8c, 0x00);
    if (status == "working") return QColor(0x43, 0xa0, 0x47);
    if (status == "starting") return flashOn ? QColor(0x43, 0xa0, 0x47) : QColor(0x9e, 0x9e, 0x9e);
    if (status == "stopped") return QColor(0xbd, 0xbd, 0xbd);
    return QColor(0x75, 0x75, 0x75); // idle
}

struct ChatInfo {
    QString host, session, tab, title, status, kind, runtime, cwd, project;
    bool unread = false;
};

class MainWindow : public QMainWindow {
public:
    MainWindow() {
        setWindowTitle("Runner (Qt)");
        // Frameless, minimal chrome (style reference: WinShun /
        // snow-shot — flat custom titlebar, no native frame).
        // On Windows, drag/snap/resize/shadow come from the
        // native frame subclass in window_frame.cpp (adapted
        // from WinShun, MIT); elsewhere Qt system move/resize.
        setWindowFlags(Qt::Window | Qt::FramelessWindowHint);
        setMouseTracking(true);
#ifndef Q_OS_WIN
        qApp->installEventFilter(this); // Qt drag/resize fallback
#endif
        auto *splitter = new QSplitter(Qt::Horizontal, this);
        splitter_ = splitter;
        splitter->setHandleWidth(1);

        tree_ = new QTreeWidget(splitter);
        tree_->setHeaderHidden(true);
        tree_->setContextMenuPolicy(Qt::CustomContextMenu);
        connect(tree_, &QTreeWidget::itemClicked, this, [this](QTreeWidgetItem *item) {
            onItemClicked(item);
        });
        connect(tree_, &QTreeWidget::customContextMenuRequested, this,
                [this](const QPoint &pos) { onContextMenu(pos); });

        terminal_ = new TerminalWidget(splitter);
        connect(terminal_, &TerminalWidget::inputBytes, this, [this](const QByteArray &data) {
            if (currentHost_.isEmpty() || currentSession_.isEmpty()) return;
            sendCommand({{"cmd", "input"}, {"host", currentHost_},
                         {"session", currentSession_},
                         {"data", QString::fromLatin1(data.toBase64())}});
        });
        connect(terminal_, &TerminalWidget::gridSizeChanged, this, [this](int cols, int rows) {
            if (currentHost_.isEmpty() || currentSession_.isEmpty()) return;
            sendCommand({{"cmd", "resize"}, {"host", currentHost_},
                         {"session", currentSession_}, {"cols", cols}, {"rows", rows}});
        });

        auto *right = new QWidget(splitter);
        rightPanel_ = right;
        auto *rightLayout = new QVBoxLayout(right);
        infoLabel_ = new QLabel("未选择会话", right);
        infoLabel_->setWordWrap(true);
        infoLabel_->setAlignment(Qt::AlignTop);
        rightLayout->addWidget(infoLabel_);
        resumeButton_ = new QPushButton("恢复会话", right);
        resumeButton_->hide();
        connect(resumeButton_, &QPushButton::clicked, this, [this] {
            sendCommand({{"cmd", "resumeSession"}, {"host", currentHost_},
                         {"session", currentSession_},
                         {"cols", terminal_->cols()}, {"rows", terminal_->rows()}});
        });
        rightLayout->addWidget(resumeButton_);
        rightLayout->addStretch();

        splitter->setCollapsible(0, false);
        splitter->setCollapsible(1, false);
        splitter->setCollapsible(2, false);
        tree_->setMinimumWidth(160);
        terminal_->setMinimumWidth(200);
        right->setMinimumWidth(160);
        connect(splitter, &QSplitter::splitterMoved, this, [this](int, int) {
            // Remember widths the user drags to (visible panels only).
            QList<int> sizes = splitter_->sizes();
            if (sizes.size() == 3) {
                if (!tree_->isHidden() && sizes[0] > 0) leftWidth_ = sizes[0];
                if (!rightPanel_->isHidden() && sizes[2] > 0) rightWidth_ = sizes[2];
            }
        });
        splitter->setStretchFactor(0, 0);
        splitter->setStretchFactor(1, 1);
        splitter->setStretchFactor(2, 0);
        splitter->setSizes({300, 780, 260});
        resize(1340, 840);
        restoreLayout();

        buildTitleBar(splitter);
        statusBar()->showMessage(QString("core %1").arg(rq_core_version()));

        auto *flash = new QTimer(this);
        connect(flash, &QTimer::timeout, this, [this] {
            flashOn_ = !flashOn_;
            refreshTreeColors();
        });
        flash->start(600);
    }

    void applyTerminalFont(const QFont &font) { terminal_->setTerminalFont(font); }

    void onEvent(const QJsonObject &ev) {
        QString type = ev["event"].toString();
        QString host = ev["host"].toString();
        if (type == "enrollment") {
            QString state = ev["state"].toString();
            if (state == "none") {
                statusBar()->showMessage("尚未注册：点标题栏「注册本机」");
            } else if (state == "waiting") {
                QString url = ev["url"].toString();
                auto answer = QMessageBox::question(this, "注册本机",
                    QString("在浏览器打开并批准注册：\n%1\n\n验证码：%2")
                        .arg(url, ev["userCode"].toString()),
                    "打开浏览器", "稍后");
                if (answer == 0 && !url.isEmpty())
                    QDesktopServices::openUrl(QUrl(url));
            } else if (state == "done") {
                statusBar()->showMessage("注册完成：" + ev["username"].toString());
            } else if (state == "failed") {
                QMessageBox::warning(this, "注册失败", ev["message"].toString());
            }
        } else if (type == "nodes") {
            onNodes(ev);
        } else if (type == "hostState") {
            hostStates_[host] = ev["state"].toString();
            hostMessages_[host] = ev["message"].toString();
            rebuildTree();
            if (ev["state"].toString() == "needsPin" && host == pendingPinHost_) {
                pendingPinHost_.clear();
                promptPin(host, ev["message"].toString());
            }
        } else if (type == "overview") {
            onOverview(host, ev["overview"].toObject());
        } else if (type == "status") {
            auto &chats = chatsByHost_[host];
            for (auto &chat : chats) {
                if (chat.session == ev["session"].toString()) {
                    chat.status = ev["status"].toString();
                    chat.unread = ev["unread"].toBool();
                }
            }
            rebuildTree();
            if (host == currentHost_ && ev["session"].toString() == currentSession_)
                updateInfo();
        } else if (type == "snapshot") {
            if (host == currentHost_ && ev["session"].toString() == currentSession_) {
                QByteArray data = QByteArray::fromBase64(ev["data"].toString().toLatin1());
                int unfinished = ev["unfinishedLen"].toInt();
                unfinished = qBound(0, unfinished, int(data.size()));
                terminal_->resetTerminal();
                terminal_->feed(data.left(data.size() - unfinished));
                terminal_->setPrecedingChar(ev["precedingChar"].toString());
                if (unfinished > 0) terminal_->feed(data.right(unfinished));
                terminal_->setFocus();
            }
        } else if (type == "output") {
            if (host == currentHost_ && ev["session"].toString() == currentSession_)
                terminal_->feed(QByteArray::fromBase64(ev["data"].toString().toLatin1()));
        } else if (type == "closed") {
            if (host == currentHost_ && ev["session"].toString() == currentSession_)
                statusBar()->showMessage("会话已停止（" + ev["reason"].toString() + "）");
        } else if (type == "result") {
            if (ev["tag"].toString() == "startChat") {
                QString session = ev["result"].toObject()["session"].toString();
                if (!session.isEmpty()) {
                    pendingOpenHost_ = host;
                    pendingOpenSession_ = session;
                }
            }
        } else if (type == "error") {
            statusBar()->showMessage("错误：" + ev["message"].toString());
        }
    }

private:
    QSplitter *splitter_;
    QWidget *rightPanel_;
    QTreeWidget *tree_;
    TerminalWidget *terminal_;
    QWidget *titleBar_ = nullptr;
    WindowFrame *frame_ = nullptr;
    QPushButton *maxButton_ = nullptr;
    QAction *toggleLeft_ = nullptr;
    QAction *toggleRight_ = nullptr;
    int leftWidth_ = panel_layout::kDefaultLeftWidth;
    int rightWidth_ = panel_layout::kDefaultRightWidth;
    QLabel *infoLabel_;
    QPushButton *resumeButton_;
    QJsonArray hosts_;
    QString selfId_;
    QMap<QString, QString> hostStates_, hostMessages_, hostNames_;
    QMap<QString, QVector<ChatInfo>> chatsByHost_;
    QMap<QString, QJsonObject> overviews_;
    QString currentHost_, currentSession_, pendingPinHost_;
    QString pendingOpenHost_, pendingOpenSession_;
    bool flashOn_ = true;



    void buildTitleBar(QSplitter *splitter) {
        auto *central = new QWidget(this);
        auto *layout = new QVBoxLayout(central);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->setSpacing(0);

        auto *bar = new QWidget(central);
        bar->setObjectName("titleBar");
        bar->setFixedHeight(38);
        titleBar_ = bar;
        auto *row = new QHBoxLayout(bar);
        row->setContentsMargins(12, 0, 0, 0);
        row->setSpacing(2);
        auto *title = new QLabel("Runner", bar);
        row->addWidget(title);
        row->addSpacing(10);

        auto addBtn = [this, bar, row](const QString &text) {
            auto *action = new QAction(text, this);
            auto *btn = new QToolButton(bar);
            btn->setDefaultAction(action);
            btn->setFocusPolicy(Qt::NoFocus);
            row->addWidget(btn);
            return action;
        };
        connect(addBtn("新建 Chat"), &QAction::triggered, this,
                [this] { createChat(QString()); });
        connect(addBtn("刷新节点"), &QAction::triggered, this,
                [] { sendCommand({{"cmd", "refreshNodes"}}); });
        connect(addBtn("注册本机"), &QAction::triggered, this,
                [] { sendCommand({{"cmd", "enroll"}}); });
        toggleLeft_ = addBtn("左栏");
        toggleLeft_->setCheckable(true);
        toggleLeft_->setChecked(!tree_->isHidden());
        toggleLeft_->setShortcut(QKeySequence("Ctrl+B"));
        connect(toggleLeft_, &QAction::toggled, this,
                [this](bool on) { setPanelVisible(tree_, on); });
        toggleRight_ = addBtn("右栏");
        toggleRight_->setCheckable(true);
        toggleRight_->setChecked(!rightPanel_->isHidden());
        toggleRight_->setShortcut(QKeySequence("Ctrl+Shift+B"));
        connect(toggleRight_, &QAction::toggled, this,
                [this](bool on) { setPanelVisible(rightPanel_, on); });
        auto *settings = addBtn("设置");
        settings->setShortcut(QKeySequence("Ctrl+,"));
        connect(settings, &QAction::triggered, this, [this] { openSettings(); });
        // Shortcuts must work while the terminal has focus.
        addAction(toggleLeft_);
        addAction(toggleRight_);
        addAction(settings);

        row->addStretch();
        auto caption = [bar, row](const QString &glyph, const char *name) {
            auto *btn = new QPushButton(glyph, bar);
            btn->setObjectName(name);
            btn->setFixedSize(46, 38);
            btn->setFocusPolicy(Qt::NoFocus);
            row->addWidget(btn);
            return btn;
        };
        connect(caption("—", "captionButton"), &QPushButton::clicked, this,
                [this] { showMinimized(); });
        maxButton_ = caption("▢", "captionButton");
        connect(maxButton_, &QPushButton::clicked, this, [this] { toggleMaximized(); });
        connect(caption("✕", "closeButton"), &QPushButton::clicked, this,
                [this] { close(); });

        layout->addWidget(bar);
        layout->addWidget(splitter, 1);
        setCentralWidget(central);
    }

    void toggleMaximized() {
        if (isMaximized()) showNormal(); else showMaximized();
    }

    void showEvent(QShowEvent *event) override {
        QMainWindow::showEvent(event);
#ifdef Q_OS_WIN
        // Native frame handling adapted from WinShun (MIT):
        // WM_NCCALCSIZE/WM_NCHITTEST subclass for shadow, snap,
        // resize edges and Snap Layouts on the maximise button.
        if (!frame_) {
            frame_ = new WindowFrame(this, titleBar_, maxButton_, this);
            connect(frame_, &WindowFrame::maximizeStateChanged, this,
                    [this](bool hovered, bool pressed) {
                        maxButton_->setProperty("hovered", hovered);
                        maxButton_->setProperty("pressed", pressed);
                        maxButton_->style()->unpolish(maxButton_);
                        maxButton_->style()->polish(maxButton_);
                    });
        }
#endif
        updateMaxButton();
    }

    void changeEvent(QEvent *event) override {
        QMainWindow::changeEvent(event);
        if (event->type() == QEvent::WindowStateChange) updateMaxButton();
    }

    void updateMaxButton() {
        if (maxButton_) maxButton_->setText(isMaximized() ? "❐" : "▢");
    }

    // Resize zones on the frameless edges (disabled maximized).
    Qt::Edges resizeEdges(const QPoint &pos) const {
        if (isMaximized()) return {};
        const int m = 6;
        Qt::Edges edges;
        if (pos.x() < m) edges |= Qt::LeftEdge;
        if (pos.x() > width() - m) edges |= Qt::RightEdge;
        if (pos.y() < m) edges |= Qt::TopEdge;
        if (pos.y() > height() - m) edges |= Qt::BottomEdge;
        return edges;
    }

    // Child widgets cover the whole window, so frameless drag /
    // resize is handled in an app-wide filter: presses on the
    // titlebar's empty area move the window, presses within 6px
    // of an edge resize it. Buttons keep their own clicks.
    bool eventFilter(QObject *obj, QEvent *event) override {
        auto type = event->type();
        if (type != QEvent::MouseButtonPress
            && type != QEvent::MouseButtonDblClick
            && type != QEvent::MouseMove)
            return QMainWindow::eventFilter(obj, event);
        auto *widget = qobject_cast<QWidget *>(obj);
        if (!widget || widget->window() != this)
            return QMainWindow::eventFilter(obj, event);
        auto *mouse = static_cast<QMouseEvent *>(event);
        QPoint pos = mapFromGlobal(mouse->globalPosition().toPoint());
        bool onButton = qobject_cast<QAbstractButton *>(widget) != nullptr;
        if (type == QEvent::MouseMove) {
            if (!mouse->buttons()) updateResizeCursor(pos);
            return QMainWindow::eventFilter(obj, event);
        }
        if (mouse->button() != Qt::LeftButton || onButton)
            return QMainWindow::eventFilter(obj, event);
        Qt::Edges edges = resizeEdges(pos);
        bool onTitleBar = titleBar_ && pos.y() < titleBar_->height();
        if (type == QEvent::MouseButtonDblClick) {
            if (onTitleBar && !edges) { toggleMaximized(); return true; }
            return QMainWindow::eventFilter(obj, event);
        }
        if (edges && windowHandle()) {
            windowHandle()->startSystemResize(edges);
            return true;
        }
        if (onTitleBar && windowHandle()) {
            windowHandle()->startSystemMove();
            return true;
        }
        return QMainWindow::eventFilter(obj, event);
    }

    void updateResizeCursor(const QPoint &pos) {
        Qt::Edges edges = resizeEdges(pos);
        if (edges == (Qt::LeftEdge | Qt::TopEdge) || edges == (Qt::RightEdge | Qt::BottomEdge))
            setCursor(Qt::SizeFDiagCursor);
        else if (edges == (Qt::RightEdge | Qt::TopEdge) || edges == (Qt::LeftEdge | Qt::BottomEdge))
            setCursor(Qt::SizeBDiagCursor);
        else if (edges & (Qt::LeftEdge | Qt::RightEdge))
            setCursor(Qt::SizeHorCursor);
        else if (edges & (Qt::TopEdge | Qt::BottomEdge))
            setCursor(Qt::SizeVerCursor);
        else
            unsetCursor();
    }

    void applyPanelSizes() {
        panel_layout::Sizes sizes = panel_layout::compute(
            splitter_->width(), !tree_->isHidden(), leftWidth_,
            !rightPanel_->isHidden(), rightWidth_);
        splitter_->setSizes({sizes.left, sizes.center, sizes.right});
    }

    void setPanelVisible(QWidget *panel, bool visible) {
        // isHidden(), not isVisible(): the latter is also false while
        // an ancestor is unshown, which desynced the toggle actions.
        if (panel->isHidden() == !visible) {
            // Already in the requested state; still re-apply sizes so
            // a visible panel stuck at width 0 (persisted by the old
            // version) recovers instead of staying unreachable.
            if (visible) applyPanelSizes();
            return;
        }
        if (!visible) {
            // Remember this panel's own width only. The old code
            // saved all three sizes, so hiding the second panel
            // overwrote the first panel's width with 0.
            QList<int> sizes = splitter_->sizes();
            if (sizes.size() == 3) {
                if (panel == tree_ && sizes[0] > 0) leftWidth_ = sizes[0];
                if (panel == rightPanel_ && sizes[2] > 0) rightWidth_ = sizes[2];
            }
        }
        panel->setVisible(visible);
        applyPanelSizes();
        saveLayout();
    }

    void restoreLayout() {
        QSettings settings;
        QByteArray geometry = settings.value("window/geometry").toByteArray();
        if (!geometry.isEmpty()) restoreGeometry(geometry);
        // Remembered widths, sanitized: the buggy version persisted
        // splitter state with 0 width for hidden panels, and
        // restoring that made them impossible to reopen. Prefer the
        // explicit width keys; fall back to splitter state sizes,
        // always through saneWidth().
        leftWidth_ = panel_layout::saneWidth(
            settings.value("window/leftWidth", 0).toInt(),
            panel_layout::kDefaultLeftWidth);
        rightWidth_ = panel_layout::saneWidth(
            settings.value("window/rightWidth", 0).toInt(),
            panel_layout::kDefaultRightWidth);
        QByteArray state = settings.value("window/splitter").toByteArray();
        if (!state.isEmpty() && splitter_->restoreState(state)) {
            QList<int> sizes = splitter_->sizes();
            if (sizes.size() == 3) {
                if (!settings.contains("window/leftWidth"))
                    leftWidth_ = panel_layout::saneWidth(
                        sizes[0], panel_layout::kDefaultLeftWidth);
                if (!settings.contains("window/rightWidth"))
                    rightWidth_ = panel_layout::saneWidth(
                        sizes[2], panel_layout::kDefaultRightWidth);
            }
        }
        tree_->setVisible(settings.value("window/leftVisible", true).toBool());
        rightPanel_->setVisible(settings.value("window/rightVisible", true).toBool());
        applyPanelSizes();
    }

    void saveLayout() {
        QSettings settings;
        settings.setValue("window/geometry", saveGeometry());
        settings.setValue("window/splitter", splitter_->saveState());
        settings.setValue("window/leftVisible", !tree_->isHidden());
        settings.setValue("window/rightVisible", !rightPanel_->isHidden());
        settings.setValue("window/leftWidth",
                          panel_layout::saneWidth(leftWidth_, panel_layout::kDefaultLeftWidth));
        settings.setValue("window/rightWidth",
                          panel_layout::saneWidth(rightWidth_, panel_layout::kDefaultRightWidth));
    }

    void closeEvent(QCloseEvent *event) override {
        saveLayout();
        QMainWindow::closeEvent(event);
    }

    void applyFonts(const QFont &uiFont, const QFont &termFont) {
        QApplication::setFont(uiFont);
        terminal_->setTerminalFont(termFont);
    }

    void openSettings() {
        QSettings settings;
        QDialog dialog(this);
        dialog.setWindowTitle("设置");
        auto *form = new QFormLayout(&dialog);
        auto *uiFamily = new QFontComboBox(&dialog);
        uiFamily->setCurrentFont(QFont(settings.value("font/uiFamily", QApplication::font().family()).toString()));
        auto *uiSize = new QSpinBox(&dialog);
        uiSize->setRange(8, 24);
        uiSize->setValue(settings.value("font/uiSize", QApplication::font().pointSize()).toInt());
        auto *termFamily = new QFontComboBox(&dialog);
        termFamily->setFontFilters(QFontComboBox::MonospacedFonts);
        termFamily->setCurrentFont(QFont(settings.value("font/termFamily", terminal_->terminalFont().family()).toString()));
        auto *termSize = new QSpinBox(&dialog);
        termSize->setRange(8, 28);
        termSize->setValue(settings.value("font/termSize", terminal_->terminalFont().pointSize()).toInt());
        form->addRow("界面字体", uiFamily);
        form->addRow("界面字号", uiSize);
        form->addRow("终端字体", termFamily);
        form->addRow("终端字号", termSize);
        auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
        form->addRow(buttons);
        connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
        connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
        if (dialog.exec() != QDialog::Accepted) return;
        QFont uiFont(uiFamily->currentFont().family(), uiSize->value());
        QFont termFont(termFamily->currentFont().family(), termSize->value());
        settings.setValue("font/uiFamily", uiFont.family());
        settings.setValue("font/uiSize", uiFont.pointSize());
        settings.setValue("font/termFamily", termFont.family());
        settings.setValue("font/termSize", termFont.pointSize());
        applyFonts(uiFont, termFont);
        terminal_->setFocus();
    }

    void onNodes(const QJsonObject &ev) {
        hosts_ = ev["hosts"].toArray();
        selfId_ = ev["selfId"].toString();
        QJsonArray paired = ev["paired"].toArray();
        for (const auto &value : hosts_) {
            QJsonObject host = value.toObject();
            QString id = host["id"].toString();
            hostNames_[id] = host["name"].toString();
            bool online = host["online"].toBool();
            bool isSelf = host["self"].toBool() || id == selfId_;
            bool isPaired = paired.contains(id);
            // Connect paired online nodes automatically (like iOS
            // follow connections); unpaired wait for a click + PIN.
            if (online && !isSelf && isPaired)
                sendCommand({{"cmd", "connect"}, {"host", id}, {"name", host["name"].toString()}});
        }
        rebuildTree();
    }

    static QStringList paneSessions(const QJsonObject &pane) {
        QStringList out;
        if (pane.contains("session")) {
            QString s = pane["session"].toString();
            if (!s.isEmpty()) out.append(s);
        }
        for (const char *key : {"a", "b"})
            if (pane[key].isObject()) out += paneSessions(pane[key].toObject());
        return out;
    }

    void onOverview(const QString &host, const QJsonObject &overview) {
        overviews_[host] = overview;
        QMap<QString, QString> projectNames;
        for (const auto &p : overview["projects"].toArray())
            projectNames[p.toObject()["id"].toString()] = p.toObject()["name"].toString();
        QJsonObject sessions = overview["sessions"].toObject();
        QVector<ChatInfo> chats;
        QSet<QString> seen;
        for (const auto &t : overview["tabs"].toArray()) {
            QJsonObject tab = t.toObject();
            QStringList ids = paneSessions(tab["panes"].toObject());
            for (const auto &s : tab["shells"].toArray()) ids.append(s.toString());
            for (const QString &id : ids) {
                if (seen.contains(id) || !sessions.contains(id)) continue;
                seen.insert(id);
                QJsonObject info = sessions[id].toObject();
                ChatInfo chat;
                chat.host = host;
                chat.session = id;
                chat.tab = tab["id"].toString();
                chat.title = info["title"].toString();
                if (chat.title.isEmpty()) chat.title = tab["name"].toString();
                if (chat.title.isEmpty()) chat.title = id.left(8);
                chat.status = info["status"].toString("idle");
                chat.kind = info["kind"].toString("chat");
                chat.runtime = info["runtime"].toString();
                chat.cwd = info["cwd"].toString();
                chat.project = projectNames.value(tab["project"].toString());
                chat.unread = info["unread"].toBool();
                chats.append(chat);
            }
        }
        // Sessions not in any tab (e.g. mission members) are skipped:
        // no crew/mission UI in this prototype.
        chatsByHost_[host] = chats;
        rebuildTree();
        if (host == pendingOpenHost_) {
            for (const auto &chat : chats) {
                if (chat.session == pendingOpenSession_) {
                    pendingOpenHost_.clear();
                    pendingOpenSession_.clear();
                    openChat(chat);
                    break;
                }
            }
        }
    }

    void rebuildTree() {
        QString selectedHost = currentHost_, selectedSession = currentSession_;
        tree_->clear();
        for (const auto &value : hosts_) {
            QJsonObject host = value.toObject();
            QString id = host["id"].toString();
            bool online = host["online"].toBool();
            bool isSelf = host["self"].toBool() || id == selfId_;
            QString state = hostStates_.value(id);
            QString label = host["name"].toString();
            if (isSelf) label += "（本机）";
            else if (!online) label += "（离线）";
            else if (state == "connected") label += " ●";
            else if (state == "needsPin") label += "（未配对）";
            else if (!state.isEmpty()) label += "（" + state + "）";
            auto *nodeItem = new QTreeWidgetItem(tree_, {label});
            nodeItem->setData(0, Qt::UserRole, id);
            nodeItem->setData(0, Qt::UserRole + 1, "node");
            nodeItem->setExpanded(true);
            for (const auto &chat : chatsByHost_.value(id)) {
                QString text = "● " + chat.title;
                if (!chat.project.isEmpty()) text += "  · " + chat.project;
                auto *item = new QTreeWidgetItem(nodeItem, {text});
                item->setData(0, Qt::UserRole, id);
                item->setData(0, Qt::UserRole + 1, "chat");
                item->setData(0, Qt::UserRole + 2, chat.session);
                item->setForeground(0, statusColor(chat.status, chat.unread, flashOn_));
                if (chat.unread) {
                    QFont font = item->font(0);
                    font.setBold(true);
                    item->setFont(0, font);
                }
                if (id == selectedHost && chat.session == selectedSession)
                    tree_->setCurrentItem(item);
            }
        }
    }

    void refreshTreeColors() {
        for (int i = 0; i < tree_->topLevelItemCount(); ++i) {
            auto *node = tree_->topLevelItem(i);
            QString host = node->data(0, Qt::UserRole).toString();
            for (int j = 0; j < node->childCount(); ++j) {
                auto *item = node->child(j);
                QString session = item->data(0, Qt::UserRole + 2).toString();
                for (const auto &chat : chatsByHost_.value(host))
                    if (chat.session == session)
                        item->setForeground(0, statusColor(chat.status, chat.unread, flashOn_));
            }
        }
    }

    const ChatInfo *findChat(const QString &host, const QString &session) {
        for (const auto &chat : chatsByHost_.value(host))
            if (chat.session == session) return &chat;
        return nullptr;
    }

    void onItemClicked(QTreeWidgetItem *item) {
        QString host = item->data(0, Qt::UserRole).toString();
        QString kind = item->data(0, Qt::UserRole + 1).toString();
        if (kind == "node") {
            if (host == selfId_) return;
            QString state = hostStates_.value(host);
            if (state == "needsPin") {
                promptPin(host, hostMessages_.value(host));
            } else if (state.isEmpty() || state == "paused") {
                pendingPinHost_ = host;
                sendCommand({{"cmd", "connect"}, {"host", host},
                             {"name", hostNames_.value(host)}});
            }
            return;
        }
        const ChatInfo *chat = findChat(host, item->data(0, Qt::UserRole + 2).toString());
        if (chat) openChat(*chat);
    }

    void openChat(const ChatInfo &chat) {
        if (!currentHost_.isEmpty() && currentSession_ != chat.session)
            sendCommand({{"cmd", "closeSession"}, {"host", currentHost_},
                         {"session", currentSession_}});
        currentHost_ = chat.host;
        currentSession_ = chat.session;
        terminal_->resetTerminal();
        updateInfo();
        if (chat.status == "stopped") {
            statusBar()->showMessage("会话已停止，可在右侧恢复");
            return;
        }
        sendCommand({{"cmd", "openSession"}, {"host", chat.host},
                     {"session", chat.session},
                     {"cols", terminal_->cols()}, {"rows", terminal_->rows()}});
        terminal_->setFocus();
    }

    void updateInfo() {
        const ChatInfo *chat = findChat(currentHost_, currentSession_);
        if (!chat) { infoLabel_->setText("未选择会话"); resumeButton_->hide(); return; }
        infoLabel_->setText(QString("标题：%1\n节点：%2\n状态：%3\n类型：%4 %5\n项目：%6\n目录：%7")
            .arg(chat->title, hostNames_.value(chat->host), chat->status,
                 chat->kind, chat->runtime, chat->project, chat->cwd));
        resumeButton_->setVisible(chat->status == "stopped");
    }

    void promptPin(const QString &host, const QString &message) {
        bool ok = false;
        QString pin = QInputDialog::getText(this, "配对 " + hostNames_.value(host),
            (message.isEmpty() ? QString() : message + "\n") +
            "输入主机 Runner 设置 → Remote access 中的 6 位 PIN：",
            QLineEdit::Normal, "", &ok);
        if (ok && !pin.trimmed().isEmpty())
            sendCommand({{"cmd", "pair"}, {"host", host},
                         {"name", hostNames_.value(host)}, {"pin", pin.trimmed()}});
    }

    void createChat(const QString &hostHint) {
        QString host = hostHint;
        if (host.isEmpty()) {
            // First connected node, else current.
            for (auto it = hostStates_.begin(); it != hostStates_.end(); ++it)
                if (it.value() == "connected") { host = it.key(); break; }
            if (host.isEmpty()) host = currentHost_;
        }
        if (host.isEmpty() || hostStates_.value(host) != "connected") {
            QMessageBox::information(this, "新建 Chat", "请先连接一个节点（点击左侧节点配对/连接）。");
            return;
        }
        sendCommand({{"cmd", "createChat"}, {"host", host},
                     {"cols", terminal_->cols()}, {"rows", terminal_->rows()}});
    }

    void onContextMenu(const QPoint &pos) {
        QTreeWidgetItem *item = tree_->itemAt(pos);
        if (!item) return;
        QString host = item->data(0, Qt::UserRole).toString();
        QString kind = item->data(0, Qt::UserRole + 1).toString();
        QMenu menu(this);
        if (kind == "node") {
            menu.addAction("在此节点新建 Chat", this, [this, host] { createChat(host); });
            menu.addAction("连接/配对", this, [this, host] {
                pendingPinHost_ = host;
                sendCommand({{"cmd", "connect"}, {"host", host},
                             {"name", hostNames_.value(host)}});
                if (hostStates_.value(host) == "needsPin")
                    promptPin(host, hostMessages_.value(host));
            });
        } else {
            const ChatInfo *found = findChat(host, item->data(0, Qt::UserRole + 2).toString());
            if (!found) return;
            ChatInfo chat = *found;
            menu.addAction("打开", this, [this, chat] { openChat(chat); });
            if (chat.status == "stopped")
                menu.addAction("恢复会话", this, [this, chat] {
                    sendCommand({{"cmd", "resumeSession"}, {"host", chat.host},
                                 {"session", chat.session},
                                 {"cols", terminal_->cols()}, {"rows", terminal_->rows()}});
                });
            menu.addAction("重命名…", this, [this, chat] {
                bool ok = false;
                QString name = QInputDialog::getText(this, "重命名", "新名称：",
                                                     QLineEdit::Normal, chat.title, &ok);
                if (ok && !name.trimmed().isEmpty())
                    sendCommand({{"cmd", "renameChat"}, {"host", chat.host},
                                 {"tab", chat.tab}, {"name", name.trimmed()}});
            });
            menu.addAction("删除（归档）…", this, [this, chat] {
                if (QMessageBox::question(this, "删除 Chat",
                        "归档「" + chat.title + "」？") == QMessageBox::Yes)
                    sendCommand({{"cmd", "deleteChat"}, {"host", chat.host},
                                 {"tab", chat.tab}});
            });
        }
        menu.exec(tree_->viewport()->mapToGlobal(pos));
    }
};

static void eventCallback(const char *json, void *ctx) {
    auto *window = static_cast<MainWindow *>(ctx);
    QJsonObject ev = QJsonDocument::fromJson(QByteArray(json)).object();
    QMetaObject::invokeMethod(window, [window, ev] { window->onEvent(ev); },
                              Qt::QueuedConnection);
}

int main(int argc, char *argv[]) {
    QApplication app(argc, argv);
    QApplication::setApplicationName("RunnerQt");
    QApplication::setOrganizationName("syrr");
    app.setStyleSheet(kLightStyle);
    QSettings settings;
    QFont uiFont(settings.value("font/uiFamily", "Segoe UI").toString(),
                 settings.value("font/uiSize", 10).toInt());
    app.setFont(uiFont);
    MainWindow window;
    QFont termFont(settings.value("font/termFamily", "Cascadia Mono").toString(),
                   settings.value("font/termSize", 11).toInt());
    window.applyTerminalFont(termFont);
    window.show();
    rq_init(eventCallback, &window);
    return app.exec();
}
