// Runner Qt client: left nodes+sessions, center terminal, right
// Files/Changes. Rust core speaks the companion protocol; UI only
// exchanges JSON with it. Frameless chrome via FramelessWin.h.
#include <QAction>
#include <QApplication>
#include <QCloseEvent>
#include <QDesktopServices>
#include <QDialogButtonBox>
#include <QFontComboBox>
#include <QFormLayout>
#include <QFrame>
#include <QIcon>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QListView>
#include <QStandardItemModel>
#include <QStringListModel>
#include <QMainWindow>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QButtonGroup>
#include <QCheckBox>
#include <QPushButton>
#include <QSet>
#include <QSettings>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QSplitter>
#include <QStackedWidget>
#include <QSystemTrayIcon>
#include <QTabWidget>
#include <QTableWidget>
#include <QHeaderView>
#include <QTimer>
#include <QAbstractButton>
#include <QTreeView>
#include <QUrl>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QToolButton>
#include <algorithm>
#include <functional>

#include "FramelessWin.h"
#include "runner_qt_core.h"
#include "notify_logic.h"
#include "panel_layout.h"
#include "terminal.h"
#include "sidebar.h"

// RUNNER_LIGHT: bg #f2f3f5 panel #f8f8fa sidebar #e2e4e9 line
// #d9dbe1 fg #1c1d22 fg2 #5f616b accent #00a66a. Square corners.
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
                 color: #1c1d22; padding: 0; font-family: "Segoe MDL2 Assets";
                 font-size: 10px; }
#captionButton:hover { background: #e5e5e5; }
#captionButton:pressed { background: #cccccc; }
#closeButton, #framelessCloseButton { background: transparent; border: none;
                 border-radius: 0; color: #1c1d22; padding: 0;
                 font-family: "Segoe MDL2 Assets"; font-size: 10px; }
#closeButton:hover, #framelessCloseButton:hover { background: #e81123; color: #ffffff; }
#closeButton:pressed { background: #f1707a; color: #ffffff; }
#framelessTitleBar { background: #f8f8fa; border-bottom: 1px solid #d9dbe1; }
#framelessTitleBar QLabel { color: #1c1d22; font-weight: 600; }
#framelessMaxButton { background: transparent; border: none; border-radius: 0; }
#framelessMaxButton:hover { background: #ecedf1; }
QTreeView#sidebar { background: #e2e4e9; border: none; outline: none;
              selection-background-color: #d6d9e0; selection-color: #1c1d22; }
