// Runner Qt client: left nodes (Agents/Terminals), center terminal,
// right Files/Changes. Rust core speaks the companion protocol; this
// UI only exchanges JSON with it. Frameless chrome via FramelessWin.h
// (boss-supplied single header; dialogs included).
#include <QAction>
#include <QApplication>
#include <QCloseEvent>
#include <QDesktopServices>
#include <QDialogButtonBox>
#include <QFontComboBox>
#include <QFormLayout>
#include <QIcon>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <functional>
#include <QLabel>
#include <QLineEdit>
#include <QMainWindow>
#include <QMenu>
#include <QPushButton>
#include <QSettings>
#include <QSpinBox>
#include <QSplitter>
#include <QStatusBar>
#include <QTabWidget>
#include <QTimer>
#include <QAbstractButton>
#include <QTreeWidget>
#include <QUrl>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QToolButton>

#include "FramelessWin.h"
#include "runner_qt_core.h"
#include "panel_layout.h"
#include "terminal.h"

// Light theme after upstream Runner Light (theme.rs RUNNER_LIGHT):
// bg #f2f3f5, panel #f8f8fa, sidebar #e2e4e9, line #d9dbe1,
// fg #1c1d22, fg2 #5f616b, accent #00a66a. Square corners throughout.
static const char *kLightStyle = R"(
QMainWindow, QWidget { background: #f2f3f5; color: #1c1d22; }
#titleBar { background: #f8f8fa; border-bottom: 1px solid #d9dbe1; }
#titleBar QLabel { color: #5f616b; }
#titleBar QLabel#appTitle { color: #1c1d22; font-weight: 600; }
#titleBar QToolButton { background: transparent; border: none; border-radius: 0;
                        padding: 4px 8px; color: #1c1d22; }
#titleBar QToolButton:hover { background: #ecedf1; }
#titleBar QToolButton:checked { background: #e2e4e9; }
#captionButton { background: transparent; border: none; border-radius: 0;
                 color: #5f616b; padding: 0; }
#captionButton:hover { background: #ecedf1; color: #1c1d22; }
#closeButton, #framelessCloseButton { background: transparent; border: none;
                 border-radius: 0; color: #5f616b; padding: 0; }
#closeButton:hover, #framelessCloseButton:hover { background: #e53935; color: #ffffff; }
#framelessTitleBar { background: #f8f8fa; border-bottom: 1px solid #d9dbe1; }
#framelessTitleBar QLabel { color: #1c1d22; font-weight: 600; }
#framelessMaxButton { background: transparent; border: none; border-radius: 0; }
#framelessMaxButton:hover { background: #ecedf1; }
QStatusBar { background: #f8f8fa; border-top: 1px solid #d9dbe1; color: #5f616b; }
QStatusBar::item { border: none; }
QStatusBar QLabel { color: #5f616b; padding: 0 8px; }
QTreeWidget { background: #e2e4e9; border: none; outline: none;
              selection-background-color: #d6d9e0; selection-color: #1c1d22; }
QTreeWidget::item { padding: 3px 4px; border: none; }
QTreeWidget::item:hover { background: #eceef2; }
QTreeWidget::item:selected { background: #d6d9e0; color: #1c1d22; }
QTreeWidget::branch { background: #e2e4e9; }
#filesTree { background: #f8f8fa; }
#filesTree::branch { background: #f8f8fa; }
QSplitter::handle { background: #d9dbe1; }
QSplitter::handle:horizontal { width: 1px; }
QTabWidget::pane { border: none; border-top: 1px solid #d9dbe1; background: #f8f8fa; }
QTabBar::tab { background: #eceef2; color: #5f616b; border: none; border-radius: 0;
               padding: 6px 14px; }
QTabBar::tab:selected { background: #f8f8fa; color: #1c1d22; font-weight: 600;
               border-bottom: 2px solid #00a66a; }
QPushButton { background: #ffffff; border: 1px solid #c6c9d1; border-radius: 0;
              padding: 5px 14px; color: #1c1d22; }
QPushButton:hover { background: #ecedf1; }
QPushButton:pressed { background: #d6d9e0; }
QMenu { background: #f8f8fa; border: 1px solid #cdd0d7; color: #1c1d22; }
QMenu::item { padding: 5px 24px 5px 12px; }
QMenu::item:selected { background: #d6d9e0; }
QLineEdit, QSpinBox, QComboBox { background: #ffffff; border: 1px solid #c6c9d1;
              border-radius: 0; padding: 3px 6px; color: #1c1d22; }
QDialog { background: #f8f8fa; }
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

// Runner icon resources (upstream MIT; see README/NOTICE).
static QIcon runnerIcon(const char *name) {
    return QIcon(QStringLiteral(":/icons/") + QLatin1String(name));
}

static QColor statusColor(const QString &status, bool unread, bool flashOn) {
    if (status == "error") return QColor(0xe5, 0x39, 0x35);
    if (status == "needsYou" || unread) return QColor(0xfb, 0x8c, 0x00);
    if (status == "working") return QColor(0x43, 0xa0, 0x47);
    if (status == "starting") return flashOn ? QColor(0x43, 0xa0, 0x47) : QColor(0x9e, 0x9e, 0x9e);
    if (status == "stopped") return QColor(0xbd, 0xbd, 0xbd);
    return QColor(0x75, 0x75, 0x75); // idle
}

// Frameless message / input dialogs (frameless::Dialog based).
static int framelessMessage(QWidget *parent, const QString &title,
                            const QString &text,
                            const QStringList &buttons) {
    frameless::Dialog dialog(parent, title);
    dialog.setMinimumWidth(360);
    auto *body = new QWidget(&dialog);
    auto *layout = new QVBoxLayout(body);
    layout->setContentsMargins(16, 14, 16, 14);
    auto *label = new QLabel(text, body);
    label->setWordWrap(true);
    layout->addWidget(label);
    auto *row = new QHBoxLayout;
    row->addStretch();
    int result = -1;
    for (int i = 0; i < buttons.size(); ++i) {
        auto *btn = new QPushButton(buttons[i], body);
        QObject::connect(btn, &QPushButton::clicked, &dialog,
                         [&dialog, &result, i] { result = i; dialog.accept(); });
        row->addWidget(btn);
    }
    layout->addLayout(row);
    dialog.contentLayout()->addWidget(body);
    dialog.exec();
    return result;
}

static QString framelessInput(QWidget *parent, const QString &title,
                              const QString &label, const QString &initial,
                              bool *ok) {
    frameless::Dialog dialog(parent, title);
    dialog.setMinimumWidth(380);
    auto *body = new QWidget(&dialog);
    auto *layout = new QVBoxLayout(body);
    layout->setContentsMargins(16, 14, 16, 14);
    auto *caption = new QLabel(label, body);
    caption->setWordWrap(true);
    layout->addWidget(caption);
    auto *edit = new QLineEdit(initial, body);
    edit->selectAll();
    layout->addWidget(edit);
    auto *buttons = new QDialogButtonBox(
        QDialogButtonBox::Ok | QDialogButtonBox::Cancel, body);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    QObject::connect(edit, &QLineEdit::returnPressed, &dialog, &QDialog::accept);
    layout->addWidget(buttons);
    dialog.contentLayout()->addWidget(body);
    edit->setFocus();
    *ok = dialog.exec() == QDialog::Accepted;
    return edit->text();
}

struct ChatInfo {
    QString host, session, tab, title, status, kind, runtime, cwd, project;
    QString branch, commit, checkoutTop;
    bool unread = false;
    bool isShell() const { return kind == "shell"; }
};

class MainWindow : public QMainWindow {
public:
    MainWindow() {
        setWindowTitle("Runner");
        setWindowIcon(runnerIcon("app-icon.png"));
        frameless::apply(this); // native snap/shadow/resize on Windows

        auto *splitter = new QSplitter(Qt::Horizontal, this);
        splitter_ = splitter;
        splitter->setHandleWidth(1);

        tree_ = new QTreeWidget(splitter);
        tree_->setHeaderHidden(true);
        tree_->setIconSize(QSize(16, 16));
        tree_->setContextMenuPolicy(Qt::CustomContextMenu);
        connect(tree_, &QTreeWidget::itemClicked, this,
                [this](QTreeWidgetItem *item) { onItemClicked(item); });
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

        rightPanel_ = buildRightPanel(splitter);

        splitter->setCollapsible(0, false);
        splitter->setCollapsible(1, false);
        splitter->setCollapsible(2, false);
        tree_->setMinimumWidth(180);
        terminal_->setMinimumWidth(200);
        rightPanel_->setMinimumWidth(200);
        connect(splitter, &QSplitter::splitterMoved, this, [this](int, int) {
            QList<int> sizes = splitter_->sizes();
            if (sizes.size() == 3) {
                if (!tree_->isHidden() && sizes[0] > 0) leftWidth_ = sizes[0];
                if (!rightPanel_->isHidden() && sizes[2] > 0) rightWidth_ = sizes[2];
            }
        });
        splitter->setStretchFactor(0, 0);
        splitter->setStretchFactor(1, 1);
        splitter->setStretchFactor(2, 0);
        splitter->setSizes({300, 740, 300});
        resize(1340, 840);
        restoreLayout();

        buildTitleBar(splitter);
        buildStatusBar();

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
                connLabel_->setText("未注册");
            } else if (state == "waiting") {
                QString url = ev["url"].toString();
                int answer = framelessMessage(this, "注册本机",
                    QString("在浏览器打开并批准注册：\n%1\n\n验证码：%2")
                        .arg(url, ev["userCode"].toString()),
                    {"打开浏览器", "稍后"});
                if (answer == 0 && !url.isEmpty())
                    QDesktopServices::openUrl(QUrl(url));
            } else if (state == "done") {
                statusBar()->showMessage("注册完成：" + ev["username"].toString());
                connLabel_->setText("已注册 " + ev["username"].toString());
            } else if (state == "failed") {
                framelessMessage(this, "注册失败", ev["message"].toString(), {"确定"});
            }
        } else if (type == "nodes") {
            onNodes(ev);
        } else if (type == "hostState") {
            hostStates_[host] = ev["state"].toString();
            hostMessages_[host] = ev["message"].toString();
            rebuildTree();
            updateStatusBar();
            if (ev["state"].toString() == "needsPin" && host == pendingPinHost_) {
                pendingPinHost_.clear();
                promptPin(host, ev["message"].toString());
            }
        } else if (type == "overview") {
            onOverview(host, ev["overview"].toObject());
        } else if (type == "status") {
            for (auto &chat : chatsByHost_[host]) {
                if (chat.session == ev["session"].toString()) {
                    chat.status = ev["status"].toString();
                    chat.unread = ev["unread"].toBool();
                }
            }
            rebuildTree();
            if (host == currentHost_ && ev["session"].toString() == currentSession_) {
                updateRightPanel();
                updateStatusBar();
            }
        } else if (type == "snapshot") {
            if (host == currentHost_ && ev["session"].toString() == currentSession_) {
                QByteArray data = QByteArray::fromBase64(ev["data"].toString().toLatin1());
                int unfinished = qBound(0, ev["unfinishedLen"].toInt(), int(data.size()));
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
            QString tag = ev["tag"].toString();
            QJsonObject result = ev["result"].toObject();
            if (tag == "startChat" || tag == "startShell") {
                QString session = result["session"].toString();
                if (!session.isEmpty()) {
                    pendingOpenHost_ = host;
                    pendingOpenSession_ = session;
                }
            } else if (tag == "folders") {
                onFolders(host, result);
            }
        } else if (type == "error") {
            statusBar()->showMessage("错误：" + ev["message"].toString());
        }
    }

protected:
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    bool nativeEvent(const QByteArray &eventType, void *message, qintptr *result) override
#else
    bool nativeEvent(const QByteArray &eventType, void *message, long *result) override
#endif
    {
        return frameless::nativeEvent(this, eventType, message, result,
            [this](const QPoint &pos) {
                // Caption = titlebar band except over interactive children.
                if (!titleBar_ || !titleBar_->geometry().contains(pos))
                    return frameless::Zone::Client;
                QWidget *child = childAt(pos);
                if (qobject_cast<QAbstractButton *>(child))
                    return frameless::Zone::Client;
                return frameless::Zone::Caption;
            });
    }

    void changeEvent(QEvent *event) override {
        QMainWindow::changeEvent(event);
        if (event->type() == QEvent::WindowStateChange && maxButton_)
            maxButton_->setText(isMaximized() ? "❐" : "▢");
    }

    void closeEvent(QCloseEvent *event) override {
        saveLayout();
        QMainWindow::closeEvent(event);
    }

private:
    QSplitter *splitter_;
    QWidget *rightPanel_;
    QTreeWidget *tree_;
    TerminalWidget *terminal_;
    QWidget *titleBar_ = nullptr;
    QLabel *nodeContext_ = nullptr;
    QPushButton *maxButton_ = nullptr;
    QAction *toggleLeft_ = nullptr;
    QAction *toggleRight_ = nullptr;
    QLabel *connLabel_ = nullptr;
    QLabel *sessionLabel_ = nullptr;
    QLabel *branchLabel_ = nullptr;
    QTabWidget *rightTabs_ = nullptr;
    QTreeWidget *filesTree_ = nullptr;
    QLabel *filesPath_ = nullptr;
    QLabel *filesNote_ = nullptr;
    QLabel *changesLabel_ = nullptr;
    QLabel *infoLabel_ = nullptr;
    QPushButton *resumeButton_ = nullptr;
    int leftWidth_ = panel_layout::kDefaultLeftWidth;
    int rightWidth_ = panel_layout::kDefaultRightWidth;
    QJsonArray hosts_;
    QString selfId_;
    QMap<QString, QString> hostStates_, hostMessages_, hostNames_;
    QMap<QString, QVector<ChatInfo>> chatsByHost_;
    QString currentHost_, currentSession_, pendingPinHost_;
    QString pendingOpenHost_, pendingOpenSession_;
    QString filesHost_, filesPathValue_, filesParent_;
    bool flashOn_ = true;

    // Titlebar after upstream Runner: brand mark + app name, node
    // context, actions, panel toggles, caption buttons (46px cells).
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
        row->setContentsMargins(10, 0, 0, 0);
        row->setSpacing(2);
        auto *brand = new QLabel(bar);
        brand->setPixmap(runnerIcon("brand-mark.svg").pixmap(20, 20));
        row->addWidget(brand);
        auto *title = new QLabel("Runner", bar);
        title->setObjectName("appTitle");
        row->addWidget(title);
        nodeContext_ = new QLabel("", bar);
        row->addWidget(nodeContext_);
        row->addSpacing(12);

        auto addBtn = [this, bar, row](const QString &text, const char *icon) {
            auto *action = new QAction(runnerIcon(icon), text, this);
            auto *btn = new QToolButton(bar);
            btn->setDefaultAction(action);
            btn->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
            btn->setIconSize(QSize(16, 16));
            btn->setFocusPolicy(Qt::NoFocus);
            row->addWidget(btn);
            return action;
        };
        connect(addBtn("新建 Chat", "square-pen.svg"), &QAction::triggered, this,
                [this] { createChat(QString(), false); });
        connect(addBtn("新建终端", "terminal.svg"), &QAction::triggered, this,
                [this] { createChat(QString(), true); });
        connect(addBtn("刷新节点", "refresh-cw.svg"), &QAction::triggered, this,
                [] { sendCommand({{"cmd", "refreshNodes"}}); });
        connect(addBtn("注册本机", "monitor.svg"), &QAction::triggered, this,
                [] { sendCommand({{"cmd", "enroll"}}); });

        row->addStretch();
        toggleLeft_ = addBtn("", "panel-left-open.svg");
        toggleLeft_->setToolTip("左栏 (Ctrl+B)");
        toggleLeft_->setCheckable(true);
        toggleLeft_->setChecked(!tree_->isHidden());
        toggleLeft_->setShortcut(QKeySequence("Ctrl+B"));
        connect(toggleLeft_, &QAction::toggled, this, [this](bool on) {
            toggleLeft_->setIcon(runnerIcon(on ? "panel-left-open.svg"
                                               : "panel-left-hidden.svg"));
            setPanelVisible(tree_, on);
        });
        toggleRight_ = addBtn("", "panel-right-open.svg");
        toggleRight_->setToolTip("右栏 (Ctrl+Shift+B)");
        toggleRight_->setCheckable(true);
        toggleRight_->setChecked(!rightPanel_->isHidden());
        toggleRight_->setShortcut(QKeySequence("Ctrl+Shift+B"));
        connect(toggleRight_, &QAction::toggled, this, [this](bool on) {
            toggleRight_->setIcon(runnerIcon(on ? "panel-right-open.svg"
                                                : "panel-right-hidden.svg"));
            setPanelVisible(rightPanel_, on);
        });
        auto *settings = addBtn("", "settings.svg");
        settings->setToolTip("设置 (Ctrl+,)");
        settings->setShortcut(QKeySequence("Ctrl+,"));
        connect(settings, &QAction::triggered, this, [this] { openSettings(); });
        addAction(toggleLeft_);
        addAction(toggleRight_);
        addAction(settings);
        row->addSpacing(6);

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
        connect(maxButton_, &QPushButton::clicked, this, [this] {
            if (isMaximized()) showNormal(); else showMaximized();
        });
        connect(caption("✕", "closeButton"), &QPushButton::clicked, this,
                [this] { close(); });

        layout->addWidget(bar);
        layout->addWidget(splitter, 1);
        setCentralWidget(central);
    }

    // Statusbar after upstream: connection / session / branch items
    // on the left, core version on the right; transient messages
    // still go through showMessage().
    void buildStatusBar() {
        connLabel_ = new QLabel("未注册", this);
        sessionLabel_ = new QLabel("", this);
        branchLabel_ = new QLabel("", this);
        statusBar()->addWidget(connLabel_);
        statusBar()->addWidget(sessionLabel_);
        statusBar()->addWidget(branchLabel_);
        statusBar()->addPermanentWidget(
            new QLabel(QString("core %1").arg(rq_core_version()), this));
        statusBar()->setSizeGripEnabled(false);
    }

    void updateStatusBar() {
        int connected = 0;
        for (auto it = hostStates_.begin(); it != hostStates_.end(); ++it)
            if (it.value() == "connected") ++connected;
        if (connected > 0)
            connLabel_->setText(QString("● %1 个节点已连接").arg(connected));
        const ChatInfo *chat = findChat(currentHost_, currentSession_);
        if (chat) {
            sessionLabel_->setText(QString("%1 · %2 · %3")
                .arg(hostNames_.value(chat->host), chat->title, chat->status));
            branchLabel_->setText(chat->branch.isEmpty()
                ? QString() : "⎇ " + chat->branch);
            nodeContext_->setText("— " + hostNames_.value(chat->host));
        } else {
            sessionLabel_->clear();
            branchLabel_->clear();
            nodeContext_->clear();
        }
    }

    // Right sidebar: Files / Changes tabs like upstream.
    QWidget *buildRightPanel(QSplitter *splitter) {
        auto *panel = new QWidget(splitter);
        auto *layout = new QVBoxLayout(panel);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->setSpacing(0);
        rightTabs_ = new QTabWidget(panel);
        rightTabs_->setDocumentMode(true);

        // Files tab. Companion protocol has no file listing; the
        // Folders action returns subfolder names only, so this is a
        // folder browser rooted at the session cwd, honestly noted.
        auto *filesPage = new QWidget(rightTabs_);
        auto *filesLayout = new QVBoxLayout(filesPage);
        filesLayout->setContentsMargins(8, 8, 8, 8);
        auto *pathRow = new QHBoxLayout;
        auto *upButton = new QPushButton("↑ 上级", filesPage);
        connect(upButton, &QPushButton::clicked, this, [this] {
            if (!filesParent_.isEmpty() && !filesHost_.isEmpty())
                requestFolders(filesHost_, filesParent_);
        });
        pathRow->addWidget(upButton);
        filesPath_ = new QLabel("未选择会话", filesPage);
        filesPath_->setWordWrap(true);
        pathRow->addWidget(filesPath_, 1);
        filesLayout->addLayout(pathRow);
        filesTree_ = new QTreeWidget(filesPage);
        filesTree_->setObjectName("filesTree");
        filesTree_->setHeaderHidden(true);
        filesTree_->setIconSize(QSize(16, 16));
        connect(filesTree_, &QTreeWidget::itemDoubleClicked, this,
                [this](QTreeWidgetItem *item) {
                    QString path = item->data(0, Qt::UserRole).toString();
                    if (!path.isEmpty() && !filesHost_.isEmpty())
                        requestFolders(filesHost_, path);
                });
        filesLayout->addWidget(filesTree_, 1);
        filesNote_ = new QLabel(
            "协议仅提供目录名（Folders），无文件列表；双击进入子目录。", filesPage);
        filesNote_->setWordWrap(true);
        filesLayout->addWidget(filesNote_);
        rightTabs_->addTab(filesPage, runnerIcon("files.svg"), "Files");

        // Changes tab. No diff/changes request in companion protocol;
        // show checkout (branch/commit) from overview + empty state.
        auto *changesPage = new QWidget(rightTabs_);
        auto *changesLayout = new QVBoxLayout(changesPage);
        changesLayout->setContentsMargins(10, 10, 10, 10);
        changesLabel_ = new QLabel("未选择会话", changesPage);
        changesLabel_->setWordWrap(true);
        changesLabel_->setAlignment(Qt::AlignTop);
        changesLayout->addWidget(changesLabel_);
        infoLabel_ = new QLabel("", changesPage);
        infoLabel_->setWordWrap(true);
        changesLayout->addWidget(infoLabel_);
        resumeButton_ = new QPushButton(runnerIcon("play.svg"), "恢复会话", changesPage);
        resumeButton_->hide();
        connect(resumeButton_, &QPushButton::clicked, this, [this] {
            sendCommand({{"cmd", "resumeSession"}, {"host", currentHost_},
                         {"session", currentSession_},
                         {"cols", terminal_->cols()}, {"rows", terminal_->rows()}});
        });
        changesLayout->addWidget(resumeButton_);
        changesLayout->addStretch();
        rightTabs_->addTab(changesPage, runnerIcon("git-compare.svg"), "Changes");

        layout->addWidget(rightTabs_);
        return panel;
    }

    void requestFolders(const QString &host, const QString &path) {
        filesHost_ = host;
        QJsonObject cmd{{"cmd", "folders"}, {"host", host}};
        if (!path.isEmpty()) cmd["path"] = path;
        sendCommand(cmd);
        filesPath_->setText(path.isEmpty() ? "加载中…" : path);
    }

    void onFolders(const QString &host, const QJsonObject &result) {
        if (host != filesHost_) return;
        filesPathValue_ = result["path"].toString();
        filesParent_ = result["parent"].toString();
        filesPath_->setText(filesPathValue_);
        filesTree_->clear();
        QString sep = filesPathValue_.contains('\\') ? "\\" : "/";
        QString base = filesPathValue_;
        if (!base.endsWith(sep)) base += sep;
        for (const auto &value : result["drives"].toArray()) {
            auto *item = new QTreeWidgetItem(filesTree_, {value.toString()});
            item->setIcon(0, runnerIcon("monitor.svg"));
            item->setData(0, Qt::UserRole, value.toString());
        }
        for (const auto &value : result["folders"].toArray()) {
            QString name = value.toString();
            auto *item = new QTreeWidgetItem(filesTree_, {name});
            item->setIcon(0, runnerIcon("folder.svg"));
            item->setData(0, Qt::UserRole, base + name);
        }
        if (filesTree_->topLevelItemCount() == 0)
            new QTreeWidgetItem(filesTree_, {"（无子目录）"});
    }

    void updateRightPanel() {
        const ChatInfo *chat = findChat(currentHost_, currentSession_);
        if (!chat) {
            changesLabel_->setText("未选择会话");
            infoLabel_->clear();
            resumeButton_->hide();
            return;
        }
        if (chat->branch.isEmpty() && chat->checkoutTop.isEmpty()) {
            changesLabel_->setText("非 git 工作目录，或主机未提供 checkout 信息。\n\n"
                "companion 协议暂无 changes/diff 请求，无法列出文件变更。");
        } else {
            changesLabel_->setText(QString("⎇ %1%2\n%3\n\n"
                "companion 协议暂无 changes/diff 请求，无法列出文件变更。")
                .arg(chat->branch.isEmpty() ? "(detached)" : chat->branch,
                     chat->commit.isEmpty() ? "" : " @ " + chat->commit.left(8),
                     chat->checkoutTop));
        }
        infoLabel_->setText(QString("标题：%1\n节点：%2\n状态：%3\n类型：%4 %5\n项目：%6\n目录：%7")
            .arg(chat->title, hostNames_.value(chat->host), chat->status,
                 chat->kind, chat->runtime, chat->project, chat->cwd));
        resumeButton_->setVisible(chat->status == "stopped");
        // Root Files at the session cwd (only when it changes).
        if (filesHost_ != chat->host || filesPathValue_ != chat->cwd) {
            filesTree_->clear();
            requestFolders(chat->host, chat->cwd);
        }
    }

    void applyPanelSizes() {
        panel_layout::Sizes sizes = panel_layout::compute(
            splitter_->width(), !tree_->isHidden(), leftWidth_,
            !rightPanel_->isHidden(), rightWidth_);
        splitter_->setSizes({sizes.left, sizes.center, sizes.right});
    }

    void setPanelVisible(QWidget *panel, bool visible) {
        if (panel->isHidden() == !visible) {
            if (visible) applyPanelSizes();
            return;
        }
        if (!visible) {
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
        leftWidth_ = panel_layout::saneWidth(
            settings.value("window/leftWidth", 0).toInt(),
            panel_layout::kDefaultLeftWidth);
        rightWidth_ = panel_layout::saneWidth(
            settings.value("window/rightWidth", 0).toInt(),
            panel_layout::kDefaultRightWidth);
        tree_->setVisible(settings.value("window/leftVisible", true).toBool());
        rightPanel_->setVisible(settings.value("window/rightVisible", true).toBool());
        applyPanelSizes();
    }

    void saveLayout() {
        QSettings settings;
        settings.setValue("window/geometry", saveGeometry());
        settings.setValue("window/leftVisible", !tree_->isHidden());
        settings.setValue("window/rightVisible", !rightPanel_->isHidden());
        settings.setValue("window/leftWidth",
                          panel_layout::saneWidth(leftWidth_, panel_layout::kDefaultLeftWidth));
        settings.setValue("window/rightWidth",
                          panel_layout::saneWidth(rightWidth_, panel_layout::kDefaultRightWidth));
    }

    void openSettings() {
        QSettings settings;
        frameless::Dialog dialog(this, "设置");
        dialog.setMinimumWidth(380);
        auto *body = new QWidget(&dialog);
        auto *form = new QFormLayout(body);
        form->setContentsMargins(16, 14, 16, 14);
        auto *uiFamily = new QFontComboBox(body);
        uiFamily->setCurrentFont(QFont(settings.value("font/uiFamily", QApplication::font().family()).toString()));
        auto *uiSize = new QSpinBox(body);
        uiSize->setRange(8, 24);
        uiSize->setValue(settings.value("font/uiSize", QApplication::font().pointSize()).toInt());
        auto *termFamily = new QFontComboBox(body);
        termFamily->setFontFilters(QFontComboBox::MonospacedFonts);
        termFamily->setCurrentFont(QFont(settings.value("font/termFamily", terminal_->terminalFont().family()).toString()));
        auto *termSize = new QSpinBox(body);
        termSize->setRange(8, 28);
        termSize->setValue(settings.value("font/termSize", terminal_->terminalFont().pointSize()).toInt());
        form->addRow("界面字体", uiFamily);
        form->addRow("界面字号", uiSize);
        form->addRow("终端字体", termFamily);
        form->addRow("终端字号", termSize);
        auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, body);
        form->addRow(buttons);
        connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
        connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
        dialog.contentLayout()->addWidget(body);
        if (dialog.exec() != QDialog::Accepted) return;
        QFont uiFont(uiFamily->currentFont().family(), uiSize->value());
        QFont termFont(termFamily->currentFont().family(), termSize->value());
        settings.setValue("font/uiFamily", uiFont.family());
        settings.setValue("font/uiSize", uiFont.pointSize());
        settings.setValue("font/termFamily", termFont.family());
        settings.setValue("font/termSize", termFont.pointSize());
        QApplication::setFont(uiFont);
        terminal_->setTerminalFont(termFont);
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
            if (online && !isSelf && paired.contains(id))
                sendCommand({{"cmd", "connect"}, {"host", id},
                             {"name", host["name"].toString()}});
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
                QJsonObject checkout = info["checkout"].toObject();
                chat.branch = checkout["branch"].toString();
                chat.commit = checkout["commit"].toString();
                chat.checkoutTop = checkout["top"].toString();
                chats.append(chat);
            }
        }
        chatsByHost_[host] = chats;
        rebuildTree();
        if (host == currentHost_) { updateRightPanel(); updateStatusBar(); }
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

    // Left sidebar: node -> Agents / Terminals sections (upstream
    // grouping: shell-only sessions under Terminals, rest Agents).
    void rebuildTree() {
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
            nodeItem->setIcon(0, runnerIcon(isSelf ? "laptop.svg" : "server.svg"));
            nodeItem->setData(0, Qt::UserRole, id);
            nodeItem->setData(0, Qt::UserRole + 1, "node");
            nodeItem->setExpanded(true);

            QVector<ChatInfo> agents, terminals;
            for (const auto &chat : chatsByHost_.value(id))
                (chat.isShell() ? terminals : agents).append(chat);
            auto addSection = [this, nodeItem, id](const QString &name,
                                                   const char *icon,
                                                   const QVector<ChatInfo> &list,
                                                   const QString &sectionKind) {
                auto *section = new QTreeWidgetItem(
                    nodeItem, {QString("%1 (%2)").arg(name).arg(list.size())});
                section->setIcon(0, runnerIcon(icon));
                section->setData(0, Qt::UserRole, id);
                section->setData(0, Qt::UserRole + 1, sectionKind);
                QFont font = section->font(0);
                font.setBold(true);
                section->setFont(0, font);
                section->setForeground(0, QColor(0x5f, 0x61, 0x6b));
                section->setExpanded(true);
                for (const auto &chat : list) {
                    QString text = "● " + chat.title;
                    if (!chat.project.isEmpty()) text += "  · " + chat.project;
                    auto *item = new QTreeWidgetItem(section, {text});
                    item->setIcon(0, runnerIcon(chat.isShell() ? "terminal.svg"
                                                               : "bot.svg"));
                    item->setData(0, Qt::UserRole, id);
                    item->setData(0, Qt::UserRole + 1, "chat");
                    item->setData(0, Qt::UserRole + 2, chat.session);
                    item->setForeground(0, statusColor(chat.status, chat.unread, flashOn_));
                    if (chat.unread) {
                        QFont f = item->font(0);
                        f.setBold(true);
                        item->setFont(0, f);
                    }
                    if (id == currentHost_ && chat.session == currentSession_)
                        tree_->setCurrentItem(item);
                }
            };
            addSection("Agents", "bot.svg", agents, "sectionAgents");
            addSection("Terminals", "terminal.svg", terminals, "sectionTerminals");
        }
    }

    void refreshTreeColors() {
        // Starting-status flash only; rebuild would lose expansion.
        std::function<void(QTreeWidgetItem *)> walk = [&](QTreeWidgetItem *item) {
            if (item->data(0, Qt::UserRole + 1).toString() == "chat") {
                const ChatInfo *chat = findChat(
                    item->data(0, Qt::UserRole).toString(),
                    item->data(0, Qt::UserRole + 2).toString());
                if (chat)
                    item->setForeground(0, statusColor(chat->status, chat->unread, flashOn_));
            }
            for (int i = 0; i < item->childCount(); ++i) walk(item->child(i));
        };
        for (int i = 0; i < tree_->topLevelItemCount(); ++i)
            walk(tree_->topLevelItem(i));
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
        if (kind != "chat") return; // section headers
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
        updateRightPanel();
        updateStatusBar();
        if (chat.status == "stopped") {
            statusBar()->showMessage("会话已停止，可在右侧 Changes 恢复");
            return;
        }
        sendCommand({{"cmd", "openSession"}, {"host", chat.host},
                     {"session", chat.session},
                     {"cols", terminal_->cols()}, {"rows", terminal_->rows()}});
        terminal_->setFocus();
    }

    void promptPin(const QString &host, const QString &message) {
        bool ok = false;
        QString pin = framelessInput(this, "配对 " + hostNames_.value(host),
            (message.isEmpty() ? QString() : message + "\n") +
            "输入主机 Runner 设置 → Remote access 中的 6 位 PIN：", "", &ok);
        if (ok && !pin.trimmed().isEmpty())
            sendCommand({{"cmd", "pair"}, {"host", host},
                         {"name", hostNames_.value(host)}, {"pin", pin.trimmed()}});
    }

    void createChat(const QString &hostHint, bool shell) {
        QString host = hostHint;
        if (host.isEmpty()) {
            for (auto it = hostStates_.begin(); it != hostStates_.end(); ++it)
                if (it.value() == "connected") { host = it.key(); break; }
            if (host.isEmpty()) host = currentHost_;
        }
        if (host.isEmpty() || hostStates_.value(host) != "connected") {
            framelessMessage(this, shell ? "新建终端" : "新建 Chat",
                             "请先连接一个节点（点击左侧节点配对/连接）。", {"确定"});
            return;
        }
        sendCommand({{"cmd", shell ? "createShell" : "createChat"}, {"host", host},
                     {"cols", terminal_->cols()}, {"rows", terminal_->rows()}});
    }

    void onContextMenu(const QPoint &pos) {
        QTreeWidgetItem *item = tree_->itemAt(pos);
        if (!item) return;
        QString host = item->data(0, Qt::UserRole).toString();
        QString kind = item->data(0, Qt::UserRole + 1).toString();
        QMenu menu(this);
        if (kind == "node" || kind.startsWith("section")) {
            menu.addAction(runnerIcon("square-pen.svg"), "在此节点新建 Chat",
                           this, [this, host] { createChat(host, false); });
            menu.addAction(runnerIcon("terminal.svg"), "在此节点新建终端",
                           this, [this, host] { createChat(host, true); });
            if (kind == "node")
                menu.addAction("连接/配对", this, [this, host] {
                    pendingPinHost_ = host;
                    sendCommand({{"cmd", "connect"}, {"host", host},
                                 {"name", hostNames_.value(host)}});
                    if (hostStates_.value(host) == "needsPin")
                        promptPin(host, hostMessages_.value(host));
                });
        } else if (kind == "chat") {
            const ChatInfo *found = findChat(host, item->data(0, Qt::UserRole + 2).toString());
            if (!found) return;
            ChatInfo chat = *found;
            menu.addAction("打开", this, [this, chat] { openChat(chat); });
            if (chat.status == "stopped")
                menu.addAction(runnerIcon("play.svg"), "恢复会话", this, [this, chat] {
                    sendCommand({{"cmd", "resumeSession"}, {"host", chat.host},
                                 {"session", chat.session},
                                 {"cols", terminal_->cols()}, {"rows", terminal_->rows()}});
                });
            menu.addAction(runnerIcon("pencil.svg"), "重命名…", this, [this, chat] {
                bool ok = false;
                QString name = framelessInput(this, "重命名", "新名称：", chat.title, &ok);
                if (ok && !name.trimmed().isEmpty())
                    sendCommand({{"cmd", "renameChat"}, {"host", chat.host},
                                 {"tab", chat.tab}, {"name", name.trimmed()}});
            });
            menu.addAction("删除（归档）…", this, [this, chat] {
                if (framelessMessage(this, "删除",
                        "归档「" + chat.title + "」？", {"归档", "取消"}) == 0)
                    sendCommand({{"cmd", "deleteChat"}, {"host", chat.host},
                                 {"tab", chat.tab}});
            });
        } else {
            return;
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
    app.setWindowIcon(runnerIcon("app-icon.png"));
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
