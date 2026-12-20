// Runner Qt client: left nodes+sessions, center terminal, right
// Files/Changes. Rust core speaks the companion protocol; UI only
// exchanges JSON with it. Frameless chrome via FramelessWin.h.
#include <QAction>
#include <QApplication>
#include <QtPlugin>
// Static Qt: image-format plugins for OSC 1337 inline images
// (PNG is built into QtGui; JPEG/GIF/WebP are plugins).
#ifdef RQ_HAVE_JPEG_PLUGIN
Q_IMPORT_PLUGIN(QJpegPlugin)
#endif
#ifdef RQ_HAVE_GIF_PLUGIN
Q_IMPORT_PLUGIN(QGifPlugin)
#endif
#ifdef RQ_HAVE_WEBP_PLUGIN
Q_IMPORT_PLUGIN(QWebpPlugin)
#endif
#include <QClipboard>
#include <QCloseEvent>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDesktopServices>
#include <QDialogButtonBox>
#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QFileSystemModel>
#include <QFontComboBox>
#include <QFormLayout>
#include <QFrame>
#include <QHostAddress>
#include <QIcon>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListView>
#include <QStandardItemModel>
#include <QStringListModel>
#include <QMainWindow>
#include <QMenu>
#include <QMouseEvent>
#include <QNetworkAccessManager>
#include <QNetworkInterface>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPainter>
#include <QPointer>
#include <QProgressBar>
#include <QButtonGroup>
#include <QCheckBox>
#include <QPlainTextEdit>
#include <QProcess>
#include <QProcessEnvironment>
#include <QPushButton>
#include <QSet>
#include <QSettings>
#include <QSignalBlocker>
#include <QSortFilterProxyModel>
#include <QSpinBox>
#include <QSplitter>
#include <QStandardPaths>
#include <QStackedWidget>
#include <QSyntaxHighlighter>
#include <QSysInfo>
#include <QSystemTrayIcon>
#include <QTabBar>
#include <QTabWidget>
#include <QTextCursor>
#include <QTextEdit>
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
#include <utility>

#include "FramelessWin.h"
#include "runner_qt_core.h"
#include "changes_logic.h"
#include "notify_logic.h"
#include "palette_logic.h"
#include "session_sort_logic.h"
#include "panel_layout.h"
#include "tabs_logic.h"
#include "terminal.h"
#include "update_logic.h"
#include "sidebar.h"

// UI font with a sane fallback chain: the chosen family first
// (default Microsoft YaHei), then YaHei for CJK coverage, then
// Segoe UI. Terminal font stays monospace (Cascadia Mono default)
// and does not go through here.
static QFont makeUiFont(const QString &family, int pointSize) {
    QStringList families;
    for (const QString &f : {family, QStringLiteral("Microsoft YaHei"),
                             QStringLiteral("Segoe UI")}) {
        if (!f.isEmpty() && !families.contains(f)) families.append(f);
    }
    QFont font;
    font.setFamilies(families);
    font.setPointSize(pointSize);
    return font;
}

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
QTreeView#localFilesTree { background: #f8f8fa; border: none; outline: none;
              selection-background-color: #d6d9e0; selection-color: #1c1d22; }
QTreeView#localFilesTree::branch:closed:has-children {
              image: url(:/icons/chevron-right.svg); }
QTreeView#localFilesTree::branch:open:has-children {
              image: url(:/icons/chevron-down.svg); }
#changesList { background: #f8f8fa; border: none; outline: none; }
#changesList::item { padding: 3px 4px; }
#changesList::item:selected { background: #d6d9e0; color: #1c1d22; }
#diffView { background: #ffffff; border: none; border-top: 1px solid #d9dbe1;
            selection-background-color: #d6d9e0; selection-color: #1c1d22; }
#panelToolButton { background: transparent; border: none; border-radius: 0;
                   padding: 3px 6px; color: #5f616b; }
#panelToolButton:hover { background: #ecedf1; color: #1c1d22; }
QSplitter::handle { background: #d9dbe1; }
QSplitter::handle:horizontal { width: 1px; }
QTabWidget::pane { border: none; border-top: 1px solid #d9dbe1; background: #f8f8fa; }
QTabBar::tab { background: #eceef2; color: #5f616b; border: none; border-radius: 0;
               padding: 6px 14px; }
QTabBar::tab:selected { background: #f8f8fa; color: #1c1d22; font-weight: 600;
               border-bottom: 2px solid #00a66a; }
#sessionTabs::pane { border: none; border-top: 1px solid #d9dbe1;
               background: #f2f3f5; }
#sessionTabs QTabBar::tab { padding: 5px 10px 5px 12px; }
#paneHeader { background: #eceef2; border-bottom: 1px solid #d9dbe1; }
#paneHeader QLabel { color: #5f616b; }
#paneCloseButton { background: transparent; border: none; border-radius: 0;
               color: #5f616b; padding: 0 6px; font-size: 13px; }
#paneCloseButton:hover { background: #e81123; color: #ffffff; }
#emptyCenter { background: #f2f3f5; color: #8a8d99; }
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
#updateBanner { background: #e6f4ea; border-bottom: 1px solid #b7dfc2; }
#updateBanner QLabel { background: transparent; color: #14532d; }
#updateBanner QPushButton { background: #ffffff; border: 1px solid #9fd3ae;
                            border-radius: 0; padding: 3px 10px; color: #14532d; }
#updateBanner QPushButton:hover { background: #eef7f0; }
QProgressBar { background: #ffffff; border: 1px solid #d9dbe1; border-radius: 0;
               text-align: center; color: #1c1d22; }
QProgressBar::chunk { background: #00a66a; }
#paletteOverlay { background: #ffffff; border: 1px solid #cdd0d7; }
#paletteEdit { background: #ffffff; border: none; border-bottom: 1px solid #d9dbe1;
               border-radius: 0; padding: 9px 12px; color: #1c1d22; }
#paletteList { background: #ffffff; border: none; outline: none; }
#paletteFooter { background: #f8f8fa; border-top: 1px solid #d9dbe1;
                 color: #8a8d99; font-size: 11px; padding: 4px 12px; }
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

// Local Files tree proxy over QFileSystemModel: hides the .git
// directory (noise, and watching it churns), sorts folders first,
// and gives the two visible columns Chinese headers.
class LocalFilesProxy : public QSortFilterProxyModel {
public:
    explicit LocalFilesProxy(QObject *parent = nullptr)
        : QSortFilterProxyModel(parent) {}
protected:
    bool filterAcceptsRow(int row, const QModelIndex &parent) const override {
        auto *model = static_cast<QFileSystemModel *>(sourceModel());
        QModelIndex idx = model->index(row, 0, parent);
        if (model->isDir(idx) && model->fileName(idx) == ".git")
            return false;
        return true;
    }
    bool lessThan(const QModelIndex &left,
                  const QModelIndex &right) const override {
        auto *model = static_cast<QFileSystemModel *>(sourceModel());
        bool leftDir = model->isDir(left), rightDir = model->isDir(right);
        if (leftDir != rightDir) return leftDir;
        return QString::localeAwareCompare(model->fileName(left),
                                           model->fileName(right)) < 0;
    }
    bool hasChildren(const QModelIndex &parent) const override {
        // QFileSystemModel fetches lazily; without this the proxy
        // reports no children and directories get no expand arrow.
        if (!parent.isValid())
            return QSortFilterProxyModel::hasChildren(parent);
        auto *model = static_cast<QFileSystemModel *>(sourceModel());
        return model->isDir(mapToSource(parent));
    }
    QVariant data(const QModelIndex &index, int role) const override {
        // Guaranteed folder/file icons in the app's icon style;
        // QFileSystemModel's shell icons are platform-dependent.
        if (role == Qt::DecorationRole && index.column() == 0) {
            auto *model = static_cast<QFileSystemModel *>(sourceModel());
            return runnerIcon(model->isDir(mapToSource(index))
                                  ? "folder.svg" : "file.svg");
        }
        return QSortFilterProxyModel::data(index, role);
    }
    QVariant headerData(int section, Qt::Orientation orientation,
                        int role) const override {
        if (orientation == Qt::Horizontal && role == Qt::DisplayRole) {
            if (section == 0) return QStringLiteral("名称");
            if (section == 1) return QStringLiteral("大小");
        }
        return QSortFilterProxyModel::headerData(section, orientation, role);
    }
};

// Read-only unified-diff coloring (line kinds from changes_logic).
class DiffHighlighter : public QSyntaxHighlighter {
public:
    explicit DiffHighlighter(QTextDocument *parent)
        : QSyntaxHighlighter(parent) {}
protected:
    void highlightBlock(const QString &text) override {
        QTextCharFormat format;
        switch (changes_logic::diffLineKind(text.toStdString())) {
        case changes_logic::DiffLine::Add:
            format.setForeground(QColor(0x0a, 0x7d, 0x42));
            format.setBackground(QColor(0xe6, 0xf4, 0xea));
            break;
        case changes_logic::DiffLine::Remove:
            format.setForeground(QColor(0xb3, 0x26, 0x1e));
            format.setBackground(QColor(0xfd, 0xec, 0xea));
            break;
        case changes_logic::DiffLine::Hunk:
            format.setForeground(QColor(0x1a, 0x56, 0xdb));
            format.setBackground(QColor(0xe8, 0xef, 0xfd));
            break;
        case changes_logic::DiffLine::Header:
            format.setForeground(QColor(0x5f, 0x61, 0x6b));
            format.setFontWeight(QFont::Bold);
            break;
        case changes_logic::DiffLine::Context:
            return;
        }
        setFormat(0, text.length(), format);
    }
};

// Run git in `cwd` asynchronously; callback(exitCode, stdout, stderr)
// on the UI thread. GIT_OPTIONAL_LOCKS=0 keeps read-only status/diff
// from contending for the index lock with the agent's own git work.
// A missing git binary reports exitCode -1 with empty output.
static void runGit(const QString &cwd, const QStringList &args,
                   std::function<void(int, const QByteArray &,
                                      const QByteArray &)> callback) {
    auto *process = new QProcess;
    process->setWorkingDirectory(cwd);
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert("GIT_OPTIONAL_LOCKS", "0");
    process->setProcessEnvironment(env);
    auto *timeout = new QTimer(process);
    timeout->setSingleShot(true);
    QObject::connect(timeout, &QTimer::timeout, process, [process] {
        process->kill();
    });
    QObject::connect(process,
        QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished),
        process, [process, callback](int exitCode, QProcess::ExitStatus) {
            callback(exitCode, process->readAllStandardOutput(),
                     process->readAllStandardError());
            process->deleteLater();
        });
    QObject::connect(process, &QProcess::errorOccurred, process,
        [process, callback](QProcess::ProcessError error) {
            if (error != QProcess::FailedToStart) return;
            callback(-1, {}, {});
            process->deleteLater();
        });
    process->start("git", args);
    timeout->start(15000);
}

// One open session in the center area: a terminal plus, when its
// tab is split, a header strip (status dot + title + close-pane
// button). Every pane stays attached to its host session, including
// in background tabs, so output keeps flowing; closing a pane/tab
// only detaches, it never kills the session. A session has at most
// one pane in the whole window (opening it again focuses/moves it).
struct SessionPane : QWidget {
    QString host, session, title, status = "idle";
    bool unread = false, isShell = false;
    bool attached = false;  // attach sent to the host
    TerminalWidget *term = nullptr;
    QWidget *header = nullptr;
    QLabel *headerLabel = nullptr;

    SessionPane(const QString &host_, const QString &session_,
                const QString &title_, QWidget *parent)
        : QWidget(parent), host(host_), session(session_), title(title_) {
        setObjectName("sessionPane");
        auto *layout = new QVBoxLayout(this);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->setSpacing(0);
        header = new QWidget(this);
        header->setObjectName("paneHeader");
        header->setFixedHeight(26);
        auto *row = new QHBoxLayout(header);
        row->setContentsMargins(10, 0, 2, 0);
        row->setSpacing(4);
        headerLabel = new QLabel(header);
        headerLabel->setTextFormat(Qt::RichText);
        row->addWidget(headerLabel, 1);
        auto *closeBtn = new QToolButton(header);
        closeBtn->setObjectName("paneCloseButton");
        closeBtn->setText(QStringLiteral("×"));
        closeBtn->setToolTip("关闭此分屏（不结束会话）");
        closeBtn->setFocusPolicy(Qt::NoFocus);
        closeBtn->setFixedSize(26, 24);
        row->addWidget(closeBtn);
        header->hide(); // shown only while the tab is split
        layout->addWidget(header);
        term = new TerminalWidget(this);
        layout->addWidget(term, 1);
        setMinimumWidth(160);
        setMinimumHeight(100);
        // The close button is wired by MainWindow (it owns layout).
        closeButton = closeBtn;
        refreshHeader(true);
    }
    QToolButton *closeButton = nullptr;

    void refreshHeader(bool flashOn) {
        QColor color = statusColor(status, unread, flashOn);
        headerLabel->setText(
            QStringLiteral("<span style=\"color:%1\">●</span> %2")
                .arg(color.name(), title.toHtmlEscaped()));
    }
    // Focus indication in split view: accent top border + darker
    // header on the focused pane. Single-pane tabs show neither.
    void setVisualState(bool split, bool focused) {
        header->setVisible(split);
        setStyleSheet(split && focused
                          ? "#sessionPane { border-top: 2px solid #00a66a; }"
                          : "#sessionPane { border-top: 2px solid transparent; }");
        header->setStyleSheet(
            focused ? "#paneHeader { background: #d6d9e0; "
                      "border-bottom: 1px solid #c6c9d1; }"
                      "#paneHeader QLabel { color: #1c1d22; font-weight: 600; }"
                    : "");
    }
    // Dim note fed into the (blank) terminal while the session is
    // not attached; the attach snapshot resets it away.
    void showPlaceholder(const QString &note) {
        term->resetTerminal();
        term->feed(("\r\n  " + title + "\r\n  " + note + "\r\n").toUtf8());
    }
};

// One center tab: one pane, or two panes in a splitter (side by
// side or stacked). `page` is the QTabWidget page; its layout holds
// either the single pane or `splitter`.
struct TabPage {
    QWidget *page = nullptr;
    QSplitter *splitter = nullptr;
    QVector<SessionPane *> panes;
    int focused = 0;
    Qt::Orientation orientation = Qt::Horizontal;
};

// One command-palette / host-switcher row. `search` is the fuzzy
// haystack (title + subtitle + keywords, incl. English aliases so
// typing "settings" finds 设置); `hint` is the right-aligned
// shortcut/status text.
struct PaletteItem {
    QString title, subtitle, hint, search;
    QIcon icon;
    std::function<void()> run;
};
inline constexpr int kPaletteSubtitleRole = Qt::UserRole + 1;
inline constexpr int kPaletteHintRole = Qt::UserRole + 2;
inline constexpr int kPaletteIndexRole = Qt::UserRole + 3;

// Two-line palette rows (icon, title / subtitle, hint at right),
// square selection like the sidebar.
class PaletteDelegate : public QStyledItemDelegate {
public:
    explicit PaletteDelegate(QObject *parent = nullptr)
        : QStyledItemDelegate(parent) {}
    QSize sizeHint(const QStyleOptionViewItem &option,
                   const QModelIndex &) const override {
        return QSize(option.rect.width(), 44);
    }
    void paint(QPainter *p, const QStyleOptionViewItem &option,
               const QModelIndex &idx) const override {
        QStyleOptionViewItem opt = option;
        initStyleOption(&opt, idx);
        const QRect r = opt.rect;
        if (opt.state & QStyle::State_Selected)
            p->fillRect(r, QColor(0xd6, 0xd9, 0xe0));
        else if (opt.state & QStyle::State_MouseOver)
            p->fillRect(r, QColor(0xee, 0xf0, 0xf3));
        p->save();
        QIcon icon = idx.data(Qt::DecorationRole).value<QIcon>();
        if (!icon.isNull())
            icon.paint(p, QRect(r.left() + 12, r.center().y() - 8, 16, 16));
        QString hint = idx.data(kPaletteHintRole).toString();
        int hintWidth = hint.isEmpty() ? 0
            : p->fontMetrics().horizontalAdvance(hint) + 24;
        int x = r.left() + 38;
        int w = qMax(0, r.width() - 38 - hintWidth - 8);
        bool enabled = opt.state & QStyle::State_Enabled;
        p->setFont(opt.font);
        p->setPen(enabled ? QColor(0x1c, 0x1d, 0x22)
                          : QColor(0x8a, 0x8d, 0x99));
        p->drawText(QRect(x, r.top() + 4, w, 19),
                    Qt::AlignVCenter | Qt::AlignLeft,
                    p->fontMetrics().elidedText(
                        idx.data(Qt::DisplayRole).toString(),
                        Qt::ElideRight, w));
        QString subtitle = idx.data(kPaletteSubtitleRole).toString();
        if (!subtitle.isEmpty()) {
            QFont smallFont = opt.font;
            smallFont.setPointSizeF(smallFont.pointSizeF() * 0.85);
            p->setFont(smallFont);
            p->setPen(QColor(0x8a, 0x8d, 0x99));
            p->drawText(QRect(x, r.top() + 23, w, 17),
                        Qt::AlignVCenter | Qt::AlignLeft,
                        p->fontMetrics().elidedText(subtitle,
                                                    Qt::ElideRight, w));
        }
        if (!hint.isEmpty()) {
            QFont smallFont = opt.font;
            smallFont.setPointSizeF(smallFont.pointSizeF() * 0.85);
            p->setFont(smallFont);
            p->setPen(QColor(0x8a, 0x8d, 0x99));
            p->drawText(QRect(r.right() - hintWidth, r.top(),
                              hintWidth - 12, r.height()),
                        Qt::AlignVCenter | Qt::AlignRight, hint);
        }
        p->restore();
    }
};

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

        // Center: session tabs (each tab one pane, or two split
        // panes) over an empty state. Terminal font/auto-copy are
        // window-level settings applied to every pane as created.
        termFont_ = QFont("Cascadia Mono", 11);
        autoCopy_ = QSettings().value("terminal/autoCopy", false).toBool();
        centerStack_ = new QStackedWidget(splitter_);
        auto *empty = new QLabel(
            "未打开会话\n\n从左侧选择会话打开标签；右键会话可分屏打开。\n"
            "Ctrl+Shift+P 命令面板，Ctrl+Shift+H 切换节点，"
            "Ctrl+1…9 跳到第 1…9 个标签，\n"
            "Ctrl+Tab / Ctrl+Shift+Tab 切换标签，Ctrl+W 关闭标签，\n"
            "Ctrl+Shift+\\ 向右分屏，Ctrl+Shift+- 向下分屏，"
            "Ctrl+Shift+W 关闭分屏。",
            centerStack_);
        empty->setObjectName("emptyCenter");
        empty->setAlignment(Qt::AlignCenter);
        centerStack_->addWidget(empty);
        tabs_ = new QTabWidget(centerStack_);
        tabs_->setObjectName("sessionTabs");
        tabs_->setDocumentMode(true);
        tabs_->setTabsClosable(true);
        tabs_->setMovable(true); // drag to reorder
        tabs_->tabBar()->setExpanding(false);
        tabs_->tabBar()->setContextMenuPolicy(Qt::CustomContextMenu);
        // Tab-bar middle-click close: application event filter.
        connect(tabs_, &QTabWidget::currentChanged, this,
                [this](int index) { onTabChanged(index); });
        connect(tabs_, &QTabWidget::tabCloseRequested, this,
                [this](int index) { closeTab(index); });
        connect(tabs_->tabBar(), &QTabBar::tabMoved, this,
                [this](int from, int to) {
                    if (from >= 0 && from < tabPages_.size() &&
                        to >= 0 && to < tabPages_.size())
                        tabPages_.move(from, to);
                    saveLayout();
                });
        connect(tabs_->tabBar(), &QWidget::customContextMenuRequested,
                this, [this](const QPoint &pos) { onTabContextMenu(pos); });
        // Split buttons at the tab bar's right end.
        auto *corner = new QWidget(tabs_);
        auto *cornerRow = new QHBoxLayout(corner);
        cornerRow->setContentsMargins(2, 0, 4, 0);
        cornerRow->setSpacing(0);
        auto addCorner = [this, corner, cornerRow](const char *icon,
                                                   const QString &tip,
                                                   Qt::Orientation orient) {
            auto *btn = new QToolButton(corner);
            btn->setObjectName("panelToolButton");
            btn->setIcon(runnerIcon(icon));
            btn->setIconSize(QSize(16, 16));
            btn->setToolTip(tip);
            btn->setFocusPolicy(Qt::NoFocus);
            connect(btn, &QToolButton::clicked, this,
                    [this, orient] { splitCurrentWithChooser(orient); });
            cornerRow->addWidget(btn);
        };
        addCorner("split-right.svg", "向右分屏 (Ctrl+Shift+\\)",
                  Qt::Horizontal);
        addCorner("split-down.svg", "向下分屏 (Ctrl+Shift+-)",
                  Qt::Vertical);
        tabs_->setCornerWidget(corner, Qt::TopRightCorner);
        centerStack_->addWidget(tabs_);
        centerStack_->setCurrentIndex(0);
        // Reserved shortcuts are dispatched centrally in
        // eventFilter (see handleShortcut); no QAction shortcuts,
        // so the terminal never swallows a reserved key and
        // non-reserved Ctrl+letter still reaches it untouched.

        rightPanel_ = buildRightPanel(splitter_);
        splitter_->setCollapsible(0, false);
        splitter_->setCollapsible(1, false);
        splitter_->setCollapsible(2, false);
        tree_->setMinimumWidth(180);
        centerStack_->setMinimumWidth(200);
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
        // Restore open tabs/splits; panes attach (or get pruned)
        // when each host's overview arrives. Must run after
        // restoreLayout and before any saveLayout can overwrite
        // the persisted layout (guarded by layoutRestored_).
        restoreTabs();
        layoutRestored_ = true;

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
            // "starting" panes flash their tab icon/header dot too.
            for (int i = 0; i < tabPages_.size(); ++i)
                for (auto *pane : tabPages_[i]->panes)
                    if (pane->status == "starting") {
                        pane->refreshHeader(flashOn_);
                        refreshTab(i);
                        break;
                    }
        });
        flash->start(600);
        buildTray();
        net_ = new QNetworkAccessManager(this);
        // Auto-update check: delayed so startup/enrollment settles
        // first; throttled to once a day inside maybeAutoCheckUpdate.
        QTimer::singleShot(8000, this, [this] { maybeAutoCheckUpdate(); });
        qApp->installEventFilter(this);
    }

    void applyTerminalFont(const QFont &font) {
        termFont_ = font;
        for (auto *tab : tabPages_)
            for (auto *pane : tab->panes)
                pane->term->setTerminalFont(font);
    }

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
                    enrollWaiting_ = false;
                    enrollUrl_.clear();
                    enrollStatus_->setText("注册失败：" + ev["message"].toString());
                    enrollButton_->setText("重新注册");
                    enrollButton_->setEnabled(true);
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
            // Reconnected (route switch / drop): re-attach every
            // open pane of this host so all tabs resume. Overview
            // follows and prunes panes whose session is gone.
            if (ev["state"].toString() == "connected") {
                for (auto *tab : tabPages_)
                    for (auto *pane : tab->panes)
                        if (pane->host == host &&
                            findChat(host, pane->session))
                            attachPane(pane);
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
            if (SessionPane *pane = paneFor(host, ev["session"].toString())) {
                pane->status = ev["status"].toString();
                pane->unread = ev["unread"].toBool();
                pane->refreshHeader(flashOn_);
                refreshTab(tabIndexOfPane(pane));
                // A resumed session attaches again.
                if (pane->status != "stopped" && !pane->attached &&
                    hostStates_.value(host) == "connected")
                    attachPane(pane);
            }
            if (host == currentHost_ && ev["session"].toString() == currentSession_) {
                updateRightPanel();
                updateTitleContext();
            }
        } else if (type == "snapshot") {
            if (SessionPane *pane = paneFor(host, ev["session"].toString())) {
                QByteArray data = QByteArray::fromBase64(ev["data"].toString().toLatin1());
                int unfinished = qBound(0, ev["unfinishedLen"].toInt(), int(data.size()));
                pane->term->resetTerminal();
                pane->term->feed(data.left(data.size() - unfinished));
                pane->term->setPrecedingChar(ev["precedingChar"].toString());
                if (unfinished > 0) pane->term->feed(data.right(unfinished));
                pane->attached = true;
                // Only the focused pane grabs keyboard focus; a
                // background tab attaching must not steal typing.
                if (pane == focusedPane() && isVisible() && isActiveWindow())
                    pane->term->setFocus();
                maybeSendPendingShellCommand(pane);
            }
        } else if (type == "output") {
            if (SessionPane *pane = paneFor(host, ev["session"].toString()))
                pane->term->feed(QByteArray::fromBase64(ev["data"].toString().toLatin1()));
        } else if (type == "closed") {
            if (SessionPane *pane = paneFor(host, ev["session"].toString())) {
                pane->attached = false;
                pane->status = "stopped";
                pane->refreshHeader(flashOn_);
                refreshTab(tabIndexOfPane(pane));
                if (tabIndexOfPane(pane) == tabs_->currentIndex())
                    showToast("会话已停止（" + ev["reason"].toString() + "）");
            }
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
                                 {"cols", newSessionCols()}, {"rows", newSessionRows()}});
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
                             {"cols", newSessionCols()}, {"rows", newSessionRows()}});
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
    bool eventFilter(QObject *watched, QEvent *event) override {
        // Reserved shortcuts, intercepted at application level
        // before the focus widget (terminal included) sees them.
        // The overlay input keeps its own keys (navigation/Esc);
        // Ctrl+Shift+P/H still toggle/switch overlays from there.
        if (overlayEdit_ && watched == overlayEdit_ &&
            event->type() == QEvent::InputMethod) {
            overlayComposing_ =
                !static_cast<QInputMethodEvent *>(event)
                     ->preeditString()
                     .isEmpty();
        }
        if (event->type() == QEvent::KeyPress ||
            event->type() == QEvent::KeyRelease) {
            auto *key = static_cast<QKeyEvent *>(event);
            if (overlayEdit_ && watched == overlayEdit_ &&
                event->type() == QEvent::KeyPress &&
                handleOverlayKey(key))
                return true;
            if (handleShortcut(key))
                return true;
        }
        // Middle-click a session tab closes it (detach only).
        if (tabs_ && watched == tabs_->tabBar() &&
            event->type() == QEvent::MouseButtonRelease) {
            auto *me = static_cast<QMouseEvent *>(event);
            if (me->button() == Qt::MiddleButton) {
                int index = tabs_->tabBar()->tabAt(me->pos());
                if (index >= 0) {
                    closeTab(index);
                    return true;
                }
            }
        }
        // Clicking/tabbing into a split pane makes it the focused
        // pane (right panel, title, sidebar selection follow).
        if (event->type() == QEvent::FocusIn) {
            if (SessionPane *pane = paneForTerminal(watched)) {
                if (pane != focusedPane() ||
                    tabIndexOfPane(pane) != tabs_->currentIndex())
                    focusPane(pane, false);
            }
        }
        return QMainWindow::eventFilter(watched, event);
    }