QTreeView#sidebar::item { padding: 0; border: none; }
QTreeView#sidebar::branch { background: #e2e4e9; }
#filesTree { background: #f8f8fa; }
#filesTree { border: none; outline: none; }
#filesTree::item { padding: 3px 4px; }
#filesTree::item:selected { background: #d6d9e0; color: #1c1d22; }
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
QSpinBox { padding-right: 22px; }
QSpinBox::up-button, QSpinBox::down-button { subcontrol-origin: border;
              subcontrol-position: right; width: 18px; border: none;
              border-left: 1px solid #e6e8ee; background: #f8f8fa; }
QSpinBox::up-button { subcontrol-position: top right; }
QSpinBox::down-button { subcontrol-position: bottom right; }
QSpinBox::up-button:hover, QSpinBox::down-button:hover { background: #ecedf1; }
QSpinBox::up-button:pressed, QSpinBox::down-button:pressed { background: #d6d9e0; }
QSpinBox::up-arrow { image: url(:/icons/chevron-up.svg); width: 12px; height: 12px; }
QSpinBox::down-arrow { image: url(:/icons/chevron-down.svg); width: 12px; height: 12px; }
QComboBox { padding-right: 26px; }
QComboBox::drop-down { subcontrol-origin: border; subcontrol-position: top right;
              width: 22px; border: none; border-left: 1px solid #e6e8ee;
              background: #f8f8fa; }
QComboBox::drop-down:hover { background: #ecedf1; }
QComboBox::down-arrow { image: url(:/icons/chevron-down.svg); width: 14px; height: 14px; }
QComboBox QAbstractItemView { background: #ffffff; border: 1px solid #c6c9d1;
              selection-background-color: #d6d9e0; selection-color: #1c1d22; outline: none; }
QDialog { background: #f8f8fa; }
QLabel { background: transparent; }
#plusButton { background: transparent; border: none; border-radius: 0;
              color: #5f616b; font-size: 15px; padding: 0; }
#plusButton:hover { background: #00a66a; color: #ffffff; }
#newPopup { background: #ffffff; border: 1px solid #cdd0d7; }
#newPopup QLabel { color: #8a8d99; font-size: 11px; padding: 4px 14px 2px 14px; }
#popupItem { background: transparent; border: none; border-radius: 0;
             text-align: left; padding: 5px 14px; color: #1c1d22; }
#popupItem:hover { background: #eef0f3; }
#toast { background: #1c1d22; color: #ffffff; padding: 6px 14px; }
#settingsNav { background: #e2e4e9; }
#settingsNavButton { background: transparent; border: none; border-radius: 0;
                     text-align: left; padding: 0 12px; color: #1c1d22; }
#settingsNavButton:hover { background: #eceef2; }
#settingsNavButton:checked { background: #d6d9e0; }
QTableWidget { background: #ffffff; border: 1px solid #d9dbe1; gridline-color: #e6e8ee; }
QHeaderView::section { background: #f8f8fa; border: none; border-bottom: 1px solid #d9dbe1;
                       padding: 4px 8px; color: #5f616b; }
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
static int framelessMessage(QWidget *parent, const QString &title,
                            const QString &text, const QStringList &buttons) {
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

// One session transition worth a Windows notification (collected
// per overview/status event, presented batched).
struct PendingNotification {
    notify_logic::Kind kind;
    QString host, session, title;
};

// Custom agent/terminal definitions (Settings, persisted QSettings).
struct CustomAgent { QString name, runtime, command, args, workingDir, model; };
struct CustomTerminal { QString name, command, args; };
static QVector<CustomAgent> loadCustomAgents() {
    QVector<CustomAgent> out;
    QJsonArray arr = QJsonDocument::fromJson(
        QSettings().value("custom/agents").toString().toUtf8()).array();
    for (const auto &v : arr) {
        QJsonObject o = v.toObject();
        out.append({o["name"].toString(), o["runtime"].toString("pi"),
                    o["command"].toString(), o["args"].toString(),
                    o["workingDir"].toString(), o["model"].toString()});
    }
    return out;
}
static void saveCustomAgents(const QVector<CustomAgent> &list) {
    QJsonArray arr;
    for (const auto &a : list)
        arr.append(QJsonObject{{"name", a.name}, {"runtime", a.runtime},
            {"command", a.command}, {"args", a.args},
            {"workingDir", a.workingDir}, {"model", a.model}});
    QSettings settings;
    settings.setValue("custom/agents",
        QString::fromUtf8(QJsonDocument(arr).toJson(QJsonDocument::Compact)));
    settings.sync();
}
static QVector<CustomTerminal> loadCustomTerminals() {
    QVector<CustomTerminal> out;
    QJsonArray arr = QJsonDocument::fromJson(
        QSettings().value("custom/terminals").toString().toUtf8()).array();
    for (const auto &v : arr) {
        QJsonObject o = v.toObject();
        out.append({o["name"].toString(), o["command"].toString(), o["args"].toString()});
    }
    return out;
}
static void saveCustomTerminals(const QVector<CustomTerminal> &list) {
    QJsonArray arr;
    for (const auto &t : list)
        arr.append(QJsonObject{{"name", t.name}, {"command", t.command}, {"args", t.args}});
    QSettings settings;
    settings.setValue("custom/terminals",
        QString::fromUtf8(QJsonDocument(arr).toJson(QJsonDocument::Compact)));
    settings.sync();
}
static QString slugify(const QString &name) {
    QString out;
    for (QChar c : name.toLower())
        if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-')
            out += c;
        else if (!out.isEmpty() && !out.endsWith('-')) out += '-';
    while (out.endsWith('-')) out.chop(1);
    if (out.isEmpty() || out[0].isDigit()) out = "qt-" + out;
    return out.left(32);
}

class MainWindow : public QMainWindow {
public:
    bool enrolledKnown_ = false;
    bool enrolled_ = false;

    MainWindow() {
        setWindowTitle("Runner");
        setWindowIcon(runnerIcon("app-icon.png"));
        frameless::apply(this);

        splitter_ = new QSplitter(Qt::Horizontal, this);
        splitter_->setHandleWidth(1);

        sidebarModel_ = new SidebarModel(this);
        tree_ = new QTreeView(splitter_);
        tree_->setObjectName("sidebar");
        tree_->setModel(sidebarModel_);
        auto *delegate = new SidebarDelegate(sidebarModel_, tree_);
        connect(delegate, &SidebarDelegate::hoverChanged, tree_,
                [this](const QModelIndex &idx) { tree_->update(idx); });
        delegate->plusClicked = [this](const QString &host,
                                       const QPoint &globalTop) {
            showNewPopup(host, globalTop);
        };
        tree_->setItemDelegate(delegate);
        tree_->setHeaderHidden(true);
        tree_->setIndentation(0);
        tree_->setRootIsDecorated(false);
        tree_->setUniformRowHeights(false);
        tree_->setMouseTracking(true);
        tree_->setContextMenuPolicy(Qt::CustomContextMenu);
        connect(tree_, &QTreeView::clicked, this,
                [this](const QModelIndex &idx) { onItemClicked(idx); });
        connect(tree_, &QTreeView::activated, this,
                [this](const QModelIndex &idx) { onItemClicked(idx); });
        connect(tree_, &QTreeView::customContextMenuRequested, this,
                [this](const QPoint &pos) { onContextMenu(pos); });
        // Expand nodes as they first appear; user collapse is
        // preserved because refreshes no longer rebuild the tree.
        connect(sidebarModel_, &QAbstractItemModel::rowsInserted, this,
                [this](const QModelIndex &parent, int first, int last) {
                    if (parent.isValid()) return;
                    for (int r = first; r <= last; ++r)
                        tree_->expand(sidebarModel_->index(r, 0));
                });

        terminal_ = new TerminalWidget(splitter_);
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

        rightPanel_ = buildRightPanel(splitter_);
        splitter_->setCollapsible(0, false);
        splitter_->setCollapsible(1, false);
        splitter_->setCollapsible(2, false);
        tree_->setMinimumWidth(180);
        terminal_->setMinimumWidth(200);
        rightPanel_->setMinimumWidth(200);
        connect(splitter_, &QSplitter::splitterMoved, this, [this](int, int) {
            QList<int> sizes = splitter_->sizes();
            if (sizes.size() == 3) {
                if (!tree_->isHidden() && sizes[0] > 0) leftWidth_ = sizes[0];
                if (!rightPanel_->isHidden() && sizes[2] > 0) rightWidth_ = sizes[2];
            }
        });
        splitter_->setStretchFactor(0, 0);
        splitter_->setStretchFactor(1, 1);
        splitter_->setStretchFactor(2, 0);
        splitter_->setSizes({300, 740, 300});
        resize(1340, 840);
        restoreLayout();
        buildTitleBar(splitter_);

        toast_ = new QLabel(this);
        toast_->setObjectName("toast");
        toast_->hide();
        toastTimer_ = new QTimer(this);
        toastTimer_->setSingleShot(true);
        connect(toastTimer_, &QTimer::timeout, toast_, &QLabel::hide);

        auto *flash = new QTimer(this);
        connect(flash, &QTimer::timeout, this, [this] {
            flashOn_ = !flashOn_;
            sidebarModel_->setFlash(flashOn_);
        });
        flash->start(600);
        buildTray();
    }

    void applyTerminalFont(const QFont &font) { terminal_->setTerminalFont(font); }

    void showToast(const QString &text) {
        toast_->setText(text);
        toast_->adjustSize();
        toast_->move((width() - toast_->width()) / 2, height() - toast_->height() - 16);
        toast_->show();
        toast_->raise();
        toastTimer_->start(4000);
    }

    void onEvent(const QJsonObject &ev) {
        QString type = ev["event"].toString();
        QString host = ev["host"].toString();
        if (type == "enrollment") {
            QString state = ev["state"].toString();
            if (state == "none") {
                enrolledKnown_ = true; enrolled_ = false;
                if (!isVisible()) showEnrollmentDialog();
            } else if (state == "waiting") {
                updateEnrollmentDialog(ev);
            } else if (state == "done") {
                enrolledKnown_ = true; enrolled_ = true;
                accountUser_ = ev["username"].toString();
                closeEnrollmentDialog();
                if (!isVisible()) show();
                showToast("注册完成：" + accountUser_);
            } else if (state == "failed") {
                if (enrollDialog_) {
                    enrollStatus_->setText("注册失败：" + ev["message"].toString() + "（可重试）");
                    enrollStart_->setEnabled(true);
                } else {
                    framelessMessage(this, "注册失败", ev["message"].toString(), {"确定"});
                }
            }
        } else if (type == "nodes") {
            enrolledKnown_ = true; enrolled_ = true;
            directEnabled_ = ev["directEnabled"].toBool(true);
            endpoints_ = ev["endpoints"].toObject();
            if (!isVisible() && !enrollDialog_) show();
            onNodes(ev);
        } else if (type == "endpoints") {
            directEnabled_ = ev["directEnabled"].toBool(true);
            endpoints_ = ev["endpoints"].toObject();
            refreshDirectTable();
        } else if (type == "presence") {
            if (ev["connected"].toBool())
                sendCommand({{"cmd", "refreshNodes"}});
        } else if (type == "hostState") {
            hostStates_[host] = ev["state"].toString();
            hostMessages_[host] = ev["message"].toString();
            hostRoutes_[host] = ev["route"].toString();
            hostRouteEndpoints_[host] = ev["endpoint"].toString();
            syncSidebar();
            updateTitleContext();
            refreshDirectTable();
            // Reconnected (route switch / drop): re-attach the
            // session being viewed so its terminal resumes.
            if (ev["state"].toString() == "connected" &&
                host == currentHost_ && !currentSession_.isEmpty()) {
                const ChatInfo *chat = findChat(host, currentSession_);
                if (!chat || chat->status != "stopped")
                    sendCommand({{"cmd", "openSession"}, {"host", host},
                                 {"session", currentSession_},
                                 {"cols", terminal_->cols()},
                                 {"rows", terminal_->rows()}});
            }
            if (ev["state"].toString() == "needsPin" && host == pendingPinHost_) {
                pendingPinHost_.clear();
                promptPin(host, ev["message"].toString());
            }
        } else if (type == "overview") {
            onOverview(host, ev["overview"].toObject());
        } else if (type == "status") {
            QVector<PendingNotification> pending;
            for (auto &chat : chatsByHost_[host]) {
                if (chat.session == ev["session"].toString()) {
                    chat.status = ev["status"].toString();
                    chat.unread = ev["unread"].toBool();
                    collectNotification(chat, pending);
                }
            }
            presentNotifications(pending);
            syncSidebar();
            if (host == currentHost_ && ev["session"].toString() == currentSession_) {
                updateRightPanel();
                updateTitleContext();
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
                maybeSendPendingShellCommand();
            }
        } else if (type == "output") {
            if (host == currentHost_ && ev["session"].toString() == currentSession_)
                terminal_->feed(QByteArray::fromBase64(ev["data"].toString().toLatin1()));
        } else if (type == "closed") {
            if (host == currentHost_ && ev["session"].toString() == currentSession_)
                showToast("会话已停止（" + ev["reason"].toString() + "）");
        } else if (type == "result") {
            QString tag = ev["tag"].toString();
            QJsonObject result = ev["result"].toObject();
            if (tag == "startChat" || tag == "startShell") {
                QString session = result["session"].toString();
                if (!session.isEmpty()) {
                    pendingOpenHost_ = host;
                    pendingOpenSession_ = session;
                }
            } else if (tag == "createRole") {
                if (host == pendingRoleHost_ && !pendingRoleHandle_.isEmpty()) {
                    sendCommand({{"cmd", "createChat"}, {"host", host},
                                 {"role", pendingRoleHandle_},
                                 {"cols", terminal_->cols()}, {"rows", terminal_->rows()}});
                    pendingRoleHost_.clear(); pendingRoleHandle_.clear();
                }
            } else if (tag == "folders") {
                onFolders(host, result);
            }
        } else if (type == "error") {
            QString tag = ev["tag"].toString();
            // Role may already exist on host: fall back to starting it.
            if (tag == "createRole" && host == pendingRoleHost_ &&
                !pendingRoleHandle_.isEmpty()) {
                sendCommand({{"cmd", "createChat"}, {"host", host},
                             {"role", pendingRoleHandle_},
                             {"cols", terminal_->cols()}, {"rows", terminal_->rows()}});
                pendingRoleHost_.clear(); pendingRoleHandle_.clear();
                return;
            }
            if (isVisible())
                showToast("错误：" + ev["message"].toString());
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
            maxButton_->setText(isMaximized() ? QStringLiteral("\uE923")
                                              : QStringLiteral("\uE922"));
    }
    void closeEvent(QCloseEvent *event) override {
        saveLayout();
        QMainWindow::closeEvent(event);
    }
    void resizeEvent(QResizeEvent *event) override {
        QMainWindow::resizeEvent(event);
        if (toast_ && toast_->isVisible())
            toast_->move((width() - toast_->width()) / 2,
                         height() - toast_->height() - 16);
    }

private:
    QSplitter *splitter_;
    QWidget *rightPanel_;
    QTreeView *tree_;
    SidebarModel *sidebarModel_;
    TerminalWidget *terminal_;
    QWidget *titleBar_ = nullptr;
    QLabel *nodeContext_ = nullptr;
    QPushButton *maxButton_ = nullptr;
    QAction *toggleLeft_ = nullptr;
    QAction *toggleRight_ = nullptr;
    QLabel *toast_ = nullptr;
    QTimer *toastTimer_ = nullptr;
    QTabWidget *rightTabs_ = nullptr;
    QListView *filesTree_ = nullptr;
    QStandardItemModel *filesModel_ = nullptr;
    QPushButton *filesUpButton_ = nullptr;
    QLabel *filesPath_ = nullptr;
    QLabel *changesLabel_ = nullptr;
    QLabel *infoLabel_ = nullptr;
    QPushButton *resumeButton_ = nullptr;
    frameless::Dialog *enrollDialog_ = nullptr;
    QLabel *enrollStatus_ = nullptr;
    QPushButton *enrollStart_ = nullptr;
    QPushButton *enrollBrowser_ = nullptr;
    QString enrollUrl_;
    int leftWidth_ = panel_layout::kDefaultLeftWidth;
    int rightWidth_ = panel_layout::kDefaultRightWidth;
    QJsonArray hosts_;
    QString selfId_, accountUser_;
    QMap<QString, QString> hostStates_, hostMessages_, hostNames_;
    // Current route per host ("lan"/"tailscale"/"relay"/"") and
    // its direct endpoint, from hostState events; learned/manual
    // endpoints + toggle from nodes/endpoints events (core state).
    QMap<QString, QString> hostRoutes_, hostRouteEndpoints_;
    QJsonObject endpoints_;
    bool directEnabled_ = true;
    QTableWidget *directTable_ = nullptr; // Settings 连接 page, while open
    QStringList directTableHosts_;
    QMap<QString, bool> hostOnline_;
    QSet<QString> pairedIds_;
    QMap<QString, QVector<ChatInfo>> chatsByHost_;
    QString currentHost_, currentSession_, pendingPinHost_;
    QString pendingOpenHost_, pendingOpenSession_;
    QString pendingRoleHost_, pendingRoleHandle_;
    QString pendingShellCommand_, pendingShellSession_;
    QString filesHost_, filesPathValue_, filesParent_;
    bool flashOn_ = true;
    QSystemTrayIcon *tray_ = nullptr;
    bool notificationsEnabled_ = true;
    notify_logic::Tracker notifyTracker_;
    QString notifyHost_, notifySession_; // click target of last toast

    // ---- Windows notifications (tray balloon/toast) ----
    // Fed only by overview/status events already received; zero
    // extra hub requests. The tray icon stays visible (showMessage
    // needs it on Windows) and doubles as a restore/quit entry.
    // Closing the window still quits (quitOnLastWindowClosed), and
    // the icon is a child of the window, so no orphan icon remains.
    void buildTray() {
        notificationsEnabled_ =
            QSettings().value("notifications/enabled", true).toBool();
        tray_ = new QSystemTrayIcon(runnerIcon("app-icon.png"), this);
        tray_->setToolTip("Runner");
        auto *menu = new QMenu(this);
        menu->addAction("打开 Runner", this, [this] { focusWindow(); });
        menu->addSeparator();
        menu->addAction("退出", this, [this] {
            saveLayout();
            QApplication::quit();
        });
        tray_->setContextMenu(menu);
        connect(tray_, &QSystemTrayIcon::activated, this,
                [this](QSystemTrayIcon::ActivationReason reason) {
                    if (reason == QSystemTrayIcon::Trigger ||
                        reason == QSystemTrayIcon::DoubleClick)
                        focusWindow();
                });
        connect(tray_, &QSystemTrayIcon::messageClicked, this, [this] {
            focusWindow();
            if (const ChatInfo *found = findChat(notifyHost_, notifySession_)) {
                ChatInfo chat = *found;
                openChat(chat);
            }
        });
        tray_->show();
    }

    void focusWindow() {
        if (enrollDialog_) {
            enrollDialog_->raise();
            enrollDialog_->activateWindow();
            return;
        }
        if (isMinimized()) showNormal(); else show();
        raise();
        activateWindow();
    }

    // Observe one session's latest state. Always recorded (even
    // when notifications are off or the session is being viewed)
    // so baselines stay current and nothing replays later.
    void collectNotification(const ChatInfo &chat,
                             QVector<PendingNotification> &out) {
        // Currently open in the active window: no notification
        // (iOS clears unread on open). Minimized/background still
        // notifies, including for the open session.
        bool viewing = chat.host == currentHost_ &&
                       chat.session == currentSession_ && isVisible() &&
                       isActiveWindow() && !isMinimized();
        notify_logic::Kind kind = notifyTracker_.observe(
            chat.host.toStdString(), chat.session.toStdString(),
            {chat.status.toStdString(), chat.unread}, viewing);
        if (kind != notify_logic::Kind::None)
            out.append({kind, chat.host, chat.session, chat.title});
    }

    static QString notifyLabel(notify_logic::Kind kind) {
        switch (kind) {
        case notify_logic::Kind::NeedsYou: return "需要你的决定";
        case notify_logic::Kind::Error: return "会话出错";
        default: return "任务完成";
        }
    }

    void presentNotifications(const QVector<PendingNotification> &items) {
        if (items.isEmpty() || !notificationsEnabled_ || !tray_ ||
            !tray_->supportsMessages())
            return;
        notifyHost_ = items.first().host;
        notifySession_ = items.first().session;
        if (items.size() == 1) {
            const auto &item = items.first();
            QString hostName = hostNames_.value(item.host);
            tray_->showMessage(
                notifyLabel(item.kind) + "：" + item.title,
                hostName.isEmpty() ? "点击打开会话"
                                   : hostName + " · 点击打开会话",
                item.kind == notify_logic::Kind::Error
                    ? QSystemTrayIcon::Critical
                : item.kind == notify_logic::Kind::NeedsYou
                    ? QSystemTrayIcon::Warning
                    : QSystemTrayIcon::Information,
                8000);
            return;
        }
        // One overview can carry several transitions; a single
        // summary toast instead of a burst. Click opens the first.
        QStringList lines;
        for (int i = 0; i < items.size() && i < 5; ++i) {
            QString hostName = hostNames_.value(items[i].host);
            lines.append("· " + notifyLabel(items[i].kind) + "：" +
                         items[i].title +
                         (hostName.isEmpty() ? "" : "（" + hostName + "）"));
        }
        if (items.size() > 5)
            lines.append(QString("…等 %1 个会话").arg(items.size()));
        tray_->showMessage(
            QString("Runner：%1 个会话有更新").arg(items.size()),
            lines.join('\n'), QSystemTrayIcon::Information, 8000);
    }

    // ---- enrollment gate (before main window) ----
    void showEnrollmentDialog() {
        if (enrollDialog_) return;
        enrollDialog_ = new frameless::Dialog(nullptr, "注册 RunnerQt");
        enrollDialog_->setMinimumWidth(420);
        auto *body = new QWidget(enrollDialog_);
        auto *layout = new QVBoxLayout(body);
        layout->setContentsMargins(20, 18, 20, 18);
        layout->setSpacing(12);
        auto *brandRow = new QHBoxLayout;
        auto *brand = new QLabel(body);
        brand->setPixmap(runnerIcon("brand-mark.svg").pixmap(28, 28));
        brandRow->addWidget(brand);
        auto *heading = new QLabel("欢迎使用 RunnerQt", body);
        QFont hf = heading->font(); hf.setPointSize(14); hf.setBold(true);
        heading->setFont(hf);
        brandRow->addWidget(heading);
        brandRow->addStretch();
        layout->addLayout(brandRow);
        auto *intro = new QLabel(
            "本机尚未注册到你的 Runner 账户。注册后即可看到所有节点，"
            "并通过 PIN 配对连接它们。", body);
        intro->setWordWrap(true);
        layout->addWidget(intro);
        enrollStatus_ = new QLabel("点击「开始注册」获取验证码。", body);
        enrollStatus_->setWordWrap(true);
        layout->addWidget(enrollStatus_);
        auto *row = new QHBoxLayout;
        enrollStart_ = new QPushButton("开始注册", body);
        connect(enrollStart_, &QPushButton::clicked, this, [this] {
            enrollStart_->setEnabled(false);
            enrollStatus_->setText("正在获取验证码…");
            sendCommand({{"cmd", "enroll"}});
        });
        enrollBrowser_ = new QPushButton("打开浏览器批准", body);
        enrollBrowser_->setEnabled(false);
        connect(enrollBrowser_, &QPushButton::clicked, this, [this] {
            if (!enrollUrl_.isEmpty()) QDesktopServices::openUrl(QUrl(enrollUrl_));
        });
        auto *quit = new QPushButton("退出", body);
        connect(quit, &QPushButton::clicked, this, [] { QApplication::quit(); });
        row->addWidget(enrollStart_);
        row->addWidget(enrollBrowser_);
        row->addStretch();
        row->addWidget(quit);
        layout->addLayout(row);
        enrollDialog_->contentLayout()->addWidget(body);
        connect(enrollDialog_, &QDialog::finished, this, [this](int) {
            if (!enrolled_ && !isVisible()) QApplication::quit();
        });
        enrollDialog_->show();
    }
    void updateEnrollmentDialog(const QJsonObject &ev) {
        if (!enrollDialog_) showEnrollmentDialog();
        enrollUrl_ = ev["url"].toString();
        enrollStatus_->setText(QString("验证码：%1\n在浏览器打开批准页确认后，本窗口会自动进入主界面。")
                                   .arg(ev["userCode"].toString()));
        enrollBrowser_->setEnabled(!enrollUrl_.isEmpty());
    }
    void closeEnrollmentDialog() {
        if (enrollDialog_) {
            enrollDialog_->close();
            enrollDialog_->deleteLater();
            enrollDialog_ = nullptr;
        }
    }

    // ---- titlebar: green brand, context, panel toggles, settings,
    // Windows-metric caption buttons. No create/refresh/register. ----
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
        nodeContext_->setSizePolicy(QSizePolicy::Ignored,
                                    QSizePolicy::Preferred);
        nodeContext_->setMinimumWidth(0);
        row->addWidget(nodeContext_, 1);
        auto addBtn = [this, bar, row](const char *icon, const QString &tip) {
            auto *action = new QAction(runnerIcon(icon), "", this);
            action->setToolTip(tip);
            auto *btn = new QToolButton(bar);
            btn->setDefaultAction(action);
            btn->setIconSize(QSize(16, 16));
            btn->setFocusPolicy(Qt::NoFocus);
            row->addWidget(btn);
            return action;
        };
        toggleLeft_ = addBtn("panel-left-open.svg", "左栏 (Ctrl+B)");
        toggleLeft_->setCheckable(true);
        toggleLeft_->setChecked(!tree_->isHidden());
        toggleLeft_->setShortcut(QKeySequence("Ctrl+B"));
        connect(toggleLeft_, &QAction::toggled, this, [this](bool on) {
            toggleLeft_->setIcon(runnerIcon(on ? "panel-left-open.svg"
                                               : "panel-left-hidden.svg"));
            setPanelVisible(tree_, on);
        });
        toggleRight_ = addBtn("panel-right-open.svg", "右栏 (Ctrl+Shift+B)");
        toggleRight_->setCheckable(true);
        toggleRight_->setChecked(!rightPanel_->isHidden());
        toggleRight_->setShortcut(QKeySequence("Ctrl+Shift+B"));
        connect(toggleRight_, &QAction::toggled, this, [this](bool on) {
            toggleRight_->setIcon(runnerIcon(on ? "panel-right-open.svg"
                                                : "panel-right-hidden.svg"));
            setPanelVisible(rightPanel_, on);
        });
        auto *settings = addBtn("settings.svg", "设置 (Ctrl+,)");
        settings->setShortcut(QKeySequence("Ctrl+,"));
        connect(settings, &QAction::triggered, this, [this] { openSettings(); });
        addAction(toggleLeft_);
        addAction(toggleRight_);
        addAction(settings);
        row->addSpacing(6);

        // Windows caption metrics: 46px cells, Segoe MDL2 glyphs.
        auto caption = [bar, row](const QString &glyph, const char *name) {
            auto *btn = new QPushButton(glyph, bar);
            btn->setObjectName(name);
            btn->setFixedSize(46, 38);
            btn->setFocusPolicy(Qt::NoFocus);
            row->addWidget(btn);
            return btn;
        };
        connect(caption(QStringLiteral("\uE921"), "captionButton"),
                &QPushButton::clicked, this, [this] { showMinimized(); });
        maxButton_ = caption(QStringLiteral("\uE922"), "captionButton");
        connect(maxButton_, &QPushButton::clicked, this, [this] {
            if (isMaximized()) showNormal(); else showMaximized();
        });
        connect(caption(QStringLiteral("\uE8BB"), "closeButton"),
                &QPushButton::clicked, this, [this] { close(); });

        layout->addWidget(bar);
        layout->addWidget(splitter, 1);
        setCentralWidget(central);
    }

    void updateTitleContext() {
        const ChatInfo *chat = findChat(currentHost_, currentSession_);
        if (chat)
            nodeContext_->setText(QString("  %1 · %2")
                .arg(hostNames_.value(chat->host), chat->title));
        else
            nodeContext_->clear();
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
        filesUpButton_ = upButton;
        upButton->setEnabled(false);
        connect(upButton, &QPushButton::clicked, this, [this] {
            if (!filesParent_.isEmpty() && !filesHost_.isEmpty())
                requestFolders(filesHost_, filesParent_);
        });
        pathRow->addWidget(upButton);
        filesPath_ = new QLabel("未选择会话", filesPage);
        filesPath_->setWordWrap(true);
        pathRow->addWidget(filesPath_, 1);
        filesLayout->addLayout(pathRow);
        filesModel_ = new QStandardItemModel(filesPage);
        filesTree_ = new QListView(filesPage);
        filesTree_->setObjectName("filesTree");
        filesTree_->setModel(filesModel_);
        filesTree_->setIconSize(QSize(16, 16));
        filesTree_->setEditTriggers(QAbstractItemView::NoEditTriggers);
        connect(filesTree_, &QListView::doubleClicked, this,
                [this](const QModelIndex &idx) {
                    QString path = idx.data(Qt::UserRole).toString();
                    if (!path.isEmpty() && !filesHost_.isEmpty())
                        requestFolders(filesHost_, path);
                });
        filesLayout->addWidget(filesTree_, 1);
        auto *filesNote = new QLabel(
            "协议仅提供目录名（Folders），无文件列表；双击进入子目录。", filesPage);
        filesNote->setWordWrap(true);
        filesLayout->addWidget(filesNote);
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
        filesUpButton_->setEnabled(!filesParent_.isEmpty());
        filesModel_->clear();
        QString sep = filesPathValue_.contains('\\') ? "\\" : "/";
        QString base = filesPathValue_;
        if (!base.endsWith(sep)) base += sep;
        for (const auto &value : result["drives"].toArray()) {
            auto *item = new QStandardItem(runnerIcon("monitor.svg"),
                                           value.toString());
            item->setData(value.toString(), Qt::UserRole);
            filesModel_->appendRow(item);
        }
        for (const auto &value : result["folders"].toArray()) {
            QString name = value.toString();
            auto *item = new QStandardItem(runnerIcon("folder.svg"), name);
            item->setData(base + name, Qt::UserRole);
            filesModel_->appendRow(item);
        }
        if (filesModel_->rowCount() == 0) {
            auto *item = new QStandardItem("（无子目录）");
            item->setEnabled(false);
            filesModel_->appendRow(item);
        }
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
            filesModel_->clear();
            filesUpButton_->setEnabled(false);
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


    // Refresh the Settings 连接 table (current route + endpoints)
    // from core events while the dialog is open. Signals blocked:
    // programmatic fills must not look like manual edits.
    void refreshDirectTable() {
        if (!directTable_) return;
        QSignalBlocker blocker(directTable_);
        for (int r = 0; r < directTableHosts_.size(); ++r) {
            QString host = directTableHosts_[r];
            QString route = hostRoutes_.value(host);
            QString routeText = route == "lan" ? "局域网直连"
                                : route == "tailscale" ? "Tailscale 直连"
                                : route == "relay" ? "中继" : "未连接";
            if (auto *item = directTable_->item(r, 1))
                item->setText(routeText);
            QJsonObject routes = endpoints_[host].toObject();
            const char *fields[2] = {"lan", "tailscale"};
            for (int c = 0; c < 2; ++c) {
                auto *item = directTable_->item(r, 2 + c);
                if (!item) continue;
                QJsonObject ep = routes[fields[c]].toObject();
                item->setText(ep["display"].toString());
                bool manual = ep["manual"].toBool();
                item->setForeground(manual || ep.isEmpty()
                                        ? QColor(0x1c, 0x1d, 0x22)
                                        : QColor(0x8a, 0x8d, 0x99));
                item->setToolTip(ep.isEmpty()
                    ? "未学习到；可手动填写 IP 或 MagicDNS 主机名"
                    : manual ? "手动设置；清空恢复自动学习"
                             : "自动学习（Welcome）；编辑后变为手动设置");
            }
        }
    }

    // ---- settings: frameless, Runner-style nav + pages ----
    void openSettings() {
        frameless::Dialog dialog(this, "设置");
        dialog.resize(760, 520);
        auto *body = new QWidget(&dialog);
        auto *layout = new QHBoxLayout(body);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->setSpacing(0);
        auto *nav = new QWidget(body);
        nav->setObjectName("settingsNav");
        nav->setFixedWidth(170);
        auto *navLayout = new QVBoxLayout(nav);
        navLayout->setContentsMargins(0, 8, 0, 8);
        navLayout->setSpacing(0);
        auto *pages = new QStackedWidget(body);
        auto *navGroup = new QButtonGroup(nav);
        navGroup->setExclusive(true);
        const QStringList categories = {"外观", "终端", "通知", "连接",
                                        "Agents", "终端类型", "账户", "关于"};
        for (int i = 0; i < categories.size(); ++i) {
            auto *btn = new QPushButton(categories[i], nav);
            btn->setObjectName("settingsNavButton");
            btn->setCheckable(true);
            btn->setFixedHeight(34);
            btn->setFocusPolicy(Qt::NoFocus);
            navGroup->addButton(btn, i);
            navLayout->addWidget(btn);
        }
        navLayout->addStretch(1);
        layout->addWidget(nav);
        layout->addWidget(pages, 1);
        connect(navGroup, &QButtonGroup::idClicked,
                pages, &QStackedWidget::setCurrentIndex);

        QSettings settings;
        // 外观
        auto *appearance = new QWidget(pages);
        auto *aForm = new QFormLayout(appearance);
        aForm->setContentsMargins(20, 16, 20, 16);
        auto *uiFamily = new QFontComboBox(appearance);
        uiFamily->setCurrentFont(QFont(settings.value("font/uiFamily", QApplication::font().family()).toString()));
        auto *uiSize = new QSpinBox(appearance);
        uiSize->setRange(8, 24);
        uiSize->setValue(settings.value("font/uiSize", QApplication::font().pointSize()).toInt());
        aForm->addRow("界面字体", uiFamily);
        aForm->addRow("界面字号", uiSize);
        aForm->addRow("主题", new QLabel("浅色（Runner Light）", appearance));
        auto *fontNote = new QLabel("字体修改点「确定」后生效；自定义 Agent/终端修改即时保存。", appearance);
        fontNote->setWordWrap(true);
        aForm->addRow(fontNote);
        pages->addWidget(appearance);
        // 终端
        auto *termPage = new QWidget(pages);
        auto *tForm = new QFormLayout(termPage);
        tForm->setContentsMargins(20, 16, 20, 16);
        auto *termFamily = new QFontComboBox(termPage);
        termFamily->setFontFilters(QFontComboBox::MonospacedFonts);
        termFamily->setCurrentFont(QFont(settings.value("font/termFamily", terminal_->terminalFont().family()).toString()));
        auto *termSize = new QSpinBox(termPage);
        termSize->setRange(8, 28);
        termSize->setValue(settings.value("font/termSize", terminal_->terminalFont().pointSize()).toInt());
        tForm->addRow("终端字体", termFamily);
        tForm->addRow("终端字号", termSize);
        // Auto-copy on selection release (instant save).
        auto *autoCopyCheck = new QCheckBox(
            "选中文本后自动复制", termPage);
        autoCopyCheck->setChecked(terminal_->autoCopy());
        connect(autoCopyCheck, &QCheckBox::toggled, this, [this](bool on) {
            terminal_->setAutoCopy(on);
            QSettings s;
            s.setValue("terminal/autoCopy", on);
            s.sync();
        });
        tForm->addRow(autoCopyCheck);
        auto *termNote = new QLabel("终端配色跟随浅色主题（Rosé Pine Dawn）。选择：拖动/双击选词/三击选行（鼠标上报时按住 Shift）；复制 Ctrl+Shift+C，粘贴 Ctrl+Shift+V，查找 Ctrl+F，Ctrl+点击打开链接。", termPage);
        termNote->setWordWrap(true);
        tForm->addRow(termNote);
        pages->addWidget(termPage);
        // 通知 (instant save, like custom agents/terminals)
        auto *notifyPage = new QWidget(pages);
        auto *nLayout = new QVBoxLayout(notifyPage);
        nLayout->setContentsMargins(20, 16, 20, 16);
        auto *notifyCheck = new QCheckBox(
            "会话状态变化时发送 Windows 通知", notifyPage);
        notifyCheck->setChecked(notificationsEnabled_);
        connect(notifyCheck, &QCheckBox::toggled, this, [this](bool on) {
            notificationsEnabled_ = on;
            QSettings s;
            s.setValue("notifications/enabled", on);
            s.sync();
        });
        nLayout->addWidget(notifyCheck);
        auto *notifyNote = new QLabel(
            "覆盖所有已配对节点：任务完成（working/starting → idle 或新未读）、"
            "需要你的决定（needsYou）、会话出错时通知。当前正在查看的会话不通知，"
            "启动时已有的状态不补发。点击通知打开对应会话。修改即时保存。",
            notifyPage);
        notifyNote->setWordWrap(true);
        nLayout->addWidget(notifyNote);
        auto *testRow = new QHBoxLayout;
        auto *testNotify = new QPushButton("发送测试通知", notifyPage);
        connect(testNotify, &QPushButton::clicked, this, [this] {
            notifyHost_.clear();
            notifySession_.clear();
            if (tray_ && tray_->supportsMessages())
                tray_->showMessage("Runner 测试通知",
                                   "通知可用。点击通知可打开对应会话。",
                                   QSystemTrayIcon::Information, 8000);
            else
                showToast("系统不支持托盘通知");
        });
        testRow->addWidget(testNotify);
        testRow->addStretch();
        nLayout->addLayout(testRow);
        nLayout->addStretch();
        pages->addWidget(notifyPage);
        // 连接 (direct routes; toggle + manual endpoints instant
        // save into core state, live channels re-race on change)
        auto *directPage = new QWidget(pages);
        auto *dLayout = new QVBoxLayout(directPage);
        dLayout->setContentsMargins(20, 16, 20, 16);
        auto *directCheck = new QCheckBox(
            "优先直连（局域网 / Tailscale），失败自动回退 hub 中继",
            directPage);
        directCheck->setChecked(directEnabled_);
        connect(directCheck, &QCheckBox::toggled, this, [this](bool on) {
            directEnabled_ = on;
            sendCommand({{"cmd", "setDirectEnabled"}, {"enabled", on}});
        });
        dLayout->addWidget(directCheck);
        auto *directNote = new QLabel(
            "与桌面端相同的线路顺序：局域网 → Tailscale → 中继。"
            "前提：主机 Runner 设置 → Remote access 中已开启 Local network / "
            "Tailscale（默认关），且 Windows 防火墙放行。地址由连接时的 "
            "Welcome 自动学习（灰色），也可手动填写 IP 或 MagicDNS 主机名"
            "（可带 :端口，默认 41920）；手动地址不被自动学习覆盖，"
            "清空恢复自动学习。本机节点不监听回环地址，请填本机的"
            "局域网或 Tailscale IP。修改即时保存并立即重新选路。",
            directPage);
        directNote->setWordWrap(true);
        dLayout->addWidget(directNote);
        auto *directTable = new QTableWidget(0, 4, directPage);
        directTable->setHorizontalHeaderLabels(
            {"节点", "当前线路", "局域网地址", "Tailscale 地址"});
        directTable->horizontalHeader()->setSectionResizeMode(
            QHeaderView::Stretch);
        directTable->verticalHeader()->hide();
        directTable->verticalHeader()->setDefaultSectionSize(28);
        directTable->setSelectionBehavior(QAbstractItemView::SelectRows);
        directTableHosts_.clear();
        for (const auto &v : hosts_) {
            QJsonObject h = v.toObject();
            QString id = h["id"].toString();
            if (!pairedIds_.contains(id) && !endpoints_.contains(id))
                continue;
            int r = directTable->rowCount();
            directTable->insertRow(r);
            directTableHosts_.append(id);
            auto *nameItem = new QTableWidgetItem(h["name"].toString());
            nameItem->setFlags(nameItem->flags() & ~Qt::ItemIsEditable);
            directTable->setItem(r, 0, nameItem);
            auto *routeItem = new QTableWidgetItem();
            routeItem->setFlags(routeItem->flags() & ~Qt::ItemIsEditable);
            directTable->setItem(r, 1, routeItem);
            directTable->setItem(r, 2, new QTableWidgetItem());
            directTable->setItem(r, 3, new QTableWidgetItem());
        }
        directTable_ = directTable;
        refreshDirectTable();
        connect(directTable, &QTableWidget::itemChanged, this,
                [this](QTableWidgetItem *item) {
            if (!directTable_ || item->column() < 2) return;
            QString host = directTableHosts_.value(item->row());
            if (host.isEmpty()) return;
            sendCommand({{"cmd", "setManualEndpoint"}, {"host", host},
                         {"route", item->column() == 2 ? "lan" : "tailscale"},
                         {"address", item->text().trimmed()}});
        });
        dLayout->addWidget(directTable, 1);
        if (directTableHosts_.isEmpty()) {
            auto *emptyNote = new QLabel(
                "暂无已配对节点；配对后这里会列出各节点的直连地址。",
                directPage);
            emptyNote->setWordWrap(true);
            dLayout->addWidget(emptyNote);
        }
        pages->addWidget(directPage);

        // Agents / 终端类型 CRUD tables
        auto makeCrudPage = [pages](const QStringList &headers, const QString &note,
                                    QTableWidget **tableOut) {
            auto *page = new QWidget(pages);
            auto *v = new QVBoxLayout(page);
            v->setContentsMargins(20, 16, 20, 16);
            auto *table = new QTableWidget(0, headers.size(), page);
            table->setHorizontalHeaderLabels(headers);
            table->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
            table->verticalHeader()->hide();
            table->verticalHeader()->setDefaultSectionSize(28);
            table->setSelectionBehavior(QAbstractItemView::SelectRows);
            v->addWidget(table, 1);
            auto *noteLabel = new QLabel(note, page);
            noteLabel->setWordWrap(true);
            v->addWidget(noteLabel);
            auto *row = new QHBoxLayout;
            auto *add = new QPushButton("添加", page);
            auto *del = new QPushButton("删除选中", page);
            del->setEnabled(false);
            connect(table, &QTableWidget::itemSelectionChanged, del,
                    [table, del] {
                        del->setEnabled(!table->selectedItems().isEmpty());
                    });
            connect(add, &QPushButton::clicked, table, [table] {
                table->insertRow(table->rowCount());
            });
            connect(del, &QPushButton::clicked, table, [table] {
                QList<int> rows;
                for (auto *item : table->selectedItems()) {
                    auto *first = table->item(item->row(), 0);
                    if (first && first->data(Qt::UserRole).toString() == "builtin")
                        continue; // built-ins are not deletable
                    if (!rows.contains(item->row())) rows.append(item->row());
                }
                std::sort(rows.begin(), rows.end(), std::greater<int>());
                for (int r : rows) table->removeRow(r);
            });
            row->addWidget(add);
            row->addWidget(del);
            row->addStretch();
            v->addLayout(row);
            pages->addWidget(page);
            *tableOut = table;
            return page;
        };
        QTableWidget *agentTable = nullptr, *termTable = nullptr;
        makeCrudPage({"名称", "Runtime", "命令", "参数", "工作目录", "模型"},
            "内置项只读；自定义 Agent 修改即时保存并出现在节点 + 选择器中。Runtime 为 pi / codex / claude-code；"
            "命令/参数通过在主机上创建同名 role 生效（StartChat 本身不能传命令）。",
            &agentTable);
        auto addBuiltinRow = [](QTableWidget *table, const QStringList &cells) {
            int r = table->rowCount();
            table->insertRow(r);
            for (int c = 0; c < cells.size(); ++c) {
                auto *item = new QTableWidgetItem(cells[c]);
                item->setFlags(item->flags() & ~Qt::ItemIsEditable);
                item->setForeground(QColor(0x8a, 0x8d, 0x99));
                if (c == 0) item->setData(Qt::UserRole, "builtin");
                table->setItem(r, c, item);
            }
        };
        // Built-ins are hard-coded in the + popup; list them here
        // read-only so both places show the same set.
        addBuiltinRow(agentTable, {"pi（内置）", "pi", "", "", "", ""});
        addBuiltinRow(agentTable, {"Codex（内置）", "codex", "", "", "", ""});
        addBuiltinRow(agentTable, {"Claude Code（内置）", "claude-code", "", "", "", ""});
        for (const auto &a : loadCustomAgents()) {
            int r = agentTable->rowCount();
            agentTable->insertRow(r);
            QStringList cells{a.name, a.runtime, a.command, a.args, a.workingDir, a.model};
            for (int c = 0; c < cells.size(); ++c)
                agentTable->setItem(r, c, new QTableWidgetItem(cells[c]));
        }
        makeCrudPage({"名称", "路径/脚本/命令", "参数"},
            "内置项只读；自定义终端修改即时保存并出现在节点 + 选择器中。companion 协议的 StartShell 不能指定 shell，"
            "实现方式：新建主机默认终端后自动执行该命令（如 cmd、Git Bash 路径、脚本）。",
            &termTable);
        addBuiltinRow(termTable, {"PowerShell（内置）", "主机默认 shell", ""});
        addBuiltinRow(termTable, {"cmd（内置）", "cmd", ""});
        for (const auto &t : loadCustomTerminals()) {
            int r = termTable->rowCount();
            termTable->insertRow(r);
            QStringList cells{t.name, t.command, t.args};
            for (int c = 0; c < cells.size(); ++c)
                termTable->setItem(r, c, new QTableWidgetItem(cells[c]));
        }
        // Custom definitions save immediately on edit/add/delete
        // (Runner-style), not only on OK — closing the dialog with
        // X must not silently drop a definition the popup then
        // cannot show. Built-in rows are skipped.
        auto saveCustomTables = [agentTable, termTable] {
            auto cell = [](QTableWidget *t, int r, int c) {
                auto *item = t->item(r, c);
                return item ? item->text().trimmed() : QString();
            };
            auto isBuiltin = [](QTableWidget *t, int r) {
                auto *item = t->item(r, 0);
                return item && item->data(Qt::UserRole).toString() == "builtin";
            };
            QVector<CustomAgent> agents;
            for (int r = 0; r < agentTable->rowCount(); ++r) {
                if (isBuiltin(agentTable, r) || cell(agentTable, r, 0).isEmpty())
                    continue;
                agents.append({cell(agentTable, r, 0),
                               cell(agentTable, r, 1).isEmpty() ? "pi" : cell(agentTable, r, 1),
                               cell(agentTable, r, 2), cell(agentTable, r, 3),
                               cell(agentTable, r, 4), cell(agentTable, r, 5)});
            }
            saveCustomAgents(agents);
            QVector<CustomTerminal> terminals;
            for (int r = 0; r < termTable->rowCount(); ++r) {
                if (isBuiltin(termTable, r) || cell(termTable, r, 0).isEmpty())
                    continue;
                terminals.append({cell(termTable, r, 0), cell(termTable, r, 1),
                                  cell(termTable, r, 2)});
            }
            saveCustomTerminals(terminals);
        };
        connect(agentTable, &QTableWidget::itemChanged, &dialog,
                [saveCustomTables](QTableWidgetItem *) { saveCustomTables(); });
        connect(termTable, &QTableWidget::itemChanged, &dialog,
                [saveCustomTables](QTableWidgetItem *) { saveCustomTables(); });
        for (QTableWidget *table : {agentTable, termTable}) {
            connect(table->model(), &QAbstractItemModel::rowsInserted, &dialog,
                    [saveCustomTables](const QModelIndex &, int, int) {
                        saveCustomTables();
                    });
            connect(table->model(), &QAbstractItemModel::rowsRemoved, &dialog,
                    [saveCustomTables](const QModelIndex &, int, int) {
                        saveCustomTables();
                    });
        }
        // 账户
        auto *account = new QWidget(pages);
        auto *accLayout = new QVBoxLayout(account);
        accLayout->setContentsMargins(20, 16, 20, 16);
        accLayout->addWidget(new QLabel(
            enrolled_ ? ("已注册" + (accountUser_.isEmpty() ? QString() : "：" + accountUser_))
                      : "未注册", account));
        accLayout->addWidget(new QLabel("已配对节点（解除配对后需重新输入 PIN）：", account));
        auto *pairedModel = new QStringListModel(account);
        auto *pairedList = new QListView(account);
        pairedList->setModel(pairedModel);
        pairedList->setEditTriggers(QAbstractItemView::NoEditTriggers);
        QMap<QString, QString> pairedIds;
        QStringList pairedNames;
        for (const auto &v : hosts_) {
            QJsonObject h = v.toObject();
            QString id = h["id"].toString();
            if (id != selfId_ && hostStates_.contains(id)) {
                pairedNames.append(h["name"].toString());
                pairedIds[h["name"].toString()] = id;
            }
        }
        pairedModel->setStringList(pairedNames);
        accLayout->addWidget(pairedList, 1);
        auto *unpair = new QPushButton("解除选中节点配对", account);
        unpair->setEnabled(false);
        connect(pairedList->selectionModel(),
                &QItemSelectionModel::selectionChanged, unpair,
                [pairedList, unpair] {
                    unpair->setEnabled(pairedList->currentIndex().isValid());
                });
        connect(unpair, &QPushButton::clicked, this,
                [this, pairedList, pairedModel, pairedIds] {
            QModelIndex idx = pairedList->currentIndex();
            if (!idx.isValid()) return;
            QString name = idx.data().toString();
            sendCommand({{"cmd", "unpair"}, {"host", pairedIds.value(name)}});
            pairedModel->removeRow(idx.row());
            showToast("已解除配对：" + name);
        });
        accLayout->addWidget(unpair);
        pages->addWidget(account);
        // 关于
        auto *about = new QWidget(pages);
        auto *aboutLayout = new QVBoxLayout(about);
        aboutLayout->setContentsMargins(20, 16, 20, 16);
        aboutLayout->addWidget(new QLabel(
            QString("RunnerQt\ncore %1 · abi %2\nQt 客户端，协议经 hub 中继连接各节点 Runner。")
                .arg(rq_core_version()).arg(rq_abi_version()), about));
        aboutLayout->addStretch();
        pages->addWidget(about);

        navGroup->button(0)->setChecked(true);
        pages->setCurrentIndex(0);
        auto *outer = new QVBoxLayout;
        outer->setContentsMargins(0, 0, 0, 0);
        outer->addWidget(body, 1);
        auto *buttons = new QDialogButtonBox(
            QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
        buttons->setContentsMargins(12, 8, 12, 12);
        connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
        connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
        outer->addWidget(buttons);
        dialog.contentLayout()->addLayout(outer);
        int dialogResult = dialog.exec();
        directTable_ = nullptr;
        directTableHosts_.clear();
        if (dialogResult != QDialog::Accepted) return;

        QFont uiFont(uiFamily->currentFont().family(), uiSize->value());
        QFont termFont(termFamily->currentFont().family(), termSize->value());
        settings.setValue("font/uiFamily", uiFont.family());
        settings.setValue("font/uiSize", uiFont.pointSize());
        settings.setValue("font/termFamily", termFont.family());
        settings.setValue("font/termSize", termFont.pointSize());
        QApplication::setFont(uiFont);
        terminal_->setTerminalFont(termFont);

        auto cell = [](QTableWidget *t, int r, int c) {
            auto *item = t->item(r, c);
            return item ? item->text().trimmed() : QString();
        };
        QVector<CustomAgent> agents;
        for (int r = 0; r < agentTable->rowCount(); ++r) {
            auto *first = agentTable->item(r, 0);
            if (first && first->data(Qt::UserRole).toString() == "builtin") continue;
            if (cell(agentTable, r, 0).isEmpty()) continue;
            agents.append({cell(agentTable, r, 0),
                           cell(agentTable, r, 1).isEmpty() ? "pi" : cell(agentTable, r, 1),
                           cell(agentTable, r, 2), cell(agentTable, r, 3),
                           cell(agentTable, r, 4), cell(agentTable, r, 5)});
        }
        saveCustomAgents(agents);
        QVector<CustomTerminal> terminals;
        for (int r = 0; r < termTable->rowCount(); ++r) {
            auto *first = termTable->item(r, 0);
            if (first && first->data(Qt::UserRole).toString() == "builtin") continue;
            if (cell(termTable, r, 0).isEmpty()) continue;
            terminals.append({cell(termTable, r, 0), cell(termTable, r, 1),
                              cell(termTable, r, 2)});
        }
        saveCustomTerminals(terminals);
        terminal_->setFocus();
    }

    void onNodes(const QJsonObject &ev) {
        hosts_ = ev["hosts"].toArray();
        selfId_ = ev["selfId"].toString();
        QJsonArray paired = ev["paired"].toArray();
        pairedIds_.clear();
        for (const auto &v : paired) pairedIds_.insert(v.toString());
        for (const auto &value : hosts_) {
            QJsonObject host = value.toObject();
            QString id = host["id"].toString();
            hostNames_[id] = host["name"].toString();
            hostOnline_[id] = host["online"].toBool();
            bool isSelf = host["self"].toBool() || id == selfId_;
            if (host["online"].toBool() && !isSelf && paired.contains(id))
                sendCommand({{"cmd", "connect"}, {"host", id},
                             {"name", host["name"].toString()}});
        }
        syncSidebar();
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
        QVector<PendingNotification> pending;
        std::set<std::string> present;
        for (const auto &chat : chats) {
            present.insert(chat.session.toStdString());
            collectNotification(chat, pending);
        }
        notifyTracker_.retainOnly(host.toStdString(), present);
        chatsByHost_[host] = chats;
        presentNotifications(pending);
        syncSidebar();
        if (host == currentHost_) { updateRightPanel(); updateTitleContext(); }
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

    // ---- left sidebar (model/view, incremental sync) ----
    // Nodes: local, online+paired, online unpaired, offline
    // (stable). Sessions flat under node, agents then terminals.
    // The model diffs; no full rebuild on refresh/status ticks.
    void syncSidebar() {
        QVector<QJsonObject> ordered;
        for (const auto &v : hosts_) ordered.append(v.toObject());
        auto rank = [this](const QJsonObject &h) {
            if (h["self"].toBool() || h["id"].toString() == selfId_) return 0;
            if (!h["online"].toBool()) return 3;
            return pairedIds_.contains(h["id"].toString()) ? 1 : 2;
        };
        std::stable_sort(ordered.begin(), ordered.end(),
                         [&](const QJsonObject &a, const QJsonObject &b) {
                             return rank(a) < rank(b);
                         });
        QVector<SidebarNode> nodes;
        for (const auto &host : ordered) {
            SidebarNode node;
            node.id = host["id"].toString();
            node.name = host["name"].toString();
            node.online = host["online"].toBool();
            node.isSelf = host["self"].toBool() || node.id == selfId_;
            node.paired = pairedIds_.contains(node.id);
            node.route = hostRoutes_.value(node.id);
            node.routeEndpoint = hostRouteEndpoints_.value(node.id);
            node.sessions = chatsByHost_.value(node.id);
            std::stable_partition(node.sessions.begin(), node.sessions.end(),
                                  [](const ChatInfo &c) { return !c.isShell(); });
            nodes.append(node);
        }
        sidebarModel_->sync(nodes);
        // Keep the open session selected without disturbing an
        // existing selection/scroll position.
        if (!currentHost_.isEmpty() && !currentSession_.isEmpty()) {
            QModelIndex idx = sidebarModel_->indexForSession(
                currentHost_, currentSession_);
            if (idx.isValid() && tree_->currentIndex() != idx)
                tree_->setCurrentIndex(idx);
        }
    }

    // + popup: left edge aligned with sidebar right border, top at
    // clicked node row, floating over center; + stays visible.
    void showNewPopup(const QString &host, const QPoint &rowGlobalTop) {
        auto *popup = new QFrame(this, Qt::Popup);
        popup->setObjectName("newPopup");
        popup->setAttribute(Qt::WA_DeleteOnClose);
        auto *layout = new QVBoxLayout(popup);
        layout->setContentsMargins(0, 6, 0, 6);
        layout->setSpacing(0);
        layout->addWidget(new QLabel(
            "在 " + hostNames_.value(host) + " 上新建 Agent", popup));
        auto addItem = [this, popup, layout, host](const QString &text,
                                                   const char *icon,
                                                   std::function<void()> fn) {
            auto *btn = new QPushButton(tintedPixmap(icon, QColor(0x00, 0xa6, 0x6a)),
                                        text, popup);
            btn->setObjectName("popupItem");
            connect(btn, &QPushButton::clicked, popup, [popup, fn] {
                popup->close();
                fn();
            });
            layout->addWidget(btn);
        };
        addItem("pi", "bot.svg", [this, host] { createAgent(host, "pi", {}); });
        addItem("Codex", "bot.svg", [this, host] { createAgent(host, "codex", {}); });
        addItem("Claude Code", "bot.svg",
                [this, host] { createAgent(host, "claude-code", {}); });
        for (const auto &a : loadCustomAgents())
            addItem(a.name + "（自定义）", "bot.svg",
                    [this, host, a] { createCustomAgent(host, a); });
        auto *sep = new QFrame(popup);
        sep->setFrameShape(QFrame::HLine);
        sep->setStyleSheet("color:#e6e8ee;");
        layout->addWidget(sep);
        layout->addWidget(new QLabel("新建终端", popup));
        addItem("PowerShell", "terminal.svg",
                [this, host] { createTerminal(host, ""); });
        addItem("cmd", "terminal.svg",
                [this, host] { createTerminal(host, "cmd"); });
        for (const auto &t : loadCustomTerminals()) {
            QString command = t.command + (t.args.isEmpty() ? "" : " " + t.args);
            addItem(t.name + "（自定义）", "terminal.svg",
                    [this, host, command] { createTerminal(host, command); });
        }
        popup->setFixedWidth(220);
        popup->adjustSize();
        // Align left edge to sidebar right border (global), top to
        // the clicked node row.
        QPoint sidebarRight = tree_->mapToGlobal(QPoint(tree_->width(), 0));
        popup->move(sidebarRight.x(), rowGlobalTop.y() - 4);
        popup->show();
    }

    bool ensureConnected(const QString &host) {
        if (hostStates_.value(host) == "connected") return true;
        if (host == selfId_ || hostOnline_.value(host)) {
            pendingPinHost_ = host;
            sendCommand({{"cmd", "connect"}, {"host", host},
                         {"name", hostNames_.value(host)}});
            if (hostStates_.value(host) == "needsPin")
                promptPin(host, hostMessages_.value(host));
            else
                showToast("正在连接 " + hostNames_.value(host) + "，连接后重试");
        } else {
            showToast("节点离线");
        }
        return false;
    }

    void createAgent(const QString &host, const QString &runtime,
                     const QJsonObject &extra) {
        if (!ensureConnected(host)) return;
        QJsonObject cmd{{"cmd", "createChat"}, {"host", host},
                        {"runtime", runtime},
                        {"cols", terminal_->cols()}, {"rows", terminal_->rows()}};
        for (auto it = extra.begin(); it != extra.end(); ++it) cmd[it.key()] = it.value();
        sendCommand(cmd);
    }

    void createCustomAgent(const QString &host, const CustomAgent &agent) {
        if (!ensureConnected(host)) return;
        if (agent.command.isEmpty() && agent.args.isEmpty()) {
            QJsonObject extra;
            if (!agent.workingDir.isEmpty()) extra["cwd"] = agent.workingDir;
            if (!agent.model.isEmpty()) extra["model"] = agent.model;
            createAgent(host, agent.runtime, extra);
            return;
        }
        // Command/args need a host role: create it, then start it.
        QString handle = slugify(agent.name);
        pendingRoleHost_ = host;
        pendingRoleHandle_ = handle;
        QJsonArray args;
        for (const QString &part : agent.args.split(' ', Qt::SkipEmptyParts))
            args.append(part);
        QJsonObject cmd{{"cmd", "createRole"}, {"host", host},
                        {"handle", handle}, {"name", agent.name},
                        {"runtime", agent.runtime}, {"args", args}};
        if (!agent.command.isEmpty()) cmd["command"] = agent.command;
        if (!agent.workingDir.isEmpty()) cmd["workingDir"] = agent.workingDir;
        if (!agent.model.isEmpty()) cmd["model"] = agent.model;
        sendCommand(cmd);
    }

    void createTerminal(const QString &host, const QString &command) {
        if (!ensureConnected(host)) return;
        // StartShell cannot pick a shell; run command in the new
        // default shell once it opens (cmd/custom script path).
        pendingShellCommand_ = command;
        pendingShellSession_.clear();
        sendCommand({{"cmd", "createShell"}, {"host", host},
                     {"cols", terminal_->cols()}, {"rows", terminal_->rows()}});
    }

    void maybeSendPendingShellCommand() {
        if (pendingShellCommand_.isEmpty()) return;
        if (!pendingShellSession_.isEmpty() &&
            pendingShellSession_ != currentSession_) return;
        QString command = pendingShellCommand_;
        pendingShellCommand_.clear();
        pendingShellSession_.clear();
        QTimer::singleShot(300, this, [this, command] {
            QByteArray data = (command + "\r").toUtf8();
            sendCommand({{"cmd", "input"}, {"host", currentHost_},
                         {"session", currentSession_},
                         {"data", QString::fromLatin1(data.toBase64())}});
        });
    }

    const ChatInfo *findChat(const QString &host, const QString &session) {
        for (const auto &chat : chatsByHost_.value(host))
            if (chat.session == session) return &chat;
        return nullptr;
    }

    void onItemClicked(const QModelIndex &idx) {
        QString host = idx.data(SidebarModel::NodeIdRole).toString();
        QString kind = idx.data(SidebarModel::KindRole).toString();
        if (kind == "node") {
            if (host != selfId_ && hostOnline_.value(host) &&
                hostStates_.value(host) != "connected")
                ensureConnected(host);
            return;
        }
        if (kind != "chat") return;
        const ChatInfo *chat = findChat(host, idx.data(SidebarModel::SessionRole).toString());
        if (chat) openChat(*chat);
    }

    void openChat(const ChatInfo &chat) {
        if (!currentHost_.isEmpty() && currentSession_ != chat.session)
            sendCommand({{"cmd", "closeSession"}, {"host", currentHost_},
                         {"session", currentSession_}});
        currentHost_ = chat.host;
        currentSession_ = chat.session;
        if (!pendingShellCommand_.isEmpty())
            pendingShellSession_ = chat.session;
        terminal_->resetTerminal();
        updateRightPanel();
        updateTitleContext();
        if (chat.status == "stopped") {
            showToast("会话已停止，可在右侧 Changes 恢复");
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

    void onContextMenu(const QPoint &pos) {
        QModelIndex idx = tree_->indexAt(pos);
        if (!idx.isValid()) return;
        QString host = idx.data(SidebarModel::NodeIdRole).toString();
        QString kind = idx.data(SidebarModel::KindRole).toString();
        QMenu menu(this);
        if (kind == "node") {
            if (host == selfId_ || hostOnline_.value(host))
            menu.addAction("新建会话…", this, [this, host, pos] {
                showNewPopup(host, tree_->viewport()->mapToGlobal(pos));
            });
            if (host != selfId_)
                menu.addAction("连接/配对", this, [this, host] {
                    ensureConnected(host);
                });
        } else if (kind == "chat") {
            const ChatInfo *found = findChat(host, idx.data(SidebarModel::SessionRole).toString());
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
    // Enrollment gate: core emits enrollment/none or nodes; main
    // window shows only once enrolled (dialog first otherwise).
    rq_init(eventCallback, &window);
    QTimer::singleShot(1500, &window, [&window] {
        if (!window.enrolledKnown_ && !window.isVisible())
            window.show(); // never trap user on a silent core
    });
    return app.exec();
}