private:
    QSplitter *splitter_;
    QWidget *rightPanel_;
    QTreeView *tree_;
    SidebarModel *sidebarModel_;
    // Center session tabs/splits. tabPages_ parallels tabs_ order
    // (kept in sync on drag-reorder via QTabBar::tabMoved).
    QStackedWidget *centerStack_ = nullptr;
    QTabWidget *tabs_ = nullptr;
    QVector<TabPage *> tabPages_;
    QFont termFont_;
    bool autoCopy_ = false;
    bool layoutRestored_ = false; // saveLayout guard during startup
    bool switchingTabs_ = false;  // reentrancy guard
    QWidget *titleBar_ = nullptr;
    QLabel *nodeContext_ = nullptr;
    QPushButton *maxButton_ = nullptr;
    QAction *toggleLeft_ = nullptr;
    QAction *toggleRight_ = nullptr;
    QLabel *toast_ = nullptr;
    QTimer *toastTimer_ = nullptr;
    QTabWidget *rightTabs_ = nullptr;
    // Files tab: local tree (same-machine node, direct fs read) and
    // remote folder browser (companion Folders action) in a stack.
    QStackedWidget *filesStack_ = nullptr;
    QTreeView *localFilesTree_ = nullptr;
    QFileSystemModel *localFilesModel_ = nullptr;
    LocalFilesProxy *localFilesProxy_ = nullptr;
    QListView *filesTree_ = nullptr;
    QStandardItemModel *filesModel_ = nullptr;
    QPushButton *filesUpButton_ = nullptr;
    QPushButton *filesRefreshButton_ = nullptr;
    QLabel *filesPath_ = nullptr;
    QLabel *filesNote_ = nullptr;
    // Changes tab: local git status list + diff, or an empty state
    // (remote node / non-git cwd / no session) in a stack.
    QLabel *changesBranch_ = nullptr;
    QPushButton *changesRefreshButton_ = nullptr;
    QStackedWidget *changesStack_ = nullptr;
    QListView *changesList_ = nullptr;
    QStandardItemModel *changesModel_ = nullptr;
    QPlainTextEdit *diffView_ = nullptr;
    QLabel *changesLabel_ = nullptr;
    QLabel *infoLabel_ = nullptr;
    QPushButton *resumeButton_ = nullptr;
    // Right-panel state: which session/cwd it currently shows, so
    // overview/status ticks do not reset expansion/selection/scroll.
    QString panelKey_, panelCwd_, panelCommit_, panelStatus_;
    bool panelLocal_ = false;
    QSet<QString> localConfirmed_; // host|session|cwd probed local
    QMap<QString, QString> localProbedCommit_; // key -> commit probed
    int gitGen_ = 0;  // drops stale status results
    int diffGen_ = 0; // drops stale diff results
    QVector<changes_logic::Change> panelChanges_;
    frameless::Dialog *enrollDialog_ = nullptr;
    QLabel *enrollStatus_ = nullptr;
    // One button drives the whole enrollment flow; its label and
    // enabled state follow the phase (start -> fetching code ->
    // waiting for browser approval -> retry after failure).
    QPushButton *enrollButton_ = nullptr;
    QString enrollUrl_;
    bool enrollWaiting_ = false; // code issued, approval pending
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
    // ---- auto-update (GitHub Releases; see update_logic.h) ----
    struct UpdateInfo {
        QString version;   // normalized, e.g. "0.10.0"
        QString tag;       // e.g. "v0.10.0"
        QString notesUrl;  // release page
        QString assetUrl;  // runner-qt-windows.zip download URL
        QString sha256;    // expected zip hash (may be fetched lazily)
        QString sha256Url; // .sha256 asset URL, if published
        qint64 size = 0;
    };
    QNetworkAccessManager *net_ = nullptr;
    UpdateInfo update_;
    bool updateAvailable_ = false;
    bool updateCheckInFlight_ = false;
    int autoCheckAttempts_ = 0;
    QWidget *updateBanner_ = nullptr;
    QLabel *updateBannerLabel_ = nullptr;
    QPushButton *updateBannerDownload_ = nullptr;
    QAction *settingsAction_ = nullptr;
    // Settings → 关于 widgets, valid only while the dialog is open.
    QPointer<QLabel> settingsUpdateStatus_;
    QPointer<QPushButton> settingsCheckBtn_, settingsDownloadBtn_,
        settingsNotesBtn_;
    bool settingsDownloadRequested_ = false;
    // Download state (one at a time; mirror first, direct fallback).
    bool downloading_ = false;
    bool downloadCancelled_ = false;
    int downloadAttempt_ = 0; // 0 = ghfast mirror, 1 = direct GitHub
    QNetworkReply *downloadReply_ = nullptr;
    QFile *downloadFile_ = nullptr;
    QString downloadZipPath_;   // final verified zip location
    QString downloadedVersion_; // version of downloadZipPath_, if verified
    QPointer<frameless::Dialog> downloadDialog_;
    QPointer<QLabel> downloadStatus_;
    QPointer<QProgressBar> downloadBar_;
    // Command palette / host switcher overlay (one at a time,
    // rebuilt per open, deleted on close).
    QFrame *overlay_ = nullptr;
    QLineEdit *overlayEdit_ = nullptr;
    QListView *overlayList_ = nullptr;
    QStandardItemModel *overlayModel_ = nullptr;
    QLabel *overlayFooter_ = nullptr;
    QVector<PaletteItem> overlayItems_;
    QString overlayKind_; // "palette" | "host"
    QWidget *overlayReturnFocus_ = nullptr;
    bool overlayComposing_ = false; // IME preedit in overlay input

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

    void sendTestNotification() {
        notifyHost_.clear();
        notifySession_.clear();
        if (tray_ && tray_->supportsMessages())
            tray_->showMessage("Runner 测试通知",
                               "通知可用。点击通知可打开对应会话。",
                               QSystemTrayIcon::Information, 8000);
        else
            showToast("系统不支持托盘通知");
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
        // Visible = its pane is in the active tab (either split
        // half counts) of the active window.
        SessionPane *pane = paneFor(chat.host, chat.session);
        bool viewing = pane && tabIndexOfPane(pane) == tabs_->currentIndex() &&
                       isVisible() && isActiveWindow() && !isMinimized();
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

    // ---- auto-update: GitHub Releases check / download / apply ----
    // Check api.github.com/repos/syrr/runner-qt/releases/latest on
    // startup (once a day, toggle in Settings → 关于） and manually.
    // Download goes through the ghfast mirror with direct-GitHub
    // fallback; the zip's SHA-256 (asset digest / .sha256 asset /
    // release notes) must verify before anything is applied, and
    // applying always waits for an explicit confirmation. The old
    // exe is kept as runner-qt.exe.old-v<version> for rollback.
    static QString currentVersion() {
        return QString::fromUtf8(rq_core_version());
    }

    void maybeAutoCheckUpdate() {
        if (!isVisible()) {
            // Enrollment gate still up; retry a few times, then
            // give up until next launch (manual check still works).
            if (++autoCheckAttempts_ <= 6)
                QTimer::singleShot(15000, this,
                                   [this] { maybeAutoCheckUpdate(); });
            return;
        }
        QSettings s;
        bool enabled = s.value("update/autoCheck", true).toBool();
        qint64 last = s.value("update/lastCheck", 0).toLongLong();
        if (!update_logic::autoCheckDue(
                enabled, last, QDateTime::currentSecsSinceEpoch()))
            return;
        // Record the attempt up front: offline/rate-limited still
        // counts, so a broken network never causes a check loop.
        s.setValue("update/lastCheck", QDateTime::currentSecsSinceEpoch());
        s.sync();
        checkForUpdates(false);
    }

    void checkForUpdates(bool manual) {
        if (updateCheckInFlight_) {
            if (manual) showToast("正在检查更新…");
            return;
        }
        updateCheckInFlight_ = true;
        if (settingsCheckBtn_) settingsCheckBtn_->setEnabled(false);
        if (settingsUpdateStatus_)
            settingsUpdateStatus_->setText("正在检查更新…");
        QNetworkRequest req(QUrl(
            "https://api.github.com/repos/syrr/runner-qt/releases/latest"));
        req.setRawHeader("Accept", "application/vnd.github+json");
        req.setRawHeader("X-GitHub-Api-Version", "2022-11-28");
        req.setHeader(QNetworkRequest::UserAgentHeader,
                      "RunnerQt/" + currentVersion());
        req.setTransferTimeout(15000);
        QNetworkReply *reply = net_->get(req);
        connect(reply, &QNetworkReply::finished, this,
                [this, reply, manual] {
            updateCheckInFlight_ = false;
            if (settingsCheckBtn_) settingsCheckBtn_->setEnabled(true);
            int status = reply->attribute(
                QNetworkRequest::HttpStatusCodeAttribute).toInt();
            QByteArray body = reply->readAll();
            reply->deleteLater();
            auto fail = [this, manual](const QString &why) {
                // Auto check fails silently (offline, rate limit).
                if (settingsUpdateStatus_)
                    settingsUpdateStatus_->setText("检查失败：" + why);
                if (manual && !settingsUpdateStatus_)
                    framelessMessage(this, "检查更新",
                                     "检查失败：" + why, {"确定"});
            };
            if (status == 403 || status == 429) {
                fail("GitHub API 限流，稍后再试");
                return;
            }
            if (status != 200) {
                fail(status ? QString("GitHub 返回 HTTP %1").arg(status)
                            : QString("网络不可用"));
                return;
            }
            QJsonObject rel = QJsonDocument::fromJson(body).object();
            QString tag = rel["tag_name"].toString();
            if (tag.isEmpty()) {
                fail("响应无法解析");
                return;
            }
            QSettings s;
            s.setValue("update/lastCheck",
                       QDateTime::currentSecsSinceEpoch());
            s.sync();
            if (!update_logic::isNewer(tag.toStdString(),
                                       currentVersion().toStdString())) {
                updateAvailable_ = false;
                refreshUpdateUi();
                if (settingsUpdateStatus_)
                    settingsUpdateStatus_->setText(
                        "已是最新版本 v" + currentVersion());
                if (manual && !settingsUpdateStatus_)
                    showToast("已是最新版本 v" + currentVersion());
                return;
            }
            UpdateInfo info;
            info.tag = tag;
            info.version = QString::fromStdString(
                update_logic::normalizeVersion(tag.toStdString()));
            info.notesUrl = rel["html_url"].toString();
            for (const auto &v : rel["assets"].toArray()) {
                QJsonObject asset = v.toObject();
                QString name = asset["name"].toString();
                if (name == "runner-qt-windows.zip") {
                    info.assetUrl =
                        asset["browser_download_url"].toString();
                    info.size = asset["size"].toVariant().toLongLong();
                    // GitHub publishes "sha256:<hex>" digests.
                    info.sha256 = QString::fromStdString(
                        update_logic::extractSha256(
                            asset["digest"].toString().toStdString()));
                } else if (name == "runner-qt-windows.zip.sha256") {
                    info.sha256Url =
                        asset["browser_download_url"].toString();
                }
            }
            if (info.sha256.isEmpty())
                info.sha256 = QString::fromStdString(
                    update_logic::extractSha256(
                        rel["body"].toString().toStdString()));
            update_ = info;
            updateAvailable_ = !info.assetUrl.isEmpty();
            refreshUpdateUi();
            if (!updateAvailable_) {
                fail("新版本缺少 Windows 安装包");
                return;
            }
            bool dismissed =
                s.value("update/dismissedVersion").toString() ==
                info.version;
            if (manual || !dismissed) {
                if (updateBanner_) updateBanner_->show();
                showToast("发现新版本 v" + info.version +
                          "，点顶部横幅下载");
            }
        });
    }

    // Banner / settings-button badge / Settings → 关于 widgets.
    void refreshUpdateUi() {
        if (settingsAction_)
            settingsAction_->setToolTip(
                updateAvailable_
                    ? "设置（有新版本 v" + update_.version + "）"
                    : "设置 (Ctrl+,)");
        if (updateBannerLabel_ && updateAvailable_)
            updateBannerLabel_->setText(
                "RunnerQt v" + update_.version + " 已发布（当前 v" +
                currentVersion() + "）");
        if (updateBannerDownload_) {
            updateBannerDownload_->setText(
                downloadedVersion_ == update_.version && updateAvailable_
                    ? "立即更新"
                    : "下载更新");
            updateBannerDownload_->setEnabled(!downloading_);
        }
        if (settingsUpdateStatus_ && updateAvailable_)
            settingsUpdateStatus_->setText(
                "发现新版本 v" + update_.version + "（当前 v" +
                currentVersion() + "）");
        if (settingsDownloadBtn_) {
            settingsDownloadBtn_->setVisible(updateAvailable_);
            settingsDownloadBtn_->setText(
                downloadedVersion_ == update_.version
                    ? "立即更新到 v" + update_.version
                    : "下载更新 v" + update_.version);
            settingsDownloadBtn_->setEnabled(!downloading_);
        }
        if (settingsNotesBtn_)
            settingsNotesBtn_->setVisible(updateAvailable_);
    }

    void downloadUpdate() {
        if (!updateAvailable_ || downloading_) return;
        if (downloadedVersion_ == update_.version &&
            QFile::exists(downloadZipPath_)) {
            promptApplyUpdate(); // already downloaded + verified
            return;
        }
        downloading_ = true;
        downloadCancelled_ = false;
        refreshUpdateUi();
        showDownloadDialog();
        if (!update_.sha256.isEmpty() || update_.sha256Url.isEmpty()) {
            startDownloadAttempt(0);
            return;
        }
        // No digest/notes hash: fetch the published .sha256 asset
        // first (mirror, then direct); without a hash we refuse to
        // download at all rather than apply unverified bytes.
        setDownloadStatus("正在获取 SHA-256 校验文件…");
        fetchChecksum(0);
    }

    void fetchChecksum(int attempt) {
        QString url = attempt == 0
            ? QString::fromStdString(
                  update_logic::mirrorUrl(update_.sha256Url.toStdString()))
            : update_.sha256Url;
        QNetworkRequest req{QUrl(url)};
        req.setHeader(QNetworkRequest::UserAgentHeader,
                      "RunnerQt/" + currentVersion());
        req.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                         QNetworkRequest::NoLessSafeRedirectPolicy);
        req.setTransferTimeout(20000);
        QNetworkReply *reply = net_->get(req);
        downloadReply_ = reply;
        connect(reply, &QNetworkReply::finished, this,
                [this, reply, attempt] {
            downloadReply_ = nullptr;
            int status = reply->attribute(
                QNetworkRequest::HttpStatusCodeAttribute).toInt();
            QString text = QString::fromUtf8(reply->readAll());
            reply->deleteLater();
            if (downloadCancelled_) {
                finishDownloadCancelled();
                return;
            }
            QString hash = QString::fromStdString(
                update_logic::extractSha256(text.toStdString()));
            if (status == 200 && !hash.isEmpty()) {
                update_.sha256 = hash;
                startDownloadAttempt(0);
            } else if (attempt == 0) {
                fetchChecksum(1);
            } else {
                downloading_ = false;
                closeDownloadDialog();
                refreshUpdateUi();
                framelessMessage(
                    this, "更新",
                    "无法获取 v" + update_.version +
                        " 的 SHA-256 校验值，已停止下载（不应用未校验的"
                        "文件）。可稍后重试，或打开发行说明手动下载。",
                    {"确定"});
            }
        });
    }

    void showDownloadDialog() {
        auto *dialog = new frameless::Dialog(
            this, "下载更新 v" + update_.version);
        dialog->setAttribute(Qt::WA_DeleteOnClose);
        dialog->setMinimumWidth(420);
        auto *body = new QWidget(dialog);
        auto *layout = new QVBoxLayout(body);
        layout->setContentsMargins(16, 14, 16, 14);
        layout->setSpacing(10);
        downloadStatus_ = new QLabel("准备下载…", body);
        downloadStatus_->setWordWrap(true);
        layout->addWidget(downloadStatus_);
        downloadBar_ = new QProgressBar(body);
        downloadBar_->setRange(0, 100);
        downloadBar_->setValue(0);
        layout->addWidget(downloadBar_);
        auto *row = new QHBoxLayout;
        row->addStretch();
        auto *cancel = new QPushButton("取消", body);
        connect(cancel, &QPushButton::clicked, this,
                [this] { cancelDownload(); });
        row->addWidget(cancel);
        layout->addLayout(row);
        dialog->contentLayout()->addWidget(body);
        downloadDialog_ = dialog;
        // Closing the dialog (X) cancels like the button.
        connect(dialog, &QDialog::finished, this, [this](int) {
            if (downloading_) cancelDownload();
        });
        dialog->show();
    }

    void setDownloadStatus(const QString &text) {
        if (downloadStatus_) downloadStatus_->setText(text);
    }

    void closeDownloadDialog() {
        if (downloadDialog_) {
            auto *dialog = downloadDialog_.data();
            downloadDialog_ = nullptr;
            dialog->close();
        }
    }

    void cancelDownload() {
        if (!downloading_) return;
        downloadCancelled_ = true;
        if (downloadReply_)
            downloadReply_->abort(); // finished handler cleans up
        else
            finishDownloadCancelled();
    }

    void finishDownloadCancelled() {
        downloading_ = false;
        if (downloadFile_) {
            downloadFile_->close();
            downloadFile_->remove();
            delete downloadFile_;
            downloadFile_ = nullptr;
        }
        closeDownloadDialog();
        refreshUpdateUi();
        showToast("已取消下载更新");
    }

    void startDownloadAttempt(int attempt) {
        downloadAttempt_ = attempt;
        QString dir = QStandardPaths::writableLocation(
                          QStandardPaths::TempLocation) +
                      "/runner-qt-update-" + update_.version;
        QDir().mkpath(dir);
        downloadZipPath_ = dir + "/runner-qt-windows.zip";
        QString partPath = downloadZipPath_ + ".part";
        downloadFile_ = new QFile(partPath);
        if (!downloadFile_->open(QIODevice::WriteOnly |
                                 QIODevice::Truncate)) {
            delete downloadFile_;
            downloadFile_ = nullptr;
            downloading_ = false;
            closeDownloadDialog();
            refreshUpdateUi();
            framelessMessage(this, "更新",
                             "无法写入临时目录：" + dir, {"确定"});
            return;
        }
        QString url = attempt == 0
            ? QString::fromStdString(
                  update_logic::mirrorUrl(update_.assetUrl.toStdString()))
            : update_.assetUrl;
        setDownloadStatus(attempt == 0
                              ? "正在经 ghfast 镜像下载 v" +
                                    update_.version + "…"
                              : "镜像失败，正在直连 GitHub 下载 v" +
                                    update_.version + "…");
        if (downloadBar_) downloadBar_->setValue(0);
        QNetworkRequest req{QUrl(url)};
        req.setHeader(QNetworkRequest::UserAgentHeader,
                      "RunnerQt/" + currentVersion());
        req.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                         QNetworkRequest::NoLessSafeRedirectPolicy);
        req.setTransferTimeout(120000);
        QNetworkReply *reply = net_->get(req);
        downloadReply_ = reply;
        connect(reply, &QNetworkReply::readyRead, this, [this, reply] {
            if (downloadFile_) downloadFile_->write(reply->readAll());
        });
        connect(reply, &QNetworkReply::downloadProgress, this,
                [this](qint64 received, qint64 total) {
            if (total <= 0 && update_.size > 0) total = update_.size;
            if (downloadBar_ && total > 0)
                downloadBar_->setValue(int(received * 100 / total));
            setDownloadStatus(
                QString("正在下载 v%1（%2）：%3 / %4 MB")
                    .arg(update_.version,
                         downloadAttempt_ == 0 ? "ghfast 镜像"
                                               : "GitHub 直连")
                    .arg(received / 1048576.0, 0, 'f', 1)
                    .arg(total > 0 ? QString::number(total / 1048576.0,
                                                     'f', 1)
                                   : QString("?")));
        });
        connect(reply, &QNetworkReply::finished, this,
                [this, reply, attempt, partPath] {
            downloadReply_ = nullptr;
            int status = reply->attribute(
                QNetworkRequest::HttpStatusCodeAttribute).toInt();
            if (downloadFile_) {
                downloadFile_->write(reply->readAll());
                downloadFile_->close();
            }
            bool ok = reply->error() == QNetworkReply::NoError &&
                      status == 200;
            QString errorText = reply->errorString();
            reply->deleteLater();
            if (downloadCancelled_) {
                finishDownloadCancelled();
                return;
            }
            auto discardPart = [this, partPath] {
                if (downloadFile_) {
                    delete downloadFile_;
                    downloadFile_ = nullptr;
                }
                QFile::remove(partPath);
            };
            if (!ok) {
                discardPart();
                if (attempt == 0) {
                    startDownloadAttempt(1); // direct-GitHub fallback
                    return;
                }
                downloading_ = false;
                closeDownloadDialog();
                refreshUpdateUi();
                framelessMessage(
                    this, "更新",
                    "下载失败（镜像与直连均失败）：" + errorText +
                        "\n可稍后重试，或打开发行说明手动下载。",
                    {"确定"});
                return;
            }
            if (downloadFile_) {
                delete downloadFile_;
                downloadFile_ = nullptr;
            }
            QFile::remove(downloadZipPath_);
            if (!QFile::rename(partPath, downloadZipPath_)) {
                QFile::remove(partPath);
                downloading_ = false;
                closeDownloadDialog();
                refreshUpdateUi();
                framelessMessage(this, "更新",
                                 "下载文件落盘失败，已停止。", {"确定"});
                return;
            }
            verifyDownloadedZip(attempt);
        });
    }

    static QString fileSha256(const QString &path) {
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly)) return {};
        QCryptographicHash hash(QCryptographicHash::Sha256);
        if (!hash.addData(&file)) return {};
        return QString::fromLatin1(hash.result().toHex());
    }

    void verifyDownloadedZip(int attempt) {
        setDownloadStatus("下载完成，正在校验 SHA-256…");
        if (downloadBar_) downloadBar_->setValue(100);
        QString actual = fileSha256(downloadZipPath_);
        if (update_.sha256.isEmpty() ||
            !update_logic::sha256Matches(update_.sha256.toStdString(),
                                         actual.toStdString())) {
            QFile::remove(downloadZipPath_);
            if (attempt == 0 && !update_.sha256.isEmpty()) {
                // Mirror served wrong bytes; try direct once.
                setDownloadStatus("镜像文件校验不符，切换直连重试…");
                startDownloadAttempt(1);
                return;
            }
            downloading_ = false;
            closeDownloadDialog();
            refreshUpdateUi();
            framelessMessage(
                this, "更新",
                update_.sha256.isEmpty()
                    ? "该版本未发布 SHA-256 校验值，已删除下载文件，"
                      "不应用未校验的更新。"
                    : "SHA-256 校验不符，已删除下载文件，不应用该更新。\n"
                      "期望：" + update_.sha256 + "\n实际：" + actual,
                {"确定"});
            return;
        }
        downloading_ = false;
        downloadedVersion_ = update_.version;
        closeDownloadDialog();
        refreshUpdateUi();
        promptApplyUpdate();
    }

    // Explicit confirmation before anything is replaced.
    void promptApplyUpdate() {
        int choice = framelessMessage(
            this, "更新到 v" + update_.version,
            "已下载并通过 SHA-256 校验。\n\n"
            "「立即重启更新」会替换当前程序并重启（会话仅分离，"
            "不会结束）；旧版保留为 runner-qt.exe.old-v" +
                currentVersion() + "，出问题可手动改名回滚。\n"
            "也可以先打开下载文件夹手动处理。",
            {"立即重启更新", "稍后", "打开下载文件夹"});
        if (choice == 0)
            extractAndApply();
        else if (choice == 2)
            QDesktopServices::openUrl(QUrl::fromLocalFile(
                QFileInfo(downloadZipPath_).absolutePath()));
    }

    void extractAndApply() {
        QString dir = QFileInfo(downloadZipPath_).absolutePath() +
                      "/extracted";
        QDir(dir).removeRecursively();
        QDir().mkpath(dir);
        showToast("正在解压更新…");
        auto *process = new QProcess(this);
        auto onDone = [this, process, dir](bool ok) {
            if (process->property("done").toBool()) return;
            process->setProperty("done", true);
            process->deleteLater();
            QString newExe = dir + "/runner-qt.exe";
            if (!ok || !QFile::exists(newExe)) {
                // Recursive fallback: zip layout may gain a folder.
                QDirIterator it(dir, {"runner-qt.exe"}, QDir::Files,
                                QDirIterator::Subdirectories);
                newExe = it.hasNext() ? it.next() : QString();
            }
            if (newExe.isEmpty() || QFileInfo(newExe).size() < 1048576) {
                int choice = framelessMessage(
                    this, "更新",
                    "解压失败或安装包内容异常，未做任何替换。\n"
                    "已校验的 zip 在下载文件夹中，可手动解压替换。",
                    {"打开下载文件夹", "确定"});
                if (choice == 0)
                    QDesktopServices::openUrl(QUrl::fromLocalFile(
                        QFileInfo(downloadZipPath_).absolutePath()));
                return;
            }
            applyUpdate(newExe);
        };
        connect(process,
                QOverload<int, QProcess::ExitStatus>::of(
                    &QProcess::finished),
                this, [process, onDone](int code, QProcess::ExitStatus) {
                    onDone(code == 0);
                });
        connect(process, &QProcess::errorOccurred, this,
                [this, process, dir, onDone](QProcess::ProcessError) {
            // No tar.exe (very old Windows): PowerShell fallback.
            if (process->property("retried").toBool()) {
                onDone(false);
                return;
            }
            process->setProperty("retried", true);
            process->start(
                "powershell",
                {"-NoProfile", "-NonInteractive", "-Command",
                 "Expand-Archive -LiteralPath '" +
                     QString(downloadZipPath_).replace("'", "''") +
                     "' -DestinationPath '" +
                     QString(dir).replace("'", "''") + "' -Force"});
        });
        // bsdtar ships with Windows 10 1803+ and reads zip.
        process->start("tar", {"-xf", downloadZipPath_, "-C", dir});
    }

    void applyUpdate(const QString &newExe) {
#ifdef Q_OS_WIN
        QString exePath = QCoreApplication::applicationFilePath();
        QString oldPath = exePath + ".old-v" + currentVersion();
        auto failWithFolder = [this](const QString &why) {
            int choice = framelessMessage(
                this, "更新", why + "\n未完成替换，当前版本不受影响。",
                {"打开下载文件夹", "确定"});
            if (choice == 0)
                QDesktopServices::openUrl(QUrl::fromLocalFile(
                    QFileInfo(downloadZipPath_).absolutePath()));
        };
        if (QFile::exists(oldPath) && !QFile::remove(oldPath)) {
            failWithFolder("无法删除上一代备份 " +
                           QFileInfo(oldPath).fileName() +
                           "（可能仍有旧实例在运行）。");
            return;
        }
        // Windows allows renaming a running exe; that frees the
        // original path for the new binary. Any failure before the
        // new exe is in place renames the old one back (rollback).
        if (!QFile::rename(exePath, oldPath)) {
            failWithFolder("无法替换当前程序文件（目录可能不可写，"
                           "或有其他实例在运行）。");
            return;
        }
        if (!QFile::copy(newExe, exePath)) {
            QFile::remove(exePath);
            QFile::rename(oldPath, exePath); // rollback
            failWithFolder("写入新版本失败，已回滚到当前版本。");
            return;
        }
        saveLayout();
        if (!QProcess::startDetached(exePath, {},
                                     QFileInfo(exePath).absolutePath())) {
            QFile::remove(exePath);
            QFile::rename(oldPath, exePath); // rollback
            failWithFolder("新版本启动失败，已回滚到当前版本。");
            return;
        }
        QApplication::quit();
#else
        Q_UNUSED(newExe);
        int choice = framelessMessage(
            this, "更新",
            "当前平台不支持原地替换；已校验的 zip 在下载文件夹中，"
            "请手动解压替换。",
            {"打开下载文件夹", "确定"});
        if (choice == 0)
            QDesktopServices::openUrl(QUrl::fromLocalFile(
                QFileInfo(downloadZipPath_).absolutePath()));
#endif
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
        enrollStatus_ = new QLabel(
            "点击「开始注册」，将自动打开浏览器批准页，"
            "确认后本窗口会自动进入主界面。", body);
        enrollStatus_->setWordWrap(true);
        layout->addWidget(enrollStatus_);
        auto *row = new QHBoxLayout;
        enrollButton_ = new QPushButton("开始注册", body);
        enrollButton_->setDefault(true);
        connect(enrollButton_, &QPushButton::clicked, this, [this] {
            if (enrollWaiting_) {
                // Approval pending: the same button reopens the
                // approval page (browser closed / didn't come up).
                if (!enrollUrl_.isEmpty() &&
                    !QDesktopServices::openUrl(QUrl(enrollUrl_)))
                    enrollStatus_->setText(
                        "无法打开浏览器，请手动打开批准页：\n" + enrollUrl_);
                return;
            }
            enrollButton_->setEnabled(false);
            enrollButton_->setText("正在获取验证码…");
            enrollStatus_->setText("正在向 Runner 申请验证码…");
            sendCommand({{"cmd", "enroll"}});
        });
        auto *quit = new QPushButton("退出", body);
        connect(quit, &QPushButton::clicked, this, [] { QApplication::quit(); });
        row->addWidget(enrollButton_);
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
        if (enrollUrl_.isEmpty()) {
            enrollWaiting_ = false;
            enrollStatus_->setText("注册失败：批准链接缺失");
            enrollButton_->setText("重新注册");
            enrollButton_->setEnabled(true);
            return;
        }
        enrollWaiting_ = true;
        // Single-button flow: open the approval page right away;
        // the button then reopens it if needed.
        bool opened = !enrollUrl_.isEmpty() &&
                      QDesktopServices::openUrl(QUrl(enrollUrl_));
        enrollStatus_->setText(
            QString("验证码：%1\n%2在浏览器确认批准后，本窗口会自动进入主界面。")
                .arg(ev["userCode"].toString(),
                     opened ? "已打开浏览器批准页，"
                            : "无法自动打开浏览器，点击按钮重试，"));
        enrollButton_->setText(opened ? "重新打开浏览器批准"
                                      : "打开浏览器批准");
        enrollButton_->setEnabled(!enrollUrl_.isEmpty());
    }
    void closeEnrollmentDialog() {
        enrollWaiting_ = false;
        enrollUrl_.clear();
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
        // Ctrl+B via handleShortcut, not an QAction shortcut.
        connect(toggleLeft_, &QAction::toggled, this, [this](bool on) {
            toggleLeft_->setIcon(runnerIcon(on ? "panel-left-open.svg"
                                               : "panel-left-hidden.svg"));
            setPanelVisible(tree_, on);
        });
        toggleRight_ = addBtn("panel-right-open.svg", "右栏 (Ctrl+Shift+B)");
        toggleRight_->setCheckable(true);
        toggleRight_->setChecked(!rightPanel_->isHidden());
        // Ctrl+Shift+B via handleShortcut.
        connect(toggleRight_, &QAction::toggled, this, [this](bool on) {
            toggleRight_->setIcon(runnerIcon(on ? "panel-right-open.svg"
                                                : "panel-right-hidden.svg"));
            setPanelVisible(rightPanel_, on);
        });
        auto *settings = addBtn("settings.svg", "设置 (Ctrl+,)");
        settingsAction_ = settings;
        // Ctrl+, via handleShortcut.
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
        // Update banner (hidden until a newer release is found and
        // not dismissed for that version).
        updateBanner_ = new QWidget(central);
        updateBanner_->setObjectName("updateBanner");
        auto *bannerRow = new QHBoxLayout(updateBanner_);
        bannerRow->setContentsMargins(12, 5, 8, 5);
        bannerRow->setSpacing(8);
        updateBannerLabel_ = new QLabel(updateBanner_);
        bannerRow->addWidget(updateBannerLabel_, 1);
        updateBannerDownload_ = new QPushButton("下载更新", updateBanner_);
        updateBannerDownload_->setFocusPolicy(Qt::NoFocus);
        connect(updateBannerDownload_, &QPushButton::clicked, this,
                [this] { downloadUpdate(); });
        bannerRow->addWidget(updateBannerDownload_);
        auto *bannerNotes = new QPushButton("发行说明", updateBanner_);
        bannerNotes->setFocusPolicy(Qt::NoFocus);
        connect(bannerNotes, &QPushButton::clicked, this, [this] {
            if (!update_.notesUrl.isEmpty())
                QDesktopServices::openUrl(QUrl(update_.notesUrl));
        });
        bannerRow->addWidget(bannerNotes);
        auto *bannerDismiss = new QPushButton("忽略此版本", updateBanner_);
        bannerDismiss->setFocusPolicy(Qt::NoFocus);
        connect(bannerDismiss, &QPushButton::clicked, this, [this] {
            QSettings s;
            s.setValue("update/dismissedVersion", update_.version);
            s.sync();
            updateBanner_->hide();
        });
        bannerRow->addWidget(bannerDismiss);
        auto *bannerClose = new QPushButton("✕", updateBanner_);
        bannerClose->setFocusPolicy(Qt::NoFocus);
        bannerClose->setToolTip("本次隐藏（下次启动仍会提示）");
        connect(bannerClose, &QPushButton::clicked, updateBanner_,
                &QWidget::hide);
        bannerRow->addWidget(bannerClose);
        updateBanner_->hide();
        layout->addWidget(updateBanner_);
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
    // The companion protocol has no file-list/diff request
    // (yicheng47/runner#1778), so:
    // - same-machine node: read the local filesystem/git directly
    //   (real file tree, real git status + diff, read-only);
    // - remote node: Files keeps the Folders-action directory
    //   browse, Changes shows branch/commit + an honest empty
    //   state. No hub request beyond the desktop/iOS scope.
    QWidget *buildRightPanel(QSplitter *splitter) {
        auto *panel = new QWidget(splitter);
        auto *layout = new QVBoxLayout(panel);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->setSpacing(0);
        rightTabs_ = new QTabWidget(panel);
        rightTabs_->setDocumentMode(true);

        // ---- Files tab ----
        auto *filesPage = new QWidget(rightTabs_);
        auto *filesLayout = new QVBoxLayout(filesPage);
        filesLayout->setContentsMargins(8, 8, 8, 8);
        filesLayout->setSpacing(6);
        auto *pathRow = new QHBoxLayout;
        pathRow->setSpacing(2);
        filesUpButton_ = new QPushButton("↑ 上级", filesPage);
        filesUpButton_->setObjectName("panelToolButton");
        filesUpButton_->setEnabled(false);
        filesUpButton_->hide(); // remote mode only
        connect(filesUpButton_, &QPushButton::clicked, this, [this] {
            if (!filesParent_.isEmpty() && !filesHost_.isEmpty())
                requestFolders(filesHost_, filesParent_);
        });
        pathRow->addWidget(filesUpButton_);
        filesPath_ = new QLabel("未选择会话", filesPage);
        filesPath_->setWordWrap(true);
        filesPath_->setTextInteractionFlags(Qt::TextSelectableByMouse);
        pathRow->addWidget(filesPath_, 1);
        filesRefreshButton_ = new QPushButton(
            runnerIcon("refresh-cw.svg"), "", filesPage);
        filesRefreshButton_->setObjectName("panelToolButton");
        filesRefreshButton_->setToolTip("刷新目录");
        filesRefreshButton_->hide(); // remote mode only; local auto-watches
        connect(filesRefreshButton_, &QPushButton::clicked, this, [this] {
            if (!filesHost_.isEmpty())
                requestFolders(filesHost_, filesPathValue_);
        });
        pathRow->addWidget(filesRefreshButton_);
        filesLayout->addLayout(pathRow);

        filesStack_ = new QStackedWidget(filesPage);
        // Page 0: local file tree (QFileSystemModel, lazy + watched).
        localFilesModel_ = new QFileSystemModel(filesPage);
        localFilesModel_->setReadOnly(true);
        localFilesModel_->setFilter(QDir::AllEntries | QDir::NoDotAndDotDot |
                                    QDir::Hidden);
        localFilesProxy_ = new LocalFilesProxy(filesPage);
        localFilesProxy_->setDynamicSortFilter(true);
        localFilesProxy_->setSourceModel(localFilesModel_);
        localFilesTree_ = new QTreeView(filesStack_);
        localFilesTree_->setObjectName("localFilesTree");
        localFilesTree_->setModel(localFilesProxy_);
        localFilesTree_->setSortingEnabled(true);
        localFilesTree_->sortByColumn(0, Qt::AscendingOrder);
        localFilesTree_->setEditTriggers(QAbstractItemView::NoEditTriggers);
        localFilesTree_->setContextMenuPolicy(Qt::CustomContextMenu);
        localFilesTree_->header()->setStretchLastSection(false);
        localFilesTree_->header()->setSectionResizeMode(
            0, QHeaderView::Stretch);
        localFilesTree_->header()->setSectionResizeMode(
            1, QHeaderView::ResizeToContents);
        localFilesTree_->hideColumn(2); // type
        localFilesTree_->hideColumn(3); // date modified
        connect(localFilesTree_, &QTreeView::doubleClicked, this,
                [this](const QModelIndex &idx) {
                    QString path = localFilePath(idx);
                    if (!path.isEmpty() && QFileInfo(path).isFile())
                        QDesktopServices::openUrl(QUrl::fromLocalFile(path));
                });
        connect(localFilesTree_, &QTreeView::customContextMenuRequested,
                this, [this](const QPoint &pos) { onLocalFileMenu(pos); });
        filesStack_->addWidget(localFilesTree_);
        // Page 1: remote folder browser (Folders action).
        filesModel_ = new QStandardItemModel(filesPage);
        filesTree_ = new QListView(filesStack_);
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
        filesStack_->addWidget(filesTree_);
        filesStack_->setCurrentIndex(1);
        filesLayout->addWidget(filesStack_, 1);
        filesNote_ = new QLabel("选择左侧会话后，这里显示其工作目录。",
                                filesPage);
        filesNote_->setWordWrap(true);
        filesLayout->addWidget(filesNote_);
        rightTabs_->addTab(filesPage, runnerIcon("files.svg"), "Files");

        // ---- Changes tab ----
        auto *changesPage = new QWidget(rightTabs_);
        auto *changesLayout = new QVBoxLayout(changesPage);
        changesLayout->setContentsMargins(8, 8, 8, 8);
        changesLayout->setSpacing(6);
        auto *branchRow = new QHBoxLayout;
        branchRow->setSpacing(2);
        changesBranch_ = new QLabel("未选择会话", changesPage);
        changesBranch_->setWordWrap(true);
        branchRow->addWidget(changesBranch_, 1);
        changesRefreshButton_ = new QPushButton(
            runnerIcon("refresh-cw.svg"), "", changesPage);
        changesRefreshButton_->setObjectName("panelToolButton");
        changesRefreshButton_->setToolTip("刷新 git 状态");
        changesRefreshButton_->hide(); // local git mode only
        connect(changesRefreshButton_, &QPushButton::clicked, this,
                [this] { refreshLocalChanges(); });
        branchRow->addWidget(changesRefreshButton_);
        changesLayout->addLayout(branchRow);

        changesStack_ = new QStackedWidget(changesPage);
        // Page 0: changed-file list over read-only diff.
        auto *changesSplitter = new QSplitter(Qt::Vertical, changesStack_);
        changesSplitter->setHandleWidth(1);
        changesModel_ = new QStandardItemModel(changesPage);
        changesList_ = new QListView(changesSplitter);
        changesList_->setObjectName("changesList");
        changesList_->setModel(changesModel_);
        changesList_->setEditTriggers(QAbstractItemView::NoEditTriggers);
        connect(changesList_->selectionModel(),
                &QItemSelectionModel::currentChanged, this,
                [this](const QModelIndex &idx) { onChangeSelected(idx); });
        changesSplitter->addWidget(changesList_);
        diffView_ = new QPlainTextEdit(changesSplitter);
        diffView_->setObjectName("diffView");
        diffView_->setReadOnly(true);
        diffView_->setLineWrapMode(QPlainTextEdit::NoWrap);
        diffView_->setPlaceholderText("选择上方文件查看 diff（只读）");
        QFont diffFont("Cascadia Mono", 10);
        diffFont.setStyleHint(QFont::Monospace);
        diffView_->setFont(diffFont);
        new DiffHighlighter(diffView_->document());
        changesSplitter->addWidget(diffView_);
        changesSplitter->setStretchFactor(0, 1);
        changesSplitter->setStretchFactor(1, 2);
        changesStack_->addWidget(changesSplitter);
        // Page 1: empty state (remote / non-git / no session).
        changesLabel_ = new QLabel("未选择会话", changesStack_);
        changesLabel_->setWordWrap(true);
        changesLabel_->setAlignment(Qt::AlignTop);
        changesLabel_->setTextInteractionFlags(Qt::TextSelectableByMouse);
        changesStack_->addWidget(changesLabel_);
        changesStack_->setCurrentIndex(1);
        changesLayout->addWidget(changesStack_, 1);

        infoLabel_ = new QLabel("", changesPage);
        infoLabel_->setWordWrap(true);
        infoLabel_->setTextInteractionFlags(Qt::TextSelectableByMouse);
        changesLayout->addWidget(infoLabel_);
        resumeButton_ = new QPushButton(runnerIcon("play.svg"), "恢复会话",
                                        changesPage);
        resumeButton_->hide();
        connect(resumeButton_, &QPushButton::clicked, this, [this] {
            sendCommand({{"cmd", "resumeSession"}, {"host", currentHost_},
                         {"session", currentSession_},
                         {"cols", newSessionCols()},
                         {"rows", newSessionRows()}});
        });
        changesLayout->addWidget(resumeButton_);
        rightTabs_->addTab(changesPage, runnerIcon("git-compare.svg"),
                           "Changes");

        layout->addWidget(rightTabs_);
        return panel;
    }

    QString localFilePath(const QModelIndex &proxyIndex) const {
        if (!proxyIndex.isValid()) return QString();
        return localFilesModel_->filePath(
            localFilesProxy_->mapToSource(proxyIndex));
    }

    void onLocalFileMenu(const QPoint &pos) {
        QModelIndex idx = localFilesTree_->indexAt(pos);
        QString path = localFilePath(idx);
        if (path.isEmpty()) return;
        bool isDir = QFileInfo(path).isDir();
        QMenu menu(this);
        menu.addAction(isDir ? "打开文件夹" : "打开", this, [path] {
            QDesktopServices::openUrl(QUrl::fromLocalFile(path));
        });
#ifdef Q_OS_WIN
        menu.addAction("在资源管理器中显示", this, [path] {
            QProcess::startDetached(
                "explorer.exe",
                {"/select," + QDir::toNativeSeparators(path)});
        });
#endif
        menu.addAction("复制路径", this, [path] {
            QApplication::clipboard()->setText(
                QDir::toNativeSeparators(path));
        });
        menu.exec(localFilesTree_->viewport()->mapToGlobal(pos));
    }

    void requestFolders(const QString &host, const QString &path) {
        filesHost_ = host;
        QJsonObject cmd{{"cmd", "folders"}, {"host", host}};
        if (!path.isEmpty()) cmd["path"] = path;
        sendCommand(cmd);
        filesPath_->setText(path.isEmpty() ? "加载中…" : path);
    }

    void onFolders(const QString &host, const QJsonObject &result) {
        if (host != filesHost_ || panelLocal_) return;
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

    // Is this session's host this very machine? Signals, strongest
    // first: node name == hostname, direct endpoint is one of this
    // machine's addresses, or the cwd exists locally and its git
    // HEAD matches the overview commit (async probe, cached). The
    // cwd must exist locally in every case — otherwise there is
    // nothing truthful to read and the remote view is shown.
    bool isLocalSession(const ChatInfo &chat) {
        if (chat.cwd.isEmpty() || !QDir(chat.cwd).exists()) return false;
        if (changes_logic::sameMachineName(
                hostNames_.value(chat.host).toStdString(),
                QSysInfo::machineHostName().toStdString()))
            return true;
        QString endpoint = hostRouteEndpoints_.value(chat.host);
        if (!endpoint.isEmpty()) {
            // display form: "ip:port", "[v6]:port" or "host:port"
            // (manual MagicDNS name).
            QString address = endpoint;
            if (address.startsWith('[')) {
                int close = address.indexOf(']');
                if (close > 0) address = address.mid(1, close - 1);
            } else {
                int colon = address.lastIndexOf(':');
                if (colon > 0) address = address.left(colon);
            }
            if (changes_logic::sameMachineName(
                    address.toStdString(),
                    QSysInfo::machineHostName().toStdString()))
                return true;
            for (const QHostAddress &addr : QNetworkInterface::allAddresses())
                if (addr.toString() == address) return true;
        }
        QString key = chat.host + "|" + chat.session + "|" + chat.cwd;
        if (localConfirmed_.contains(key)) return true;
        if (chat.commit.isEmpty() ||
            localProbedCommit_.value(key) == chat.commit)
            return false;
        // Probe once per overview commit; until it answers the
        // remote view shows, then updateRightPanel re-runs and
        // switches if it matched.
        localProbedCommit_[key] = chat.commit;
        QString commit = chat.commit;
        runGit(chat.cwd, {"rev-parse", "HEAD"},
               [this, key, commit](int exitCode, const QByteArray &out,
                                   const QByteArray &) {
                   bool match = exitCode == 0 &&
                       changes_logic::commitMatches(
                           commit.toStdString(),
                           QString::fromUtf8(out).trimmed().toStdString());
                   if (match) {
                       localConfirmed_.insert(key);
                       updateRightPanel();
                   }
               });
        return false;
    }

    void updateRightPanel() {
        const ChatInfo *found = findChat(currentHost_, currentSession_);
        if (!found) {
            panelKey_.clear();
            panelLocal_ = false;
            filesPath_->setText("未选择会话");
            filesStack_->setCurrentIndex(1);
            filesModel_->clear();
            filesUpButton_->hide();
            filesRefreshButton_->hide();
            filesNote_->setText("选择左侧会话后，这里显示其工作目录。");
            changesBranch_->setText("未选择会话");
            changesRefreshButton_->hide();
            changesStack_->setCurrentIndex(1);
            changesLabel_->setText("选择左侧会话后，这里显示其 git 变更。");
            infoLabel_->clear();
            resumeButton_->hide();
            return;
        }
        ChatInfo chat = *found;
        infoLabel_->setText(
            QString("标题：%1\n节点：%2\n状态：%3\n类型：%4 %5\n项目：%6\n目录：%7")
                .arg(chat.title, hostNames_.value(chat.host), chat.status,
                     chat.kind, chat.runtime, chat.project, chat.cwd));
        resumeButton_->setVisible(chat.status == "stopped");

        QString key = chat.host + "|" + chat.session;
        bool local = isLocalSession(chat);
        bool samePanel = key == panelKey_ && chat.cwd == panelCwd_ &&
                         local == panelLocal_;
        if (samePanel) {
            // Overview/status tick for the session already shown:
            // keep expansion/selection/scroll. Only a new commit
            // (agent committed) or a finished turn refreshes git.
            if (local && chat.commit != panelCommit_) {
                panelCommit_ = chat.commit;
                refreshLocalChanges();
            } else if (local && chat.status != panelStatus_ &&
                       (chat.status == "idle" || chat.status == "needsYou" ||
                        chat.status == "error")) {
                refreshLocalChanges();
            }
            panelStatus_ = chat.status;
            return;
        }
        panelKey_ = key;
        panelCwd_ = chat.cwd;
        panelCommit_ = chat.commit;
        panelStatus_ = chat.status;
        panelLocal_ = local;
        ++gitGen_;
        ++diffGen_;

        if (local) {
            // Files: real tree rooted at the session cwd.
            filesStack_->setCurrentIndex(0);
            filesUpButton_->hide();
            filesRefreshButton_->hide();
            filesPath_->setText(chat.cwd);
            filesNote_->setText(
                "本机节点：直读本地文件系统（自动刷新）；双击打开文件，"
                "右键可在资源管理器中显示。");
            localFilesModel_->setRootPath(chat.cwd);
            localFilesTree_->setRootIndex(localFilesProxy_->mapFromSource(
                localFilesModel_->index(chat.cwd)));
            // Changes: real git status + diff.
            changesRefreshButton_->show();
            changesBranch_->setText("⎇ 读取 git 状态…");
            refreshLocalChanges();
        } else {
            // Remote node: Folders browse + honest Changes empty state.
            filesStack_->setCurrentIndex(1);
            filesUpButton_->show();
            filesRefreshButton_->show();
            filesNote_->setText(
                "远程节点：companion 协议仅提供目录名（Folders），无文件"
                "列表；双击进入子目录。已向上游请求文件/变更接口"
                "（yicheng47/runner#1778）。");
            filesModel_->clear();
            filesUpButton_->setEnabled(false);
            requestFolders(chat.host, chat.cwd);
            changesRefreshButton_->hide();
            if (chat.branch.isEmpty() && chat.checkoutTop.isEmpty()) {
                changesBranch_->setText("远程节点");
                changesLabel_->setText(
                    "非 git 工作目录，或主机未提供 checkout 信息。\n\n"
                    "companion 协议暂无 changes/diff 请求，远程节点无法"
                    "列出文件变更（已请求：yicheng47/runner#1778）。"
                    "同机节点的会话可直读本地 git。");
            } else {
                changesBranch_->setText(
                    QString("⎇ %1%2")
                        .arg(chat.branch.isEmpty() ? "(detached)" : chat.branch,
                             chat.commit.isEmpty()
                                 ? ""
                                 : " @ " + chat.commit.left(8)));
                changesLabel_->setText(
                    QString("%1\n\ncompanion 协议暂无 changes/diff 请求，"
                            "远程节点无法列出文件变更（已请求："
                            "yicheng47/runner#1778）。同机节点的会话可"
                            "直读本地 git。")
                        .arg(chat.checkoutTop));
            }
            changesStack_->setCurrentIndex(1);
        }
    }

    // One git spawn per refresh (porcelain v2 carries branch, oid,
    // upstream ahead/behind and every change). Async; a generation
    // counter drops results for a session no longer shown.
    void refreshLocalChanges() {
        if (!panelLocal_ || panelCwd_.isEmpty()) return;
        int gen = ++gitGen_;
        QString cwd = panelCwd_;
        runGit(cwd,
               {"-c", "core.quotepath=false", "status", "--porcelain=v2",
                "--branch", "-z", "--untracked-files=all"},
               [this, gen, cwd](int exitCode, const QByteArray &out,
                                const QByteArray &err) {
                   if (gen != gitGen_ || !panelLocal_ || cwd != panelCwd_)
                       return;
                   if (exitCode != 0) {
                       changesStack_->setCurrentIndex(1);
                       if (exitCode == -1) {
                           changesBranch_->setText("本机节点");
                           changesLabel_->setText(
                               "未找到 git：请安装 Git for Windows 并确认 "
                               "git 在 PATH 中，然后点右上角刷新。");
                       } else if (QString::fromUtf8(err).contains(
                                      "not a git repository")) {
                           changesBranch_->setText("本机节点");
                           changesLabel_->setText(
                               QString("%1\n\n非 git 工作目录，无变更可列。")
                                   .arg(cwd));
                       } else {
                           changesBranch_->setText("本机节点");
                           changesLabel_->setText(
                               "git status 失败：\n" +
                               QString::fromUtf8(err).trimmed());
                       }
                       return;
                   }
                   showLocalChanges(changes_logic::parseStatus(
                       std::string(out.constData(), out.size())));
               });
    }

    void showLocalChanges(const changes_logic::Status &status) {
        panelChanges_ =
            QVector<changes_logic::Change>(status.changes.begin(),
                                           status.changes.end());
        QString branch = status.branch.empty()
                             ? QStringLiteral("(detached)")
                             : QString::fromStdString(status.branch);
        QString text = "⎇ " + branch;
        if (!status.oid.empty())
            text += " @ " + QString::fromStdString(status.oid).left(8);
        if (!status.upstream.empty() &&
            (status.ahead > 0 || status.behind > 0))
            text += QString("（↑%1 ↓%2）").arg(status.ahead).arg(status.behind);
        text += QString(" · %1 个变更").arg(panelChanges_.size());
        changesBranch_->setText(text);

        // Preserve the selected file across refreshes when possible.
        QString selectedPath;
        QModelIndex current = changesList_->currentIndex();
        if (current.isValid())
            selectedPath = current.data(Qt::UserRole).toString();
        {
            QSignalBlocker blocker(changesList_->selectionModel());
            changesModel_->clear();
            for (const auto &change : panelChanges_) {
                QString badge =
                    QString::fromStdString(changes_logic::badge(change));
                QString path = QString::fromStdString(change.path);
                auto *item = new QStandardItem(badge + "  " + path);
                item->setData(path, Qt::UserRole);
                item->setToolTip(
                    QString::fromStdString(changes_logic::label(change)) +
                    (change.origPath.empty()
                         ? QString()
                         : "\n原路径：" +
                               QString::fromStdString(change.origPath)));
                QColor color = change.untracked()   ? QColor(0x8a, 0x8d, 0x99)
                               : change.conflicted() ? QColor(0xd3, 0x2f, 0x2f)
                               : change.index != '.' && change.worktree == '.'
                                   ? QColor(0x0a, 0x7d, 0x42)
                                   : QColor(0xe0, 0x7b, 0x00);
                item->setForeground(color);
                changesModel_->appendRow(item);
            }
            if (changesModel_->rowCount() == 0) {
                auto *item = new QStandardItem("工作区干净，无变更");
                item->setEnabled(false);
                changesModel_->appendRow(item);
            }
        }
        changesStack_->setCurrentIndex(0);
        int row = -1;
        for (int i = 0; i < panelChanges_.size(); ++i)
            if (QString::fromStdString(panelChanges_[i].path) == selectedPath)
                row = i;
        if (row < 0 && !panelChanges_.isEmpty()) row = 0;
        if (row >= 0)
            changesList_->setCurrentIndex(changesModel_->index(row, 0));
        else
            diffView_->clear();
    }

    void onChangeSelected(const QModelIndex &idx) {
        if (!idx.isValid() || idx.row() >= panelChanges_.size()) return;
        const changes_logic::Change change = panelChanges_[idx.row()];
        int gen = ++diffGen_;
        QString cwd = panelCwd_;
        QString path = QString::fromStdString(change.path);
        diffView_->setPlainText("加载 diff…");
        QStringList args;
        if (change.untracked()) {
            // No index entry to diff against: compare with /dev/null
            // (git special-cases it on Windows too). Exit code 1
            // simply means "differences found".
            args = {"-c", "core.quotepath=false", "diff", "--no-index",
                    "--", "/dev/null", path};
        } else {
            args = {"-c", "core.quotepath=false", "diff", "HEAD", "--",
                    path};
            if (!change.origPath.empty())
                args.append(QString::fromStdString(change.origPath));
        }
        runGit(cwd, args,
               [this, gen](int exitCode, const QByteArray &out,
                           const QByteArray &err) {
                   if (gen != diffGen_) return;
                   if (exitCode != 0 && exitCode != 1) {
                       diffView_->setPlainText(
                           exitCode == -1
                               ? "未找到 git。"
                               : "git diff 失败：\n" +
                                     QString::fromUtf8(err).trimmed());
                       return;
                   }
                   const int kCap = 512 * 1024;
                   QByteArray text = out.left(kCap);
                   QString shown = QString::fromUtf8(text);
                   if (out.size() > kCap)
                       shown += "\n…（diff 过大，已截断显示前 512 KB）";
                   if (shown.trimmed().isEmpty())
                       shown = "（无 diff：文件内容与 HEAD 一致，或仅模式变更）";
                   diffView_->setPlainText(shown);
                   diffView_->moveCursor(QTextCursor::Start);
               });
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
        if (!layoutRestored_) return; // startup: don't clobber tabs
        QSettings settings;
        settings.setValue("tabs/layout", tabsLayoutJson());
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
    void openSettings(int page = 0) {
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
        QStringList categories = {"外观", "终端", "通知", "连接",
                                  "Agents", "终端类型", "账户", "关于"};
        if (updateAvailable_) categories[7] += " ●"; // update badge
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
        termFamily->setCurrentFont(QFont(settings.value("font/termFamily", termFont_.family()).toString()));
        auto *termSize = new QSpinBox(termPage);
        termSize->setRange(8, 28);
        termSize->setValue(settings.value("font/termSize", termFont_.pointSize()).toInt());
        tForm->addRow("终端字体", termFamily);
        tForm->addRow("终端字号", termSize);
        // Auto-copy on selection release (instant save).
        auto *autoCopyCheck = new QCheckBox(
            "选中文本后自动复制", termPage);
        autoCopyCheck->setChecked(autoCopy_);
        connect(autoCopyCheck, &QCheckBox::toggled, this, [this](bool on) {
            autoCopy_ = on;
            for (auto *tab : tabPages_)
                for (auto *pane : tab->panes)
                    pane->term->setAutoCopy(on);
            QSettings s;
            s.setValue("terminal/autoCopy", on);
            s.sync();
        });
        tForm->addRow(autoCopyCheck);
        auto *termNote = new QLabel("终端配色跟随浅色主题（Rosé Pine Dawn）。选择：拖动/双击选词/三击选行（鼠标上报时按住 Shift）；复制 Ctrl+Shift+C，粘贴 Ctrl+Shift+V，查找 Ctrl+F，Ctrl+点击打开链接。命令面板 Ctrl+Shift+P，切换节点 Ctrl+Shift+H，Ctrl+1…9 跳标签；全部快捷键见「关于」页。除保留键外，普通 Ctrl+字母（如 Ctrl+C 中断）原样发送到终端。", termPage);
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
        connect(testNotify, &QPushButton::clicked, this,
                [this] { sendTestNotification(); });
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
        // 关于 (version + the full shortcut list)
        auto *about = new QWidget(pages);
        auto *aboutLayout = new QVBoxLayout(about);
        aboutLayout->setContentsMargins(20, 16, 20, 16);
        aboutLayout->addWidget(new QLabel(
            QString("RunnerQt v%1\ncore %1 · abi %2\nQt 客户端，协议经 hub 中继连接各节点 Runner。")
                .arg(rq_core_version()).arg(rq_abi_version()), about));
        // 更新：自动检查开关（即时保存）+ 手动检查 + 状态/下载。
        auto *updateTitle = new QLabel("更新", about);
        QFont updateFont = updateTitle->font();
        updateFont.setBold(true);
        updateTitle->setFont(updateFont);
        aboutLayout->addWidget(updateTitle);
        auto *autoCheck = new QCheckBox(
            "启动时自动检查更新（每天最多一次）", about);
        autoCheck->setChecked(
            settings.value("update/autoCheck", true).toBool());
        connect(autoCheck, &QCheckBox::toggled, this, [](bool on) {
            QSettings s;
            s.setValue("update/autoCheck", on);
            s.sync();
        });
        aboutLayout->addWidget(autoCheck);
        auto *updateRow = new QHBoxLayout;
        settingsCheckBtn_ = new QPushButton("检查更新", about);
        connect(settingsCheckBtn_, &QPushButton::clicked, this,
                [this] { checkForUpdates(true); });
        updateRow->addWidget(settingsCheckBtn_);
        settingsDownloadBtn_ = new QPushButton(about);
        connect(settingsDownloadBtn_, &QPushButton::clicked, this,
                [this, &dialog] {
            // Close Settings first (saving font edits via accept),
            // then download with its own progress dialog.
            settingsDownloadRequested_ = true;
            dialog.accept();
        });
        updateRow->addWidget(settingsDownloadBtn_);
        settingsNotesBtn_ = new QPushButton("发行说明", about);
        connect(settingsNotesBtn_, &QPushButton::clicked, this, [this] {
            if (!update_.notesUrl.isEmpty())
                QDesktopServices::openUrl(QUrl(update_.notesUrl));
        });
        updateRow->addWidget(settingsNotesBtn_);
        updateRow->addStretch();
        aboutLayout->addLayout(updateRow);
        settingsUpdateStatus_ = new QLabel(about);
        settingsUpdateStatus_->setWordWrap(true);
        qint64 lastCheck = settings.value("update/lastCheck", 0).toLongLong();
        settingsUpdateStatus_->setText(
            updateAvailable_
                ? "发现新版本 v" + update_.version + "（当前 v" +
                      currentVersion() + "）"
                : lastCheck > 0
                      ? "上次检查：" +
                            QDateTime::fromSecsSinceEpoch(lastCheck)
                                .toString("yyyy-MM-dd HH:mm")
                      : "尚未检查过更新");
        aboutLayout->addWidget(settingsUpdateStatus_);
        auto *updateNote = new QLabel(
            "下载经 ghfast 镜像（失败自动直连 GitHub），SHA-256 校验"
            "通过后才询问是否重启更新，不会静默安装；旧版保留为 "
            "runner-qt.exe.old-v<版本>，可手动改名回滚。", about);
        updateNote->setWordWrap(true);
        aboutLayout->addWidget(updateNote);
        refreshUpdateUi();
        auto *shortcutTitle = new QLabel("快捷键", about);
        QFont shortcutFont = shortcutTitle->font();
        shortcutFont.setBold(true);
        shortcutTitle->setFont(shortcutFont);
        aboutLayout->addWidget(shortcutTitle);
        const QVector<QPair<QString, QString>> shortcuts = {
            {"Ctrl+Shift+P", "命令面板（模糊搜索全部会话与操作）"},
            {"Ctrl+Shift+H", "切换节点（本机 → 在线已配对 → 在线未配对 → 离线）"},
            {"Ctrl+1…9", "跳到第 1…9 个标签（按标签顺序，9 是第九个）"},
            {"Ctrl+Tab / Ctrl+Shift+Tab", "下一个 / 上一个标签"},
            {"Ctrl+W", "关闭当前标签（仅分离，不结束会话）"},
            {"Ctrl+Shift+\\", "向右分屏（选择会话）"},
            {"Ctrl+Shift+-", "向下分屏（选择会话）"},
            {"Ctrl+Shift+W", "关闭当前分屏（仅分离）"},
            {"Ctrl+Shift+[ / Ctrl+Shift+]", "上一个 / 下一个分屏焦点"},
            {"Ctrl+B", "显示 / 隐藏左栏"},
            {"Ctrl+Shift+B", "显示 / 隐藏右栏"},
            {"Ctrl+,", "设置"},
            {"Ctrl+F", "终端查找（查找框内再按全选；Enter / Shift+Enter 上 / 下一个匹配；Esc 关闭）"},
            {"Ctrl+Shift+C / Ctrl+Shift+V", "终端复制 / 粘贴"},
            {"Ctrl+Shift+A", "终端全选"},
            {"Shift+PageUp / Shift+PageDown", "终端本地滚动回溯"},
            {"Ctrl+点击", "打开终端中的链接"},
            {"↑ / ↓ 或 Ctrl+N / Ctrl+P", "命令面板 / 节点切换中移动选择"},
            {"Enter / Esc", "命令面板 / 节点切换中确认 / 关闭；侧栏 Enter 打开选中会话"},
            {"中键点击标签", "关闭该标签（仅分离）"},
        };
        auto *shortcutTable = new QTableWidget(
            int(shortcuts.size()), 2, about);
        shortcutTable->setHorizontalHeaderLabels({"快捷键", "功能"});
        shortcutTable->horizontalHeader()->setSectionResizeMode(
            0, QHeaderView::ResizeToContents);
        shortcutTable->horizontalHeader()->setSectionResizeMode(
            1, QHeaderView::Stretch);
        shortcutTable->verticalHeader()->hide();
        shortcutTable->verticalHeader()->setDefaultSectionSize(26);
        shortcutTable->setEditTriggers(
            QAbstractItemView::NoEditTriggers);
        shortcutTable->setSelectionMode(QAbstractItemView::NoSelection);
        shortcutTable->setFocusPolicy(Qt::NoFocus);
        for (int r = 0; r < shortcuts.size(); ++r) {
            shortcutTable->setItem(
                r, 0, new QTableWidgetItem(shortcuts[r].first));
            shortcutTable->setItem(
                r, 1, new QTableWidgetItem(shortcuts[r].second));
        }
        aboutLayout->addWidget(shortcutTable, 1);
        auto *shortcutNote = new QLabel(
            "除上表保留键外，普通 Ctrl+字母（如 Ctrl+C 中断、Ctrl+D、"
            "Ctrl+L、Ctrl+P 历史）原样发送到终端。在可编辑文本框"
            "（查找框、设置输入框等）中，Ctrl+W、Ctrl+1…9 等编辑相关"
            "保留键不拦截；Ctrl+Shift+P / H、Ctrl+B、Ctrl+, 仍生效。"
            "设置等模态对话框打开时，主窗口快捷键不生效。", about);
        shortcutNote->setWordWrap(true);
        aboutLayout->addWidget(shortcutNote);
        pages->addWidget(about);

        int startPage = qBound(0, page, int(categories.size()) - 1);
        navGroup->button(startPage)->setChecked(true);
        pages->setCurrentIndex(startPage);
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
        settingsUpdateStatus_ = nullptr;
        settingsCheckBtn_ = nullptr;
        settingsDownloadBtn_ = nullptr;
        settingsNotesBtn_ = nullptr;
        if (dialogResult != QDialog::Accepted) return;

        QFont uiFont = makeUiFont(uiFamily->currentFont().family(),
                                  uiSize->value());
        QFont termFont(termFamily->currentFont().family(), termSize->value());
        settings.setValue("font/uiFamily", uiFont.family());
        settings.setValue("font/uiSize", uiFont.pointSize());
        settings.setValue("font/termFamily", termFont.family());
        settings.setValue("font/termSize", termFont.pointSize());
        QApplication::setFont(uiFont);
        applyTerminalFont(termFont);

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
        if (SessionPane *pane = focusedPane()) pane->term->setFocus();
        if (settingsDownloadRequested_) {
            settingsDownloadRequested_ = false;
            downloadUpdate();
        }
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
        // Update/prune/attach this host's panes (restored tabs
        // validate here; archived sessions lose their pane).
        syncPanesWithOverview(host, chats);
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
    // (stable). Sessions flat under node, status priority order.
    // The model diffs; no full rebuild on refresh/status ticks.
    void syncSidebar() {
        QVector<SidebarNode> nodes;
        for (const QJsonObject &host : orderedHosts()) {
            SidebarNode node;
            node.id = host["id"].toString();
            node.name = host["name"].toString();
            node.online = host["online"].toBool();
            node.isSelf = host["self"].toBool() || node.id == selfId_;
            node.paired = pairedIds_.contains(node.id);
            node.route = hostRoutes_.value(node.id);
            node.routeEndpoint = hostRouteEndpoints_.value(node.id);
            node.sessions = sessionsOf(node.id);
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
                        {"cols", newSessionCols()}, {"rows", newSessionRows()}};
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
                     {"cols", newSessionCols()}, {"rows", newSessionRows()}});
    }

    void maybeSendPendingShellCommand(SessionPane *pane) {
        if (pendingShellCommand_.isEmpty() || !pane) return;
        if (!pendingShellSession_.isEmpty() &&
            pendingShellSession_ != pane->session) return;
        QString command = pendingShellCommand_;
        pendingShellCommand_.clear();
        pendingShellSession_.clear();
        QString host = pane->host, session = pane->session;
        QTimer::singleShot(300, this, [host, session, command] {
            QByteArray data = (command + "\r").toUtf8();
            sendCommand({{"cmd", "input"}, {"host", host},
                         {"session", session},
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

    // ---- session tabs & split view ----
    // Each tab holds one pane, or two in a splitter. All panes stay
    // attached (background tabs keep receiving output); closing a
    // tab/pane only detaches. Layout persists in QSettings
    // (tabs/layout) and restores on startup; panes whose session
    // vanished are pruned when their host's overview arrives.
    // Shortcuts (Ctrl+Tab cycle, Ctrl+W close tab, split right/
    // down with a session chooser, Ctrl+Shift+W
    // close pane, Ctrl+Shift+[ / ] pane focus, Ctrl+1..9 jump)
    // are dispatched in handleShortcut above.
    // ---- command palette, host switcher, reserved shortcuts ----
    // Ctrl+Shift+P: fuzzy palette over every session (all nodes)
    // plus actions. Ctrl+Shift+H: host switcher in sidebar node
    // order （本机 -> 在线已配对 -> 在线未配对 -> 离线）. Ctrl+1..9
    // jumps to the tab with that 1-based index.
    //
    // Reserved keys are dispatched here from the application
    // event filter, before the focus widget sees them, so the
    // terminal cannot swallow them; every non-reserved key
    // (plain Ctrl+letter included: Ctrl+C/D/L/P, Ctrl+[, ...)
    // passes through untouched and reaches the terminal encoder.
    // Reserved set: Ctrl+Shift+P/H, Ctrl+B, Ctrl+Shift+B, Ctrl+,,
    // Ctrl+Tab / Ctrl+Shift+Tab, Ctrl+W, Ctrl+Shift+W,
    // Ctrl+Shift+\ / - / [ / ], Ctrl+F, Ctrl+1..9. In an editable
    // text field only the global ones (palette/host/panels/
    // settings) fire, so Ctrl+W in the find bar still edits text;
    // a modal dialog (Settings, PIN, ...) disables them all.
    // The full list is documented in Settings -> 关于.
    QVector<QJsonObject> orderedHosts() {
        QVector<QJsonObject> ordered;
        for (const auto &v : hosts_) ordered.append(v.toObject());
        auto rank = [this](const QJsonObject &h) {
            return palette_logic::nodeRank(hostIsSelf(h),
                                           h["online"].toBool(),
                                           pairedIds_.contains(
                                               h["id"].toString()));
        };
        std::stable_sort(ordered.begin(), ordered.end(),
                         [&](const QJsonObject &a, const QJsonObject &b) {
                             return rank(a) < rank(b);
                         });
        return ordered;
    }
    bool hostIsSelf(const QJsonObject &host) const {
        return host["self"].toBool() ||
               host["id"].toString() == selfId_;
    }
    // Sessions of one node in sidebar order: overall status
    // priority (needsYou/unread, working/starting, idle, error,
    // stopped last), agents before terminals and title only as
    // tie-breaks inside one status group, so refreshes don't
    // reshuffle rows whose status didn't change. The sidebar
    // model diffs incrementally (moveRows), preserving expansion,
    // selection and scroll.
    QVector<ChatInfo> sessionsOf(const QString &host) {
        QVector<ChatInfo> chats = chatsByHost_.value(host);
        std::stable_sort(chats.begin(), chats.end(),
                         [](const ChatInfo &a, const ChatInfo &b) {
            int ra = session_sort_logic::statusRank(
                a.status.toStdString(), a.unread);
            int rb = session_sort_logic::statusRank(
                b.status.toStdString(), b.unread);
            if (ra != rb) return ra < rb;
            if (a.isShell() != b.isShell()) return !a.isShell();
            int byTitle = QString::compare(a.title, b.title,
                                           Qt::CaseInsensitive);
            if (byTitle != 0) return byTitle < 0;
            return a.session < b.session;
        });
        return chats;
    }
    static QString statusLabel(const QString &status, bool unread) {
        QString label = status == "working" ? "工作中"
                        : status == "starting" ? "启动中"
                        : status == "needsYou" ? "需要决定"
                        : status == "error" ? "出错"
                        : status == "stopped" ? "已停止"
                                              : "空闲";
        return unread ? label + " · 未读" : label;
    }

    enum Shortcut {
        ShortcutNone = 0,
        ShortcutPalette,
        ShortcutHost,
        ShortcutToggleLeft,
        ShortcutToggleRight,
        ShortcutSettings,
        ShortcutNextTab,
        ShortcutPrevTab,
        ShortcutCloseTab,
        ShortcutClosePane,
        ShortcutSplitRight,
        ShortcutSplitDown,
        ShortcutPrevPane,
        ShortcutNextPane,
        ShortcutFind,
        ShortcutJumpTab = 100, // + digit 1..9
    };
    Shortcut classifyShortcut(QKeyEvent *key) const {
        Qt::KeyboardModifiers mods = key->modifiers();
        if (!(mods & Qt::ControlModifier)) return ShortcutNone;
        // AltGr arrives as Ctrl+Alt on Windows: never steal it.
        if (mods & (Qt::AltModifier | Qt::MetaModifier))
            return ShortcutNone;
        bool shift = mods & Qt::ShiftModifier;
        switch (key->key()) {
        case Qt::Key_P: return shift ? ShortcutPalette : ShortcutNone;
        case Qt::Key_H: return shift ? ShortcutHost : ShortcutNone;
        case Qt::Key_B:
            return shift ? ShortcutToggleRight : ShortcutToggleLeft;
        case Qt::Key_Comma: return shift ? ShortcutNone : ShortcutSettings;
        case Qt::Key_Tab: return shift ? ShortcutPrevTab : ShortcutNextTab;
        case Qt::Key_Backtab: return ShortcutPrevTab;
        case Qt::Key_W: return shift ? ShortcutClosePane : ShortcutCloseTab;
        case Qt::Key_Backslash:
            return shift ? ShortcutSplitRight : ShortcutNone;
        case Qt::Key_Minus: return shift ? ShortcutSplitDown : ShortcutNone;
        case Qt::Key_BracketLeft:
            return shift ? ShortcutPrevPane : ShortcutNone;
        case Qt::Key_BracketRight:
            return shift ? ShortcutNextPane : ShortcutNone;
        case Qt::Key_F: return shift ? ShortcutNone : ShortcutFind;
        default:
            if (!shift && key->key() >= Qt::Key_1 &&
                key->key() <= Qt::Key_9)
                return Shortcut(ShortcutJumpTab +
                                (key->key() - Qt::Key_1) + 1);
            return ShortcutNone;
        }
    }
    bool focusInEditableText() {
        QWidget *focus = QApplication::focusWidget();
        if (auto *edit = qobject_cast<QLineEdit *>(focus))
            return !edit->isReadOnly();
        if (auto *edit = qobject_cast<QPlainTextEdit *>(focus))
            return !edit->isReadOnly();
        if (auto *edit = qobject_cast<QTextEdit *>(focus))
            return !edit->isReadOnly();
        return false;
    }
    // True when the key was a reserved shortcut and is consumed.
    bool handleShortcut(QKeyEvent *key) {
        Shortcut shortcut = classifyShortcut(key);
        if (shortcut == ShortcutNone) return false;
        if (shortcut == ShortcutPalette || shortcut == ShortcutHost) {
            if (QApplication::activeModalWidget()) return false;
            if (!overlay_ && !isVisible()) return false;
            if (key->type() == QEvent::KeyRelease ||
                key->isAutoRepeat())
                return true;
            toggleOverlay(shortcut == ShortcutPalette ? "palette"
                                                      : "host");
            return true;
        }
        if (overlay_) return false; // keys belong to the overlay input
        if (QApplication::activeModalWidget() || !isVisible())
            return false;
        bool global = shortcut == ShortcutToggleLeft ||
                      shortcut == ShortcutToggleRight ||
                      shortcut == ShortcutSettings;
        if (!global && focusInEditableText()) return false;
        // Reserved keys never reach the terminal, press or release
        // (the release would otherwise hit the Kitty encoder).
        if (key->type() == QEvent::KeyRelease) return true;
        switch (shortcut) {
        case ShortcutToggleLeft:
            if (toggleLeft_) toggleLeft_->toggle();
            break;
        case ShortcutToggleRight:
            if (toggleRight_) toggleRight_->toggle();
            break;
        case ShortcutSettings:
            if (!key->isAutoRepeat()) openSettings();
            break;
        case ShortcutNextTab: cycleTab(1); break;
        case ShortcutPrevTab: cycleTab(-1); break;
        case ShortcutCloseTab:
            if (tabs_->currentIndex() >= 0)
                closeTab(tabs_->currentIndex());
            break;
        case ShortcutClosePane:
            if (SessionPane *pane = focusedPane()) closePane(pane);
            break;
        case ShortcutSplitRight:
            splitCurrentWithChooser(Qt::Horizontal);
            break;
        case ShortcutSplitDown:
            splitCurrentWithChooser(Qt::Vertical);
            break;
        case ShortcutPrevPane: cyclePane(-1); break;
        case ShortcutNextPane: cyclePane(1); break;
        case ShortcutFind:
            if (SessionPane *pane = focusedPane()) {
                pane->term->setFocus();
                pane->term->openFind();
            }
            break;
        default: { // Ctrl+1..9: jump by tab index
            int digit = int(shortcut) - ShortcutJumpTab;
            int index = palette_logic::jumpTabIndex(
                digit, int(tabPages_.size()));
            if (index >= 0)
                tabs_->setCurrentIndex(index);
            else
                showToast(QString("无第 %1 个标签").arg(digit));
            break;
        }
        }
        return true;
    }

    void toggleOverlay(const QString &kind) {
        if (overlay_ && overlayKind_ == kind) {
            closeOverlay(true);
            return;
        }
        showOverlay(kind);
    }
    // Frameless square popup under the titlebar, keyboard-first:
    // type to fuzzy-filter, arrows/Ctrl+N/P move, Enter runs,
    // Esc closes, click-outside closes (Qt::Popup).
    void showOverlay(const QString &kind) {
        QWidget *returnFocus = overlay_ ? overlayReturnFocus_
                                        : QApplication::focusWidget();
        if (overlay_) closeOverlay(false);
        overlayKind_ = kind;
        overlayReturnFocus_ = returnFocus;
        overlayComposing_ = false;
        overlayItems_ = kind == "host" ? buildHostItems()
                                       : buildPaletteItems();
        auto *frame = new QFrame(this, Qt::Popup |
                                           Qt::FramelessWindowHint);
        overlay_ = frame;
        frame->setObjectName("paletteOverlay");
        frame->setAttribute(Qt::WA_DeleteOnClose);
        frame->setFocusPolicy(Qt::NoFocus);
        auto *layout = new QVBoxLayout(frame);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->setSpacing(0);
        overlayEdit_ = new QLineEdit(frame);
        overlayEdit_->setObjectName("paletteEdit");
        overlayEdit_->setPlaceholderText(
            kind == "host" ? "切换节点（输入过滤）…"
                           : "搜索会话或操作…");
        overlayEdit_->setClearButtonEnabled(true);
        layout->addWidget(overlayEdit_);
        overlayModel_ = new QStandardItemModel(frame);
        overlayList_ = new QListView(frame);
        overlayList_->setObjectName("paletteList");
        overlayList_->setModel(overlayModel_);
        overlayList_->setItemDelegate(new PaletteDelegate(overlayList_));
        overlayList_->setFocusPolicy(Qt::NoFocus);
        overlayList_->setMouseTracking(true);
        overlayList_->setUniformItemSizes(true);
        overlayList_->setSelectionMode(
            QAbstractItemView::SingleSelection);
        overlayList_->setHorizontalScrollBarPolicy(
            Qt::ScrollBarAlwaysOff);
        layout->addWidget(overlayList_);
        overlayFooter_ = new QLabel(frame);
        overlayFooter_->setObjectName("paletteFooter");
        layout->addWidget(overlayFooter_);
        connect(overlayEdit_, &QLineEdit::textChanged, this,
                [this](const QString &text) { refreshOverlay(text); });
        connect(overlayList_, &QListView::clicked, this,
                [this](const QModelIndex &idx) {
                    executeOverlayItem(idx);
                });
        connect(overlayList_, &QAbstractItemView::entered, this,
                [this](const QModelIndex &idx) {
                    overlayList_->setCurrentIndex(idx);
                });
        connect(frame, &QObject::destroyed, this, [this, frame] {
            if (overlay_ != frame) return;
            overlay_ = nullptr;
            overlayEdit_ = nullptr;
            overlayList_ = nullptr;
            overlayModel_ = nullptr;
            overlayFooter_ = nullptr;
            overlayKind_.clear();
            overlayReturnFocus_ = nullptr;
            // Click-outside close: do not strand keyboard focus.
            QTimer::singleShot(0, this, [this] {
                if (overlay_ || QApplication::activeModalWidget())
                    return;
                QWidget *focus = QApplication::focusWidget();
                if ((!focus || focus == this) && focusedPane())
                    focusedPane()->term->setFocus();
            });
        });
        // No per-widget event filter on the input: the application
        // filter already sees its keys (a second filter on the
        // same object would double-handle them).
        refreshOverlay(QString());
        int width = qBound(360, kind == "host" ? 520 : 640,
                           qMax(360, this->width() - 48));
        frame->resize(width, overlayHeight());
        frame->move(mapToGlobal(
            QPoint((this->width() - width) / 2, 56)));
        frame->show();
        overlayEdit_->setFocus();
    }
    int overlayHeight() {
        int maxRows = qBound(1, (height() - 140) / 44, 8);
        int rows = overlayModel_
                       ? qMin(overlayModel_->rowCount(), maxRows)
                       : 0;
        int edit = overlayEdit_ ? overlayEdit_->sizeHint().height() : 40;
        int footer = overlayFooter_
                         ? overlayFooter_->sizeHint().height()
                         : 24;
        return edit + rows * 44 + footer + 2;
    }
    void refreshOverlay(const QString &query) {
        if (!overlayModel_ || !overlayList_) return;
        QString q = query.trimmed();
        QVector<QPair<int, int>> scored; // score, overlayItems_ index
        for (int i = 0; i < overlayItems_.size(); ++i) {
            const PaletteItem &item = overlayItems_[i];
            if (q.isEmpty()) {
                scored.append({0, i});
                continue;
            }
            int title = palette_logic::fuzzyScore(
                q.toStdString(), item.title.toStdString());
            int search = palette_logic::fuzzyScore(
                q.toStdString(), item.search.toStdString());
            if (title < 0 && search < 0) continue;
            int score = search;
            if (title >= 0) score = qMax(score, title + 30);
            scored.append({score, i});
        }
        if (!q.isEmpty())
            std::stable_sort(scored.begin(), scored.end(),
                             [](const QPair<int, int> &a,
                                const QPair<int, int> &b) {
                                 return a.first > b.first;
                             });
        overlayModel_->clear();
        for (const auto &entry : scored) {
            const PaletteItem &item = overlayItems_[entry.second];
            auto *row = new QStandardItem(item.icon, item.title);
            row->setData(item.subtitle, kPaletteSubtitleRole);
            row->setData(item.hint, kPaletteHintRole);
            row->setData(entry.second, kPaletteIndexRole);
            row->setEditable(false);
            overlayModel_->appendRow(row);
        }
        if (overlayModel_->rowCount() == 0) {
            auto *row = new QStandardItem("无匹配项");
            row->setData(overlayKind_ == "host"
                             ? "没有匹配的节点"
                             : "没有匹配的会话或操作，换个关键词试试",
                         kPaletteSubtitleRole);
            row->setData(-1, kPaletteIndexRole);
            row->setEnabled(false);
            row->setEditable(false);
            overlayModel_->appendRow(row);
        }
        overlayList_->setCurrentIndex(overlayModel_->index(0, 0));
        if (overlayFooter_)
            overlayFooter_->setText(
                QString("%1 项 · ↑↓ / Ctrl+N/P 选择 · Enter %2 · Esc 关闭")
                    .arg(scored.size())
                    .arg(overlayKind_ == "host" ? "切换" : "执行"));
        if (overlay_ && overlay_->isVisible())
            overlay_->resize(overlay_->width(), overlayHeight());
    }
    bool handleOverlayKey(QKeyEvent *key) {
        if (!overlay_ || !overlayList_ || !overlayModel_) return false;
        // IME composition owns Enter/Esc/arrows (candidate pick).
        if (overlayComposing_) return false;
        Qt::KeyboardModifiers mods = key->modifiers();
        bool ctrl = mods & Qt::ControlModifier;
        int count = overlayModel_->rowCount();
        auto move = [this, count](int delta) {
            if (count <= 0) return;
            int cur = overlayList_->currentIndex().row();
            int next = cur < 0 ? 0 : (cur + delta) % count;
            if (next < 0) next += count;
            QModelIndex idx = overlayModel_->index(next, 0);
            overlayList_->setCurrentIndex(idx);
            overlayList_->scrollTo(idx);
        };
        switch (key->key()) {
        case Qt::Key_Escape:
            closeOverlay(true);
            return true;
        case Qt::Key_Return:
        case Qt::Key_Enter:
            executeOverlayItem(overlayList_->currentIndex());
            return true;
        case Qt::Key_Down: move(1); return true;
        case Qt::Key_Up: move(-1); return true;
        case Qt::Key_PageDown: move(8); return true;
        case Qt::Key_PageUp: move(-8); return true;
        case Qt::Key_Home:
            if (overlayEdit_ && overlayEdit_->text().isEmpty()) {
                move(-count);
                return true;
            }
            return false; // cursor to start of the query
        case Qt::Key_End:
            if (overlayEdit_ && overlayEdit_->text().isEmpty()) {
                move(count - 1);
                return true;
            }
            return false;
        case Qt::Key_N:
            if (ctrl) { move(1); return true; }
            return false;
        case Qt::Key_P:
            // Plain Ctrl+P moves up; Ctrl+Shift+P toggles the
            // overlay (handled by handleShortcut).
            if (ctrl && !(mods & Qt::ShiftModifier)) {
                move(-1);
                return true;
            }
            return false;
        case Qt::Key_U:
            if (ctrl && overlayEdit_) {
                overlayEdit_->clear();
                return true;
            }
            return false;
        default:
            return false;
        }
    }
    void closeOverlay(bool restoreFocus) {
        if (!overlay_) return;
        QFrame *frame = overlay_;
        QWidget *returnFocus = overlayReturnFocus_;
        // Clear first so the destroyed handler does not treat
        // this as a click-outside close.
        overlay_ = nullptr;
        overlayEdit_ = nullptr;
        overlayList_ = nullptr;
        overlayModel_ = nullptr;
        overlayFooter_ = nullptr;
        overlayKind_.clear();
        overlayReturnFocus_ = nullptr;
        frame->close();
        if (restoreFocus) {
            if (returnFocus && returnFocus->isVisible())
                returnFocus->setFocus();
            else if (SessionPane *pane = focusedPane())
                pane->term->setFocus();
        }
    }
    void executeOverlayItem(const QModelIndex &idx) {
        if (!idx.isValid() || !overlayModel_) return;
        int itemIndex = idx.data(kPaletteIndexRole).toInt();
        if (itemIndex < 0 || itemIndex >= overlayItems_.size()) return;
        PaletteItem item = overlayItems_[itemIndex];
        closeOverlay(false);
        // Run after the popup is gone: actions may open a modal
        // dialog (Settings), a menu (split chooser) or the other
        // overlay (switch node).
        QTimer::singleShot(0, this, [this, item] {
            if (item.run) item.run();
            if (!overlay_ && !QApplication::activeModalWidget()) {
                QWidget *focus = QApplication::focusWidget();
                if ((!focus || focus == this) && focusedPane())
                    focusedPane()->term->setFocus();
            }
        });
    }

    QVector<PaletteItem> buildHostItems() {
        QVector<PaletteItem> items;
        for (const QJsonObject &host : orderedHosts()) {
            QString id = host["id"].toString();
            QString name = host["name"].toString();
            bool self = hostIsSelf(host);
            bool online = host["online"].toBool();
            QStringList parts;
            if (self) {
                parts << "本机" << "不作为主机，无会话列表";
            } else {
                parts << (online ? "在线" : "离线")
                      << (pairedIds_.contains(id) ? "已配对" : "未配对");
                QString route = routeShortLabel(hostRoutes_.value(id));
                if (!route.isEmpty()) parts << route;
                parts << QString("%1 个会话")
                             .arg(sessionsOf(id).size());
            }
            PaletteItem item;
            item.title = self ? name + "（本机）" : name;
            item.subtitle = parts.join(" · ");
            item.hint = currentHost_ == id ? "当前" : "";
            item.icon = QIcon(tintedPixmap(
                self ? "laptop.svg" : "server.svg",
                self ? QColor(0x00, 0xa6, 0x6a)
                     : online ? QColor(0x1c, 0x1d, 0x22)
                              : QColor(0xc3, 0xc6, 0xcf)));
            item.search = item.title + " " + item.subtitle +
                          " host node switch 切换节点";
            item.run = [this, id] { selectNode(id); };
            items.append(item);
        }
        if (items.isEmpty()) {
            PaletteItem item;
            item.title = "暂无节点";
            item.subtitle = "节点列表尚未到达，稍后再试";
            item.search = item.title;
            item.run = [this] { showToast("暂无节点"); };
            items.append(item);
        }
        return items;
    }

    // Enter in the host switcher: expand the node in the sidebar
    // and focus its active/open session, else the session most
    // needing attention (palette_logic::pickSessionIndex). The
    // sidebar is only forced open when there is no session to
    // focus (offline / unpaired / empty / this machine), so
    // switching works with the sidebar hidden.
    void selectNode(const QString &host) {
        QModelIndex nodeIdx = sidebarModel_->indexForNode(host);
        if (nodeIdx.isValid()) tree_->expand(nodeIdx);
        auto revealSidebar = [this] {
            if (!tree_->isHidden()) return;
            if (toggleLeft_ && !toggleLeft_->isChecked())
                toggleLeft_->setChecked(true);
            else
                setPanelVisible(tree_, true);
        };
        auto selectRow = [this](const QModelIndex &idx) {
            if (!idx.isValid()) return;
            tree_->setCurrentIndex(idx);
            if (!tree_->isHidden()) tree_->scrollTo(idx);
        };
        QString name = hostNames_.value(host);
        if (host == selfId_) {
            revealSidebar();
            selectRow(nodeIdx);
            showToast("本机不作为主机，无会话列表");
            return;
        }
        if (!hostOnline_.value(host)) {
            revealSidebar();
            selectRow(nodeIdx);
            showToast("节点离线：" + name);
            return;
        }
        if (hostStates_.value(host) != "connected") {
            revealSidebar();
            selectRow(nodeIdx);
            ensureConnected(host); // connect / PIN pairing flow
            return;
        }
        QVector<ChatInfo> sessions = sessionsOf(host);
        if (sessions.isEmpty()) {
            revealSidebar();
            selectRow(nodeIdx);
            showToast(name + " 暂无会话，可用节点行 + 新建");
            return;
        }
        SessionPane *pane = nullptr;
        if (currentHost_ == host)
            pane = paneFor(host, currentSession_);
        if (!pane)
            for (auto *tab : tabPages_) {
                for (auto *p : tab->panes)
                    if (p->host == host) { pane = p; break; }
                if (pane) break;
            }
        if (pane) {
            focusPane(pane, true);
            selectRow(sidebarModel_->indexForSession(host,
                                                     pane->session));
            return;
        }
        std::vector<palette_logic::SessionState> states;
        for (const auto &chat : sessions)
            states.push_back({chat.status.toStdString(), chat.unread});
        int pick = palette_logic::pickSessionIndex(states);
        if (pick < 0) pick = 0;
        openChat(sessions[pick]);
        selectRow(sidebarModel_->indexForSession(
            host, sessions[pick].session));
    }

    QVector<PaletteItem> buildPaletteItems() {
        QVector<PaletteItem> items;
        // Sessions first (all nodes, sidebar order), then actions.
        for (const QJsonObject &host : orderedHosts()) {
            QString hostId = host["id"].toString();
            QString hostName = host["name"].toString();
            for (const ChatInfo &chat : sessionsOf(hostId)) {
                PaletteItem item;
                item.title = chat.title;
                QStringList parts{"会话", hostName};
                if (!chat.project.isEmpty()) parts << chat.project;
                if (!chat.cwd.isEmpty()) parts << chat.cwd;
                item.subtitle = parts.join(" · ");
                item.hint = statusLabel(chat.status, chat.unread) +
                            (paneFor(chat.host, chat.session)
                                 ? " · 已打开"
                                 : "");
                item.icon = QIcon(tintedPixmap(
                    chat.isShell() ? "terminal.svg" : "bot.svg",
                    statusColor(chat.status, chat.unread, flashOn_)));
                item.search = item.title + " " + item.subtitle + " " +
                              chat.runtime +
                              " session chat agent terminal 会话";
                item.run = [this, chat] { openChat(chat); };
                items.append(item);
            }
        }
        auto add = [&items](const QString &title,
                            const QString &subtitle,
                            const QString &hint, const QIcon &icon,
                            const QString &keywords,
                            std::function<void()> run) {
            PaletteItem item;
            item.title = title;
            item.subtitle = subtitle;
            item.hint = hint;
            item.icon = icon;
            item.search = title + " " + subtitle + " " + keywords;
            item.run = std::move(run);
            items.append(item);
        };
        QIcon greenBot(tintedPixmap("bot.svg", QColor(0x00, 0xa6, 0x6a)));
        QIcon greenTerm(
            tintedPixmap("terminal.svg", QColor(0x00, 0xa6, 0x6a)));
        add("切换节点…", "操作 · 选择要聚焦的节点", "Ctrl+Shift+H",
            runnerIcon("server.svg"), "switch host node 切换节点",
            [this] { showOverlay("host"); });
        // New agent/terminal per node (same set as the node-row
        // + popup; offline nodes cannot create, so they are out).
        for (const QJsonObject &host : orderedHosts()) {
            QString hostId = host["id"].toString();
            QString hostName = host["name"].toString();
            if (!host["online"].toBool() && !hostIsSelf(host)) continue;
            auto addAgent = [&](const QString &label,
                                std::function<void()> run) {
                add(QString("在 %1 新建 %2 Agent").arg(hostName, label),
                    "操作 · 新建 Agent", "", greenBot,
                    "new agent create 新建 " + hostName, std::move(run));
            };
            addAgent("pi", [this, hostId] {
                createAgent(hostId, "pi", {});
            });
            addAgent("Codex", [this, hostId] {
                createAgent(hostId, "codex", {});
            });
            addAgent("Claude Code", [this, hostId] {
                createAgent(hostId, "claude-code", {});
            });
            for (const CustomAgent &agent : loadCustomAgents())
                addAgent(agent.name + "（自定义）",
                         [this, hostId, agent] {
                             createCustomAgent(hostId, agent);
                         });
            auto addTerminal = [&](const QString &label,
                                   const QString &command) {
                add(QString("在 %1 新建 %2 终端").arg(hostName, label),
                    "操作 · 新建终端", "", greenTerm,
                    "new terminal shell create 新建 " + hostName,
                    [this, hostId, command] {
                        createTerminal(hostId, command);
                    });
            };
            addTerminal("PowerShell", "");
            addTerminal("cmd", "cmd");
            for (const CustomTerminal &term : loadCustomTerminals())
                addTerminal(term.name + "（自定义）",
                            term.command +
                                (term.args.isEmpty()
                                     ? QString()
                                     : " " + term.args));
        }
        // Tabs and splits (only what currently applies).
        if (!tabPages_.isEmpty()) {
            add("向右分屏…", "操作 · 选择会话放入右侧分屏",
                "Ctrl+Shift+\\", runnerIcon("split-right.svg"),
                "split right pane 分屏",
                [this] { splitCurrentWithChooser(Qt::Horizontal); });
            add("向下分屏…", "操作 · 选择会话放入下方分屏",
                "Ctrl+Shift+-", runnerIcon("split-down.svg"),
                "split down pane 分屏",
                [this] { splitCurrentWithChooser(Qt::Vertical); });
            add("关闭当前标签", "操作 · 仅分离，不结束会话", "Ctrl+W",
                QIcon(), "close tab 关闭标签", [this] {
                    if (tabs_->currentIndex() >= 0)
                        closeTab(tabs_->currentIndex());
                });
            if (tabPages_.size() > 1) {
                add("关闭其他标签", "操作 · 仅分离，不结束会话", "",
                    QIcon(), "close other tabs 关闭其他标签", [this] {
                        int keep = tabs_->currentIndex();
                        for (int i = int(tabPages_.size()) - 1; i >= 0;
                             --i)
                            if (i != keep) closeTab(i);
                    });
                add("下一个标签", "操作", "Ctrl+Tab", QIcon(),
                    "next tab 下一个标签", [this] { cycleTab(1); });
                add("上一个标签", "操作", "Ctrl+Shift+Tab", QIcon(),
                    "previous tab 上一个标签",
                    [this] { cycleTab(-1); });
            }
            TabPage *tab = activeTab();
            if (tab && tab->panes.size() == 2) {
                add("关闭当前分屏", "操作 · 仅分离，不结束会话",
                    "Ctrl+Shift+W", QIcon(), "close pane 关闭分屏",
                    [this] {
                        if (SessionPane *pane = focusedPane())
                            closePane(pane);
                    });
                add("取消分屏", "操作 · 保留聚焦分屏", "", QIcon(),
                    "unsplit pane 取消分屏", [this] {
                        unsplitTab(tabs_->currentIndex());
                    });
                add("切换分屏焦点", "操作", "Ctrl+Shift+[ / ]", QIcon(),
                    "focus pane 分屏焦点", [this] { cyclePane(1); });
            }
            add("终端查找", "操作 · 在当前终端中查找", "Ctrl+F",
                runnerIcon("terminal.svg"), "find search 查找",
                [this] {
                    if (SessionPane *pane = focusedPane()) {
                        pane->term->setFocus();
                        pane->term->openFind();
                    }
                });
        }
        add(tree_->isHidden() ? "显示左栏" : "隐藏左栏",
            "操作 · 节点与会话列表", "Ctrl+B",
            runnerIcon("panel-left-open.svg"),
            "toggle left panel sidebar 左栏",
            [this] { if (toggleLeft_) toggleLeft_->toggle(); });
        add(rightPanel_->isHidden() ? "显示右栏" : "隐藏右栏",
            "操作 · Files / Changes", "Ctrl+Shift+B",
            runnerIcon("panel-right-open.svg"),
            "toggle right panel 右栏",
            [this] { if (toggleRight_) toggleRight_->toggle(); });
        add("打开设置", "操作", "Ctrl+,", runnerIcon("settings.svg"),
            "settings preferences 设置", [this] { openSettings(); });
        add("查看快捷键一览", "操作 · 设置 → 关于", "",
            runnerIcon("settings.svg"), "shortcuts keys 快捷键",
            [this] { openSettings(7); });
        add("发送测试通知", "操作 · Windows 通知", "",
            runnerIcon("message-square.svg"),
            "test notification 通知",
            [this] { sendTestNotification(); });
        add(updateAvailable_ ? "下载更新 v" + update_.version
                             : "检查更新",
            "操作 · GitHub Releases", "",
            runnerIcon("refresh-cw.svg"),
            "update check download 更新 检查 下载",
            [this] {
                if (updateAvailable_) downloadUpdate();
                else checkForUpdates(true);
            });
        add("刷新节点列表", "操作", "", runnerIcon("refresh-cw.svg"),
            "refresh nodes 刷新节点", [this] {
                sendCommand({{"cmd", "refreshNodes"}});
                showToast("已请求刷新节点列表");
            });
        return items;
    }

    SessionPane *paneFor(const QString &host, const QString &session) {
        if (host.isEmpty() || session.isEmpty()) return nullptr;
        for (auto *tab : tabPages_)
            for (auto *pane : tab->panes)
                if (pane->host == host && pane->session == session)
                    return pane;
        return nullptr;
    }
    SessionPane *paneForTerminal(QObject *obj) {
        for (auto *tab : tabPages_)
            for (auto *pane : tab->panes)
                if (pane->term == obj) return pane;
        return nullptr;
    }
    int tabIndexOfPane(SessionPane *pane) {
        for (int i = 0; i < tabPages_.size(); ++i)
            if (tabPages_[i]->panes.contains(pane)) return i;
        return -1;
    }
    TabPage *activeTab() {
        int i = tabs_ ? tabs_->currentIndex() : -1;
        return i >= 0 && i < tabPages_.size() ? tabPages_[i] : nullptr;
    }
    SessionPane *focusedPane() {
        TabPage *tab = activeTab();
        if (!tab || tab->panes.isEmpty()) return nullptr;
        return tab->panes.value(qBound(0, tab->focused,
                                       int(tab->panes.size()) - 1));
    }
    int newSessionCols() {
        SessionPane *pane = focusedPane();
        return pane ? pane->term->cols() : 80;
    }
    int newSessionRows() {
        SessionPane *pane = focusedPane();
        return pane ? pane->term->rows() : 24;
    }

    SessionPane *makePane(const QString &host, const QString &session,
                          const QString &title) {
        auto *pane = new SessionPane(host, session, title, this);
        pane->term->setTerminalFont(termFont_);
        pane->term->setAutoCopy(autoCopy_);
        // Pane FocusIn tracking: application event filter.
        connect(pane->closeButton, &QToolButton::clicked, this,
                [this, pane] { closePane(pane); });
        connect(pane->term, &TerminalWidget::inputBytes, this,
                [pane](const QByteArray &data) {
                    sendCommand({{"cmd", "input"}, {"host", pane->host},
                                 {"session", pane->session},
                                 {"data", QString::fromLatin1(data.toBase64())}});
                });
        connect(pane->term, &TerminalWidget::gridSizeChanged, this,
                [this, pane](int cols, int rows) {
                    // Hidden tabs report stale/tiny grids; the
                    // viewport is re-sent when the tab activates.
                    if (!pane->attached ||
                        tabIndexOfPane(pane) != tabs_->currentIndex())
                        return;
                    sendCommand({{"cmd", "resize"}, {"host", pane->host},
                                 {"session", pane->session},
                                 {"cols", cols}, {"rows", rows}});
                });
        return pane;
    }

    void attachPane(SessionPane *pane) {
        const ChatInfo *chat = findChat(pane->host, pane->session);
        if (chat) {
            pane->status = chat->status;
            pane->unread = chat->unread;
            pane->isShell = chat->isShell();
            pane->title = chat->title;
        }
        if (pane->status == "stopped") {
            pane->attached = false;
            return;
        }
        // Even if the host channel is not up yet, the hostState
        // "connected" handler re-attaches; send now for the common
        // already-connected case.
        sendCommand({{"cmd", "openSession"}, {"host", pane->host},
                     {"session", pane->session},
                     {"cols", pane->term->cols()},
                     {"rows", pane->term->rows()}});
        pane->attached = true;
    }
    void detachPane(SessionPane *pane) {
        if (!pane->attached) return;
        pane->attached = false;
        sendCommand({{"cmd", "closeSession"}, {"host", pane->host},
                     {"session", pane->session}});
    }

    // (Re)build a tab page's layout from its panes: single pane
    // directly, two panes in a splitter. Pane widgets are
    // reparented, terminal state survives split/unsplit/move.
    void rebuildTabPage(TabPage *tab, const QList<int> &sizes = {}) {
        auto *layout = static_cast<QVBoxLayout *>(tab->page->layout());
        if (!layout) {
            layout = new QVBoxLayout(tab->page);
            layout->setContentsMargins(0, 0, 0, 0);
            layout->setSpacing(0);
        }
        for (auto *pane : tab->panes) {
            pane->setParent(tab->page);
            pane->show();
        }
        if (tab->splitter) {
            tab->splitter->hide();
            tab->splitter->deleteLater();
            tab->splitter = nullptr;
        }
        while (layout->count() > 0) layout->takeAt(0);
        if (tab->panes.size() == 2) {
            tab->splitter = new QSplitter(tab->orientation, tab->page);
            tab->splitter->setHandleWidth(1);
            tab->splitter->setChildrenCollapsible(false);
            for (auto *pane : tab->panes) tab->splitter->addWidget(pane);
            tab->splitter->setStretchFactor(0, 1);
            tab->splitter->setStretchFactor(1, 1);
            if (sizes.size() == 2 && sizes[0] > 0 && sizes[1] > 0)
                tab->splitter->setSizes(sizes);
            connect(tab->splitter, &QSplitter::splitterMoved, this,
                    [this](int, int) { saveLayout(); });
            layout->addWidget(tab->splitter);
        } else if (!tab->panes.isEmpty()) {
            layout->addWidget(tab->panes.first());
        }
        refreshTab(tabPages_.indexOf(tab));
    }

    void refreshTab(int index) {
        if (index < 0 || index >= tabPages_.size()) return;
        TabPage *tab = tabPages_[index];
        if (tab->panes.isEmpty()) return;
        QStringList titles;
        QStringList tips;
        SessionPane *worst = tab->panes.first();
        for (auto *pane : tab->panes) {
            titles.append(pane->title);
            QString hostName = hostNames_.value(pane->host);
            tips.append((hostName.isEmpty() ? QString() : hostName + " · ") +
                        pane->title + "（" + pane->status + "）");
            if (tabs_logic::statusPriority(pane->status.toStdString(),
                                           pane->unread) >
                tabs_logic::statusPriority(worst->status.toStdString(),
                                           worst->unread))
                worst = pane;
            pane->refreshHeader(flashOn_);
            pane->setVisualState(tab->panes.size() == 2,
                                 tab->panes.indexOf(pane) == tab->focused);
        }
        tabs_->setTabText(index, titles.join(" | "));
        tabs_->setTabToolTip(index, tips.join("\n"));
        tabs_->setTabIcon(index,
            QIcon(tintedPixmap(worst->isShell ? "terminal.svg" : "bot.svg",
                               statusColor(worst->status, worst->unread,
                                           flashOn_))));
    }
    void refreshAllTabs() {
        for (int i = 0; i < tabPages_.size(); ++i) refreshTab(i);
    }

    TabPage *addTab(SessionPane *pane) {
        auto *tab = new TabPage;
        tab->page = new QWidget(tabs_);
        tab->panes.append(pane);
        tabPages_.append(tab);
        rebuildTabPage(tab);
        tabs_->addTab(tab->page, pane->title);
        refreshTab(int(tabPages_.size()) - 1);
        centerStack_->setCurrentWidget(tabs_);
        return tab;
    }

    // Make `pane` the focused pane of its tab (activating the tab),
    // and sync current session / right panel / title / sidebar.
    void focusPane(SessionPane *pane, bool grabFocus) {
        int index = tabIndexOfPane(pane);
        if (index < 0) return;
        TabPage *tab = tabPages_[index];
        tab->focused = int(tab->panes.indexOf(pane));
        if (tabs_->currentIndex() != index) {
            switchingTabs_ = true;
            tabs_->setCurrentIndex(index);
            switchingTabs_ = false;
        }
        centerStack_->setCurrentWidget(tabs_);
        currentHost_ = pane->host;
        currentSession_ = pane->session;
        refreshTab(index);
        updateRightPanel();
        updateTitleContext();
        QModelIndex idx = sidebarModel_->indexForSession(pane->host,
                                                         pane->session);
        if (idx.isValid() && tree_->currentIndex() != idx)
            tree_->setCurrentIndex(idx);
        // Visible panes may have resized while hidden: re-send
        // their viewports once layout settles.
        QTimer::singleShot(0, this, [this, index] {
            if (index != tabs_->currentIndex() ||
                index >= tabPages_.size())
                return;
            for (auto *p : tabPages_[index]->panes)
                if (p->attached)
                    sendCommand({{"cmd", "resize"}, {"host", p->host},
                                 {"session", p->session},
                                 {"cols", p->term->cols()},
                                 {"rows", p->term->rows()}});
        });
        if (grabFocus) pane->term->setFocus();
        saveLayout();
    }

    void onTabChanged(int index) {
        if (switchingTabs_ || index < 0 || index >= tabPages_.size())
            return;
        TabPage *tab = tabPages_[index];
        if (!tab->panes.isEmpty())
            focusPane(tab->panes.value(
                          qBound(0, tab->focused,
                                 int(tab->panes.size()) - 1)),
                      true);
    }

    void cycleTab(int direction) {
        int next = tabs_logic::cycleIndex(tabs_->currentIndex(),
                                          int(tabPages_.size()), direction);
        if (next >= 0) tabs_->setCurrentIndex(next);
    }
    void cyclePane(int direction) {
        TabPage *tab = activeTab();
        if (!tab || tab->panes.size() < 2) return;
        int next = tabs_logic::cycleIndex(tab->focused,
                                          int(tab->panes.size()), direction);
        focusPane(tab->panes[next], true);
    }

    // Sidebar / tray / notification entry: open a tab for the
    // session, or focus its existing pane.
    void openChat(const ChatInfo &chat) {
        if (!pendingShellCommand_.isEmpty())
            pendingShellSession_ = chat.session;
        if (SessionPane *pane = paneFor(chat.host, chat.session)) {
            pane->title = chat.title;
            pane->status = chat.status;
            if (!pane->attached && chat.status != "stopped")
                attachPane(pane);
            focusPane(pane, true);
            if (chat.status == "stopped")
                showToast("会话已停止，可在右侧 Changes 恢复");
            return;
        }
        if (int(tabPages_.size()) >= tabs_logic::kMaxTabs) {
            showToast(QString("标签已达上限 %1，先关闭一些标签")
                          .arg(tabs_logic::kMaxTabs));
            return;
        }
        SessionPane *pane = makePane(chat.host, chat.session, chat.title);
        pane->status = chat.status;
        pane->unread = chat.unread;
        pane->isShell = chat.isShell();
        addTab(pane);
        if (chat.status == "stopped") {
            pane->showPlaceholder("会话已停止，可在右侧 Changes 恢复。");
            focusPane(pane, true);
            showToast("会话已停止，可在右侧 Changes 恢复");
            return;
        }
        attachPane(pane);
        focusPane(pane, true);
    }

    // Open `chat` as the second pane of the active tab (or move its
    // existing pane there). Already-split tab: the unfocused pane
    // is detached and replaced (its session keeps running).
    void openInSplit(const ChatInfo &chat, Qt::Orientation orientation) {
        TabPage *tab = activeTab();
        if (!tab) { openChat(chat); return; }
        if (SessionPane *pane = paneFor(chat.host, chat.session)) {
            if (tabIndexOfPane(pane) == tabs_->currentIndex()) {
                focusPane(pane, true);
                return;
            }
            // Move the pane out of its old tab into this split.
            removePaneFromTab(pane, false);
            insertPaneIntoSplit(tab, pane, orientation);
            focusPane(pane, true);
            return;
        }
        SessionPane *pane = makePane(chat.host, chat.session, chat.title);
        pane->status = chat.status;
        pane->unread = chat.unread;
        pane->isShell = chat.isShell();
        insertPaneIntoSplit(tab, pane, orientation);
        if (chat.status == "stopped")
            pane->showPlaceholder("会话已停止，可在右侧 Changes 恢复。");
        else
            attachPane(pane);
        focusPane(pane, true);
    }

    void insertPaneIntoSplit(TabPage *tab, SessionPane *pane,
                             Qt::Orientation orientation) {
        if (tab->panes.size() >= 2) {
            SessionPane *victim = tab->panes[1 - tab->focused];
            detachPane(victim);
            tab->panes.removeOne(victim);
            victim->deleteLater();
            showToast("已替换未聚焦分屏（原会话仍在运行，可从侧栏重开）");
        }
        tab->orientation = orientation;
        tab->panes.append(pane);
        tab->focused = int(tab->panes.size()) - 1;
        rebuildTabPage(tab);
    }

    // Detach `pane` from its tab without deleting it (move), or
    // with detach+delete handled by closePane. Empty tabs vanish;
    // a split left with one pane unsplits.
    void removePaneFromTab(SessionPane *pane, bool deletePane) {
        int index = tabIndexOfPane(pane);
        if (index < 0) return;
        TabPage *tab = tabPages_[index];
        bool wasActive = index == tabs_->currentIndex();
        // Keyboard focus follows to the surviving pane only if it
        // was inside the removed one (Ctrl+W must not strand it,
        // background pruning must not steal it).
        QWidget *focus = QApplication::focusWidget();
        bool hadFocus = focus && pane->isAncestorOf(focus);
        tab->panes.removeOne(pane);
        if (deletePane) pane->deleteLater();
        if (tab->panes.isEmpty()) {
            int neighbor = tabs_logic::neighborAfterClose(
                index, int(tabPages_.size()));
            tabPages_.removeAt(index);
            tabs_->removeTab(index);
            tab->page->deleteLater();
            delete tab;
            if (tabPages_.isEmpty()) {
                currentHost_.clear();
                currentSession_.clear();
                centerStack_->setCurrentIndex(0);
                updateRightPanel();
                updateTitleContext();
            } else if (wasActive && neighbor >= 0) {
                // removeTab may already have switched; focusPane
                // re-syncs current session either way.
                TabPage *next = tabPages_[qMin(neighbor,
                                               int(tabPages_.size()) - 1)];
                focusPane(next->panes.value(
                              qBound(0, next->focused,
                                     int(next->panes.size()) - 1)),
                          hadFocus);
            }
        } else {
            tab->focused = qBound(0, tab->focused,
                                  int(tab->panes.size()) - 1);
            rebuildTabPage(tab);
            if (wasActive)
                focusPane(tab->panes[tab->focused], hadFocus);
        }
        saveLayout();
    }

    void closePane(SessionPane *pane) {
        if (!pane) return;
        detachPane(pane); // detach only; session keeps running
        removePaneFromTab(pane, true);
    }

    void closeTab(int index) {
        if (index < 0 || index >= tabPages_.size()) return;
        // Copy: closePane mutates tabPages_ and may delete the tab.
        QVector<SessionPane *> panes = tabPages_[index]->panes;
        for (auto *pane : panes) closePane(pane);
    }

    void unsplitTab(int index) {
        if (index < 0 || index >= tabPages_.size()) return;
        TabPage *tab = tabPages_[index];
        if (tab->panes.size() < 2) return;
        closePane(tab->panes[1 - tab->focused]);
    }

    // Session chooser for split buttons/shortcuts: every known
    // session except those already in the active tab; sessions open
    // in other tabs are moved into the split.
    void splitCurrentWithChooser(Qt::Orientation orientation) {
        if (!activeTab()) {
            showToast("先从左侧打开一个会话，再分屏");
            return;
        }
        QMenu menu(this);
        bool any = false;
        for (auto it = chatsByHost_.begin(); it != chatsByHost_.end(); ++it) {
            QVector<ChatInfo> chats = it.value();
            std::stable_partition(chats.begin(), chats.end(),
                                  [](const ChatInfo &c) { return !c.isShell(); });
            bool headerAdded = false;
            for (const auto &chat : chats) {
                SessionPane *existing = paneFor(chat.host, chat.session);
                if (existing &&
                    tabIndexOfPane(existing) == tabs_->currentIndex())
                    continue;
                if (!headerAdded) {
                    QAction *header = menu.addAction(
                        hostNames_.value(chat.host));
                    header->setEnabled(false);
                    headerAdded = true;
                }
                QString label = chat.title +
                    (existing ? "（移入分屏）" : "") +
                    (chat.status == "stopped" ? "（已停止）" : "");
                menu.addAction(
                    QIcon(tintedPixmap(chat.isShell() ? "terminal.svg"
                                                      : "bot.svg",
                                       statusColor(chat.status, chat.unread,
                                                   flashOn_))),
                    label, this, [this, chat, orientation] {
                        openInSplit(chat, orientation);
                    });
                any = true;
            }
        }
        if (!any) {
            QAction *none = menu.addAction("无其他会话（先在侧栏新建）");
            none->setEnabled(false);
        }
        QPoint pos = tabs_->tabBar()->mapToGlobal(
            QPoint(qMax(0, tabs_->tabBar()->width() - 220),
                   tabs_->tabBar()->height()));
        menu.exec(pos);
    }

    void onTabContextMenu(const QPoint &pos) {
        int index = tabs_->tabBar()->tabAt(pos);
        if (index < 0 || index >= tabPages_.size()) return;
        tabs_->setCurrentIndex(index);
        QMenu menu(this);
        menu.addAction("向右分屏…", this,
                       [this] { splitCurrentWithChooser(Qt::Horizontal); });
        menu.addAction("向下分屏…", this,
                       [this] { splitCurrentWithChooser(Qt::Vertical); });
        if (tabPages_[index]->panes.size() == 2)
            menu.addAction("取消分屏（保留聚焦分屏）", this,
                           [this, index] { unsplitTab(index); });
        menu.addSeparator();
        menu.addAction("关闭标签 (Ctrl+W)", this,
                       [this, index] { closeTab(index); });
        if (tabPages_.size() > 1)
            menu.addAction("关闭其他标签", this, [this, index] {
                for (int i = int(tabPages_.size()) - 1; i >= 0; --i)
                    if (i != index) closeTab(i);
            });
        menu.exec(tabs_->tabBar()->mapToGlobal(pos));
    }

    // Overview is authoritative for a host: update its panes'
    // title/status, attach resumed/unattached ones, and prune
    // panes whose session no longer exists (archived elsewhere, or
    // a restored tab for a deleted session).
    void syncPanesWithOverview(const QString &host,
                               const QVector<ChatInfo> &chats) {
        QVector<SessionPane *> mine;
        for (auto *tab : tabPages_)
            for (auto *pane : tab->panes)
                if (pane->host == host) mine.append(pane);
        for (auto *pane : mine) {
            const ChatInfo *chat = nullptr;
            for (const auto &c : chats)
                if (c.session == pane->session) { chat = &c; break; }
            if (!chat) {
                closePane(pane);
                continue;
            }
            pane->title = chat->title;
            pane->status = chat->status;
            pane->unread = chat->unread;
            pane->isShell = chat->isShell();
            if (chat->status != "stopped" && !pane->attached)
                attachPane(pane);
            if (chat->status == "stopped") pane->attached = false;
        }
        refreshAllTabs();
    }

    QString tabsLayoutJson() {
        QJsonArray tabs;
        for (auto *tab : tabPages_) {
            QJsonArray panes;
            for (auto *pane : tab->panes)
                panes.append(QJsonObject{{"host", pane->host},
                                         {"session", pane->session},
                                         {"title", pane->title}});
            QJsonObject entry{{"vertical",
                               tab->orientation == Qt::Vertical},
                              {"focused", tab->focused},
                              {"panes", panes}};
            if (tab->splitter) {
                QJsonArray sizes;
                for (int s : tab->splitter->sizes()) sizes.append(s);
                entry["sizes"] = sizes;
            }
            tabs.append(entry);
        }
        QJsonObject root{{"version", 1},
                         {"active", tabs_ ? tabs_->currentIndex() : -1},
                         {"tabs", tabs}};
        return QString::fromUtf8(
            QJsonDocument(root).toJson(QJsonDocument::Compact));
    }

    void restoreTabs() {
        QJsonObject root = QJsonDocument::fromJson(
            QSettings().value("tabs/layout").toString().toUtf8()).object();
        std::vector<tabs_logic::TabLayout> wanted;
        QVector<QList<int>> wantedSizes;
        for (const auto &v : root["tabs"].toArray()) {
            QJsonObject entry = v.toObject();
            tabs_logic::TabLayout layout;
            layout.vertical = entry["vertical"].toBool();
            layout.focused = entry["focused"].toInt();
            for (const auto &p : entry["panes"].toArray()) {
                QJsonObject pane = p.toObject();
                layout.panes.push_back(
                    {pane["host"].toString().toStdString(),
                     pane["session"].toString().toStdString()});
            }
            wanted.push_back(layout);
            QList<int> sizes;
            for (const auto &s : entry["sizes"].toArray())
                sizes.append(s.toInt());
            wantedSizes.append(sizes);
        }
        // Titles are cosmetic until the overview lands; keep the
        // persisted ones by (host, session).
        QMap<QString, QString> titles;
        for (const auto &v : root["tabs"].toArray())
            for (const auto &p : v.toObject()["panes"].toArray()) {
                QJsonObject pane = p.toObject();
                titles[pane["host"].toString() + "|" +
                       pane["session"].toString()] =
                    pane["title"].toString();
            }
        auto clean = tabs_logic::sanitize(wanted);
        for (int i = 0; i < int(clean.size()); ++i) {
            TabPage *tab = nullptr;
            for (const auto &ref : clean[i].panes) {
                QString host = QString::fromStdString(ref.host);
                QString session = QString::fromStdString(ref.session);
                QString title = titles.value(host + "|" + session);
                if (title.isEmpty()) title = session.left(8);
                SessionPane *pane = makePane(host, session, title);
                pane->showPlaceholder("正在恢复会话…（节点离线时保持等待）");
                if (!tab) {
                    tab = addTab(pane);
                } else {
                    tab->panes.append(pane);
                }
            }
            if (!tab) continue;
            tab->orientation = clean[i].vertical ? Qt::Vertical
                                                 : Qt::Horizontal;
            tab->focused = clean[i].focused;
            rebuildTabPage(tab, wantedSizes.value(i));
        }
        if (tabPages_.isEmpty()) return;
        int active = tabs_logic::clampIndex(root["active"].toInt(),
                                            int(tabPages_.size()));
        TabPage *tab = tabPages_[active];
        // layoutRestored_ is still false: focusPane's saveLayout
        // is a no-op here, so restore never rewrites itself.
        focusPane(tab->panes.value(qBound(0, tab->focused,
                                          int(tab->panes.size()) - 1)),
                  false);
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
            menu.addAction(runnerIcon("split-right.svg"),
                           "在右侧分屏打开", this, [this, chat] {
                               openInSplit(chat, Qt::Horizontal);
                           });
            menu.addAction(runnerIcon("split-down.svg"),
                           "在下方分屏打开", this, [this, chat] {
                               openInSplit(chat, Qt::Vertical);
                           });
            if (chat.status == "stopped")
                menu.addAction(runnerIcon("play.svg"), "恢复会话", this, [this, chat] {
                    sendCommand({{"cmd", "resumeSession"}, {"host", chat.host},
                                 {"session", chat.session},
                                 {"cols", newSessionCols()}, {"rows", newSessionRows()}});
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
    // One-time migration: the old default "Segoe UI" may have been
    // saved by merely opening Settings and clicking OK, so treat a
    // saved old-default as the default and move it to Microsoft
    // YaHei. Any other saved family is a real customization and is
    // kept; after this runs once, even re-picking Segoe UI sticks.
    if (!settings.value("font/yaHeiDefaultMigrated", false).toBool()) {
        if (settings.value("font/uiFamily").toString() == "Segoe UI")
            settings.setValue("font/uiFamily", "Microsoft YaHei");
        settings.setValue("font/yaHeiDefaultMigrated", true);
    }
    QFont uiFont = makeUiFont(
        settings.value("font/uiFamily", "Microsoft YaHei").toString(),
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
