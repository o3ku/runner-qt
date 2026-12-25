// Runner Qt client, minimal layout: titlebar chat tabs over a
// full-window terminal; sessions are picked from the + popover.
// Rust core speaks the companion protocol; UI only exchanges JSON
// with it. Frameless chrome via FramelessWin.h.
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
#include <QElapsedTimer>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QFontComboBox>
#include <QFormLayout>
#include <QFrame>
#include <QIcon>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListView>
#include <QStandardItemModel>
#include <QMainWindow>
#include <QMenu>
#include <QMouseEvent>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPainter>
#include <QPointer>
#include <QProgressBar>
#include <QButtonGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QPlainTextEdit>
#include <QProcess>
#include <QPushButton>
#include <QSet>
#include <QSettings>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QSplitter>
#include <QStyleFactory>
#include <QStandardPaths>
#include <QScrollArea>
#include <QScrollBar>
#include <QStackedWidget>
#include <QStyledItemDelegate>
#include <QTabWidget>
#include <QTextEdit>
#include <QTableWidget>
#include <QHeaderView>
#include <QTimer>
#include <QAbstractButton>
#include <QUrl>
#include <QWindow>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QToolButton>
#include <algorithm>
#include <functional>
#include <thread>
#include <memory>
#include <utility>

#include "FramelessWin.h"
#ifdef Q_OS_WIN
// Undocumented but stable user32 export (the Alt-Tab activation
// path); used only as a last resort in tryBringToFrontWin.
extern "C" void WINAPI SwitchToThisWindow(HWND hwnd, BOOL altTab);
#endif
#include "runner_qt_core.h"
#include "agent_discovery.h"
#include "notify_logic.h"
#include "win_toast.h"
#include "palette_logic.h"
#include "session_sort_logic.h"
#include "tabs_logic.h"
#include "terminal.h"
#include "update_logic.h"
#include "session_actions_logic.h"
#include "session_info.h"
#include "title_tabs.h"
#include "light_style.h"
#include "ui_theme.h"
#include <QStyleHints>
#include "unread_logic.h"
#include "glyph_cache.h"
#include "lazy_attach_logic.h"
#include "scrollback_budget.h"
#include "perf_log.h"
#include "ime_log.h"
#include "create_log.h"
#include "overview_diff.h"
#include "single_instance.h"
#include "settings_logic.h"
#include "session_title_logic.h"
#include "tab_prefs_logic.h"
#include <QThread>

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


static void sendCommand(const QJsonObject &cmd) {
    QByteArray json = QJsonDocument(cmd).toJson(QJsonDocument::Compact);
    rq_command(json.constData());
}
// Key input fast path (v0.18.0): raw bytes straight into the
// core -- no QJsonObject/base64/QJsonDocument per key frame.
// Ordering, IME commits, bracketed paste and Kitty sequences
// are byte-identical to the old bridge; the core coalesces
// adjacent queued frames for the same session.
static void sendInput(const QString &host, const QString &session,
                      const QByteArray &data) {
    if (data.isEmpty()) return;
    QByteArray hostUtf8 = host.toUtf8();
    QByteArray sessionUtf8 = session.toUtf8();
    rq_input(hostUtf8.constData(), sessionUtf8.constData(),
             reinterpret_cast<const unsigned char *>(data.constData()),
             size_t(data.size()));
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

// QSettings save with visible failure: sync() + status check.
// Callers surface false to the user (toast/message) instead of
// silently losing settings (audit v0.23.30).
static bool syncSettings(QSettings &settings) {
    settings.sync();
    return settings.status() == QSettings::NoError;
}

// Custom agent presets / terminal definitions (Settings,
// persisted QSettings). A preset is only name+runtime+cwd+model
// and starts through the native createChat runtime path.
// Custom command/args were removed (boss ruling: no CreateRole
// workaround; runnerd has no native custom-command agent), and
// any command/args saved by older versions are ignored on load.
struct CustomAgent { QString name, runtime, workingDir, model; };
struct CustomTerminal { QString name, command, args; };
static QVector<CustomAgent> loadCustomAgents() {
    QVector<CustomAgent> out;
    QJsonArray arr = QJsonDocument::fromJson(
        QSettings().value("custom/agents").toString().toUtf8()).array();
    for (const auto &v : arr) {
        QJsonObject o = v.toObject();
        out.append({o["name"].toString(), o["runtime"].toString("pi"),
                    o["workingDir"].toString(), o["model"].toString()});
    }
    return out;
}
static bool saveCustomAgents(const QVector<CustomAgent> &list) {
    QJsonArray arr;
    for (const auto &a : list)
        arr.append(QJsonObject{{"name", a.name}, {"runtime", a.runtime},
            {"workingDir", a.workingDir}, {"model", a.model}});
    QSettings settings;
    settings.setValue("custom/agents",
        QString::fromUtf8(QJsonDocument(arr).toJson(QJsonDocument::Compact)));
    return syncSettings(settings);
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
static bool saveCustomTerminals(const QVector<CustomTerminal> &list) {
    QJsonArray arr;
    for (const auto &t : list)
        arr.append(QJsonObject{{"name", t.name}, {"command", t.command}, {"args", t.args}});
    QSettings settings;
    settings.setValue("custom/terminals",
        QString::fromUtf8(QJsonDocument(arr).toJson(QJsonDocument::Compact)));
    return syncSettings(settings);
}

// One open session in the center area: a terminal plus, when its
// tab is split, a header strip (status dot + title + close-pane
// button). Lazy attach (v0.17.0): only the current tab's panes
// attach; background panes are detached placeholders (terminal
// reset, scrollback freed) that attach on activation and repaint
// from the host snapshot. Status/unread/notifications still flow
// via overview/status events. Closing a pane/tab only detaches,
// it never kills the session. A session has at most one pane in
// the whole window (opening it again focuses/moves it).
struct SessionPane : QWidget {
    QString host, session, title, status = "idle";
    QString labelColor; // colour label hex, empty = none (v0.22.0)
    QString agentTitle; // host/agent-reported title (v0.23.0);
                        // `title` is the display title (manual
                        // override wins, see session_title_logic)
    bool unread = false, isShell = false;
    bool attached = false;  // attach sent to the host
    bool snapshotSeen = false; // snapshot/output actually arrived
    bool placeholderShown = false; // terminal holds only the note
    QString placeholderNote;       // dedup: same note, no re-feed
    qint64 attachSentAt = 0;   // ms epoch of last attach attempt
    int attachErrorRetries = 0; // attach-error retries this attach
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
    // Focus indication in split view: brand-amber top border + darker
    // header on the focused pane. Single-pane tabs show neither.
    void setVisualState(bool split, bool focused) {
        header->setVisible(split);
        setStyleSheet(split && focused
                          ? "#sessionPane { border-top: 2px solid #d97706; }"
                          : "#sessionPane { border-top: 2px solid transparent; }");
        header->setStyleSheet(
            focused ? (uitheme::dark()
                           ? "#paneHeader { background: #4b4f59; "
                             "border-bottom: 1px solid #555861; }"
                             "#paneHeader QLabel { color: #dcdfe4; font-weight: 600; }"
                           : "#paneHeader { background: #d6d9e0; "
                             "border-bottom: 1px solid #c6c9d1; }"
                             "#paneHeader QLabel { color: #1c1d22; font-weight: 600; }")
                    : "");
    }
    // Dim note fed into the (blank) terminal while the session is
    // not attached; the attach snapshot resets it away. Resetting
    // frees scrollback/image memory -- that is the lazy-attach
    // saving for background tabs. Same title+note is a no-op so
    // overview ticks never churn a placeholder pane.
    void showPlaceholder(const QString &note) {
        if (placeholderShown && placeholderNote == note + "|" + title)
            return;
        placeholderShown = true;
        placeholderNote = note + "|" + title;
        term->resetTerminal();
        term->feed(("\r\n  " + title + "\r\n  " + note + "\r\n").toUtf8(),
                   false); // placeholder, not session output
    }
    void clearPlaceholder() {
        placeholderShown = false;
        placeholderNote.clear();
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
    bool pinned = false; // pinned tabs stay left (v0.22.0)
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
// square selection.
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
            p->fillRect(r, uitheme::selBg());
        else if (opt.state & QStyle::State_MouseOver)
            p->fillRect(r, uitheme::hoverBg());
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
        p->setPen(enabled ? uitheme::fg()
                          : uitheme::muted());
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
            p->setPen(uitheme::muted());
            p->drawText(QRect(x, r.top() + 23, w, 17),
                        Qt::AlignVCenter | Qt::AlignLeft,
                        p->fontMetrics().elidedText(subtitle,
                                                    Qt::ElideRight, w));
        }
        if (!hint.isEmpty()) {
            QFont smallFont = opt.font;
            smallFont.setPointSizeF(smallFont.pointSizeF() * 0.85);
            p->setFont(smallFont);
            p->setPen(uitheme::muted());
            p->drawText(QRect(r.right() - hintWidth, r.top(),
                              hintWidth - 12, r.height()),
                        Qt::AlignVCenter | Qt::AlignRight, hint);
        }
        p->restore();
    }
};

// + picker rows: node headers (name · route, + at right for new
// session) and session rows (status icon, title, 已打开 marker).
// Model/view: QStandardItemModel + this delegate; row identity in
// roles so refreshes can rebuild without losing the query.
inline constexpr int kPickerKindRole = Qt::UserRole + 11; // node|chat|mission|ask|section|empty
inline constexpr int kPickerHostRole = Qt::UserRole + 12;
inline constexpr int kPickerSessionRole = Qt::UserRole + 13;
inline constexpr int kPickerOpenRole = Qt::UserRole + 14;
inline constexpr int kPickerPlusRole = Qt::UserRole + 15; // node can create
inline constexpr int kPickerRouteRole = Qt::UserRole + 16;
inline constexpr int kPickerOnlineRole = Qt::UserRole + 17;
inline constexpr int kPickerSubRole = Qt::UserRole + 18;  // second line
inline constexpr int kPickerHintRole = Qt::UserRole + 19; // right label
inline constexpr int kPickerMissionRole = Qt::UserRole + 20;
inline constexpr int kPickerAskRole = Qt::UserRole + 21; // asker handle
inline constexpr int kPickerHintColorRole = Qt::UserRole + 22;
inline constexpr int kPickerPinnedRole = Qt::UserRole + 23;
inline constexpr int kPickerLabelColorRole = Qt::UserRole + 24;

class PickerDelegate : public QStyledItemDelegate {
public:
    bool flashOn = true;
    explicit PickerDelegate(QObject *parent = nullptr)
        : QStyledItemDelegate(parent) {}
    static QRect plusRect(const QRect &row) {
        return QRect(row.right() - 36, row.center().y() - 13, 26, 26);
    }
    QSize sizeHint(const QStyleOptionViewItem &option,
                   const QModelIndex &idx) const override {
        QString kind = idx.data(kPickerKindRole).toString();
        int h = kind == "node" ? 32
                : kind == "ask" ? 44
                : kind == "section" ? 26
                                    : 34;
        return QSize(option.rect.width(), h);
    }
    void paint(QPainter *p, const QStyleOptionViewItem &option,
               const QModelIndex &idx) const override {
        QStyleOptionViewItem opt = option;
        initStyleOption(&opt, idx);
        const QRect r = opt.rect;
        QString kind = idx.data(kPickerKindRole).toString();
        if (opt.state & QStyle::State_Selected)
            p->fillRect(r, uitheme::hoverBg());
        else if (opt.state & QStyle::State_MouseOver)
            p->fillRect(r, uitheme::hoverBg());
        p->save();
        QFont smallFont = opt.font;
        smallFont.setPointSizeF(smallFont.pointSizeF() * 0.85);
        if (kind == "node") {
            bool online = idx.data(kPickerOnlineRole).toBool();
            QFont f = opt.font;
            f.setBold(true);
            p->setFont(f);
            p->setPen(online ? uitheme::fg()
                             : uitheme::muted());
            QString name = idx.data(Qt::DisplayRole).toString();
            int w = r.width() - 12 - 44;
            p->drawText(QRect(r.left() + 12, r.top(), w, r.height()),
                        Qt::AlignVCenter | Qt::AlignLeft,
                        p->fontMetrics().elidedText(name, Qt::ElideRight,
                                                    w));
            QString route = idx.data(kPickerRouteRole).toString();
            if (!route.isEmpty()) {
                int x = r.left() + 12 +
                        qMin(p->fontMetrics().horizontalAdvance(name), w) +
                        8;
                p->setFont(smallFont);
                p->setPen(route == QStringLiteral("直连")
                              ? uitheme::statusGreen()
                              : uitheme::muted());
                p->drawText(QRect(x, r.top(), 64, r.height()),
                            Qt::AlignVCenter | Qt::AlignLeft,
                            QStringLiteral("· ") + route);
            }
            if (idx.data(kPickerPlusRole).toBool()) {
                QRect plus = plusRect(r);
                bool hover = (opt.state & QStyle::State_MouseOver) &&
                             plus.contains(hoverPos_);
                if (hover) p->fillRect(plus, uitheme::amber());
                p->setPen(hover ? Qt::white : uitheme::fg2());
                QFont pf = opt.font;
                pf.setPointSize(15);
                p->setFont(pf);
                p->drawText(plus, Qt::AlignCenter, QStringLiteral("+"));
            }
        } else if (kind == "mission" || kind == "section") {
            bool mission = kind == "mission";
            int x = r.left() + 12;
            if (mission) {
                QIcon icon = idx.data(Qt::DecorationRole).value<QIcon>();
                if (!icon.isNull())
                    icon.paint(p, QRect(x, r.center().y() - 8, 16, 16));
                x += 24;
            }
            QFont f = opt.font;
            f.setBold(mission);
            if (!mission) f.setPointSizeF(f.pointSizeF() * 0.85);
            p->setFont(f);
            p->setPen(mission ? uitheme::fg()
                              : uitheme::muted());
            QString hint = idx.data(kPickerHintRole).toString();
            int hintW = hint.isEmpty()
                            ? 0
                            : p->fontMetrics().horizontalAdvance(hint) + 20;
            int w = qMax(0, r.width() - (x - r.left()) - hintW - 12);
            p->drawText(QRect(x, r.top(), w, r.height()),
                        Qt::AlignVCenter | Qt::AlignLeft,
                        p->fontMetrics().elidedText(
                            idx.data(Qt::DisplayRole).toString(),
                            Qt::ElideRight, w));
            if (!hint.isEmpty()) {
                p->setFont(smallFont);
                QColor hintColor =
                    idx.data(kPickerHintColorRole).value<QColor>();
                p->setPen(hintColor.isValid()
                              ? hintColor
                              : uitheme::muted());
                p->drawText(QRect(r.right() - hintW, r.top(),
                                  hintW - 12, r.height()),
                            Qt::AlignVCenter | Qt::AlignRight, hint);
            }
        } else if (kind == "ask") {
            // Pending mission question: orange ? marker, prompt on
            // line one, asker/choices on line two. Clicking opens
            // the asker's session to answer there.
            p->setFont(opt.font);
            p->setPen(uitheme::needsYou());
            p->drawText(QRect(r.left() + 28, r.top() + 3, 16, 20),
                        Qt::AlignCenter, QStringLiteral("?"));
            int x = r.left() + 48;
            int w = qMax(0, r.width() - 48 - 12);
            p->setPen(uitheme::fg());
            p->drawText(QRect(x, r.top() + 3, w, 20),
                        Qt::AlignVCenter | Qt::AlignLeft,
                        p->fontMetrics().elidedText(
                            idx.data(Qt::DisplayRole).toString(),
                            Qt::ElideRight, w));
            p->setFont(smallFont);
            p->setPen(uitheme::muted());
            p->drawText(QRect(x, r.top() + 23, w, 17),
                        Qt::AlignVCenter | Qt::AlignLeft,
                        p->fontMetrics().elidedText(
                            idx.data(kPickerSubRole).toString(),
                            Qt::ElideRight, w));
        } else if (kind == "chat") {
            bool open = idx.data(kPickerOpenRole).toBool();
            // Status by icon colour alone (boss: no backing chip
            // or border). The icon is rendered 18px with a thicker
            // stroke at build time so the colour reads; it stays
            // full strength on already-open rows (only the title
            // greys) so status remains scannable.
            bool member = !idx.data(kPickerMissionRole)
                               .toString()
                               .isEmpty();
            int indent = member ? 16 : 0;
            // Colour label: flat strip on the row's left edge;
            // pin: small amber square+stem before the hint.
            QColor labelColor =
                idx.data(kPickerLabelColorRole).value<QColor>();
            if (labelColor.isValid())
                p->fillRect(QRect(r.left(), r.top(), 3, r.height()),
                            labelColor);
            QIcon icon = idx.data(Qt::DecorationRole).value<QIcon>();
            if (!icon.isNull())
                icon.paint(p, QRect(r.left() + 16 + indent,
                                    r.center().y() - 9, 18, 18));
            int x = r.left() + 42 + indent;
            QString hint = idx.data(kPickerHintRole).toString();
            if (hint.isEmpty() && open) hint = QStringLiteral("已打开");
            p->setFont(smallFont);
            int hintW = hint.isEmpty()
                            ? 0
                            : p->fontMetrics().horizontalAdvance(hint) + 20;
            int w = qMax(0, r.width() - 42 - indent - hintW - 12);
            p->setFont(opt.font);
            bool archived =
                hint == QStringLiteral("已归档");
            p->setPen(open || archived ? uitheme::muted()
                                       : uitheme::fg());
            p->drawText(QRect(x, r.top(), w, r.height()),
                        Qt::AlignVCenter | Qt::AlignLeft,
                        p->fontMetrics().elidedText(
                            idx.data(Qt::DisplayRole).toString(),
                            Qt::ElideRight, w));
            if (idx.data(kPickerPinnedRole).toBool()) {
                int px = r.right() - hintW - 18;
                int cy = r.center().y();
                p->setPen(Qt::NoPen);
                p->setBrush(uitheme::amber());
                p->drawRect(QRect(px, cy - 5, 8, 6));
                p->drawRect(QRect(px + 3, cy + 1, 2, 5));
            }
            if (!hint.isEmpty()) {
                p->setFont(smallFont);
                p->setPen(archived ? uitheme::muted()
                                   : uitheme::statusGreen());
                p->drawText(QRect(r.right() - hintW, r.top(),
                                  hintW - 12, r.height()),
                            Qt::AlignVCenter | Qt::AlignRight, hint);
            }
        } else { // empty / hint row
            p->setFont(opt.font);
            p->setPen(uitheme::muted());
            p->drawText(QRect(r.left() + 12, r.top(), r.width() - 24,
                              r.height()),
                        Qt::AlignVCenter | Qt::AlignLeft,
                        idx.data(Qt::DisplayRole).toString());
        }
        p->restore();
    }
    bool editorEvent(QEvent *event, QAbstractItemModel *,
                     const QStyleOptionViewItem &,
                     const QModelIndex &) override {
        if (event->type() == QEvent::MouseMove) {
            hoverPos_ = static_cast<QMouseEvent *>(event)->pos();
        }
        return false;
    }

private:
    QPoint hoverPos_{-1, -1};
};

// Titlebar button (+ / settings / caption / close): full-height
// hit area (Windows caption metrics), but hover/pressed/checked
// background painted with the same vertical inset as the active
// tab highlight, so tabs and buttons share one visual height.
// Square corners. Glyph (Segoe MDL2) or icon centred.
class TitleBarButton : public QAbstractButton {
public:
    enum class Kind { Tool, Caption, Close };
    explicit TitleBarButton(Kind kind, QWidget *parent = nullptr)
        : QAbstractButton(parent), kind_(kind) {
        setFocusPolicy(Qt::NoFocus);
        setMouseTracking(true);
    }
    void setGlyph(const QString &glyph) { glyph_ = glyph; update(); }
protected:
    void enterEvent(QEnterEvent *event) override {
        QAbstractButton::enterEvent(event); update();
    }
    void leaveEvent(QEvent *event) override {
        QAbstractButton::leaveEvent(event); update();
    }
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        const bool hover = underMouse();
        QColor bg;
        if (kind_ == Kind::Close && (hover || isDown()))
            bg = isDown() ? QColor(0xf1, 0x70, 0x7a)
                          : QColor(0xe8, 0x11, 0x23);
        else if (isDown())
            bg = kind_ == Kind::Tool ? uitheme::selBg()
                                     : uitheme::selBg();
        else if (isChecked())
            bg = uitheme::selBg();
        else if (hover)
            bg = kind_ == Kind::Tool ? uitheme::tabHoverBg()
                                     : uitheme::tabHoverBg();
        if (bg.isValid())
            p.fillRect(rect().adjusted(0, kTitleBarHighlightInset, 0,
                                       -kTitleBarHighlightInset), bg);
        if (!icon().isNull()) {
            QSize sz = iconSize();
            QRect r((width() - sz.width()) / 2,
                    (height() - sz.height()) / 2,
                    sz.width(), sz.height());
            icon().paint(&p, r);
        } else if (!glyph_.isEmpty()) {
            QFont f(QStringLiteral("Segoe MDL2 Assets"));
            f.setPixelSize(10);
            p.setFont(f);
            p.setPen(kind_ == Kind::Close && (hover || isDown())
                         ? Qt::white : uitheme::fg());
            p.drawText(rect(), Qt::AlignCenter, glyph_);
        }
    }
private:
    Kind kind_;
    QString glyph_;
};

class MainWindow : public QMainWindow {
public:
    bool enrolledKnown_ = false;
    bool enrolled_ = false;

    // Second launch (single_instance.h): foreground this window
    // instead of opening a duplicate. During the enrollment
    // gate, never show the main window early -- the enrollment
    // event decides what appears (showing now would suppress
    // the enrollment dialog); the dialog itself, when up, is
    // what gets focused.
    void wakeExisting() {
        if (enrollDialog_) {
            focusWindow();
        } else if (enrolledKnown_ && enrolled_) {
            focusWindow();
        }
        // else: first instance still starting; it will show the
        // right surface on its own.
    }

    void handleLaunchPayload(const QString &payload) {
        handleLaunchPayloadImpl(payload);
    }

    MainWindow() {
        setWindowTitle("Runner");
        // Window icon comes from QApplication::setWindowIcon in
        // main() (cached runnerIcon); setting it again here only
        // re-decoded the PNG on the startup path.
        frameless::apply(this);

        // Full-window terminal area: session tab pages (each tab
        // one pane, or two split panes) over an empty state. The
        // visible tab strip lives in the titlebar (TitleTabBar);
        // QTabWidget only owns the pages, its own bar stays hidden.
        // Terminal font/auto-copy are window-level settings applied
        // to every pane as created.
        termFont_ = QFont("Cascadia Mono", 11);
        // Already loaded with the rest of the terminal settings
        // (member init); no second QSettings read at startup.
        centerStack_ = new QStackedWidget(this);
        auto *empty = new QWidget(centerStack_);
        empty->setObjectName("emptyCenter");
        auto *emptyLayout = new QVBoxLayout(empty);
        emptyLayout->addStretch();
        auto *openBtn = new QPushButton("+ 打开会话", empty);
        openBtn->setMinimumSize(190, 40);
        connect(openBtn, &QPushButton::clicked, this,
                [this] { showPicker(); });
        auto *openRow = new QHBoxLayout;
        openRow->addStretch();
        openRow->addWidget(openBtn);
        openRow->addStretch();
        emptyLayout->addLayout(openRow);
        auto *emptyHint = new QLabel(
            "从节点选择已有会话，或在节点行 + 新建\n"
            "Ctrl+Shift+P 命令面板 · Ctrl+Shift+H 切换节点 · "
            "Alt+1…9 / Ctrl+1…9 跳标签 · Alt+F 关闭标签\n"
            "Ctrl+Shift+\\ 向右分屏 · Ctrl+Shift+- 向下分屏",
            empty);
        emptyHint->setObjectName("emptyHint");
        emptyHint->setAlignment(Qt::AlignCenter);
        emptyLayout->addSpacing(14);
        emptyLayout->addWidget(emptyHint);
        emptyLayout->addStretch();
        centerStack_->addWidget(empty);
        tabs_ = new QTabWidget(centerStack_);
        tabs_->setObjectName("sessionTabs");
        tabs_->setDocumentMode(true);
        tabs_->tabBar()->hide(); // titlebar TitleTabBar is the strip
        connect(tabs_, &QTabWidget::currentChanged, this,
                [this](int index) { onTabChanged(index); });
        centerStack_->addWidget(tabs_);
        centerStack_->setCurrentIndex(0);
        // Reserved shortcuts are dispatched centrally in
        // eventFilter (see handleShortcut); no QAction shortcuts,
        // so the terminal never swallows a reserved key and
        // non-reserved Ctrl+letter still reaches it untouched.

        resize(1340, 840);
        restoreLayout();
        tabPrefs_ = QJsonDocument::fromJson(
                        QSettings().value("tabs/prefs")
                            .toString()
                            .toUtf8())
                        .object();
        buildTitleBar(centerStack_);
        // Restore open tabs/splits; panes attach (or get pruned)
        // when each host's overview arrives. Must run after
        // restoreLayout and before any saveLayout can overwrite
        // the persisted layout (guarded by layoutRestored_).
        restoreTabs();
        layoutRestored_ = true;
        refreshTitleTabs(); // strip reflects restored tabs at once
        if (perf_log::enabled()) {
            // Startup attach count: only the restored active
            // tab's panes will attach (on first overview/connect);
            // every other restored pane stays a placeholder.
            int panes = 0, visible = 0;
            for (int i = 0; i < tabPages_.size(); ++i) {
                panes += int(tabPages_[i]->panes.size());
                if (i == tabs_->currentIndex())
                    visible = int(tabPages_[i]->panes.size());
            }
            perf_log::write(QStringLiteral(
                "startup tabs=%1 panes=%2 visiblePanes=%3 "
                "backgroundPlaceholders=%4 memEstBytes=%5")
                .arg(tabPages_.size()).arg(panes).arg(visible)
                .arg(panes - visible).arg(totalPaneMemoryBytes()));
            applyPerfEnabled();
        }

        toast_ = new QLabel(this);
        toast_->setObjectName("toast");
        toast_->hide();
        toastTimer_ = new QTimer(this);
        toastTimer_->setSingleShot(true);
        connect(toastTimer_, &QTimer::timeout, toast_, &QLabel::hide);

        auto *flash = new QTimer(this);
        connect(flash, &QTimer::timeout, this, [this] {
            flashOn_ = !flashOn_;
            if (picker_) {
                bool anyStarting = false;
                for (const auto &chats : chatsByHost_)
                    for (const auto &c : chats)
                        if (c.status == "starting") anyStarting = true;
                if (anyStarting) refreshPicker();
            }
            // "starting" panes flash their tab dot/header too.
            for (int i = 0; i < tabPages_.size(); ++i)
                for (auto *pane : tabPages_[i]->panes)
                    if (pane->status == "starting") {
                        pane->refreshHeader(flashOn_);
                        refreshTab(i);
                        break;
                    }
        });
        flash->start(600);
        initNotifications();
        // QNetworkAccessManager is created lazily on first use
        // (ensureNet): the updater is its only consumer, and its
        // first check is already delayed 8s, so the network/TLS
        // stack stays off the startup path.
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

    session_actions_logic::Palette effectivePalette(
        const QString &host) {
        // Dark theme pins One Half Dark (boss palette) over any
        // host palette; light keeps follow-host behaviour.
        if (uitheme::dark())
            return session_actions_logic::oneHalfDarkPalette();
        return followHostPalette_
                   ? hostPalettes_.value(host)
                   : session_actions_logic::Palette{};
    }
    // Boss ruling (2026-12-24): theme switch writes the palette
    // to the LOCAL daemon (terminal_palette op) so local agents
    // (pi) answering OSC 11/996 from the daemon model flip with
    // us. Persisted in daemon DB: affects the official app and
    // remote viewers of this machine too; remote hosts cannot
    // be written (companion has no palette setter). Sent on
    // startup as well as flips; core queues it while the pipe
    // is down and replays the latest on connect.
    void syncDaemonPalette(bool dark) {
        if (daemonPaletteDark_ == (dark ? 1 : 0)) return;
        daemonPaletteDark_ = dark ? 1 : 0;
        auto pal = dark ? session_actions_logic::oneHalfDarkPalette()
                        : session_actions_logic::lightPalette();
        auto rgb = [](session_actions_logic::Rgb c) {
            return QJsonArray{c.r, c.g, c.b};
        };
        QJsonArray ansi;
        for (auto c : pal.ansi) ansi.append(rgb(c));
        sendCommand({{"cmd", "setLocalPalette"},
                     {"host", "local"},
                     {"palette",
                      QJsonObject{{"background", rgb(pal.background)},
                                  {"foreground", rgb(pal.foreground)},
                                  {"cursor", rgb(pal.cursor)},
                                  {"cursor_accent", rgb(pal.cursorAccent)},
                                  {"selection", rgb(pal.selection)},
                                  {"ansi", ansi}}}});
    }
    int daemonPaletteDark_ = -1; // -1 unsent, 0 light, 1 dark
    void applyTheme() {
        bool systemDark = false;
#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
        systemDark = QApplication::styleHints()->colorScheme() ==
                     Qt::ColorScheme::Dark;
#endif
        const bool dark = themeMode_ == 2 ||
                          (themeMode_ == 0 && systemDark);
        uitheme::setDark(dark);
        syncDaemonPalette(dark);
        qApp->setStyleSheet(dark ? kDarkStyle : kLightStyle);
        QPalette pal = QApplication::style()->standardPalette();
        if (dark) {
            pal.setColor(QPalette::Window, QColor(0x34, 0x37, 0x3f));
            pal.setColor(QPalette::WindowText, uitheme::fg());
            pal.setColor(QPalette::Base, QColor(0x2f, 0x32, 0x39));
            pal.setColor(QPalette::Text, uitheme::fg());
            pal.setColor(QPalette::Button, QColor(0x40, 0x43, 0x4b));
            pal.setColor(QPalette::ButtonText, uitheme::fg());
            pal.setColor(QPalette::Highlight, uitheme::selBg());
            pal.setColor(QPalette::HighlightedText, uitheme::fg());
        }
        qApp->setPalette(pal);
        applyTerminalSettings();
        refreshTitleTabs();
        update();
    }
    void applyTerminalSettings() {
        for (auto *tab : tabPages_)
            for (auto *pane : tab->panes) {
                pane->term->applySettings(termSettings_);
                pane->term->setPalette(effectivePalette(pane->host));
            }
        rebalanceScrollback();
    }

    // Agents offered for new sessions on `host`: enabled ones,
    // filtered to locally-detected when the host is this machine
    // (remote hosts keep all enabled -- the companion protocol has
    // no installed-runtime list; see agent_discovery.h).
    QVector<agent_discovery::Detected> agentsForHost(const QString &host) {
        bool local = host == "local" || host == selfId_;
        return agent_discovery::offered(agent_discovery::discover(),
                                        local);
    }

    void showToast(const QString &text) {
        toast_->setText(text);
        toast_->adjustSize();
        toast_->move((width() - toast_->width()) / 2, height() - toast_->height() - 16);
        toast_->show();
        toast_->raise();
        toastTimer_->start(4000);
    }
    // Error surface that stays visible over a modal dialog
    // (Settings/PIN): a toast on the main window sits behind the
    // modal and pairing/save failures looked like nothing
    // happened (audit v0.23.30).
    void showError(const QString &text) {
        if (QWidget *modal = QApplication::activeModalWidget();
            modal && modal != this) {
            framelessMessage(modal, "RunnerQt", text, {"确定"});
            return;
        }
        showToast(text);
    }
    bool saveSettingChecked(const QString &key, const QVariant &value) {
        QSettings s;
        s.setValue(key, value);
        if (syncSettings(s)) return true;
        showError("设置保存失败（" + key + "），重启后可能丢失。");
        return false;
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
            localEnabled_ = ev["localEnabled"].toBool(true);
            endpoints_ = ev["endpoints"].toObject();
            if (!ev["username"].toString().isEmpty())
                accountUser_ = ev["username"].toString();
            if (!isVisible() && !enrollDialog_) show();
            onNodes(ev);
        } else if (type == "endpoints") {
            directEnabled_ = ev["directEnabled"].toBool(true);
            localEnabled_ = ev["localEnabled"].toBool(true);
            endpoints_ = ev["endpoints"].toObject();
            refreshDirectTable();
            refreshSessionUi();
        } else if (type == "presence") {
            if (ev["connected"].toBool())
                sendCommand({{"cmd", "refreshNodes"}});
        } else if (type == "hostState") {
            hostStates_[host] = ev["state"].toString();
            hostMessages_[host] = ev["message"].toString();
            hostRoutes_[host] = ev["route"].toString();
            if (host == "local") {
                hostNames_[host] = QStringLiteral("本机");
                hostOnline_[host] =
                    ev["state"].toString() == "connected";
            }
            hostRouteEndpoints_[host] = ev["endpoint"].toString();
            refreshSessionUi();
            refreshDirectTable();
            // Reconnected (route switch / drop): re-attach this
            // host's panes in the current tab so the visible
            // session resumes. Background panes stay lazy
            // placeholders and attach on activation (attachPane
            // refuses them anyway). Overview follows and prunes
            // panes whose session is gone.
            if (ev["state"].toString() == "connected") {
                for (auto *tab : tabPages_)
                    for (auto *pane : tab->panes)
                        if (pane->host == host &&
                            paneInCurrentTab(pane))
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
                    applyAskOverride(chat);
                    collectNotification(chat, pending);
                }
            }
            presentNotifications(pending);
            refreshSessionUi();
            if (SessionPane *pane = paneFor(host, ev["session"].toString())) {
                pane->status = ev["status"].toString();
                if (const ChatInfo *chat =
                        findChat(host, pane->session))
                    pane->status = chat->status; // ask override
                pane->unread = unread_logic::merge(
                    pane->unread, ev["unread"].toBool(),
                    isPaneViewed(pane));
                if (ev["unread"].toBool()) markPaneViewed(pane, true);
                pane->refreshHeader(flashOn_);
                refreshTab(tabIndexOfPane(pane));
                // A resumed session attaches again -- current tab
                // only; a background pane keeps its placeholder
                // (status/unread above already updated its tab).
                if (pane->status == "stopped") {
                    showPanePlaceholder(pane);
                    rebalanceScrollback();
                }
                else if (!pane->attached && paneInCurrentTab(pane) &&
                         hostStates_.value(host) == "connected")
                    attachPane(pane);
            }
        } else if (type == "snapshot") {
            if (SessionPane *pane = paneFor(host, ev["session"].toString())) {
                // In-flight snapshot for a pane since backgrounded
                // (lazy detach raced it): drop it rather than
                // resurrecting scrollback memory; activation
                // re-attaches and gets a fresh snapshot.
                if (!paneInCurrentTab(pane)) {
                    pane->attached = false;
                    pane->snapshotSeen = false;
                    // Attach completed after lazy detach raced
                    // it: cancel the host subscription instead
                    // of leaking it (its later error/output
                    // would surface in another tab).
                    sendCommand({{"cmd", "closeSession"},
                                 {"host", pane->host},
                                 {"session", pane->session}});
                    showPanePlaceholder(pane);
                    if (perf_log::enabled())
                        perf_log::write(QStringLiteral(
                            "snapshot-drop-background host=%1 "
                            "session=%2").arg(host, pane->session.left(8)));
                    return;
                }
                if (perf_log::enabled()) {
                    ++perfSnapshotCount_;
                    perf_log::write(QStringLiteral(
                        "snapshot host=%1 session=%2 format=%3 "
                        "bytes=%4 attachToSnapshotMs=%5")
                        .arg(host, pane->session.left(8),
                             ev["format"].toString())
                        .arg(ev["data"].toString().size() * 3 / 4)
                        .arg(pane->attachSentAt
                                 ? QDateTime::currentMSecsSinceEpoch() -
                                       pane->attachSentAt
                                 : -1));
                }
                QByteArray data = QByteArray::fromBase64(ev["data"].toString().toLatin1());
                int unfinished = qBound(0, ev["unfinishedLen"].toInt(), int(data.size()));
                pane->term->syncGrid();
                if (ev["format"].toString() == "ghostty" &&
                    (ev["unavailable"].toBool() ||
                     !pane->term->restoreGhosttySnapshot(data))) {
                    // Never feed GhosttyBinary as VT (blank pane).
                    // Mark unattached; overview sync retries.
                    pane->attached = false;
                    pane->snapshotSeen = false;
                    pane->attachSentAt =
                        QDateTime::currentMSecsSinceEpoch() - 4000;
                    pane->showPlaceholder(
                        "会话内容加载失败，正在重试…");
                    return;
                }
                if (ev["format"].toString() == "ghostty") {
                    pane->attached = true;
                    pane->snapshotSeen = true;
                    pane->attachErrorRetries = 0;
                    pane->clearPlaceholder();
                    resendViewport(pane);
                    if (pane == focusedPane() && isVisible() &&
                        isActiveWindow() && !overlay_ && !picker_)
                        pane->term->setFocus();
                    maybeSendPendingShellCommand(pane);
                    return;
                }
                pane->term->resetTerminal();
                pane->term->feed(data.left(data.size() - unfinished));
                pane->term->setPrecedingChar(ev["precedingChar"].toString());
                if (unfinished > 0) pane->term->feed(data.right(unfinished));
                pane->term->scrollToBottom();
                pane->attached = true;
                pane->snapshotSeen = true;
                pane->attachErrorRetries = 0;
                pane->clearPlaceholder();
                resendViewport(pane);
                // Only the focused pane grabs keyboard focus; a
                // background tab attaching must not steal typing.
                if (pane == focusedPane() && isVisible() &&
                        isActiveWindow() && !overlay_ && !picker_)
                    pane->term->setFocus();
                maybeSendPendingShellCommand(pane);
            }
        } else if (type == "resized") {
            // Host accepted a (possibly other-controller) size:
            // adopt it so cursor/content mapping stays true.
            if (SessionPane *pane = paneFor(host, ev["session"].toString());
                pane && paneInCurrentTab(pane))
                pane->term->setGridSize(ev["cols"].toInt(),
                                        ev["rows"].toInt());
        } else if (type == "output") {
            if (SessionPane *pane = paneFor(host, ev["session"].toString())) {
                // Background panes are detached; any in-flight
                // output is dropped (snapshot on activation is
                // authoritative), keeping feed/paint at zero.
                if (!paneInCurrentTab(pane)) return;
                pane->snapshotSeen = true;
                pane->attachErrorRetries = 0;
                pane->clearPlaceholder();
                pane->term->feed(QByteArray::fromBase64(ev["data"].toString().toLatin1()));
            }
        } else if (type == "closed") {
            if (SessionPane *pane = paneFor(host, ev["session"].toString())) {
                pane->attached = false;
                pane->status = "stopped";
                showPanePlaceholder(pane);
                rebalanceScrollback();
                pane->refreshHeader(flashOn_);
                refreshTab(tabIndexOfPane(pane));
                if (tabIndexOfPane(pane) == tabs_->currentIndex())
                    showToast("会话已停止（" + ev["reason"].toString() + "）");
            }
        } else if (type == "result") {
            QString tag = ev["tag"].toString();
            QJsonObject result = ev["result"].toObject();
            if (tag == "startChat" || tag == "startShell" ||
                tag == "fork") {
                QString session = result["session"].toString();
                create_log::write(QStringLiteral(
                    "result %1 host=%2 session=%3")
                                      .arg(tag, host, session.left(8)));
                if (!session.isEmpty()) {
                    if (tag == "startShell" &&
                        host == pendingShellHost_)
                        pendingShellSession_ = session;
                    if (tag == "fork")
                        showToast("已派生新会话，正在打开…");
                    if (const ChatInfo *chat = findChat(host, session)) {
                        ChatInfo copy = *chat;
                        openChat(copy);
                    } else {
                        pendingOpenHost_ = host;
                        pendingOpenSession_ = session;
                        create_log::write(QStringLiteral(
                            "pendingOpen host=%1 session=%2 (awaiting overview)")
                                              .arg(host, session.left(8)));
                    }
                }
            } else if (tag == "resume") {
                // Resume completed: attach now (current tab
                // only via attachPane) instead of relying on a
                // status tick that may race session readiness.
                QString session = result["session"].toString();
                if (SessionPane *pane = paneFor(host, session)) {
                    if (pane->status == "stopped")
                        pane->status = "starting";
                    pane->attached = false;
                    pane->clearPlaceholder();
                    attachPane(pane);
                    refreshSessionUi();
                }
            } else if (tag == "restart") {
                QString session = result["session"].toString();
                SessionPane *pane =
                    host == pendingRestartHost_
                        ? paneFor(host, pendingRestartSession_)
                        : nullptr;
                if (pane && !session.isEmpty() &&
                    session != pane->session) {
                    // Retarget the existing tab at the restarted
                    // session instead of opening a duplicate; guard
                    // against a stale overview pruning it before
                    // the new id shows up there.
                    detachPane(pane);
                    pane->session = session;
                    pane->status = "starting";
                    pane->attached = false;
                    pane->clearPlaceholder();
                    pruneGuard_[host + "|" + session] =
                        QDateTime::currentMSecsSinceEpoch() + 15000;
                    // Background restart: stays a placeholder and
                    // attaches on activation; no focus steal.
                    attachPane(pane);
                    saveLayout();
                    refreshSessionUi();
                } else if (pane && !session.isEmpty()) {
                    pane->status = "starting";
                    pane->attached = false;
                    pane->clearPlaceholder();
                    attachPane(pane); // current-tab only, as above
                    refreshSessionUi();
                } else if (!session.isEmpty()) {
                    if (const ChatInfo *chat = findChat(host, session)) {
                        ChatInfo copy = *chat;
                        openChat(copy);
                    } else {
                        pendingOpenHost_ = host;
                        pendingOpenSession_ = session;
                    }
                }
                pendingRestartHost_.clear();
                pendingRestartSession_.clear();
                showToast("会话已重启");
            } else if (tag == "stop") {
                showToast("已停止会话");
            } else if (tag == "unarchive") {
                showToast("已恢复归档会话，正在打开…");
                // pendingOpen was set when the restore was asked;
                // the next overview carries the session again.
            }
        } else if (type == "error") {
            QString tag = ev["tag"].toString();
            if (tag == "restart") {
                pendingRestartHost_.clear();
                pendingRestartSession_.clear();
            }
            if (tag == "fork" || tag == "unarchive") {
                pendingOpenHost_.clear();
                pendingOpenSession_.clear();
            }
            // Benign races (resume -> switch tab) must not
            // toast; see lazy_attach::suppressHostError.
            bool awaitingCurrentAttach = false;
            bool stoppedPaneCurrent = false;
            SessionPane *awaitingPane = nullptr;
            for (auto *tab : tabPages_)
                for (auto *pane : tab->panes) {
                    if (pane->host != host ||
                        !paneInCurrentTab(pane))
                        continue;
                    if (pane->attached && !pane->snapshotSeen) {
                        awaitingCurrentAttach = true;
                        awaitingPane = pane;
                    }
                    if (pane->status == "stopped")
                        stoppedPaneCurrent = true;
                }
            if (lazy_attach::suppressHostError(
                    tag.toStdString(), awaitingCurrentAttach,
                    stoppedPaneCurrent))
                return;
            // Attach raced session readiness (just resumed):
            // retry a couple of times before surfacing.
            if (tag == "attach" && awaitingPane &&
                awaitingPane->attachErrorRetries < 2) {
                ++awaitingPane->attachErrorRetries;
                awaitingPane->attached = false;
                QPointer<SessionPane> guard(awaitingPane);
                QTimer::singleShot(600, this, [this, guard] {
                    if (guard && paneInCurrentTab(guard) &&
                        !guard->snapshotSeen)
                        attachPane(guard);
                });
                return;
            }
            if (isVisible())
                showError("错误：" + ev["message"].toString());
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
                // Actual tabs and buttons are clickable client
                // area; everything else in the titlebar —
                // including the empty remainder of the tab strip,
                // which stretches across most of it — drags /
                // double-click maximizes (Caption zone). Treating
                // the whole strip as client made the window
                // undraggable.
                if (titleTabBar_ &&
                    titleTabBar_->isOverTab(
                        titleTabBar_->mapFrom(this, pos)))
                    return frameless::Zone::Client;
                for (QWidget *w = childAt(pos); w && w != titleBar_;
                     w = w->parentWidget()) {
                    if (qobject_cast<QAbstractButton *>(w))
                        return frameless::Zone::Client;
                }
                return frameless::Zone::Caption;
            });
    }
    void showEvent(QShowEvent *event) override {
        QMainWindow::showEvent(event);
        // Tabs restored before first show must paint with real
        // geometry; refresh + log the strip state (diagnostic for
        // the v0.11.x invisible-tabs report).
        refreshTitleTabs();
        if (titleTabBar_) titleTabBar_->logState("window-show");
    }
    void changeEvent(QEvent *event) override {
        QMainWindow::changeEvent(event);
        if (event->type() == QEvent::WindowStateChange && maxButton_)
            maxButton_->setGlyph(isMaximized() ? QStringLiteral("\uE923")
                                              : QStringLiteral("\uE922"));
        if (event->type() == QEvent::WindowStateChange &&
            centralLayout_) {
            const int frame =
                (isMaximized() || isFullScreen()) ? 0 : 1;
            centralLayout_->setContentsMargins(frame, frame, frame,
                                               frame);
        }
        // Returning to the window views the current tab: clear
        // its unread now (not on background attach/overview).
        if (event->type() == QEvent::ActivationChange ||
            event->type() == QEvent::WindowStateChange)
            markActiveTabViewed();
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
        if (overlay_)
            overlay_->move((width() - overlay_->width()) / 2, 56);
        if (picker_)
            picker_->move(qMax(0, width() - picker_->width() - 8),
                          38);
    }
    bool eventFilter(QObject *watched, QEvent *event) override {
        // Palette/picker are child overlays (not Qt::Popup
        // top-levels -- see showOverlay), so click-outside is
        // handled here: a press outside the overlay closes it
        // and is consumed, like a popup. Presses inside a
        // context menu / modal opened from the overlay are
        // exempt (their actions still need the overlay state).
        if (event->type() == QEvent::MouseButtonPress &&
            (overlay_ || picker_) &&
            !QApplication::activeModalWidget()) {
            auto *mouse = static_cast<QMouseEvent *>(event);
            QWidget *popup = QApplication::activePopupWidget();
            bool inPopup = false;
            for (QObject *o = watched; o; o = o->parent())
                if (popup && o == popup) inPopup = true;
            if (!inPopup) {
                QFrame *frame = overlay_ ? overlay_ : picker_;
                QPoint global = mouse->globalPosition().toPoint();
                if (!QRect(frame->mapToGlobal(QPoint(0, 0)),
                           frame->size())
                         .contains(global)) {
                    if (overlay_) closeOverlay(false);
                    else closePicker(false);
                    return true;
                }
            }
        }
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
        if (pickerEdit_ && watched == pickerEdit_ &&
            event->type() == QEvent::InputMethod) {
            pickerComposing_ =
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
            if (pickerEdit_ && watched == pickerEdit_ &&
                event->type() == QEvent::KeyPress &&
                handlePickerKey(key))
                return true;
            if (handleShortcut(key))
                return true;
        }
        // Clicking/tabbing into a split pane makes it the focused
        // pane (titlebar tab state follows).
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
    // Session tab pages/splits. tabPages_ parallels tabs_ order
    // and the titlebar strip (kept in sync on drag-reorder).
    QStackedWidget *centerStack_ = nullptr;
    QTabWidget *tabs_ = nullptr;
    QVector<TabPage *> tabPages_;
    // Per-session tab prefs (pin + colour label), keyed
    // "host|session", persisted in QSettings "tabs/prefs" so
    // they survive tab close and restart (v0.22.0).
    QJsonObject tabPrefs_;
    QFont termFont_;
    bool layoutRestored_ = false;
    bool layoutSaveErrorShown_ = false; // saveLayout guard during startup
    bool switchingTabs_ = false;  // reentrancy guard
    int tabSwitchGen_ = 0; // rapid-switch coalescing generation
    // Perf instrumentation state (perf_log.h): summary timer runs
    // only while enabled; counters accumulate only then.
    QTimer *perfTimer_ = nullptr;
    QMap<QString, TerminalWidget::PerfStats> perfLastByPane_;
    qint64 perfOverviewCount_ = 0, perfOverviewNs_ = 0;
    qint64 perfAttachCount_ = 0, perfDetachCount_ = 0,
           perfSnapshotCount_ = 0;
    qint64 perfLastOverviewCount_ = 0, perfLastOverviewNs_ = 0;
    qint64 perfLastAttachCount_ = 0, perfLastDetachCount_ = 0,
           perfLastSnapshotCount_ = 0;
    QWidget *titleBar_ = nullptr;
    QVBoxLayout *centralLayout_ = nullptr; // amber frame inset
    TitleTabBar *titleTabBar_ = nullptr;
    TitleBarButton *plusButton_ = nullptr;
    TitleBarButton *settingsButton_ = nullptr;
    TitleBarButton *maxButton_ = nullptr;
    QLabel *toast_ = nullptr;
    QTimer *toastTimer_ = nullptr;
    frameless::Dialog *enrollDialog_ = nullptr;
    QLabel *enrollStatus_ = nullptr;
    // One button drives the whole enrollment flow; its label and
    // enabled state follow the phase (start -> fetching code ->
    // waiting for browser approval -> retry after failure).
    QPushButton *enrollButton_ = nullptr;
    QString enrollUrl_;
    bool enrollWaiting_ = false; // code issued, approval pending
    QJsonArray hosts_;
    QString selfId_, accountUser_;
    QMap<QString, QString> hostStates_, hostMessages_, hostNames_;
    // Current route per host ("lan"/"tailscale"/"relay"/"") and
    // its direct endpoint, from hostState events; learned/manual
    // endpoints + toggle from nodes/endpoints events (core state).
    QMap<QString, QString> hostRoutes_, hostRouteEndpoints_;
    QJsonObject endpoints_;
    bool directEnabled_ = true;
    bool localEnabled_ = true; // local runnerd node (core state)
    QTableWidget *directTable_ = nullptr; // Settings 账户 page, while open
    QStringList directTableHosts_;
    // Rebuilds account node rows from orderedHosts() (same node
    // set/order as the Add Session picker) while Settings open.
    std::function<void()> rebuildDirectTable_;
    QMap<QString, bool> hostOnline_;
    QSet<QString> pairedIds_;
    QMap<QString, QVector<ChatInfo>> chatsByHost_;
    // Mission visibility (Overview.missions) + archived direct
    // sessions (local daemon only) + per-host terminal palette
    // (Overview.terminalPalette; absent = built-in fallback).
    QMap<QString, QVector<MissionInfo>> missionsByHost_;
    QMap<QString, QVector<ChatInfo>> archivedByHost_;
    QMap<QString, session_actions_logic::Palette> hostPalettes_;
    // Panes retargeted by restart: don't prune on a stale
    // overview that predates the new session id (host|session ->
    // expiry epoch ms).
    QMap<QString, qint64> pruneGuard_;
    QString pendingRestartHost_, pendingRestartSession_;
    QString currentHost_, currentSession_, pendingPinHost_;
    // Most-recently-focused sessions (host|session, front = most
    // recent) for switcher ordering; in-memory only.
    QStringList recentSessions_;
    QString pendingOpenHost_, pendingOpenSession_;
    QString pendingShellCommand_, pendingShellSession_, pendingShellHost_;
    qint64 pendingShellExpiry_ = 0;
    bool flashOn_ = true;
    bool notificationsEnabled_ = true;
    bool notifyCompleted_ = true, notifyNeedsYou_ = true,
         notifyError_ = true, notifySound_ = true;
    TerminalWidget::Settings termSettings_ = TerminalWidget::loadSettings();
    bool followHostPalette_ =
        QSettings().value("terminal/followHostPalette", true).toBool();
    // Theme: 0 follow system, 1 light, 2 dark (One Half Dark).
    int themeMode_ = qBound(0, QSettings().value("appearance/theme", 0).toInt(), 2);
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
    QNetworkAccessManager *ensureNet() {
        if (!net_) net_ = new QNetworkAccessManager(this);
        return net_;
    }
    UpdateInfo update_;
    bool updateAvailable_ = false;
    bool updateCheckInFlight_ = false;
    int autoCheckAttempts_ = 0;
    QWidget *updateBanner_ = nullptr;
    QLabel *updateBannerLabel_ = nullptr;
    QPushButton *updateBannerDownload_ = nullptr;
    // Settings → 关于 widgets, valid only while the dialog is open.
    QPointer<QLabel> settingsUpdateStatus_;
    QPointer<QPushButton> settingsCheckBtn_, settingsDownloadBtn_,
        settingsNotesBtn_;
    bool settingsDownloadRequested_ = false;
    // Download state (one at a time; mirror first, direct fallback).
    bool downloading_ = false;
    bool downloadCancelled_ = false;
    int downloadAttempt_ = 0; // index into update_logic sources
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
    QString overlayKind_; // palette|session|host|palette-* submenu
    QWidget *overlayReturnFocus_ = nullptr;
    bool overlayComposing_ = false; // IME preedit in overlay input
    QElapsedTimer overlayRefreshTimer_;
    // + session picker popover (rebuilt per open, deleted on
    // close; model rows are node headers + sessions).
    QFrame *picker_ = nullptr;
    QLineEdit *pickerEdit_ = nullptr;
    QListView *pickerList_ = nullptr;
    QStandardItemModel *pickerModel_ = nullptr;
    QLabel *pickerFooter_ = nullptr;
    bool pickerComposing_ = false;

    // ---- Windows notifications (WinRT toast, no tray icon) ----
    // Fed only by overview/status events already received; zero
    // extra hub requests. WinRT toasts (Action Center, click opens
    // the session); no tray icon (boss ruling), WinRT failure
    // falls back to an in-app toast. Closing quits as before.
    void initNotifications() {
        QSettings ns;
        notificationsEnabled_ = ns.value("notifications/enabled", true).toBool();
        notifyCompleted_ = ns.value("notifications/completed", true).toBool();
        notifyNeedsYou_ = ns.value("notifications/needsYou", true).toBool();
        notifyError_ = ns.value("notifications/error", true).toBool();
        notifySound_ = ns.value("notifications/sound", true).toBool();
        // WinRT toast identity: set the process AUMID now (cheap,
        // taskbar grouping); the Start Menu shortcut is created /
        // repaired automatically shortly after startup (v0.21.0:
        // no Settings button for it any more), deferred past the
        // first paint so COM + file IO stays off the ctor path.
        // ensureIdentity is idempotent and skips the rewrite when
        // the shortcut already targets this exe; the first toast
        // re-ensures as a fallback. Failure = in-app fallback.
        win_toast::setProcessAumid();
        QTimer::singleShot(0, this, [this] {
            if (!win_toast::ensureIdentity())
                toastIdentityError_ = win_toast::lastError();
            toastIdentityEnsured_ = true;
        });
    }

    void openNotifiedSession(const QString &host, const QString &session) {
        if (!host.isEmpty() && !session.isEmpty()) {
            if (const ChatInfo *found = findChat(host, session)) {
                ChatInfo chat = *found;
                openChat(chat);
            } else {
                // Cold start from an Action Center click: the
                // overview has not arrived yet; pendingOpen
                // opens it when it does.
                pendingOpenHost_ = host;
                pendingOpenSession_ = session;
            }
        }
        focusWindow();
    }
    // Toast launch payload ("host<US>session", percent-encoded
    // in the XML; Windows passes it as a command-line argument
    // when the app was not running, and our second launch
    // forwards it through the single-instance pipe).
    void handleLaunchPayloadImpl(const QString &payload) {
        QString decoded = QUrl::fromPercentEncoding(payload.toUtf8());
        QStringList parts = decoded.split(QChar(0x1f));
        if (parts.size() == 2)
            openNotifiedSession(parts[0], parts[1]);
        else
            wakeExisting();
    }

    // One notification through WinRT toast; false = caller falls
    // back to an in-app toast.
    bool toastIdentityEnsured_ = false;
    QString toastIdentityError_;
    QString lastToastError_;
    bool showWinToast(const QString &title, const QString &body,
                      const QString &host, const QString &session) {
        if (!toastIdentityEnsured_) {
            toastIdentityEnsured_ = true;
            if (!win_toast::ensureIdentity())
                toastIdentityError_ = win_toast::lastError();
        }
        bool ok = win_toast::show(
            title, body, host + QChar(0x1f) + session, notifySound_,
            [this, host, session] {
                // Activated fires on a WinRT thread.
                QMetaObject::invokeMethod(
                    this, [this, host, session] {
                        openNotifiedSession(host, session);
                    },
                    Qt::QueuedConnection);
            });
        if (!ok) {
            lastToastError_ = win_toast::lastError();
            if (!toastIdentityError_.isEmpty())
                lastToastError_ +=
                    QStringLiteral("；身份：") + toastIdentityError_;
            create_log::write(
                QStringLiteral("winrt toast failed: %1")
                    .arg(lastToastError_));
        }
        return ok;
    }

    void sendTestNotification() {
        if (!notificationsEnabled_) {
            showToast("通知总开关已关闭，先开启「发送 Windows 通知」");
            return;
        }
        notifyHost_.clear();
        notifySession_.clear();
        if (showWinToast("Runner 测试通知", "通知可用。点击通知将打开 RunnerQt。",
                         QString(), QString()))
            return;
        // Discriminator: stage + HRESULT in one short line the
        // boss can report verbatim (also in create.log).
        showToast(lastToastError_.isEmpty()
                      ? QStringLiteral("WinRT 通知不可用")
                      : QStringLiteral("WinRT 通知不可用：") +
                            lastToastError_);
    }

    // Bring `w` to the foreground and give it keyboard focus.
    //
    // Why this is hard: notifications here are tray balloons
    // (QSystemTrayIcon::showMessage / Shell_NotifyIcon), not WinRT
    // toasts with a COM activator, so clicking one grants this
    // process NO foreground rights -- the shell stays foreground
    // and SetForegroundWindow is refused by the foreground lock
    // (boss device v0.11.1-v0.11.5: taskbar button flashed, i.e.
    // our FlashWindowEx fallback ran, window never came front).
    // AllowSetForegroundWindow cannot help: only the current
    // foreground process may grant rights, and that is the shell.
    //
    // Reliable combination, in order:
    //  1. Restore via WM_SYSCOMMAND/SC_RESTORE if iconic (the
    //     taskbar-click path), else SW_SHOW.
    //  2. Simulated Alt press (SendInput VK_MENU): a process that
    //     just received/sent menu-key input is treated as having
    //     user input, which lifts the foreground lock. Long-
    //     standing workaround; harmless if Alt is already down.
    //  3. AttachThreadInput(foregroundThread -> ourThread): share
    //     the foreground thread's input queue so SetForeground-
    //     Window/SetActiveWindow/SetFocus are honoured. NOTE the
    //     direction -- foreground thread attaches TO ours; the
    //     previous code attached the reverse way.
    //  4. BringWindowToTop + SetForegroundWindow (return value
    //     checked and logged).
    //  5. If still not foreground: SetWindowPos HWND_TOPMOST then
    //     HWND_NOTOPMOST toggle (forces Z-order front), retry
    //     SetForegroundWindow, then SwitchToThisWindow (the
    //     Alt-Tab path, undocumented but stable in user32).
    //  6. Delayed retries (150/400/900 ms): the click races the
    //     shell's toast-dismissal animation, during which the
    //     shell may re-take foreground after we win it. Flash the
    //     taskbar only after the last retry still fails.
    // Every attempt is appended to <AppData>/foreground.log so a
    // device failure can be diagnosed from evidence, not guesses.
    static void logForeground(const QString &line) {
        QString dir = QStandardPaths::writableLocation(
            QStandardPaths::AppDataLocation);
        if (dir.isEmpty()) return;
        QDir().mkpath(dir);
        QFile file(dir + "/foreground.log");
        if (file.size() > 64 * 1024) file.remove();
        if (file.open(QIODevice::Append | QIODevice::Text)) {
            file.write(QDateTime::currentDateTime()
                           .toString(Qt::ISODate)
                           .toUtf8());
            file.write(" ");
            file.write(line.toUtf8());
            file.write("\n");
        }
    }

#ifdef Q_OS_WIN
    static bool tryBringToFrontWin(HWND hwnd, const char *phase) {
        const bool iconic = IsIconic(hwnd);
        const bool visible = IsWindowVisible(hwnd);
        HWND fgBefore = GetForegroundWindow();
        if (iconic)
            SendMessageW(hwnd, WM_SYSCOMMAND, SC_RESTORE, 0);
        else
            ShowWindow(hwnd, SW_SHOW);

        INPUT altDown{};
        altDown.type = INPUT_KEYBOARD;
        altDown.ki.wVk = VK_MENU;
        INPUT altUp = altDown;
        altUp.ki.dwFlags = KEYEVENTF_KEYUP;
        SendInput(1, &altDown, sizeof(INPUT));

        DWORD fgThread = 0;
        if (HWND fg = GetForegroundWindow())
            fgThread = GetWindowThreadProcessId(fg, nullptr);
        const DWORD curThread = GetCurrentThreadId();
        const bool attached = fgThread && fgThread != curThread &&
            AttachThreadInput(fgThread, curThread, TRUE);
        BringWindowToTop(hwnd);
        BOOL sfw = SetForegroundWindow(hwnd);
        SetActiveWindow(hwnd);
        SetFocus(hwnd);
        if (attached) AttachThreadInput(fgThread, curThread, FALSE);
        SendInput(1, &altUp, sizeof(INPUT));

        if (GetForegroundWindow() != hwnd) {
            SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 0, 0,
                         SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
            SetWindowPos(hwnd, HWND_NOTOPMOST, 0, 0, 0, 0,
                         SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
            sfw = SetForegroundWindow(hwnd);
        }
        if (GetForegroundWindow() != hwnd)
            SwitchToThisWindow(hwnd, TRUE);

        HWND fgAfter = GetForegroundWindow();
        logForeground(QString("%1 iconic=%2 visible=%3 fgBefore=%4 "
                              "attached=%5 sfw=%6 fgAfter=%7 ok=%8")
                          .arg(phase)
                          .arg(iconic)
                          .arg(visible)
                          .arg(reinterpret_cast<quintptr>(fgBefore), 0, 16)
                          .arg(attached)
                          .arg(sfw)
                          .arg(reinterpret_cast<quintptr>(fgAfter), 0, 16)
                          .arg(fgAfter == hwnd));
        return fgAfter == hwnd;
    }
#endif

    static void bringToFront(QWidget *w) {
        if (w->isMinimized()) w->showNormal(); else w->show();
#ifdef Q_OS_WIN
        HWND hwnd = reinterpret_cast<HWND>(w->winId());
        if (!tryBringToFrontWin(hwnd, "immediate")) {
            QPointer<QWidget> guard(w);
            const int delays[] = {150, 400, 900};
            for (int i = 0; i < 3; ++i) {
                const bool last = i == 2;
                QTimer::singleShot(delays[i], w, [guard, hwnd, last] {
                    if (!guard || !IsWindow(hwnd)) return;
                    if (GetForegroundWindow() == hwnd) return;
                    if (tryBringToFrontWin(hwnd, "retry")) {
                        guard->raise();
                        guard->activateWindow();
                    } else if (last) {
                        FLASHWINFO flash{sizeof(flash), hwnd,
                                         FLASHW_ALL | FLASHW_TIMERNOFG,
                                         3, 0};
                        FlashWindowEx(&flash);
                    }
                });
            }
        }
#endif
        w->raise();
        w->activateWindow();
        if (QWindow *win = w->windowHandle()) win->requestActivate();
    }

    void focusWindow() {
        bringToFront(enrollDialog_ ? static_cast<QWidget *>(enrollDialog_)
                                   : static_cast<QWidget *>(this));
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
        if (kind != notify_logic::Kind::None) {
            QString title = displayTitle(chat.host, chat.session,
                                         chat.title);
            if (chat.isMissionMember())
                title += "（Mission：" + chat.missionTitle +
                         (chat.handle.isEmpty()
                              ? QString()
                              : " · @" + chat.handle) +
                         "）";
            out.append({kind, chat.host, chat.session, title});
        }
    }

    static QString notifyLabel(notify_logic::Kind kind) {
        switch (kind) {
        case notify_logic::Kind::NeedsYou: return "需要你的决定";
        case notify_logic::Kind::Error: return "会话出错";
        default: return "任务完成";
        }
    }

    void presentNotifications(const QVector<PendingNotification> &all) {
        QVector<PendingNotification> items;
        for (const auto &item : all) {
            bool on = item.kind == notify_logic::Kind::Completed
                          ? notifyCompleted_
                      : item.kind == notify_logic::Kind::NeedsYou
                          ? notifyNeedsYou_
                          : notifyError_;
            if (on) items.append(item);
        }
        if (items.isEmpty() || !notificationsEnabled_) return;
        // WinRT toast (Action Center); in-app toast fallback.
        {
            QString title, body;
            if (items.size() == 1) {
                const auto &item = items.first();
                QString hostName = hostNames_.value(item.host);
                title = notifyLabel(item.kind) + "：" + item.title;
                body = hostName.isEmpty() ? "点击打开会话"
                                          : hostName + " · 点击打开会话";
            } else {
                title = QString("Runner：%1 个会话有更新").arg(items.size());
                QStringList lines;
                for (int i = 0; i < items.size() && i < 5; ++i) {
                    QString hostName = hostNames_.value(items[i].host);
                    lines.append("· " + notifyLabel(items[i].kind) + "：" +
                                 items[i].title +
                                 (hostName.isEmpty() ? "" : "（" + hostName + "）"));
                }
                if (items.size() > 5)
                    lines.append(QString("…等 %1 个会话").arg(items.size()));
                body = lines.join('\n');
            }
            if (showWinToast(title, body, items.first().host,
                             items.first().session))
                return;
        }
        // No tray icon (boss ruling): WinRT is the only system
        // notification path; fallback is an in-app toast.
        showToast(items.size() == 1
                      ? notifyLabel(items.first().kind) + "：" +
                            items.first().title
                      : QString("Runner：%1 个会话有更新")
                            .arg(items.size()));
    }

    // ---- auto-update: GitHub Releases check / download / apply ----
    // Check api.github.com/repos/syrr/runner-qt/releases/latest on
    // startup (once a day, toggle in Settings → 关于） and manually.
    // Download goes through domestic mirrors (gh-proxy.com,
    // gh-proxy.org, ghfast.top) with direct-GitHub fallback; the zip's SHA-256 (asset digest / .sha256 asset /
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
        QNetworkReply *reply = ensureNet()->get(req);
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
        if (settingsButton_)
            settingsButton_->setToolTip(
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
            settingsNotesBtn_->setVisible(updateAvailable_ &&
                                          !update_.notesUrl.isEmpty());
        if (settingsCheckBtn_)
            settingsCheckBtn_->setEnabled(!updateCheckInFlight_);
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
        QString url = QString::fromStdString(update_logic::mirrorUrl(
            update_.sha256Url.toStdString(), attempt));
        QNetworkRequest req{QUrl(url)};
        req.setHeader(QNetworkRequest::UserAgentHeader,
                      "RunnerQt/" + currentVersion());
        req.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                         QNetworkRequest::NoLessSafeRedirectPolicy);
        req.setTransferTimeout(20000);
        QNetworkReply *reply = ensureNet()->get(req);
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
            } else if (attempt + 1 <
                       update_logic::downloadAttemptCount()) {
                fetchChecksum(attempt + 1);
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
        QString url = QString::fromStdString(update_logic::mirrorUrl(
            update_.assetUrl.toStdString(), attempt));
        setDownloadStatus("正在经 " +
                          QString::fromStdString(
                              update_logic::attemptLabel(attempt)) +
                          " 下载 v" + update_.version + "…");
        if (downloadBar_) downloadBar_->setValue(0);
        QNetworkRequest req{QUrl(url)};
        req.setHeader(QNetworkRequest::UserAgentHeader,
                      "RunnerQt/" + currentVersion());
        req.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                         QNetworkRequest::NoLessSafeRedirectPolicy);
        req.setTransferTimeout(120000);
        QNetworkReply *reply = ensureNet()->get(req);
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
                         QString::fromStdString(
                             update_logic::attemptLabel(
                                 downloadAttempt_)))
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
                if (attempt + 1 <
                    update_logic::downloadAttemptCount()) {
                    startDownloadAttempt(attempt + 1);
                    return;
                }
                downloading_ = false;
                closeDownloadDialog();
                refreshUpdateUi();
                framelessMessage(
                    this, "更新",
                    "下载失败（全部镜像与直连均失败）：" + errorText +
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
            if (!update_.sha256.isEmpty() &&
                attempt + 1 < update_logic::downloadAttemptCount()) {
                // This source served wrong bytes; try the next
                // mirror/direct source in the chain.
                setDownloadStatus("文件校验不符，切换下载源重试…");
                startDownloadAttempt(attempt + 1);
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
        // --rq-restarted: the new exe must take over as the
        // single instance once this process exits, not wake it
        // and exit itself (see main()).
        if (!QProcess::startDetached(
                exePath, {QStringLiteral("--rq-restarted")},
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

    // ---- titlebar: logo / chat tabs (horizontal scroll) / +
    // fixed immediately left of settings / settings / Windows-
    // metric caption buttons. Empty strip drags the window. ----
    void buildTitleBar(QWidget *center) {
        auto *central = new QWidget(this);
        // 1px amber frame around the whole window (brand
        // colour): the central widget paints #d97706 and the
        // layout inset leaves it visible on all four edges.
        // Maximized/fullscreen drops the inset (changeEvent).
        central->setObjectName("mainFrame");
        auto *layout = new QVBoxLayout(central);
        centralLayout_ = layout;
        layout->setContentsMargins(1, 1, 1, 1);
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
        brand->setToolTip("Runner");
        row->addWidget(brand);
        row->addSpacing(4);
        titleTabBar_ = new TitleTabBar(bar);
        titleTabBar_->setFixedHeight(38);
        titleTabBar_->activated = [this](int index) {
            if (index >= 0 && index < tabPages_.size())
                tabs_->setCurrentIndex(index);
        };
        titleTabBar_->closeRequested = [this](int index) {
            closeTab(index); // detach only, session keeps running
        };
        titleTabBar_->moved = [this](int from, int to) {
            if (from < 0 || from >= tabPages_.size() || to < 0 ||
                to >= tabPages_.size() || from == to)
                return;
            std::vector<bool> pinned;
            for (auto *t : tabPages_) pinned.push_back(t->pinned);
            to = tab_prefs_logic::clampDropIndex(from, to, pinned);
            if (to == from) return;
            tabPages_.move(from, to);
            QWidget *page = tabs_->widget(from);
            QString text = tabs_->tabText(from);
            QSignalBlocker blocker(tabs_);
            tabs_->removeTab(from);
            tabs_->insertTab(to, page, text);
            tabs_->setCurrentIndex(to);
            refreshTitleTabs();
            saveLayout();
        };
        titleTabBar_->contextMenu = [this](int index,
                                           const QPoint &global) {
            QTimer::singleShot(0, this, [this, index, global] {
                onTabContextMenu(index, global);
            });
        };
        row->addWidget(titleTabBar_, 1);
        // + is fixed here, left of settings, however many tabs
        // overflow the scrolling strip.
        plusButton_ = new TitleBarButton(TitleBarButton::Kind::Tool, bar);
        plusButton_->setObjectName("titlePlusButton");
        plusButton_->setIcon(runnerIcon("plus.svg"));
        plusButton_->setIconSize(QSize(16, 16));
        plusButton_->setFixedSize(36, 38);
        plusButton_->setToolTip("打开会话");
        plusButton_->setFocusPolicy(Qt::NoFocus);
        connect(plusButton_, &QAbstractButton::clicked, this,
                [this] { showPicker(); });
        row->addWidget(plusButton_);
        settingsButton_ =
            new TitleBarButton(TitleBarButton::Kind::Tool, bar);
        settingsButton_->setIcon(runnerIcon("settings.svg"));
        settingsButton_->setIconSize(QSize(16, 16));
        settingsButton_->setFixedSize(36, 38);
        settingsButton_->setToolTip("设置 (Ctrl+,)");
        connect(settingsButton_, &QAbstractButton::clicked, this,
                [this] { openSettings(); });
        row->addWidget(settingsButton_);
        // Ctrl+, via handleShortcut.

        // Windows caption metrics: 46px cells, Segoe MDL2 glyphs.
        auto caption = [bar, row](const QString &glyph,
                                  TitleBarButton::Kind kind) {
            auto *btn = new TitleBarButton(kind, bar);
            btn->setGlyph(glyph);
            btn->setFixedSize(46, 38);
            row->addWidget(btn);
            return btn;
        };
        connect(caption(QStringLiteral("\uE921"),
                        TitleBarButton::Kind::Caption),
                &QAbstractButton::clicked, this,
                [this] { showMinimized(); });
        maxButton_ = caption(QStringLiteral("\uE922"),
                             TitleBarButton::Kind::Caption);
        connect(maxButton_, &QAbstractButton::clicked, this, [this] {
            if (isMaximized()) showNormal(); else showMaximized();
        });
        connect(caption(QStringLiteral("\uE8BB"),
                        TitleBarButton::Kind::Close),
                &QAbstractButton::clicked, this, [this] { close(); });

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
            saveSettingChecked("update/dismissedVersion",
                               update_.version);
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
        layout->addWidget(center, 1);
        setCentralWidget(central);
    }

    // Window geometry + open tabs persist; tab pages/splits are
    // (de)serialized by tabsLayoutJson/restoreTabs.
    void restoreLayout() {
        QByteArray geometry =
            QSettings().value("window/geometry").toByteArray();
        if (!geometry.isEmpty()) restoreGeometry(geometry);
    }
    void saveLayout() {
        if (!layoutRestored_) return; // startup: don't clobber tabs
        QSettings settings;
        settings.setValue("tabs/layout", tabsLayoutJson());
        settings.setValue("window/geometry", saveGeometry());
        if (!syncSettings(settings) && !layoutSaveErrorShown_) {
            layoutSaveErrorShown_ = true;
            showError("窗口/标签布局保存失败，重启后可能丢失。");
        }
    }

    // Refresh the Settings 账户 node table (current route +
    // endpoints) from core events while the dialog is open.
    // Signals blocked: programmatic fills must not look like
    // manual edits.
    void refreshDirectTable() {
        if (!directTable_) return;
        QSignalBlocker blocker(directTable_);
        for (int r = 0; r < directTableHosts_.size(); ++r) {
            QString host = directTableHosts_[r];
            auto setCol = [&](int c, const QString &text) {
                if (auto *item = directTable_->item(r, c))
                    item->setText(text);
            };
            if (host == "local") {
                setCol(1, "本机");
                setCol(2, !localEnabled_ ? "已关闭"
                          : hostStates_.value("local") == "connected"
                              ? "本地进程" : "未运行");
                continue;
            }
            if (host == selfId_) {
                setCol(1, "本机");
                setCol(2, "—");
                continue;
            }
            bool online = hostOnline_.value(host);
            bool paired = pairedIds_.contains(host);
            setCol(1, !online ? (paired ? "离线 · 已配对" : "离线 · 未配对")
                     : paired ? "在线 · 已配对" : "在线 · 未配对");
            QString route = hostRoutes_.value(host);
            setCol(2, !online ? "离线"
                     : !paired ? "未配对"
                     : route == "lan" ? "局域网直连"
                     : route == "tailscale" ? "Tailscale 直连"
                     : route == "relay" ? "中继" : "未连接");
            QJsonObject routes = endpoints_[host].toObject();
            const char *fields[2] = {"lan", "tailscale"};
            for (int c = 0; c < 2; ++c) {
                auto *item = directTable_->item(r, 3 + c);
                if (!item) continue;
                if (!paired) {
                    item->setText("—");
                    item->setFlags(item->flags() & ~Qt::ItemIsEditable);
                    item->setForeground(uitheme::muted());
                    item->setToolTip("配对后可设置直连地址");
                    continue;
                }
                item->setFlags(item->flags() | Qt::ItemIsEditable);
                QJsonObject ep = routes[fields[c]].toObject();
                item->setText(ep["display"].toString());
                bool manual = ep["manual"].toBool();
                item->setForeground(manual || ep.isEmpty()
                                        ? uitheme::fg()
                                        : uitheme::muted());
                item->setToolTip(ep.isEmpty()
                    ? "未学习到；可手动填写 IP 或 MagicDNS 主机名"
                    : manual ? "手动设置；清空恢复自动学习"
                             : "自动学习（Welcome）；编辑后变为手动设置");
            }
        }
    }

    // ---- settings: frameless, Runner-style nav + pages ----
    void openSettings(int page = 0) {
        if (picker_) closePicker(false);
        frameless::Dialog dialog(this, "设置");
        dialog.resize(820, 600);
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
        // Official Runner shape: Remote access lives inside
        // the account page, not as its own category.
        // v0.21.0: 7 -> 5 pages; v0.23.6: 终端类型 moved from
        // 智能体 to the 终端 page; v0.23.9 nav order 终端/智能体/
        // 账户/通知/关于; v0.23.10 快捷键 own page before 关于.
        // Shape: settings_logic.h. Pages are
        // constructed below in dependency order and inserted at
        // their nav index.
        QStringList categories;
        for (const auto &c : settings_logic::categories())
            categories.append(QString::fromUtf8(c.c_str()));
        if (updateAvailable_)
            categories[settings_logic::kAboutPage] += " ●";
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
        // All settings apply + persist instantly (official Runner
        // behaviour); the dialog only has a Close button.
        auto saveSetting = [this](const QString &key,
                                  const QVariant &value) {
            saveSettingChecked(key, value);
        };
        // Merged pages can outgrow the dialog: wrap content in a
        // flat scroll area (square corners, no frame).
        auto makeScrollPage = [pages](QWidget *content, int index) {
            auto *scroll = new QScrollArea(pages);
            scroll->setWidgetResizable(true);
            scroll->setFrameShape(QFrame::NoFrame);
            scroll->setHorizontalScrollBarPolicy(
                Qt::ScrollBarAlwaysOff);
            scroll->setWidget(content);
            pages->insertWidget(index, scroll);
            return scroll;
        };
        auto sectionHeading = [](const QString &text, QWidget *parent) {
            auto *label = new QLabel(text, parent);
            QFont f = label->font();
            f.setBold(true);
            label->setFont(f);
            return label;
        };
        QTableWidget *termTable = nullptr;
        auto makeCrudSection = [sectionHeading](
                                   QWidget *content,
                                   QVBoxLayout *contentLayout,
                                   const QString &title,
                                   const QStringList &headers,
                                   QTableWidget **tableOut) {
            auto *page = new QWidget(content);
            auto *v = new QVBoxLayout(page);
            v->setContentsMargins(0, 0, 0, 0);
            auto *crudHead = sectionHeading(title, page);
            crudHead->setContentsMargins(0, 14, 0, 2);
            v->addWidget(crudHead);
            auto *table = new QTableWidget(0, headers.size(), page);
            table->setMinimumHeight(150);
            table->setHorizontalHeaderLabels(headers);
            table->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
            table->verticalHeader()->hide();
            table->verticalHeader()->setDefaultSectionSize(28);
            table->setSelectionBehavior(QAbstractItemView::SelectRows);
            v->addWidget(table, 1);
            auto *row = new QHBoxLayout;
            auto *add = new QPushButton("添加", page);
            auto *del = new QPushButton("删除选中", page);
            del->setEnabled(false);
            connect(table, &QTableWidget::itemSelectionChanged, del,
                    [table, del] {
                        bool deletable = false;
                        for (auto *item : table->selectedItems()) {
                            auto *first = table->item(item->row(), 0);
                            if (first && first->data(Qt::UserRole).toString() != "builtin")
                                deletable = true;
                        }
                        del->setEnabled(deletable);
                    });
            connect(add, &QPushButton::clicked, table, [table] {
                int r = table->rowCount();
                table->insertRow(r);
                table->setCurrentCell(r, 0);
                if (auto *item = table->item(r, 0)) table->editItem(item);
                else { table->setItem(r, 0, new QTableWidgetItem); table->editItem(table->item(r, 0)); }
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
            contentLayout->addWidget(page);
            *tableOut = table;
            return page;
        };
        // 终端 page (scheme B, v0.23.9): 终端 groups first
        // （字体与配色 -> 光标 -> 选择与粘贴 -> 其他）, then
        // 终端类型， and 外观与启动 (merged v0.21.0) last.
        // The appearance form is built here but only added to
        // the layout at the bottom, below the terminal types.
        auto *termContent = new QWidget(pages);
        auto *termLayout = new QVBoxLayout(termContent);
        termLayout->setContentsMargins(20, 16, 20, 16);
        auto *aForm = new QFormLayout;
        aForm->setContentsMargins(0, 0, 0, 0);
        aForm->setVerticalSpacing(8);
        auto *uiFamily = new QFontComboBox(termContent);
        uiFamily->setFixedWidth(240);
        uiFamily->setCurrentFont(QFont(settings.value("font/uiFamily", QApplication::font().family()).toString()));
        auto *uiSize = new QSpinBox(termContent);
        uiSize->setFixedWidth(240);
        uiSize->setRange(8, 24);
        uiSize->setValue(settings.value("font/uiSize", QApplication::font().pointSize()).toInt());
        auto applyUiFont = [this, uiFamily, uiSize, saveSetting] {
            QFont font = makeUiFont(uiFamily->currentFont().family(),
                                    uiSize->value());
            saveSetting("font/uiFamily", font.family());
            saveSetting("font/uiSize", font.pointSize());
            QApplication::setFont(font);
            refreshTitleTabs();
        };
        connect(uiFamily, &QFontComboBox::currentFontChanged, this,
                [applyUiFont](const QFont &) { applyUiFont(); });
        connect(uiSize, &QSpinBox::valueChanged, this,
                [applyUiFont](int) { applyUiFont(); });
        auto *themeCombo = new QComboBox(termContent);
        themeCombo->setFixedWidth(240);
        themeCombo->addItems({"跟随系统", "浅色", "深色（One Half Dark）"});
        themeCombo->setCurrentIndex(themeMode_);
        connect(themeCombo, &QComboBox::currentIndexChanged, this,
                [this, saveSetting](int v) {
                    themeMode_ = v;
                    saveSetting("appearance/theme", v);
                    applyTheme();
                });
        aForm->addRow("主题", themeCombo);
        auto *themeHint = new QLabel(
            "切换主题会把配色写入本机 Runner（daemon）并持久化，"
            "官方 Runner 与远程查看本机时也会受影响；远程节点的配色改不了。",
            termContent);
        themeHint->setWordWrap(true);
        aForm->addRow(themeHint);
        aForm->addRow("界面字体", uiFamily);
        aForm->addRow("界面字号", uiSize);
        auto *restoreCheck = new QCheckBox("启动时恢复已打开的标签", termContent);
        restoreCheck->setChecked(
            settings.value("window/restoreTabs", true).toBool());
        connect(restoreCheck, &QCheckBox::toggled, this,
                [saveSetting](bool on) {
                    saveSetting("window/restoreTabs", on);
                });
        aForm->addRow(restoreCheck);
        termLayout->addWidget(sectionHeading("终端", termContent));
        auto *termPage = termContent;
        auto *tForm = new QFormLayout;
        tForm->setContentsMargins(0, 0, 0, 0);
        tForm->setVerticalSpacing(8);
        termLayout->addLayout(tForm);
        auto groupHeading = [tForm, termPage](const QString &text,
                                              bool first = false) {
            auto *label = new QLabel(text, termPage);
            QFont f = label->font();
            f.setBold(true);
            label->setFont(f);
            // Section hierarchy: clear air above each group title
            // (boss: 配色跟随主机 -> 光标 too close).
            label->setContentsMargins(0, first ? 2 : 18, 0, 2);
            label->setStyleSheet(uitheme::dark() ? "color: #a7adb8;" : "color: #5f616b;");
            tForm->addRow(label);
        };
        auto addTermCheck = [this, tForm, termPage, saveSetting](
                                const QString &label, bool checked,
                                const QString &key,
                                std::function<void(bool)> apply) {
            auto *check = new QCheckBox(label, termPage);
            check->setChecked(checked);
            connect(check, &QCheckBox::toggled, this,
                    [this, key, saveSetting, apply](bool on) {
                        apply(on);
                        saveSetting(key, on);
                        applyTerminalSettings();
                    });
            tForm->addRow(check);
            return check;
        };
        groupHeading("字体与配色", true);
        auto *termFamily = new QFontComboBox(termPage);
        termFamily->setFixedWidth(240);
        termFamily->setFontFilters(QFontComboBox::MonospacedFonts);
        termFamily->setCurrentFont(QFont(settings.value("font/termFamily", termFont_.family()).toString()));
        auto *termSize = new QSpinBox(termPage);
        termSize->setFixedWidth(240);
        termSize->setRange(8, 32);
        termSize->setValue(settings.value("font/termSize", termFont_.pointSize()).toInt());
        auto applyTermFont = [this, termFamily, termSize, saveSetting] {
            QFont font(termFamily->currentFont().family(), termSize->value());
            saveSetting("font/termFamily", font.family());
            saveSetting("font/termSize", font.pointSize());
            applyTerminalFont(font);
        };
        connect(termFamily, &QFontComboBox::currentFontChanged, this,
                [applyTermFont](const QFont &) { applyTermFont(); });
        connect(termSize, &QSpinBox::valueChanged, this,
                [applyTermFont](int) { applyTermFont(); });
        tForm->addRow("终端字体", termFamily);
        tForm->addRow("终端字号", termSize);
        auto *lineHeight = new QDoubleSpinBox(termPage);
        lineHeight->setFixedWidth(240);
        lineHeight->setRange(1.0, 1.6);
        lineHeight->setSingleStep(0.05);
        lineHeight->setDecimals(2);
        lineHeight->setValue(termSettings_.lineHeight);
        connect(lineHeight, &QDoubleSpinBox::valueChanged, this,
                [this, saveSetting](double v) {
                    termSettings_.lineHeight = v;
                    saveSetting("terminal/lineHeight", v);
                    applyTerminalSettings();
                });
        tForm->addRow("行高", lineHeight);
        auto *followCheck = addTermCheck(
            "配色跟随主机（仅浅色远程节点）", followHostPalette_,
            "terminal/followHostPalette",
            [this](bool on) { followHostPalette_ = on; });
        followCheck->setEnabled(!uitheme::dark());
        followCheck->setToolTip(uitheme::dark()
            ? "深色主题固定 One Half Dark，此项不生效"
            : "远程主机配色覆盖本地浅色");
        groupHeading("光标");
        auto *cursorStyle = new QComboBox(termPage);
        cursorStyle->setFixedWidth(240);
        cursorStyle->addItems({"方块", "下划线", "竖线"});
        cursorStyle->setCurrentIndex(termSettings_.cursorStyle);
        connect(cursorStyle, &QComboBox::currentIndexChanged, this,
                [this, saveSetting](int v) {
                    termSettings_.cursorStyle = v;
                    saveSetting("terminal/cursorStyle", v);
                    applyTerminalSettings();
                });
        tForm->addRow("光标样式", cursorStyle);
        addTermCheck("光标闪烁", termSettings_.cursorBlink,
                     "terminal/cursorBlink",
                     [this](bool on) { termSettings_.cursorBlink = on; });
        groupHeading("选择与粘贴");
        auto *delimRow = new QWidget(termPage);
        auto *delimLayout = new QHBoxLayout(delimRow);
        delimLayout->setContentsMargins(0, 0, 0, 0);
        auto *delimiters = new QLineEdit(termPage);
        delimiters->setFixedWidth(240);
        delimiters->setText(termSettings_.wordDelimiters);
        auto *delimReset = new QPushButton("恢复默认", termPage);
        delimLayout->addWidget(delimiters);
        delimLayout->addWidget(delimReset);
        delimLayout->addStretch();
        connect(delimiters, &QLineEdit::textChanged, this,
                [this, saveSetting](const QString &v) {
                    termSettings_.wordDelimiters = v;
                    saveSetting("terminal/wordDelimiters", v);
                    applyTerminalSettings();
                });
        connect(delimReset, &QPushButton::clicked, delimiters,
                [delimiters] {
                    delimiters->setText(
                        worddelimiters::defaultDelimiters());
                });
        tForm->addRow("双击选词分词符", delimRow);
        addTermCheck("选中文本后自动复制", termSettings_.copyOnSelect,
                     "terminal/autoCopy",
                     [this](bool on) { termSettings_.copyOnSelect = on; });
        addTermCheck("中键粘贴", termSettings_.middleClickPaste,
                     "terminal/middleClickPaste",
                     [this](bool on) { termSettings_.middleClickPaste = on; });
        addTermCheck("多行粘贴前确认", termSettings_.pasteConfirm,
                     "terminal/pasteConfirm",
                     [this](bool on) { termSettings_.pasteConfirm = on; });
        groupHeading("其他");
        auto *scrollback = new QSpinBox(termPage);
        scrollback->setFixedWidth(240);
        scrollback->setRange(100, 200000);
        scrollback->setSingleStep(1000);
        scrollback->setValue(termSettings_.scrollbackLines);
        connect(scrollback, &QSpinBox::valueChanged, this,
                [this, saveSetting](int v) {
                    termSettings_.scrollbackLines = v;
                    saveSetting("terminal/scrollbackLines", v);
                    applyTerminalSettings();
                });
        tForm->addRow("回溯行数", scrollback);
        auto *bell = new QComboBox(termPage);
        bell->setFixedWidth(240);
        bell->addItems({"响铃", "视觉闪烁", "关闭"});
        bell->setCurrentIndex(termSettings_.bell);
        connect(bell, &QComboBox::currentIndexChanged, this,
                [this, saveSetting](int v) {
                    termSettings_.bell = v;
                    saveSetting("terminal/bell", v);
                    applyTerminalSettings();
                });
        tForm->addRow("铃声（BEL）", bell);
        // 终端类型 lives on the 终端 page (v0.23.6, moved from
        // 智能体）: shell definitions are terminal configuration.
        makeCrudSection(termContent, termLayout, "终端类型",
                        {"名称", "路径/脚本/命令", "参数"}, &termTable);
        {
            auto *note = new QLabel(
                "说明：runnerd 的 StartShell 不能选 shell，也没有"
                "“默认终端”设置；主机默认 shell 由 runnerd 决定"
                "（Windows 通常 PowerShell）。cmd/自定义终端是在"
                "默认 shell 打开后运行命令，不是原生切换 shell。",
                termContent);
            note->setWordWrap(true);
            note->setStyleSheet(uitheme::dark() ? "color: #8b919d;" : "color: #8a8d99;");
            termLayout->addWidget(note);
        }
        {
            auto *appearHead =
                sectionHeading("外观与启动", termContent);
            appearHead->setContentsMargins(0, 18, 0, 2);
            termLayout->addWidget(appearHead);
        }
        termLayout->addLayout(aForm);
        termLayout->addStretch(1);
        makeScrollPage(termContent, settings_logic::kTerminalPage);
        // 通知
        auto *notifyPage = new QWidget(pages);
        auto *nLayout = new QVBoxLayout(notifyPage);
        nLayout->setContentsMargins(20, 16, 20, 16);
        auto addNotifyCheck = [this, nLayout, notifyPage, saveSetting](
                                  const QString &label, bool checked,
                                  const QString &key, bool *member,
                                  bool sub = false) {
            auto *check = new QCheckBox(label, notifyPage);
            check->setChecked(checked);
            if (sub) check->setContentsMargins(24, 0, 0, 0);
            connect(check, &QCheckBox::toggled, this,
                    [key, saveSetting, member](bool on) {
                        *member = on;
                        saveSetting(key, on);
                    });
            nLayout->addWidget(check);
            return check;
        };
        auto *notifyMaster = addNotifyCheck(
            "发送 Windows 通知", notificationsEnabled_,
            "notifications/enabled", &notificationsEnabled_);
        // Event subs indented under the master, urgency order;
        // sound is a modifier, separated below the events.
        QVector<QCheckBox *> notifySubs = {
            addNotifyCheck("需要你的决定", notifyNeedsYou_,
                           "notifications/needsYou", &notifyNeedsYou_,
                           true),
            addNotifyCheck("任务完成", notifyCompleted_,
                           "notifications/completed", &notifyCompleted_,
                           true),
            addNotifyCheck("会话出错", notifyError_,
                           "notifications/error", &notifyError_, true)};
        nLayout->addSpacing(8);
        notifySubs.append(addNotifyCheck(
            "通知声音", notifySound_, "notifications/sound",
            &notifySound_));
        auto syncNotifySubs = [notifySubs](bool on) {
            for (auto *sub : notifySubs) sub->setEnabled(on);
        };
        syncNotifySubs(notificationsEnabled_);
        connect(notifyMaster, &QCheckBox::toggled, notifyPage,
                syncNotifySubs);
        auto *testRow = new QHBoxLayout;
        auto *testNotify = new QPushButton("发送测试通知", notifyPage);
        connect(testNotify, &QPushButton::clicked, this,
                [this] { sendTestNotification(); });
        testRow->addWidget(testNotify);
        testRow->addStretch();
        nLayout->addLayout(testRow);
        nLayout->addStretch();
        pages->insertWidget(settings_logic::kNotifyPage, notifyPage);
        // 账户页的节点/远程访问部分（与已配对节点合并为一张
        // 表：本机行置顶，已配对节点一行含线路与手动地址；
        // toggles + manual endpoints instant-save into core
        // state, live channels re-race on change). Embedded into
        // the account page below, not a settings page itself.
        auto *directPage = new QWidget(pages);
        auto *dLayout = new QVBoxLayout(directPage);
        dLayout->setContentsMargins(0, 0, 0, 0);
        auto *localCheck = new QCheckBox(
            "连接本地 Runner 进程（本机节点，connect-only）", directPage);
        localCheck->setChecked(localEnabled_);
        connect(localCheck, &QCheckBox::toggled, this, [this](bool on) {
            localEnabled_ = on;
            sendCommand({{"cmd", "setLocalEnabled"}, {"enabled", on}});
            if (rebuildDirectTable_) rebuildDirectTable_();
            refreshSessionUi();
        });
        dLayout->addWidget(localCheck);
        auto *directCheck = new QCheckBox(
            "优先直连（局域网 / Tailscale），失败自动回退 hub 中继",
            directPage);
        directCheck->setChecked(directEnabled_);
        connect(directCheck, &QCheckBox::toggled, this, [this](bool on) {
            directEnabled_ = on;
            sendCommand({{"cmd", "setDirectEnabled"}, {"enabled", on}});
        });
        dLayout->addWidget(directCheck);
        auto *directTable = new QTableWidget(0, 5, directPage);
        directTable->setHorizontalHeaderLabels(
            {"节点", "状态", "当前线路", "局域网地址", "Tailscale 地址"});
        directTable->horizontalHeader()->setSectionResizeMode(
            QHeaderView::Stretch);
        directTable->verticalHeader()->hide();
        directTable->verticalHeader()->setDefaultSectionSize(28);
        directTable->setSelectionBehavior(QAbstractItemView::SelectRows);
        directTable_ = directTable;
        // Same node set and order as the Add Session picker
        // (orderedHosts: 本机 -> 在线已配对 -> 在线未配对 ->
        // 离线), rebuilt live on nodes events while open.
        auto rebuildRows = [this, directTable] {
            // Nodes tick (60 s) must not wipe a manual-address
            // edit in progress: defer until editing ends.
            QWidget *focus = QApplication::focusWidget();
            bool editing = focus && focus != directTable &&
                           directTable->isAncestorOf(focus);
            if (editing) {
                QTimer::singleShot(2000, this, [this] {
                    if (rebuildDirectTable_) rebuildDirectTable_();
                });
                return;
            }
            QString selected = directTableHosts_.value(
                directTable->currentRow());
            QSignalBlocker blocker(directTable);
            directTable->setRowCount(0);
            directTableHosts_.clear();
            for (const QJsonObject &h : orderedHosts()) {
                QString id = h["id"].toString();
                int r = directTable->rowCount();
                directTable->insertRow(r);
                directTableHosts_.append(id);
                auto *nameItem =
                    new QTableWidgetItem(h["name"].toString());
                nameItem->setFlags(nameItem->flags() &
                                   ~Qt::ItemIsEditable);
                directTable->setItem(r, 0, nameItem);
                for (int c = 1; c < 5; ++c) {
                    auto *item = new QTableWidgetItem(
                        (id == "local" || id == selfId_) && c >= 3
                            ? "—" : "");
                    if (c < 3 || id == "local" || id == selfId_)
                        item->setFlags(item->flags() &
                                       ~Qt::ItemIsEditable);
                    if (c >= 3)
                        item->setForeground(uitheme::muted());
                    directTable->setItem(r, c, item);
                }
                if (id == selected) directTable->setCurrentCell(r, 0);
            }
            refreshDirectTable();
        };
        rebuildDirectTable_ = rebuildRows;
        rebuildRows();
        connect(directTable, &QTableWidget::itemChanged, this,
                [this](QTableWidgetItem *item) {
            if (!directTable_ || item->column() < 3) return;
            QString host = directTableHosts_.value(item->row());
            if (host.isEmpty() || host == "local" ||
                !pairedIds_.contains(host))
                return;
            sendCommand({{"cmd", "setManualEndpoint"}, {"host", host},
                         {"route", item->column() == 3 ? "lan" : "tailscale"},
                         {"address", item->text().trimmed()}});
        });
        dLayout->addWidget(directTable, 1);
        auto *unpairRow = new QHBoxLayout;
        auto *pairBtn = new QPushButton("配对选中节点", directPage);
        pairBtn->setEnabled(false);
        auto *unpair = new QPushButton("解除选中节点配对", directPage);
        unpair->setEnabled(false);
        auto updatePairButtons = [this, directTable, pairBtn, unpair] {
            int r = directTable->currentRow();
            QString host = directTableHosts_.value(r);
            bool remote = r >= 0 && host != "local" && host != selfId_;
            pairBtn->setEnabled(remote && !pairedIds_.contains(host) &&
                                hostOnline_.value(host));
            unpair->setEnabled(remote && pairedIds_.contains(host));
        };
        connect(directTable, &QTableWidget::itemSelectionChanged,
                directPage, updatePairButtons);
        connect(pairBtn, &QPushButton::clicked, this,
                [this, directTable] {
                    QString host = directTableHosts_.value(
                        directTable->currentRow());
                    if (!host.isEmpty()) promptPin(host, QString());
                });
        connect(unpair, &QPushButton::clicked, this,
                [this, directTable, updatePairButtons] {
                    int r = directTable->currentRow();
                    QString host = directTableHosts_.value(r);
                    if (r < 0 || host.isEmpty() || host == "local")
                        return;
                    QString name = directTable->item(r, 0)
                                       ? directTable->item(r, 0)->text()
                                       : host;
                    if (framelessMessage(directTable, "解除配对",
                            "解除与「" + name + "」的配对？之后连接需要重新输入 PIN。",
                            {"解除配对", "取消"}) != 0)
                        return;
                    sendCommand({{"cmd", "unpair"}, {"host", host}});
                    pairedIds_.remove(host);
                    // Node stays listed (now 未配对), in sync
                    // with the picker; only its status changes.
                    if (rebuildDirectTable_) rebuildDirectTable_();
                    updatePairButtons();
                    showToast("已解除配对：" + name);
                });
        unpairRow->addWidget(pairBtn);
        unpairRow->addWidget(unpair);
        unpairRow->addStretch();
        dLayout->addLayout(unpairRow);

        // 智能体 page: detected + custom agents only (terminal
        // types moved to the 终端 page in v0.23.6).
        auto *agentsContent = new QWidget(pages);
        auto *agentsLayout = new QVBoxLayout(agentsContent);
        agentsLayout->setContentsMargins(20, 16, 20, 16);
        QTableWidget *agentTable = nullptr;
        makeCrudSection(agentsContent, agentsLayout, "自定义智能体预设",
                        {"名称", "Runtime", "工作目录", "模型"},
                        &agentTable);
        {
            auto *note = new QLabel(
                "预设只保存 Runtime / 工作目录 / 模型，走 runnerd "
                "原生新建路径；runnerd 不支持自定义命令，未提供命令/参数。",
                agentsContent);
            note->setWordWrap(true);
            note->setForegroundRole(QPalette::Mid);
            agentsLayout->addWidget(note);
        }
        // Detected agents (official catalog, this machine's PATH +
        // known install dirs), refreshed on every Settings open.
        // Enable toggles use official disabled_agents semantics.
        {
            auto *page = agentsContent;
            auto *v = agentsLayout;
            auto *detected = new QTableWidget(0, 4, page);
            detected->setHorizontalHeaderLabels(
                {"智能体", "状态", "路径", "启用"});
            detected->horizontalHeader()->setSectionResizeMode(
                0, QHeaderView::ResizeToContents);
            detected->horizontalHeader()->setSectionResizeMode(
                1, QHeaderView::ResizeToContents);
            detected->horizontalHeader()->setSectionResizeMode(
                2, QHeaderView::Stretch);
            detected->horizontalHeader()->setSectionResizeMode(
                3, QHeaderView::ResizeToContents);
            detected->setMinimumHeight(180);
            detected->verticalHeader()->hide();
            detected->verticalHeader()->setDefaultSectionSize(28);
            detected->setEditTriggers(QAbstractItemView::NoEditTriggers);
            detected->setSelectionMode(QAbstractItemView::NoSelection);
            // Shared ownership: the refresh std::function must
            // outlive this block (checkbox/refresh-button slots
            // call it long after Settings construction returns).
            // Capturing the block-local by reference was a
            // use-after-free on toggle (boss crash v0.23.11).
            auto refreshDetected =
                std::make_shared<std::function<void()>>();
            auto populateDetected = std::make_shared<
                std::function<void(QVector<agent_discovery::Detected>)>>();
            *populateDetected =
                [detected, refreshDetected](
                    QVector<agent_discovery::Detected> list) {
                detected->setRowCount(0);
                for (const auto &d : list) {
                    int r = detected->rowCount();
                    detected->insertRow(r);
                    detected->setItem(r, 0,
                                      new QTableWidgetItem(d.spec.label));
                    auto *state = new QTableWidgetItem(
                        d.found() ? "已检测到" : "未找到");
                    state->setForeground(d.found()
                                             ? uitheme::statusGreen()
                                             : uitheme::muted());
                    detected->setItem(r, 1, state);
                    auto *path = new QTableWidgetItem(d.path);
                    path->setToolTip(d.path);
                    detected->setItem(r, 2, path);
                    auto *enable = new QCheckBox(detected);
                    enable->setChecked(d.enabled);
                    QString runtime = d.spec.runtime;
                    connect(enable, &QCheckBox::toggled, detected,
                            [detected, runtime, refreshDetected](bool on) {
                                agent_discovery::setAgentEnabled(runtime,
                                                                 on);
                                create_log::write(QStringLiteral(
                                    "agent toggle runtime=%1 enabled=%2")
                                                      .arg(runtime)
                                                      .arg(on));
                                // Deferred rebuild: rebuilding
                                // synchronously here deletes this
                                // checkbox (setRowCount(0)) while
                                // its toggled() signal is still on
                                // the stack -- the other half of
                                // the toggle crash. Re-sort:
                                // 已启用 -> 已检测到 -> 未找到.
                                QTimer::singleShot(
                                    0, detected,
                                    [refreshDetected] {
                                        (*refreshDetected)();
                                    });
                            });
                    detected->setCellWidget(r, 3, enable);
                }
            };
            // Async: a full discovery pass is thousands of stats
            // and used to block the Settings dialog (audit
            // v0.23.30). Old rows stay until the scan lands; a
            // generation counter drops stale results.
            auto detectGen = std::make_shared<int>(0);
            *refreshDetected = [detected, populateDetected, detectGen] {
                int gen = ++(*detectGen);
                QPointer<QTableWidget> guard(detected);
                std::thread([guard, populateDetected, detectGen, gen] {
                    auto list = agent_discovery::discover(true);
                    // Deliver via qApp: QPointer may only be
                    // touched on the UI thread.
                    QMetaObject::invokeMethod(
                        qApp,
                        [guard, populateDetected, detectGen, gen, list] {
                            if (guard && gen == *detectGen)
                                (*populateDetected)(list);
                        },
                        Qt::QueuedConnection);
                }).detach();
            };
            (*refreshDetected)();
            auto *headRow = new QHBoxLayout;
            auto *headLabel = new QLabel("已检测的智能体（本机）", page);
            QFont headFont = headLabel->font();
            headFont.setBold(true);
            headLabel->setFont(headFont);
            headRow->addWidget(headLabel);
            headRow->addStretch();
            auto *refreshBtn = new QPushButton("重新检测", page);
            connect(refreshBtn, &QPushButton::clicked, detected,
                    [refreshDetected] { (*refreshDetected)(); });
            headRow->addWidget(refreshBtn);
            v->insertLayout(0, headRow);
            v->insertWidget(1, detected);
        }
        auto addBuiltinRow = [](QTableWidget *table, const QStringList &cells) {
            int r = table->rowCount();
            table->insertRow(r);
            for (int c = 0; c < cells.size(); ++c) {
                auto *item = new QTableWidgetItem(cells[c]);
                item->setFlags(item->flags() & ~Qt::ItemIsEditable);
                item->setForeground(uitheme::muted());
                if (c == 0) item->setData(Qt::UserRole, "builtin");
                table->setItem(r, c, item);
            }
        };
        agentsLayout->addStretch(1);
        makeScrollPage(agentsContent, settings_logic::kAgentsPage);
        for (const auto &a : loadCustomAgents()) {
            int r = agentTable->rowCount();
            agentTable->insertRow(r);
            QStringList cells{a.name, a.runtime, a.workingDir, a.model};
            for (int c = 0; c < cells.size(); ++c)
                agentTable->setItem(r, c, new QTableWidgetItem(cells[c]));
        }
        addBuiltinRow(termTable, {"主机默认 shell（内置）", "runnerd 决定，通常 PowerShell", ""});
        addBuiltinRow(termTable, {"cmd（内置）", "在主机默认 shell 内运行 cmd", ""});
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
        auto saveCustomTables = [this, agentTable, termTable] {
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
                               cell(agentTable, r, 2), cell(agentTable, r, 3)});
            }
            bool okAgents = saveCustomAgents(agents);
            QVector<CustomTerminal> terminals;
            for (int r = 0; r < termTable->rowCount(); ++r) {
                if (isBuiltin(termTable, r) || cell(termTable, r, 0).isEmpty())
                    continue;
                terminals.append({cell(termTable, r, 0), cell(termTable, r, 1),
                                  cell(termTable, r, 2)});
            }
            bool okTerminals = saveCustomTerminals(terminals);
            if (!okAgents || !okTerminals)
                showError("自定义定义保存失败，重启后可能丢失。");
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
        // 账户与远程访问：单节。注册状态 + 本地/直连开关 +
        // 节点表（本机置顶，已配对节点含线路与手动地址，
        // 选中行可解除配对）——不再分「已配对节点」与
        // 「Remote access」两节重复列节点。
        auto *account = new QWidget(pages);
        auto *accLayout = new QVBoxLayout(account);
        accLayout->setContentsMargins(20, 16, 20, 16);
        auto *accTitle = new QLabel("账户与远程访问", account);
        QFont accFont = accTitle->font();
        accFont.setBold(true);
        accTitle->setFont(accFont);
        accLayout->addWidget(accTitle);
        accLayout->addWidget(new QLabel(
            enrolled_ ? ("已注册" + (accountUser_.isEmpty() ? QString() : "：" + accountUser_))
                      : "未注册", account));
        directPage->setParent(account);
        accLayout->addWidget(directPage, 1);
        pages->insertWidget(settings_logic::kAccountPage, account);
        // 关于 (version + update + 诊断; shortcuts own page)
        auto *about = new QWidget(pages);
        auto *aboutLayout = new QVBoxLayout(about);
        aboutLayout->setContentsMargins(20, 16, 20, 16);
        auto *aboutLogo = new QLabel(about);
        aboutLogo->setPixmap(runnerIcon("app-icon.png").pixmap(48, 48));
        aboutLayout->addWidget(aboutLogo);
        aboutLayout->addWidget(new QLabel(
            QString("RunnerQt v%1\ncore %1 · abi %2\nQt 客户端，协议经 hub 中继连接各节点 Runner。")
                .arg(rq_core_version()).arg(rq_abi_version()), about));
        // 更新：自动检查开关（即时保存）+ 手动检查 + 状态/下载。
        auto *updateTitle = new QLabel("更新", about);
        QFont updateFont = updateTitle->font();
        updateFont.setBold(true);
        updateTitle->setFont(updateFont);
        updateTitle->setContentsMargins(0, 18, 0, 2);
        aboutLayout->addWidget(updateTitle);
        auto *autoCheck = new QCheckBox(
            "启动时自动检查更新（每天最多一次）", about);
        autoCheck->setChecked(
            settings.value("update/autoCheck", true).toBool());
        connect(autoCheck, &QCheckBox::toggled, this, [this](bool on) {
            saveSettingChecked("update/autoCheck", on);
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
        refreshUpdateUi();
        auto *diagTitle = new QLabel("诊断", about);
        QFont diagFont = diagTitle->font();
        diagFont.setBold(true);
        diagTitle->setFont(diagFont);
        diagTitle->setContentsMargins(0, 18, 0, 2);
        aboutLayout->addWidget(diagTitle);
        // Toast identity: the one piece of shell state we write.
        QString shortcutPath;
        bool identityOk = win_toast::identityInstalled(&shortcutPath);
        auto *identityLabel = new QLabel(
            QString("通知身份：%1（开始菜单快捷方式 %2）")
                .arg(QString::fromLatin1(win_toast::appUserModelId()),
                     identityOk ? "已创建" : "未创建"),
            about);
        identityLabel->setToolTip(shortcutPath);
        aboutLayout->addWidget(identityLabel);
        // No repair button (v0.21.0): the shortcut is created /
        // repaired automatically on startup (initNotifications).
        // Hidden perf instrumentation (perf_log.h): off by
        // default, zero overhead while off. Env RUNNER_QT_PERF
        // overrides this checkbox for the current run.
        auto *perfCheck = new QCheckBox(
            "性能日志（诊断，写入 perf.log）", about);
        perfCheck->setChecked(perf_log::settingEnabled());
        perfCheck->setToolTip(
            "记录 feed/paint/overview 耗时与各标签内存估计到\n" +
            perf_log::logPath() +
            "\n（上限 1 MiB，轮转 perf.log.1；环境变量 "
            "RUNNER_QT_PERF=1/0 可覆盖）");
        connect(perfCheck, &QCheckBox::toggled, this,
                [this](bool on) {
                    saveSettingChecked("perf/enabled", on);
                    perf_log::setEnabled(perf_log::resolveEnabled(
                        perf_log::envOverride(), on));
                    applyPerfEnabled();
                });
        aboutLayout->addWidget(perfCheck);
        // Bottom spring: content hugs the top, extra height
        // collects below (boss report v0.23.14: About page had
        // no stretch, widgets spread over the full height).
        // Other pages audited: 终端/智能体/通知 have addStretch,
        // 账户/快捷键 fill via stretch-factor table widgets.
        aboutLayout->addStretch(1);
        // 快捷键 (own page, v0.23.10): full table; About no
        // longer carries a short list or README link.
        auto *shortcutsPage = new QWidget(pages);
        auto *scLayout = new QVBoxLayout(shortcutsPage);
        scLayout->setContentsMargins(20, 16, 20, 16);
        auto *scTitle = new QLabel("快捷键", shortcutsPage);
        QFont scFont = scTitle->font();
        scFont.setBold(true);
        scTitle->setFont(scFont);
        scLayout->addWidget(scTitle);
        QVector<QPair<QString, QString>> shortcuts;
        for (const auto &kv : settings_logic::fullShortcuts())
            shortcuts.append({QString::fromUtf8(kv.first.c_str()),
                              QString::fromUtf8(kv.second.c_str())});
        auto *shortcutTable = new QTableWidget(
            int(shortcuts.size()), 2, shortcutsPage);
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
        scLayout->addWidget(shortcutTable, 1);
        pages->insertWidget(settings_logic::kShortcutsPage,
                            shortcutsPage);
        pages->insertWidget(settings_logic::kAboutPage, about);

        int startPage = settings_logic::resolvePage(page);
        navGroup->button(startPage)->setChecked(true);
        pages->setCurrentIndex(startPage);
        auto *outer = new QVBoxLayout;
        outer->setContentsMargins(0, 0, 0, 0);
        outer->addWidget(body, 1);
        auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close,
                                             &dialog);
        buttons->setContentsMargins(12, 8, 12, 12);
        connect(buttons, &QDialogButtonBox::rejected, &dialog,
                &QDialog::accept);
        outer->addWidget(buttons);
        dialog.contentLayout()->addLayout(outer);
        int dialogResult = dialog.exec();
        directTable_ = nullptr;
        directTableHosts_.clear();
        rebuildDirectTable_ = nullptr;
        settingsUpdateStatus_ = nullptr;
        settingsCheckBtn_ = nullptr;
        settingsDownloadBtn_ = nullptr;
        settingsNotesBtn_ = nullptr;
        Q_UNUSED(dialogResult);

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
                           cell(agentTable, r, 2), cell(agentTable, r, 3)});
        }
        bool okAgents = saveCustomAgents(agents);
        QVector<CustomTerminal> terminals;
        for (int r = 0; r < termTable->rowCount(); ++r) {
            auto *first = termTable->item(r, 0);
            if (first && first->data(Qt::UserRole).toString() == "builtin") continue;
            if (cell(termTable, r, 0).isEmpty()) continue;
            terminals.append({cell(termTable, r, 0), cell(termTable, r, 1),
                              cell(termTable, r, 2)});
        }
        bool okTerminals = saveCustomTerminals(terminals);
        if (!okAgents || !okTerminals)
            showError("自定义定义保存失败，重启后可能丢失。");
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
        if (rebuildDirectTable_) rebuildDirectTable_();
        refreshSessionUi();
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

    // Parse Overview.terminalPalette tolerantly: any malformed
    // component rejects the whole palette (built-in fallback),
    // never a half-host mix.
    static session_actions_logic::Palette parseHostPalette(
            const QJsonValue &value) {
        using namespace session_actions_logic;
        Palette palette;
        QJsonObject obj = value.toObject();
        auto rgb = [&obj](const char *key, Rgb *out) {
            QJsonArray a = obj[QLatin1String(key)].toArray();
            if (a.size() != 3) return false;
            int v[3] = {a[0].toInt(-1), a[1].toInt(-1), a[2].toInt(-1)};
            // toInt(-1) also masks non-numbers as malformed.
            for (int i = 0; i < 3; ++i)
                if (!a[i].isDouble()) return false;
            return parseRgb(v, out);
        };
        if (!rgb("background", &palette.background) ||
            !rgb("foreground", &palette.foreground) ||
            !rgb("cursor", &palette.cursor) ||
            !rgb("cursorAccent", &palette.cursorAccent) ||
            !rgb("selection", &palette.selection))
            return Palette{};
        QJsonArray ansi = obj["ansi"].toArray();
        if (ansi.size() != 16) return Palette{};
        for (int i = 0; i < 16; ++i) {
            QJsonArray a = ansi[i].toArray();
            if (a.size() != 3) return Palette{};
            int v[3] = {a[0].toInt(-1), a[1].toInt(-1), a[2].toInt(-1)};
            for (int k = 0; k < 3; ++k)
                if (!a[k].isDouble()) return Palette{};
            if (!parseRgb(v, &palette.ansi[i])) return Palette{};
        }
        palette.valid = true;
        return palette;
    }

    // A pending mission ask means the asker needs the user, even
    // if its session status hasn't flipped to needsYou yet. Route
    // it through the existing status chain (tab dot, picker icon,
    // notification) instead of inventing a parallel signal.
    void applyAskOverride(ChatInfo &chat) {
        if (chat.missionId.isEmpty() || chat.handle.isEmpty() ||
            chat.status == "stopped" || chat.status == "error")
            return;
        for (const MissionInfo &mission : missionsByHost_.value(chat.host)) {
            if (mission.id != chat.missionId) continue;
            for (const AskInfo &ask : mission.asks)
                if (ask.from == chat.handle) {
                    chat.status = "needsYou";
                    return;
                }
        }
    }

    void onOverview(const QString &host, const QJsonObject &overview) {
        QElapsedTimer perfTimer;
        if (perf_log::enabled()) perfTimer.start();
        // Host terminal palette: follow it per pane; absent or
        // malformed reverts to the built-in palette. setPalette
        // no-ops when unchanged, so ticks don't flicker.
        session_actions_logic::Palette palette =
            parseHostPalette(overview["terminalPalette"]);
        // Incremental (v0.20.0, overview_diff.h): downstream work
        // is driven by what actually changed vs the previous
        // overview of this host. An identical tick (the common
        // periodic case) now costs only the synthesis + diff.
        const bool paletteChanged =
            hostPalettes_.value(host) != palette;
        if (palette.valid)
            hostPalettes_[host] = palette;
        else
            hostPalettes_.remove(host);
        if (paletteChanged)
            for (auto *tab : tabPages_)
                for (auto *pane : tab->panes)
                    if (pane->host == host)
                        pane->term->setPalette(
                            effectivePalette(host));

        QMap<QString, QString> projectNames;
        for (const auto &p : overview["projects"].toArray())
            projectNames[p.toObject()["id"].toString()] = p.toObject()["name"].toString();
        QJsonObject sessions = overview["sessions"].toObject();
        auto fillFromSession = [&](ChatInfo &chat, const QJsonObject &info) {
            chat.title = info["title"].toString();
            chat.status = info["status"].toString("idle");
            chat.kind = info["kind"].toString("chat");
            chat.runtime = info["runtime"].toString();
            chat.cwd = info["cwd"].toString();
            chat.unread = info["unread"].toBool();
            if (info["forkable"].isBool())
                chat.forkable = info["forkable"].toBool();
            QJsonObject checkout = info["checkout"].toObject();
            chat.branch = checkout["branch"].toString();
            chat.commit = checkout["commit"].toString();
            chat.checkoutTop = checkout["top"].toString();
        };
        QVector<ChatInfo> chats;
        QSet<QString> seen;
        for (const auto &t : overview["tabs"].toArray()) {
            QJsonObject tab = t.toObject();
            QStringList ids = paneSessions(tab["panes"].toObject());
            for (const auto &sh : tab["shells"].toArray()) ids.append(sh.toString());
            for (const QString &id : ids) {
                if (seen.contains(id) || !sessions.contains(id)) continue;
                seen.insert(id);
                ChatInfo chat;
                chat.host = host;
                chat.session = id;
                chat.tab = tab["id"].toString();
                fillFromSession(chat, sessions[id].toObject());
                if (chat.title.isEmpty()) chat.title = tab["name"].toString();
                if (chat.title.isEmpty()) chat.title = id.left(8);
                chat.project = projectNames.value(tab["project"].toString());
                chats.append(chat);
            }
        }
        // Missions: member sessions + shells become regular chats
        // annotated with mission/handle (visibility only; no
        // feed/crew editing). A member already in a tab keeps its
        // tab and just gains the annotation.
        QVector<MissionInfo> missions;
        for (const auto &m : overview["missions"].toArray()) {
            QJsonObject obj = m.toObject();
            MissionInfo mission;
            mission.host = host;
            mission.id = obj["id"].toString();
            if (mission.id.isEmpty()) continue;
            mission.title = obj["title"].toString();
            if (mission.title.isEmpty()) mission.title = mission.id.left(8);
            mission.crew = obj["crew"].toString();
            mission.state = obj["state"].toString();
            mission.phase = obj["phase"].toString();
            mission.project =
                projectNames.value(obj["project"].toString());
            for (const auto &a : obj["asks"].toArray()) {
                QJsonObject askObj = a.toObject();
                AskInfo ask;
                ask.question = askObj["question"].toString();
                ask.from = askObj["from"].toString();
                ask.prompt = askObj["prompt"].toString();
                for (const auto &c : askObj["choices"].toArray())
                    ask.choices.append(c.toString());
                if (!ask.prompt.isEmpty() || !ask.from.isEmpty())
                    mission.asks.append(ask);
            }
            auto addMember = [&](const QString &id, const QString &handle,
                                 bool lead, bool shell) {
                if (id.isEmpty()) return;
                mission.memberSessions.append(id);
                for (ChatInfo &existing : chats) {
                    if (existing.session == id) {
                        existing.missionId = mission.id;
                        existing.missionTitle = mission.title;
                        existing.handle = handle;
                        existing.lead = lead;
                        return;
                    }
                }
                if (!sessions.contains(id)) return;
                ChatInfo chat;
                chat.host = host;
                chat.session = id;
                fillFromSession(chat, sessions[id].toObject());
                if (chat.kind.isEmpty() || chat.kind == "chat")
                    chat.kind = shell ? "shell" : "agent";
                if (chat.title.isEmpty())
                    chat.title = handle.isEmpty() ? id.left(8) : handle;
                chat.missionId = mission.id;
                chat.missionTitle = mission.title;
                chat.handle = handle;
                chat.lead = lead;
                chat.project = mission.project;
                chats.append(chat);
            };
            for (const auto &mem : obj["members"].toArray()) {
                QJsonObject member = mem.toObject();
                addMember(member["session"].toString(),
                          member["handle"].toString(),
                          member["lead"].toBool(), false);
            }
            for (const auto &sh : obj["shells"].toArray())
                addMember(sh.toString(), QString(), false, true);
            missions.append(mission);
        }
        const bool missionsChanged = !overview_diff::missionsEqual(
            missionsByHost_.value(host), missions);
        missionsByHost_[host] = missions;
        for (ChatInfo &chat : chats) applyAskOverride(chat);
        // Archived direct sessions (local daemon only; companion
        // overviews never carry this). Kept apart from chats so
        // pane pruning still treats archiving as "gone".
        QVector<ChatInfo> archived;
        for (const auto &a : overview["archived"].toArray()) {
            QJsonObject obj = a.toObject();
            ChatInfo chat;
            chat.host = host;
            chat.session = obj["session"].toString();
            if (chat.session.isEmpty()) continue;
            chat.title = obj["title"].toString();
            if (chat.title.isEmpty()) chat.title = chat.session.left(8);
            chat.status = "stopped";
            chat.kind = obj["runtime"].toString() == "shell"
                            ? "shell" : "chat";
            chat.runtime = obj["runtime"].toString();
            chat.cwd = obj["cwd"].toString();
            chat.project = projectNames.value(obj["project"].toString());
            chat.archived = true;
            archived.append(chat);
        }
        const bool archivedChanged = !overview_diff::archivedEqual(
            archivedByHost_.value(host), archived);
        archivedByHost_[host] = archived;
        const overview_diff::ChatsDiff diff =
            overview_diff::diffChats(chatsByHost_.value(host), chats);
        QVector<PendingNotification> pending;
        // Only added/changed sessions can produce a notification
        // transition (the tracker classifies status/unread
        // changes; an unchanged report is always None), so the
        // rest are not re-observed.
        for (const auto &chat : chats)
            if (diff.touches(chat.session))
                collectNotification(chat, pending);
        if (!diff.removed.isEmpty()) {
            std::set<std::string> present;
            for (const auto &chat : chats)
                present.insert(chat.session.toStdString());
            notifyTracker_.retainOnly(host.toStdString(), present);
        }
        chatsByHost_[host] = chats;
        presentNotifications(pending);
        // Update/prune/attach this host's panes (restored tabs
        // validate here; archived sessions lose their pane).
        // The diff lets sync skip panes whose session did not
        // change (attach retries and prune-guard expiry are
        // still checked every tick inside).
        syncPanesWithOverview(host, chats, diff);
        // Titlebar/picker rebuild only when something visible
        // changed; an identical tick leaves both untouched.
        if (diff.any() || missionsChanged || archivedChanged ||
            paletteChanged)
            refreshSessionUi();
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
        if (perf_log::enabled()) {
            ++perfOverviewCount_;
            perfOverviewNs_ += perfTimer.nsecsElapsed();
            perf_log::write(QStringLiteral(
                "overview host=%1 chats=%2 ms=%3 panes=%4 "
                "memEstBytes=%5 diff=+%6/-%7/~%8%9")
                .arg(host).arg(chats.size())
                .arg(perfTimer.nsecsElapsed() / 1e6, 0, 'f', 3)
                .arg([this] {
                    int n = 0;
                    for (auto *t : tabPages_) n += int(t->panes.size());
                    return n;
                }())
                .arg(totalPaneMemoryBytes())
                .arg(diff.added.size()).arg(diff.removed.size())
                .arg(diff.changed.size())
                .arg(diff.any() || missionsChanged || archivedChanged ||
                             paletteChanged
                         ? ""
                         : " skipped"));
        }
    }

    // ---- session UI refresh (titlebar tabs + picker) ----
    // Called on nodes/overview/status/hostState ticks. Tabs are
    // rebuilt from tabPages_ (cheap, shape-preserving in
    // TitleTabBar); an open picker rebuilds its model keeping the
    // query and selection.
    void refreshSessionUi() {
        refreshTitleTabs();
        if (picker_) refreshPicker();
        // Open palette must not show a stale snapshot: rebuild
        // items on overview/status ticks, throttled, keeping
        // the query and (by title) the selection.
        if (overlay_ && !overlayKind_.isEmpty() &&
            overlayRefreshTimer_.elapsed() > 1000) {
            overlayRefreshTimer_.restart();
            QString query = overlayEdit_ ? overlayEdit_->text()
                                         : QString();
            QString selectedTitle;
            if (overlayList_ && overlayModel_) {
                int row = overlayList_->currentIndex().row();
                if (row >= 0 && row < overlayModel_->rowCount())
                    selectedTitle =
                        overlayModel_->item(row)->text();
            }
            overlayItems_ = buildOverlayItems(overlayKind_);
            refreshOverlay(query);
            if (!selectedTitle.isEmpty() && overlayModel_ &&
                overlayList_) {
                for (int r = 0; r < overlayModel_->rowCount(); ++r)
                    if (overlayModel_->item(r)->text() ==
                        selectedTitle) {
                        overlayList_->setCurrentIndex(
                            overlayModel_->index(r, 0));
                        break;
                    }
            }
        }
    }

    // Host label for tabs/tooltips. hostNames_ is filled by the
    // nodes event; a tab created before that (or for a host the
    // last nodes tick did not carry) must still show an
    // identifier, so fall back to the raw hosts list, then a
    // short id -- never empty for a remote host.
    QString hostDisplayName(const QString &host) const {
        QString name = hostNames_.value(host);
        if (!name.isEmpty()) return name;
        if (host == "local") return QStringLiteral("本机");
        for (const auto &value : hosts_) {
            QJsonObject h = value.toObject();
            if (h["id"].toString() == host &&
                !h["name"].toString().isEmpty())
                return h["name"].toString();
        }
        return host.left(8);
    }

    // Sequential host colours (boss 2026-12-25: hash slots
    // collided, nodes read as the same colour). Remote hosts
    // take slots in first-seen order -- seeded from the nodes
    // list order so all known nodes are distinct immediately,
    // persisted so a host keeps its colour across restarts and
    // list reorderings. Local is fixed slot 0.
    std::vector<std::string> hostColorOrder_;
    bool hostColorOrderLoaded_ = false;
    QColor hostColorFor(const QString &host) {
        if (!hostColorOrderLoaded_) {
            hostColorOrderLoaded_ = true;
            QSettings s;
            for (const QString &id :
                 s.value("hosts/colorOrder").toStringList())
                if (!id.isEmpty() && id != "local")
                    hostColorOrder_.push_back(id.toStdString());
        }
        size_t before = hostColorOrder_.size();
        for (const auto &value : hosts_) {
            QString id = value.toObject()["id"].toString();
            if (!id.isEmpty())
                title_tabs_logic::assignHostColorIndex(
                    hostColorOrder_, id.toStdString());
        }
        int index = title_tabs_logic::assignHostColorIndex(
            hostColorOrder_, host.toStdString());
        if (hostColorOrder_.size() != before) {
            QStringList ids;
            for (const std::string &id : hostColorOrder_)
                ids << QString::fromStdString(id);
            QSettings s;
            s.setValue("hosts/colorOrder", ids);
        }
        return uitheme::hostColor(index);
    }

    void refreshTitleTabs() {
        if (!titleTabBar_) return;
        QVector<TitleTabInfo> infos;
        for (int i = 0; i < tabPages_.size(); ++i) {
            TabPage *tab = tabPages_[i];
            if (tab->panes.isEmpty()) continue;
            SessionPane *worst = tab->panes.first();
            for (auto *pane : tab->panes)
                if (tabs_logic::statusPriority(
                        pane->status.toStdString(), pane->unread) >
                    tabs_logic::statusPriority(
                        worst->status.toStdString(), worst->unread))
                    worst = pane;
            SessionPane *focused =
                tab->panes.value(qBound(0, tab->focused,
                                        int(tab->panes.size()) - 1));
            TitleTabInfo info;
            info.title = focused->title;
            if (tab->panes.size() == 2)
                info.title += " | " + tab->panes[1 - tab->focused]->title;
            info.node = hostDisplayName(focused->host);
            info.nodeColor = hostColorFor(focused->host);
            info.color = statusColor(worst->status, worst->unread,
                                     flashOn_);
            info.isShell = focused->isShell;
            info.active = i == tabs_->currentIndex();
            info.bold = worst->unread || worst->status == "needsYou";
            info.pinned = tab->pinned;
            if (!focused->labelColor.isEmpty())
                info.labelColor = QColor(focused->labelColor);
            QStringList tips;
            for (auto *pane : tab->panes) {
                // Tooltip carries the full info the tab may
                // elide: full title, type, node, status.
                QString tip = pane->title + "\n" +
                              (pane->isShell ? "终端" : "Agent") +
                              " · " + hostDisplayName(pane->host) +
                              " · " +
                              statusLabel(pane->status, pane->unread);
                if (const ChatInfo *chat =
                        findChat(pane->host, pane->session)) {
                    if (chat->isMissionMember()) {
                        tip += "\nMission：" + chat->missionTitle;
                        if (!chat->handle.isEmpty())
                            tip += " · @" + chat->handle;
                        for (const MissionInfo &mission :
                             missionsByHost_.value(pane->host))
                            if (mission.id == chat->missionId)
                                for (const AskInfo &ask : mission.asks)
                                    if (ask.from == chat->handle)
                                        tip += "\n待回答：" + ask.prompt;
                    }
                }
                if (tab->pinned) tip += "\n已固定";
                if (!pane->labelColor.isEmpty())
                    tip += "\n颜色标签：" +
                           QString::fromUtf8(tab_prefs_logic::colorName(
                                                 pane->labelColor
                                                     .toStdString())
                                                 .c_str());
                QString route = routeTooltip(
                    hostRoutes_.value(pane->host),
                    hostRouteEndpoints_.value(pane->host));
                if (!route.isEmpty()) tip += "\n" + route;
                tips.append(tip);
            }
            info.tooltip = tips.join("\n");
            infos.append(info);
        }
        titleTabBar_->setTabs(infos);
    }

    // Suspend/restore terminal IME while palette/picker owns
    // text input. The overlay search box is the only IME
    // target; a composition must never commit into the
    // session underneath (boss report v0.23.0).
    void setTerminalImeSuspended(bool suspended) {
        ime_log::write(suspended
                           ? QStringLiteral("overlay open: suspend terminals")
                           : QStringLiteral("overlay close: resume terminals"));
        for (auto *tab : tabPages_)
            for (auto *pane : tab->panes)
                pane->term->setImeSuspended(suspended);
        if (suspended)
            QGuiApplication::inputMethod()->reset();
    }

    // ---- deferred menu actions (v0.23.7 crash fix) ----
    // A QMenu action handler must NEVER do the work itself, and
    // singleShot(0) does not save it either: menu.exec() runs a
    // nested event loop that pumps the timer (and WA_DeleteOnClose
    // deferred deletes) before exec() returns, while the signal
    // that opened the menu (picker list clicked(), context-menu
    // request, tab-bar mouse handler) is still on the stack
    // below. Closing the picker there destroyed the list under
    // its own clicked() emission -- use-after-free, reproduced
    // offscreen (segfault) with the v0.23.6 pattern. So actions
    // only RECORD the chosen work; execMenu runs it after exec()
    // has returned, via singleShot so the opening signal stack
    // has unwound too.
    std::function<void()> menuChosen_;
    QAction *addDeferredAction(QMenu &menu, const QIcon &icon,
                               const QString &text,
                               std::function<void()> fn) {
        return menu.addAction(icon, text, this,
                              [this, fn] { menuChosen_ = fn; });
    }
    QAction *addDeferredAction(QMenu &menu, const QString &text,
                               std::function<void()> fn) {
        return menu.addAction(text, this,
                              [this, fn] { menuChosen_ = fn; });
    }
    void execMenu(QMenu &menu, const QPoint &pos) {
        menuChosen_ = nullptr;
        menu.exec(pos);
        std::function<void()> fn = std::move(menuChosen_);
        menuChosen_ = nullptr;
        create_log::write(fn ? QStringLiteral("menu: chosen, running deferred")
                             : QStringLiteral("menu: dismissed"));
        if (fn)
            QTimer::singleShot(0, this, [fn] { fn(); });
    }

    // ---- + session picker ----
    // Right-aligned popover under the fixed titlebar +: search,
    // nodes grouped 本机 -> online paired -> online unpaired ->
    // offline, sessions status-sorted, already-open marked.
    // Node-row + opens the new-session menu. Model/view list;
    // keyboard: arrows/Ctrl+N/P, Enter, Esc.
    void showPicker() {
        if (picker_) {
            closePicker(true);
            return;
        }
        if (overlay_) closeOverlay(false);
        // Child overlay, not Qt::Popup: a popup top-level kept
        // the Windows IME context on the main window, so
        // composition/commit went to the terminal underneath
        // while the search box had keyboard focus.
        auto *frame = new QFrame(this);
        picker_ = frame;
        frame->setObjectName("pickerPopup");
        frame->setAttribute(Qt::WA_DeleteOnClose);
        frame->setFocusPolicy(Qt::NoFocus);
        auto *layout = new QVBoxLayout(frame);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->setSpacing(0);
        pickerEdit_ = new QLineEdit(frame);
        pickerEdit_->setObjectName("pickerEdit");
        pickerEdit_->setAttribute(Qt::WA_InputMethodEnabled,
                                  true);
        pickerEdit_->setPlaceholderText("搜索会话…");
        pickerEdit_->setClearButtonEnabled(true);
        layout->addWidget(pickerEdit_);
        pickerModel_ = new QStandardItemModel(frame);
        pickerList_ = new QListView(frame);
        pickerList_->setObjectName("pickerList");
        pickerList_->setModel(pickerModel_);
        auto *delegate = new PickerDelegate(pickerList_);
        delegate->flashOn = flashOn_;
        pickerList_->setItemDelegate(delegate);
        pickerList_->setFocusPolicy(Qt::NoFocus);
        pickerList_->setMouseTracking(true);
        pickerList_->setSelectionMode(
            QAbstractItemView::SingleSelection);
        pickerList_->setHorizontalScrollBarPolicy(
            Qt::ScrollBarAlwaysOff);
        pickerList_->setContextMenuPolicy(Qt::CustomContextMenu);
        layout->addWidget(pickerList_);
        pickerFooter_ = new QLabel(frame);
        pickerFooter_->setObjectName("pickerFooter");
        pickerFooter_->setText(
            "↑↓ 选择 · Enter 打开 · 右键会话操作 · 节点行 + 新建 · Esc 关闭");
        layout->addWidget(pickerFooter_);
        connect(pickerEdit_, &QLineEdit::textChanged, this,
                [this] { refreshPicker(); });
        connect(pickerList_, &QListView::clicked, this,
                [this](const QModelIndex &idx) {
                    QRect row = pickerList_->visualRect(idx);
                    QPoint pos = pickerList_->viewport()->mapFromGlobal(
                        QCursor::pos());
                    bool plus = idx.data(kPickerKindRole).toString() ==
                                    "node" &&
                                PickerDelegate::plusRect(row).contains(pos);
                    activatePickerRow(idx, plus);
                });
        connect(pickerList_, &QAbstractItemView::entered, this,
                [this](const QModelIndex &idx) {
                    pickerList_->setCurrentIndex(idx);
                    pickerList_->viewport()->update();
                });
        connect(pickerList_, &QWidget::customContextMenuRequested,
                this, [this](const QPoint &pos) {
                    QModelIndex idx = pickerList_->indexAt(pos);
                    if (!idx.isValid()) return;
                    QString kind =
                        idx.data(kPickerKindRole).toString();
                    QString host =
                        idx.data(kPickerHostRole).toString();
                    const ChatInfo *chat = nullptr;
                    if (kind == "chat") {
                        chat = findChat(
                            host,
                            idx.data(kPickerSessionRole).toString());
                        if (!chat)
                            chat = findArchived(
                                host,
                                idx.data(kPickerSessionRole).toString());
                    } else if (kind == "mission" || kind == "ask") {
                        chat = missionOpenTarget(
                            host,
                            idx.data(kPickerMissionRole).toString(),
                            idx.data(kPickerAskRole).toString());
                    }
                    if (chat) {
                        ChatInfo copy = *chat;
                        QPoint global =
                            pickerList_->viewport()->mapToGlobal(pos);
                        // Defer past this signal stack: the menu's
                        // nested loop must not run under the list.
                        QTimer::singleShot(0, this, [this, copy, global] {
                            showSessionContextMenu(copy, global);
                        });
                    }
                });
        connect(frame, &QObject::destroyed, this, [this, frame] {
            if (picker_ != frame) return;
            picker_ = nullptr;
            pickerEdit_ = nullptr;
            pickerList_ = nullptr;
            pickerModel_ = nullptr;
            pickerFooter_ = nullptr;
            QTimer::singleShot(0, this, [this] {
                if (picker_ || overlay_ ||
                    QApplication::activeModalWidget())
                    return;
                QWidget *focus = QApplication::focusWidget();
                if ((!focus || focus == this) && focusedPane())
                    focusedPane()->term->setFocus();
            });
        });
        refreshPicker();
        int width = qBound(340, 430, qMax(340, this->width() - 24));
        frame->resize(width, pickerHeight());
        QPoint anchor = plusButton_
            ? plusButton_->mapTo(
                  this, QPoint(plusButton_->width(),
                               plusButton_->height()))
            : QPoint(this->width(), 38);
        int x = qMax(0, anchor.x() - width);
        frame->move(x, anchor.y());
        setTerminalImeSuspended(true);
        frame->show();
        frame->raise();
        pickerEdit_->setFocus(Qt::OtherFocusReason);
        QGuiApplication::inputMethod()->update(
            Qt::ImCursorRectangle);
    }
    void closePicker(bool restoreFocus) {
        if (!picker_) return;
        if (!overlay_) setTerminalImeSuspended(false);
        QFrame *frame = picker_;
        picker_ = nullptr;
        pickerEdit_ = nullptr;
        pickerList_ = nullptr;
        pickerModel_ = nullptr;
        pickerFooter_ = nullptr;
        frame->close();
        if (restoreFocus && focusedPane() &&
            !QApplication::activeModalWidget())
            focusedPane()->term->setFocus();
    }
    int pickerHeight() {
        int rows = 0;
        if (pickerModel_)
            for (int r = 0; r < pickerModel_->rowCount(); ++r) {
                QString kind = pickerModel_->item(r)
                                   ->data(kPickerKindRole)
                                   .toString();
                rows += kind == "node" ? 32
                        : kind == "ask" ? 44
                        : kind == "section" ? 26
                                            : 34;
            }
        int edit = pickerEdit_ ? pickerEdit_->sizeHint().height() : 40;
        int footer =
            pickerFooter_ ? pickerFooter_->sizeHint().height() : 24;
        int maxH = qMax(200, height() - 70);
        return qMin(edit + rows + footer + 2, maxH);
    }
    void refreshPicker() {
        if (!pickerModel_ || !pickerList_) return;
        QString query = pickerEdit_ ? pickerEdit_->text().trimmed()
                                    : QString();
        // Preserve selection across rebuilds (status ticks).
        QString selKey;
        QModelIndex cur = pickerList_->currentIndex();
        if (cur.isValid())
            selKey = cur.data(kPickerKindRole).toString() + "|" +
                     cur.data(kPickerHostRole).toString() + "|" +
                     cur.data(kPickerSessionRole).toString() + "|" +
                     cur.data(kPickerMissionRole).toString() + "|" +
                     cur.data(kPickerAskRole).toString();
        pickerModel_->clear();
        auto matches = [&query](const QString &hay) {
            return query.isEmpty() ||
                   hay.contains(query, Qt::CaseInsensitive);
        };
        auto chatHay = [this](const ChatInfo &chat, const QString &node) {
            return chat.title + " " +
                   displayTitle(chat.host, chat.session, chat.title) +
                   " " + chat.project + " " + chat.cwd +
                   " " + chat.runtime + " " + chat.missionTitle +
                   " @" + chat.handle + " " + node;
        };
        int sessionCount = 0;
        for (const QJsonObject &host : orderedHosts()) {
            QString id = host["id"].toString();
            QString name = host["name"].toString();
            bool self = hostIsSelf(host);
            bool online = host["online"].toBool() || self;
            QVector<ChatInfo> sessions = sessionsOf(id);
            QVector<MissionInfo> missions = missionsByHost_.value(id);
            QVector<ChatInfo> archived = archivedByHost_.value(id);
            bool nodeMatches = matches(name);
            // Decide visibility per group first so an empty node
            // header never appears under a search.
            QVector<ChatInfo> direct;
            for (const ChatInfo &chat : sessions)
                if (!chat.isMissionMember() &&
                    (nodeMatches || matches(chatHay(chat, name))))
                    direct.append(chat);
            struct MissionRows {
                MissionInfo mission;
                QVector<ChatInfo> members;
                QVector<AskInfo> asks;
            };
            QVector<MissionRows> missionRows;
            for (const MissionInfo &mission : missions) {
                MissionRows rows;
                rows.mission = mission;
                bool missionMatches =
                    nodeMatches || matches(mission.title + " " +
                                           mission.crew + " " + name);
                for (const QString &sid : mission.memberSessions)
                    for (const ChatInfo &chat : sessions)
                        if (chat.session == sid &&
                            (missionMatches ||
                             matches(chatHay(chat, name))))
                            rows.members.append(chat);
                for (const AskInfo &ask : mission.asks)
                    if (missionMatches ||
                        matches(ask.prompt + " @" + ask.from + " " +
                                mission.title))
                        rows.asks.append(ask);
                if (!rows.members.isEmpty() || !rows.asks.isEmpty() ||
                    (query.isEmpty() && !mission.memberSessions.isEmpty()))
                    missionRows.append(rows);
            }
            QVector<ChatInfo> shownArchived;
            for (const ChatInfo &chat : archived)
                if (nodeMatches || matches(chatHay(chat, name) +
                                           " 已归档 archived"))
                    shownArchived.append(chat);
            if (!query.isEmpty() && direct.isEmpty() &&
                missionRows.isEmpty() && shownArchived.isEmpty() &&
                !nodeMatches)
                continue;
            QString route = routeShortLabel(hostRoutes_.value(id));
            if (id == "local" && !online)
                route = QStringLiteral("未运行");
            if (route.isEmpty())
                route = !online ? QStringLiteral("离线")
                        : self  ? QStringLiteral("本机")
                        : !pairedIds_.contains(id)
                            ? QStringLiteral("未配对")
                            : QStringLiteral("在线");
            auto *nodeRow = new QStandardItem(name);
            nodeRow->setData("node", kPickerKindRole);
            nodeRow->setData(id, kPickerHostRole);
            nodeRow->setData(online, kPickerPlusRole);
            nodeRow->setData(route, kPickerRouteRole);
            nodeRow->setData(online, kPickerOnlineRole);
            QString tip = routeTooltip(hostRoutes_.value(id),
                                       hostRouteEndpoints_.value(id));
            if (!tip.isEmpty()) nodeRow->setToolTip(tip);
            nodeRow->setEditable(false);
            pickerModel_->appendRow(nodeRow);
            auto addChatRow = [&](const ChatInfo &chat) {
                ++sessionCount;
                bool open = paneFor(chat.host, chat.session) != nullptr;
                QColor color =
                    statusColor(chat.status, chat.unread, flashOn_);
                QString label = displayTitle(chat.host, chat.session,
                                             chat.title);
                if (chat.isMissionMember() && !chat.handle.isEmpty() &&
                    !label.contains(chat.handle))
                    label = "@" + chat.handle + " · " + label;
                auto *row = new QStandardItem(
                    QIcon(tintedPixmap(
                        chat.isShell() ? "terminal.svg" : "bot.svg",
                        color, 36, 2.75)),
                    label);
                row->setData("chat", kPickerKindRole);
                row->setData(chat.host, kPickerHostRole);
                row->setData(chat.session, kPickerSessionRole);
                row->setData(chat.missionId, kPickerMissionRole);
                row->setData(open, kPickerOpenRole);
                row->setData(sessionPinned(chat.host, chat.session),
                             kPickerPinnedRole);
                QString labelColor =
                    sessionLabelColor(chat.host, chat.session);
                if (!labelColor.isEmpty())
                    row->setData(QColor(labelColor),
                                 kPickerLabelColorRole);
                if (chat.archived)
                    row->setData(QStringLiteral("已归档"),
                                 kPickerHintRole);
                QStringList tipParts{name,
                                     statusLabel(chat.status,
                                                 chat.unread)};
                if (chat.isMissionMember())
                    tipParts << "Mission：" + chat.missionTitle +
                                    (chat.handle.isEmpty()
                                         ? QString()
                                         : " · @" + chat.handle);
                if (!chat.project.isEmpty()) tipParts << chat.project;
                if (!chat.cwd.isEmpty()) tipParts << chat.cwd;
                row->setToolTip(tipParts.join(" · "));
                row->setEditable(false);
                pickerModel_->appendRow(row);
            };
            for (const ChatInfo &chat : direct) addChatRow(chat);
            for (const MissionRows &rows : missionRows) {
                const MissionInfo &mission = rows.mission;
                auto *header = new QStandardItem(
                    QIcon(tintedPixmap(
                        "message-square.svg",
                        missionPhaseColor(mission.phase, mission.state),
                        36, 2.75)),
                    mission.title);
                header->setData("mission", kPickerKindRole);
                header->setData(id, kPickerHostRole);
                header->setData(mission.id, kPickerMissionRole);
                QString hint =
                    missionPhaseLabel(mission.phase, mission.state);
                if (!mission.asks.isEmpty())
                    hint += QString(" · %1 个问题")
                                .arg(mission.asks.size());
                header->setData(hint, kPickerHintRole);
                header->setData(
                    mission.asks.isEmpty()
                        ? missionPhaseColor(mission.phase,
                                            mission.state)
                        : uitheme::needsYou(),
                    kPickerHintColorRole);
                QStringList tip{"Mission", name};
                if (!mission.crew.isEmpty()) tip << mission.crew;
                if (!mission.project.isEmpty()) tip << mission.project;
                tip << "点击打开成员会话";
                header->setToolTip(tip.join(" · "));
                header->setEditable(false);
                pickerModel_->appendRow(header);
                for (const AskInfo &ask : rows.asks) {
                    auto *row = new QStandardItem(ask.prompt);
                    row->setData("ask", kPickerKindRole);
                    row->setData(id, kPickerHostRole);
                    row->setData(mission.id, kPickerMissionRole);
                    row->setData(ask.from, kPickerAskRole);
                    QString sub = "@" + ask.from + " 待回答";
                    if (!ask.choices.isEmpty())
                        sub += " · " + ask.choices.join(" / ");
                    sub += " · 点击打开其会话";
                    row->setData(sub, kPickerSubRole);
                    row->setToolTip(mission.title + " · " + ask.prompt);
                    row->setEditable(false);
                    pickerModel_->appendRow(row);
                }
                for (const ChatInfo &chat : rows.members)
                    addChatRow(chat);
            }
            if (!shownArchived.isEmpty()) {
                auto *section =
                    new QStandardItem(QStringLiteral("已归档"));
                section->setData("section", kPickerKindRole);
                section->setData(id, kPickerHostRole);
                section->setToolTip(
                    "点击已归档会话可恢复并打开（仅本机）");
                section->setEditable(false);
                pickerModel_->appendRow(section);
                for (const ChatInfo &chat : shownArchived)
                    addChatRow(chat);
            }
        }
        if (pickerModel_->rowCount() == 0) {
            auto *row = new QStandardItem(
                query.isEmpty() ? "暂无节点（列表尚未到达）"
                                : "无匹配会话");
            row->setData("empty", kPickerKindRole);
            row->setEnabled(false);
            row->setEditable(false);
            pickerModel_->appendRow(row);
        }
        // Restore selection, else first session row, else first row.
        int select = -1, firstChat = -1;
        for (int r = 0; r < pickerModel_->rowCount(); ++r) {
            QStandardItem *item = pickerModel_->item(r);
            QString key = item->data(kPickerKindRole).toString() + "|" +
                          item->data(kPickerHostRole).toString() + "|" +
                          item->data(kPickerSessionRole).toString() +
                          "|" +
                          item->data(kPickerMissionRole).toString() +
                          "|" + item->data(kPickerAskRole).toString();
            if (!selKey.isEmpty() && key == selKey) select = r;
            if (firstChat < 0 &&
                item->data(kPickerKindRole).toString() == "chat")
                firstChat = r;
        }
        if (select < 0) select = firstChat >= 0 ? firstChat : 0;
        pickerList_->setCurrentIndex(pickerModel_->index(select, 0));
        if (picker_ && picker_->isVisible())
            picker_->resize(picker_->width(), pickerHeight());
    }
    bool handlePickerKey(QKeyEvent *key) {
        if (!picker_ || !pickerList_ || !pickerModel_) return false;
        if (pickerComposing_) return false; // IME owns keys
        int count = pickerModel_->rowCount();
        auto move = [this, count](int delta) {
            if (count <= 0) return;
            int cur = pickerList_->currentIndex().row();
            int next = cur < 0 ? 0 : (cur + delta) % count;
            if (next < 0) next += count;
            QModelIndex idx = pickerModel_->index(next, 0);
            pickerList_->setCurrentIndex(idx);
            pickerList_->scrollTo(idx);
        };
        bool ctrl = key->modifiers() & Qt::ControlModifier;
        switch (key->key()) {
        case Qt::Key_Escape: closePicker(true); return true;
        case Qt::Key_Return:
        case Qt::Key_Enter: {
            QModelIndex idx = pickerList_->currentIndex();
            bool plus = idx.data(kPickerKindRole).toString() == "node" &&
                        idx.data(kPickerPlusRole).toBool();
            activatePickerRow(idx, plus);
            return true;
        }
        case Qt::Key_Down: move(1); return true;
        case Qt::Key_Up: move(-1); return true;
        case Qt::Key_N:
            if (ctrl) { move(1); return true; }
            return false;
        case Qt::Key_P:
            if (ctrl && !(key->modifiers() & Qt::ShiftModifier)) {
                move(-1);
                return true;
            }
            return false;
        default: return false;
        }
    }
    void activatePickerRow(const QModelIndex &idx, bool plusClicked) {
        if (!idx.isValid() || !pickerList_) return;
        QString kind = idx.data(kPickerKindRole).toString();
        QString host = idx.data(kPickerHostRole).toString();
        create_log::write(QStringLiteral(
            "picker activate kind=%1 host=%2 plus=%3")
                              .arg(kind, host)
                              .arg(plusClicked ? 1 : 0));
        // Everything below is deferred past the list's clicked()
        // emission: closing the picker (WA_DeleteOnClose) or
        // opening a menu/dialog from inside that stack lets a
        // nested event loop destroy the list under itself
        // (v0.23.7 crash; see execMenu).
        if (kind == "chat") {
            QString session = idx.data(kPickerSessionRole).toString();
            const ChatInfo *chat = findChat(host, session);
            bool archived = false;
            if (!chat) {
                chat = findArchived(host, session);
                archived = chat != nullptr;
            }
            if (!chat) return;
            ChatInfo copy = *chat;
            QTimer::singleShot(0, this, [this, copy, archived] {
                closePicker(false);
                if (archived)
                    restoreArchived(copy);
                else
                    openChat(copy);
            });
        } else if (kind == "mission" || kind == "ask") {
            const ChatInfo *chat = missionOpenTarget(
                host, idx.data(kPickerMissionRole).toString(),
                idx.data(kPickerAskRole).toString());
            if (!chat) {
                showToast("该 Mission 暂无可打开的成员会话");
                return;
            }
            ChatInfo copy = *chat;
            QTimer::singleShot(0, this, [this, copy] {
                closePicker(false);
                openChat(copy);
            });
        } else if (kind == "node") {
            if (plusClicked && idx.data(kPickerPlusRole).toBool()) {
                QRect row = pickerList_->visualRect(idx);
                QPoint topRight = pickerList_->viewport()->mapToGlobal(
                    QPoint(row.left(), row.top()));
                QTimer::singleShot(0, this, [this, host, topRight] {
                    showNewPopup(host, topRight);
                });
            } else if (host != selfId_ &&
                       hostStates_.value(host) != "connected") {
                QTimer::singleShot(0, this, [this, host] {
                    ensureConnected(host); // connect / PIN / prompt
                });
            }
        }
    }

    // New-session menu for one node, flown out to the left of the
    // picker at the node row. Built-ins + Settings-defined custom
    // agents/terminals listed directly.
    void showNewPopup(const QString &host, const QPoint &rowGlobalTop) {
        // Parent is the main window, never the picker: the picker
        // is WA_DeleteOnClose, so closing it from a menu action
        // deleted this stack QMenu (and its actions) while
        // menu.exec() was still on the stack -- crash on picking
        // an entry (reported: local node + -> cmd).
        create_log::write(QStringLiteral("new popup host=%1").arg(host));
        QMenu menu(this);
        menu.setObjectName("newPopup");
        QAction *header = menu.addAction(
            "在 " + hostNames_.value(host) + " 新建");
        header->setEnabled(false);
        auto addItem = [this, &menu, host](const QString &text,
                                           const char *icon,
                                           std::function<void()> fn) {
            // Record-only (execMenu runs it after exec returns):
            // singleShot(0) here was pumped by exec's nested loop
            // and destroyed the picker under its clicked() stack
            // -- the v0.23.6 crash that survived the parent fix.
            addDeferredAction(
                menu,
                QIcon(tintedPixmap(icon, uitheme::amber())),
                text, [this, host, text, fn] {
                    create_log::write(QStringLiteral(
                        "new popup chosen host=%1 item=%2")
                                          .arg(host, text));
                    closePicker(false);
                    fn();
                });
        };
        auto agents = agentsForHost(host);
        if (agents.isEmpty()) {
            QAction *none = menu.addAction("本机未检测到 Agent");
            none->setEnabled(false);
        }
        for (const auto &d : agents)
            addItem(d.spec.label, "bot.svg",
                    [this, host, runtime = d.spec.runtime] {
                        createAgent(host, runtime, {});
                    });
        for (const auto &a : loadCustomAgents())
            addItem(a.name + "（自定义）", "bot.svg",
                    [this, host, a] { createCustomAgent(host, a); });
        menu.addSeparator();
        addItem("主机默认 shell", "terminal.svg",
                [this, host] { createTerminal(host, ""); });
        addItem("cmd", "terminal.svg",
                [this, host] { createTerminal(host, "cmd"); });
        for (const auto &t : loadCustomTerminals()) {
            QString command = t.command + (t.args.isEmpty() ? "" : " " + t.args);
            addItem(t.name + "（自定义）", "terminal.svg",
                    [this, host, command] { createTerminal(host, command); });
        }
        QSize hint = menu.sizeHint();
        execMenu(menu, QPoint(qMax(0, rowGlobalTop.x() - hint.width()),
                              rowGlobalTop.y()));
    }

    bool ensureConnected(const QString &host) {
        if (hostStates_.value(host) == "connected") return true;
        if (host == "local") {
            showToast("本地 Runner 未运行，请打开官方 Runner 后重试");
            return false;
        }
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
        create_log::write(QStringLiteral(
            "createAgent host=%1 runtime=%2").arg(host, runtime));
        if (!ensureConnected(host)) {
            create_log::write(QStringLiteral(
                "createAgent aborted: not connected host=%1").arg(host));
            return;
        }
        QJsonObject cmd{{"cmd", "createChat"}, {"host", host},
                        {"runtime", runtime},
                        {"cols", newSessionCols()}, {"rows", newSessionRows()}};
        for (auto it = extra.begin(); it != extra.end(); ++it) cmd[it.key()] = it.value();
        create_log::write(QStringLiteral("send createChat host=%1").arg(host));
        sendCommand(cmd);
    }

    void createCustomAgent(const QString &host, const CustomAgent &agent) {
        create_log::write(QStringLiteral(
            "createCustomAgent host=%1 name=%2").arg(host, agent.name));
        QJsonObject extra;
        if (!agent.workingDir.isEmpty()) extra["cwd"] = agent.workingDir;
        if (!agent.model.isEmpty()) extra["model"] = agent.model;
        createAgent(host, agent.runtime, extra);
    }

    void createTerminal(const QString &host, const QString &command) {
        create_log::write(QStringLiteral(
            "createTerminal host=%1 command=%2")
                              .arg(host, command.isEmpty()
                                             ? QStringLiteral("(default)")
                                             : command));
        if (!ensureConnected(host)) {
            create_log::write(QStringLiteral(
                "createTerminal aborted: not connected host=%1")
                                  .arg(host));
            return;
        }
        // StartShell cannot pick a shell; run command in the new
        // default shell once it opens (cmd/custom script path).
        pendingShellCommand_ = command;
        pendingShellSession_.clear();
        pendingShellHost_ = host;
        pendingShellExpiry_ = QDateTime::currentMSecsSinceEpoch() + 30000;
        create_log::write(QStringLiteral("send createShell host=%1").arg(host));
        sendCommand({{"cmd", "createShell"}, {"host", host},
                     {"cols", newSessionCols()}, {"rows", newSessionRows()}});
    }

    void maybeSendPendingShellCommand(SessionPane *pane) {
        if (pendingShellCommand_.isEmpty() || !pane) return;
        if (pendingShellSession_.isEmpty() ||
            pendingShellSession_ != pane->session ||
            pendingShellHost_ != pane->host ||
            QDateTime::currentMSecsSinceEpoch() > pendingShellExpiry_) {
            if (QDateTime::currentMSecsSinceEpoch() > pendingShellExpiry_) {
                pendingShellCommand_.clear();
                pendingShellSession_.clear();
                pendingShellHost_.clear();
            }
            return;
        }
        QString command = pendingShellCommand_;
        pendingShellCommand_.clear();
        pendingShellSession_.clear();
        pendingShellHost_.clear();
        QString host = pane->host, session = pane->session;
        QTimer::singleShot(300, this, [host, session, command] {
            sendInput(host, session, (command + "\r").toUtf8());
        });
    }

    // Pointers into map storage (findInHostMap, session_info.h);
    // valid until the next overview sync replaces the entry.
    // The previous `.value(host)` range-for returned addresses
    // into a temporary QVector -- dangling on every call, the
    // root cause of the repeated boss crashes through v0.23.12.
    const ChatInfo *findChat(const QString &host, const QString &session) {
        return findInHostMap(chatsByHost_, host, [&](const ChatInfo &c) {
            return c.session == session;
        });
    }
    const ChatInfo *findArchived(const QString &host,
                                 const QString &session) {
        return findInHostMap(archivedByHost_, host,
                             [&](const ChatInfo &c) {
                                 return c.session == session;
                             });
    }
    const MissionInfo *findMission(const QString &host,
                                   const QString &missionId) {
        return findInHostMap(missionsByHost_, host,
                             [&](const MissionInfo &m) {
                                 return m.id == missionId;
                             });
    }
    // The member a mission/ask row opens: the asker for an ask,
    // else needsYou first, then lead, then roster order.
    const ChatInfo *missionOpenTarget(const QString &host,
                                      const QString &missionId,
                                      const QString &asker = {}) {
        const MissionInfo *mission = findMission(host, missionId);
        if (!mission) return nullptr;
        const ChatInfo *lead = nullptr, *first = nullptr;
        for (const QString &sid : mission->memberSessions) {
            const ChatInfo *chat = findChat(host, sid);
            if (!chat) continue;
            if (!first) first = chat;
            if (!asker.isEmpty() && chat->handle == asker) return chat;
            if (chat->status == "needsYou" && asker.isEmpty())
                return chat;
            if (chat->lead && !lead) lead = chat;
        }
        return lead ? lead : first;
    }

    // ---- session tabs & split view ----
    // Each tab holds one pane, or two in a splitter. All panes stay
    // attached (background tabs keep receiving output); closing a
    // tab/pane only detaches. Layout persists in QSettings
    // (tabs/layout) and restores on startup; panes whose session
    // vanished are pruned when their host's overview arrives.
    // Shortcuts (Ctrl+Tab cycle, Alt+F close tab, split right/
    // down with a session chooser, Ctrl+Shift+W
    // close pane, Ctrl+Shift+[ / ] pane focus, Alt/Ctrl+1..9 jump)
    // are dispatched in handleShortcut above.
    // ---- command palette, host switcher, reserved shortcuts ----
    // Ctrl+Shift+P: fuzzy palette over every session (all nodes)
    // plus actions. Ctrl+Shift+H: host switcher in node order
    // （本机 -> 在线已配对 -> 在线未配对 -> 离线）. Alt/Ctrl+1..9
    // jumps to the tab with that 1-based index.
    //
    // Reserved keys are dispatched here from the application
    // event filter, before the focus widget sees them, so the
    // terminal cannot swallow them; every non-reserved key
    // (plain Ctrl+letter included: Ctrl+C/D/L/P, Ctrl+[, ...)
    // passes through untouched and reaches the terminal encoder.
    // Reserved set: Ctrl+Shift+P/H, Ctrl+,, Ctrl+Tab /
    // Ctrl+Shift+Tab, Alt+F, Ctrl+Shift+W, Ctrl+Shift+\ / - /
    // [ / ], Ctrl+Shift+F, Alt/Ctrl+1..9. (Ctrl+B/W/F are NOT
    // reserved: they reach the terminal, e.g. tmux prefix,
    // readline delete-word / forward-char.) In an editable
    // text field only the global ones (palette/host/settings)
    // fire, so Alt+F in the find bar still edits text;
    // a modal dialog (Settings, PIN, ...) disables them all.
    // The full list is documented in Settings -> 关于.
    QVector<QJsonObject> orderedHosts() {
        QVector<QJsonObject> ordered;
        for (const auto &v : hosts_) {
            QJsonObject host = v.toObject();
            // The local runnerd node replaces the hub self node
            // (which has no sessions) while local connect is on.
            if (localEnabled_ && hostIsSelf(host)) continue;
            ordered.append(host);
        }
        if (localEnabled_) {
            QJsonObject local;
            local["id"] = "local";
            local["name"] = QStringLiteral("本机");
            local["online"] = hostStates_.value("local") == "connected";
            ordered.prepend(local);
        }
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
    // Sessions of one node in picker order: overall status
    // priority (needsYou/unread, working/starting, idle, error,
    // stopped last), agents before terminals and title only as
    // tie-breaks inside one status group, so refreshes don't
    // reshuffle rows whose status didn't change.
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
        ShortcutSession,
        ShortcutHost,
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
        // Alt+1..9 jumps tabs and Alt+F closes the tab (boss
        // ruling, so Ctrl+W returns to the VT for delete-word;
        // Alt+F is readline forward-word, reserved knowingly).
        // Alt alone only: Ctrl+Alt is AltGr on Windows and must
        // reach the terminal/IME untouched, Alt+Shift+digit
        // types symbols, and every other Alt combo (Alt+Enter
        // follow-up in pi, other Alt+letter) still passes
        // through. Only Alt+digit and Alt+F are reserved.
        if ((mods & Qt::AltModifier) &&
            !(mods & (Qt::ControlModifier | Qt::MetaModifier |
                      Qt::ShiftModifier))) {
            if (key->key() >= Qt::Key_1 && key->key() <= Qt::Key_9)
                return Shortcut(ShortcutJumpTab +
                                (key->key() - Qt::Key_1) + 1);
            if (key->key() == Qt::Key_F) return ShortcutCloseTab;
        }
        if (!(mods & Qt::ControlModifier)) return ShortcutNone;
        // AltGr arrives as Ctrl+Alt on Windows: never steal it.
        if (mods & (Qt::AltModifier | Qt::MetaModifier))
            return ShortcutNone;
        bool shift = mods & Qt::ShiftModifier;
        switch (key->key()) {
        case Qt::Key_P: return shift ? ShortcutPalette : ShortcutNone;
        case Qt::Key_H: return shift ? ShortcutHost : ShortcutNone;
        case Qt::Key_K: return shift ? ShortcutSession : ShortcutNone;
        case Qt::Key_Comma: return shift ? ShortcutNone : ShortcutSettings;
        case Qt::Key_Tab: return shift ? ShortcutPrevTab : ShortcutNextTab;
        case Qt::Key_Backtab: return ShortcutPrevTab;
        case Qt::Key_W: return shift ? ShortcutClosePane : ShortcutNone;
        case Qt::Key_Backslash:
            return shift ? ShortcutSplitRight : ShortcutNone;
        case Qt::Key_Minus: return shift ? ShortcutSplitDown : ShortcutNone;
        case Qt::Key_BracketLeft:
            return shift ? ShortcutPrevPane : ShortcutNone;
        case Qt::Key_BracketRight:
            return shift ? ShortcutNextPane : ShortcutNone;
        case Qt::Key_F: return shift ? ShortcutFind : ShortcutNone;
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
        if (shortcut == ShortcutPalette || shortcut == ShortcutHost ||
            shortcut == ShortcutSession) {
            if (QApplication::activeModalWidget()) return false;
            if (!overlay_ && !isVisible()) return false;
            if (key->type() == QEvent::KeyRelease ||
                key->isAutoRepeat())
                return true;
            toggleOverlay(shortcut == ShortcutPalette   ? "palette"
                          : shortcut == ShortcutSession ? "session"
                                                        : "host");
            return true;
        }
        if (overlay_ || picker_) return false; // keys belong to inputs
        if (QApplication::activeModalWidget() || !isVisible())
            return false;
        bool global = shortcut == ShortcutSettings;
        if (!global && focusInEditableText()) return false;
        // Reserved keys never reach the terminal, press or release
        // (the release would otherwise hit the Kitty encoder).
        if (key->type() == QEvent::KeyRelease) return true;
        switch (shortcut) {
        case ShortcutSettings:
            if (!key->isAutoRepeat()) openSettings();
            break;
        case ShortcutNextTab: cycleTab(1); break;
        case ShortcutPrevTab: cycleTab(-1); break;
        case ShortcutCloseTab:
            if (!key->isAutoRepeat() && tabs_->currentIndex() >= 0)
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
        default: { // Alt/Ctrl+1..9: jump by tab index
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
    // Esc closes, click-outside closes (event filter).
    void showOverlay(const QString &kind) {
        if (picker_) closePicker(false);
        QWidget *returnFocus = overlay_ ? overlayReturnFocus_
                                        : QApplication::focusWidget();
        if (overlay_) closeOverlay(false);
        overlayKind_ = kind;
        overlayRefreshTimer_.restart();
        overlayReturnFocus_ = returnFocus;
        overlayComposing_ = false;
        overlayItems_.clear(); // populated after show (instant)
        // Child overlay, not Qt::Popup (IME context, above).
        auto *frame = new QFrame(this);
        overlay_ = frame;
        frame->setObjectName("paletteOverlay");
        frame->setAttribute(Qt::WA_DeleteOnClose);
        frame->setFocusPolicy(Qt::NoFocus);
        auto *layout = new QVBoxLayout(frame);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->setSpacing(0);
        overlayEdit_ = new QLineEdit(frame);
        overlayEdit_->setObjectName("paletteEdit");
        overlayEdit_->setAttribute(Qt::WA_InputMethodEnabled,
                                   true);
        overlayEdit_->setPlaceholderText(
            kind == "host"        ? "切换电脑（输入过滤）…"
            : kind == "session"   ? "切换会话（输入过滤）…"
            : kind == "palette-chats" ? "Chats（输入过滤）…"
            : kind == "palette-computers" ? "Computers（输入过滤）…"
            : kind == "palette-settings"  ? "设置（输入过滤）…"
            : kind == "palette-new"       ? "新建（输入过滤）…"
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
        int width = qBound(360, kind == "host" ? 520 : 640,
                           qMax(360, this->width() - 48));
        frame->resize(width, overlayHeight());
        frame->move((this->width() - width) / 2, 56);
        setTerminalImeSuspended(true);
        frame->show();
        frame->raise();
        overlayEdit_->setFocus(Qt::OtherFocusReason);
        QGuiApplication::inputMethod()->update(
            Qt::ImCursorRectangle);
        // Show first, build items next event-loop turn: building
        // used to block the popup (agent discovery + icons).
        QTimer::singleShot(0, this, [this, kind, frame] {
            if (overlay_ != frame || overlayKind_ != kind) return;
            overlayItems_ = buildOverlayItems(kind);
            refreshOverlay(overlayEdit_ ? overlayEdit_->text()
                                        : QString());
            if (overlay_)
                overlay_->resize(overlay_->width(),
                                 overlayHeight());
        });
    }
    QVector<PaletteItem> buildOverlayItems(const QString &kind) {
        if (kind == "host" || kind == "palette-computers")
            return buildHostItems();
        if (kind == "session" || kind == "palette-chats")
            return buildSessionItems();
        if (kind == "palette-settings") return buildSettingsItems();
        if (kind == "palette-new") {
            QVector<PaletteItem> out;
            for (const PaletteItem &item : buildPaletteItems())
                if (item.subtitle.startsWith("操作 · 新建")) out.append(item);
            return out;
        }
        return buildPaletteItems();
    }
    QVector<PaletteItem> buildSettingsItems() {
        QVector<PaletteItem> items;
        QStringList cats;
        for (const auto &c : settings_logic::categories())
            cats.append(QString::fromUtf8(c.c_str()));
        for (int i = 0; i < cats.size(); ++i) {
            PaletteItem item;
            item.title = "设置：" + cats[i];
            item.subtitle = "设置";
            item.icon = runnerIcon("settings.svg");
            item.search = item.title + " settings 设置 " + cats[i] +
                (i == settings_logic::kTerminalPage
                     ? " 终端类型 terminal types shell PowerShell cmd"
                     : i == settings_logic::kAgentsPage
                           ? " agent agents 智能体 检测 自定义"
                           : "");
            item.run = [this, i] { openSettings(i); };
            items.append(item);
        }
        return items;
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
            row->setData("没有匹配项，换个关键词试试",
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
                    .arg(overlayKind_ == "palette" ? "执行" : "打开"));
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
            if (overlayKind_.startsWith("palette-"))
                showOverlay("palette");
            else
                closeOverlay(true);
            return true;
        case Qt::Key_Backspace:
            if (overlayKind_.startsWith("palette-") && overlayEdit_ &&
                overlayEdit_->text().isEmpty()) {
                showOverlay("palette");
                return true;
            }
            return false;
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
        if (!picker_) setTerminalImeSuspended(false);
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
        create_log::write(QStringLiteral("palette execute title=%1")
                              .arg(item.title));
        // Close + run after the list's clicked() stack unwinds:
        // actions may open a modal dialog (Settings), a menu
        // (split chooser), the other overlay, or create a
        // session -- none of that under the list (v0.23.7).
        QTimer::singleShot(0, this, [this, item] {
            closeOverlay(false);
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
            if (id == "local") {
                parts << (online ? "本地进程" : "未运行，请打开官方 Runner")
                      << QString("%1 个会话").arg(sessionsOf(id).size());
            } else if (self) {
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
            item.title = self && id != "local" ? name + "（本机）" : name;
            item.subtitle = parts.join(" · ");
            item.hint = currentHost_ == id ? "当前" : "";
            item.icon = QIcon(tintedPixmap(
                (self || id == "local") ? "laptop.svg" : "server.svg",
                (self || id == "local") ? uitheme::hostColor(0)
                     : online ? uitheme::fg()
                              : uitheme::faint()));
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

    // Enter in the host switcher: focus the node's active/open
    // session, else the session most needing attention
    // (palette_logic::pickSessionIndex). Offline / unpaired /
    // empty nodes toast (and start connect/PIN where applicable).
    void selectNode(const QString &host) {
        QString name = hostNames_.value(host);
        if (host == selfId_) {
            showToast("本机不作为主机，无会话列表");
            return;
        }
        if (!hostOnline_.value(host)) {
            showToast(host == "local"
                          ? "本地 Runner 未运行，请打开官方 Runner"
                          : "节点离线：" + name);
            return;
        }
        if (hostStates_.value(host) != "connected") {
            ensureConnected(host); // connect / PIN pairing flow
            return;
        }
        QVector<ChatInfo> sessions = sessionsOf(host);
        if (sessions.isEmpty()) {
            showToast(name + " 暂无会话，可在 + 选择器节点行新建");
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
            return;
        }
        std::vector<palette_logic::SessionState> states;
        for (const auto &chat : sessions)
            states.push_back({chat.status.toStdString(), chat.unread});
        int pick = palette_logic::pickSessionIndex(states);
        if (pick < 0) pick = 0;
        openChat(sessions[pick]);
    }

    // Switch contexts (Ctrl+Shift+K, palette Chats submenu and
    // the palette root session list) share this order: already-
    // open sessions first, most-recently-used first (tab order
    // for panes never focused this run), then unopened sessions
    // status-sorted across nodes. Mission asks follow the open
    // group (they need an answer); archived restore entries
    // stay last. The + picker is unchanged (node-grouped,
    // status-sorted, already-open greyed).
    QVector<PaletteItem> buildSessionItems() {
        struct Entry {
            PaletteItem item;
            session_sort_logic::SwitchKey key;
            int group = 0; // 0 session, 1 mission ask, 2 archived
            int seq = 0;
        };
        QVector<Entry> entries;
        int seq = 0;
        // Tab order per open pane, recent-use rank per session.
        QMap<QString, int> tabOrder;
        int paneSeq = 0;
        for (auto *tab : tabPages_)
            for (auto *pane : tab->panes)
                tabOrder[pane->host + "|" + pane->session] = paneSeq++;
        auto recentRank = [this, &tabOrder](const QString &host,
                                            const QString &session) {
            const QString k = host + "|" + session;
            int i = int(recentSessions_.indexOf(k));
            if (i >= 0) return i;
            // Never focused this run: after every recent one,
            // in tab order.
            return 100000 + tabOrder.value(k, 0);
        };
        int nodeSeq = 0;
        for (const QJsonObject &host : orderedHosts()) {
            QString hostId = host["id"].toString();
            QString hostName = host["name"].toString();
            for (const ChatInfo &chat : sessionsOf(hostId)) {
                PaletteItem item;
                item.title = displayTitle(chat.host, chat.session,
                                          chat.title);
                QStringList parts{"会话", hostName};
                if (chat.isMissionMember())
                    parts << "Mission：" + chat.missionTitle +
                                 (chat.handle.isEmpty()
                                      ? QString()
                                      : " · @" + chat.handle);
                if (!chat.project.isEmpty()) parts << chat.project;
                if (!chat.cwd.isEmpty()) parts << chat.cwd;
                item.subtitle = parts.join(" · ");
                const bool open = paneFor(chat.host, chat.session);
                item.hint = statusLabel(chat.status, chat.unread) +
                            (open ? " · 已打开" : "") +
                            (sessionPinned(chat.host, chat.session)
                                 ? " · 已固定"
                                 : "");
                item.icon = QIcon(tintedPixmap(
                    chat.isShell() ? "terminal.svg" : "bot.svg",
                    statusColor(chat.status, chat.unread, flashOn_)));
                item.search = item.title + " " + item.subtitle + " " +
                              chat.runtime +
                              " session chat agent terminal mission 会话";
                item.run = [this, chat] { openChat(chat); };
                Entry e;
                e.item = item;
                e.key.open = open;
                e.key.recentRank =
                    open ? recentRank(chat.host, chat.session) : 0;
                e.key.status = session_sort_logic::statusRank(
                    chat.status.toStdString(), chat.unread);
                e.key.nodeRank = nodeSeq;
                e.key.shell = chat.isShell();
                e.seq = seq++;
                entries.append(e);
            }
            // Pending mission asks: open the asker's session.
            for (const MissionInfo &mission :
                 missionsByHost_.value(hostId)) {
                for (const AskInfo &ask : mission.asks) {
                    const ChatInfo *target = missionOpenTarget(
                        hostId, mission.id, ask.from);
                    if (!target) continue;
                    ChatInfo chat = *target;
                    PaletteItem item;
                    item.title = ask.prompt;
                    item.subtitle = "Mission 待回答 · " + hostName +
                                    " · " + mission.title + " · @" +
                                    ask.from;
                    item.hint = "需要决定";
                    item.icon = QIcon(tintedPixmap(
                        "message-square.svg", uitheme::needsYou()));
                    item.search = item.title + " " + item.subtitle +
                                  " mission ask question 待回答 问题";
                    item.run = [this, chat] { openChat(chat); };
                    Entry e;
                    e.item = item;
                    e.group = 1;
                    e.seq = seq++;
                    entries.append(e);
                }
            }
            // Archived (local only): restore + open.
            for (const ChatInfo &chat : archivedByHost_.value(hostId)) {
                PaletteItem item;
                item.title = displayTitle(chat.host, chat.session,
                                          chat.title);
                item.subtitle = "已归档会话 · " + hostName +
                                (chat.project.isEmpty()
                                     ? QString()
                                     : " · " + chat.project);
                item.hint = "恢复归档";
                item.icon = QIcon(tintedPixmap(
                    "bot.svg", uitheme::faint()));
                item.search = item.title + " " + item.subtitle +
                              " archived restore 已归档 恢复";
                item.run = [this, chat] { restoreArchived(chat); };
                Entry e;
                e.item = item;
                e.group = 2;
                e.seq = seq++;
                entries.append(e);
            }
            ++nodeSeq;
        }
        std::stable_sort(entries.begin(), entries.end(),
                         [](const Entry &a, const Entry &b) {
            // Open sessions, then mission asks, then unopened
            // sessions, then archived.
            auto band = [](const Entry &e) {
                if (e.group == 1) return 1;
                if (e.group == 2) return 3;
                return e.key.open ? 0 : 2;
            };
            if (band(a) != band(b)) return band(a) < band(b);
            if (a.group == 0 && b.group == 0 &&
                session_sort_logic::switchLess(a.key, b.key) !=
                    session_sort_logic::switchLess(b.key, a.key))
                return session_sort_logic::switchLess(a.key, b.key);
            return a.seq < b.seq;
        });
        QVector<PaletteItem> items;
        for (const Entry &e : entries) items.append(e.item);
        return items;
    }
    QVector<PaletteItem> buildPaletteItems() {
        QVector<PaletteItem> items;
        // Hierarchy first (official Runner palette shape):
        // second-level menus for session switch / computers /
        // chats / settings / new, then sessions + actions so
        // typing still finds everything directly.
        auto addMenu = [&items, this](const QString &title,
                                      const QString &subtitle,
                                      const QString &hint,
                                      const char *icon,
                                      const QString &kind,
                                      const QString &keywords) {
            PaletteItem item;
            item.title = title;
            item.subtitle = subtitle;
            item.hint = hint;
            item.icon = runnerIcon(icon);
            item.search = title + " " + subtitle + " " + keywords;
            item.run = [this, kind] { showOverlay(kind); };
            items.append(item);
        };
        addMenu("切换会话…", "菜单 · 全部电脑的会话", "Ctrl+Shift+K",
                "message-square.svg", "session",
                "switch session chat 切换会话");
        addMenu("Computers…", "菜单 · 电脑 / 节点", "Ctrl+Shift+H",
                "server.svg", "palette-computers",
                "computers hosts nodes 电脑 节点");
        addMenu("Chats…", "菜单 · 全部会话", "", "bot.svg",
                "palette-chats", "chats sessions 会话");
        addMenu("设置…", "菜单 · 终端（含终端类型）/ 智能体 / 账户 / 通知",
                "Ctrl+,", "settings.svg", "palette-settings",
                "settings preferences 设置");
        addMenu("新建…", "菜单 · 在各电脑新建 Agent / 终端", "",
                "plus.svg", "palette-new", "new create 新建");
        items += buildSessionItems();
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
        QIcon amberBot(tintedPixmap("bot.svg", uitheme::amber()));
        QIcon amberTerm(
            tintedPixmap("terminal.svg", uitheme::amber()));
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
                    "操作 · 新建 Agent", "", amberBot,
                    "new agent create 新建 " + hostName, std::move(run));
            };
            for (const auto &d : agentsForHost(hostId))
                addAgent(d.spec.label, [this, hostId, runtime = d.spec.runtime] {
                    createAgent(hostId, runtime, {});
                });
            for (const CustomAgent &agent : loadCustomAgents())
                addAgent(agent.name + "（自定义）",
                         [this, hostId, agent] {
                             createCustomAgent(hostId, agent);
                         });
            auto addTerminal = [&](const QString &label,
                                   const QString &command) {
                add(QString("在 %1 新建 %2 终端").arg(hostName, label),
                    "操作 · 新建终端", "", amberTerm,
                    "new terminal shell create 新建 " + hostName,
                    [this, hostId, command] {
                        createTerminal(hostId, command);
                    });
            };
            addTerminal("主机默认 shell", "");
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
            add("关闭当前标签", "操作 · 仅分离，不结束会话", "Alt+F",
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
            add("终端查找", "操作 · 在当前终端中查找", "Ctrl+Shift+F",
                runnerIcon("terminal.svg"), "find search 查找",
                [this] {
                    if (SessionPane *pane = focusedPane()) {
                        pane->term->setFocus();
                        pane->term->openFind();
                    }
                });
        }
        add("打开会话…", "操作 · 节点与会话选择器", "",
            runnerIcon("plus.svg"), "open session picker 打开会话",
            [this] { showPicker(); });
        add("打开设置", "操作", "Ctrl+,", runnerIcon("settings.svg"),
            "settings preferences 设置", [this] { openSettings(); });
        add("查看快捷键一览", "操作 · 设置 → 快捷键", "",
            runnerIcon("settings.svg"), "shortcuts keys 快捷键",
            [this] { openSettings(settings_logic::kShortcutsPage); });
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
    // A pane counts as viewed only while its tab is current in a
    // visible, active, non-minimized window with no modal dialog
    // covering it. Background attach / overview refresh must
    // never clear unread or send markViewed (boss rule); only
    // actual viewing does.
    bool isPaneViewed(SessionPane *pane) {
        return unread_logic::viewed(
                   pane && tabs_ &&
                       tabIndexOfPane(pane) == tabs_->currentIndex(),
                   isVisible(), isActiveWindow(), isMinimized()) &&
               !QApplication::activeModalWidget();
    }
    void markPaneViewed(SessionPane *pane, bool force) {
        if (!pane || !isPaneViewed(pane)) return;
        if (!force &&
            !unread_logic::shouldMarkViewed(pane->unread, true))
            return;
        sendCommand({{"cmd", "markViewed"}, {"host", pane->host},
                     {"session", pane->session}});
        pane->unread = false;
        for (auto &chat : chatsByHost_[pane->host])
            if (chat.session == pane->session) chat.unread = false;
        refreshTab(tabIndexOfPane(pane));
    }
    // Focus/activation entry point: every pane of the current tab
    // is on screen (both split halves), so all count as viewed.
    // Force-send: server unread may be set even when our local
    // flag is not (restored tab before first overview).
    void markActiveTabViewed() {
        TabPage *tab = activeTab();
        if (!tab) return;
        for (auto *pane : tab->panes) markPaneViewed(pane, true);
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
        pane->labelColor = sessionLabelColor(host, session);
        pane->agentTitle = title;
        pane->title = displayTitle(host, session, title);
        pane->term->setPalette(effectivePalette(host));
        pane->term->setTerminalFont(termFont_);
        pane->term->applySettings(termSettings_);
        // Pane FocusIn tracking: application event filter.
        connect(pane->closeButton, &QToolButton::clicked, this,
                [this, pane] { closePane(pane); });
        // Read host/session from the pane at send time: restart
        // retargets pane->session in place, and a cached copy
        // kept sending keystrokes to the dead session (audit
        // v0.23.28). QPointer guards pane teardown.
        QPointer<SessionPane> guard(pane);
        connect(pane->term, &TerminalWidget::inputBytes, this,
                [guard](const QByteArray &data) {
                    if (data.isEmpty() || !guard) return;
                    QByteArray hostUtf8 = guard->host.toUtf8();
                    QByteArray sessionUtf8 = guard->session.toUtf8();
                    rq_input(hostUtf8.constData(),
                             sessionUtf8.constData(),
                             reinterpret_cast<const unsigned char *>(
                                 data.constData()),
                             size_t(data.size()));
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

    // After a snapshot, re-assert our viewport: the snapshot may
    // have been made for another size (official app, pre-layout
    // default) and the host only redraws pwsh/PSReadLine prompts
    // on a resize it actually receives.
    void resendViewport(SessionPane *pane) {
        if (tabIndexOfPane(pane) != tabs_->currentIndex()) return;
        pane->term->syncGrid();
        sendCommand({{"cmd", "resize"}, {"host", pane->host},
                     {"session", pane->session},
                     {"cols", pane->term->cols()},
                     {"rows", pane->term->rows()}});
    }

    // ---- lazy attach (v0.17.0) ----
    bool paneInCurrentTab(SessionPane *pane) {
        return pane && tabs_ &&
               tabIndexOfPane(pane) == tabs_->currentIndex() &&
               tabs_->currentIndex() >= 0;
    }
    // Adaptive scrollback (v0.19.0, scrollback_budget.h):
    // current-tab live panes get the full user setting;
    // background panes and stopped placeholders share the
    // reduced pool, bounding the total retained-line cap
    // across all panes. Idempotent; called on activation
    // (before detach/attach, so a restored pane is back at
    // full before its snapshot arrives), on attach, on
    // settings change, and when panes come/go or stop.
    void rebalanceScrollback() {
        int current = 0, background = 0;
        for (int i = 0; i < tabPages_.size(); ++i)
            for (auto *pane : tabPages_[i]->panes)
                if (i == tabs_->currentIndex() &&
                    pane->status != "stopped")
                    ++current;
                else
                    ++background;
        const auto plan = scrollback_budget::plan(
            termSettings_.scrollbackLines, current, background);
        for (int i = 0; i < tabPages_.size(); ++i)
            for (auto *pane : tabPages_[i]->panes)
                pane->term->setScrollbackBudget(
                    i == tabs_->currentIndex() &&
                            pane->status != "stopped"
                        ? plan.currentLines
                        : plan.backgroundLines);
    }
    static QString lazyPlaceholderNote() {
        return QStringLiteral("未加载（切换到此标签时加载）");
    }
    static QString stoppedPlaceholderNote() {
        return QStringLiteral("会话已停止，右键标签可恢复。");
    }
    // Put a non-attached pane into its placeholder state (reset
    // frees scrollback). No-op for a live current-tab pane: its
    // snapshot replaces whatever note is showing.
    void showPanePlaceholder(SessionPane *pane) {
        switch (lazy_attach::placeholderFor(
                    paneInCurrentTab(pane),
                    pane->status.toStdString())) {
        case lazy_attach::Placeholder::Stopped:
            pane->showPlaceholder(stoppedPlaceholderNote());
            break;
        case lazy_attach::Placeholder::Lazy:
            pane->showPlaceholder(lazyPlaceholderNote());
            break;
        case lazy_attach::Placeholder::None:
            break;
        }
    }
    qint64 totalPaneMemoryBytes() {
        qint64 total = 0;
        for (auto *tab : tabPages_)
            for (auto *pane : tab->panes)
                total += pane->term->estimatedMemoryBytes();
        return total;
    }
    // Attach every pane of the current tab (both split halves)
    // that needs it. Called on activation (focusPane) only;
    // overview/connect/status retries call attachPane directly,
    // which enforces the same current-tab rule.
    void attachVisiblePanes() {
        TabPage *tab = activeTab();
        if (!tab) return;
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        for (auto *pane : tab->panes) {
            if (pane->status == "stopped") {
                showPanePlaceholder(pane);
            } else if (lazy_attach::shouldAttachOnFocus(
                           pane->attached, pane->snapshotSeen,
                           now - pane->attachSentAt)) {
                attachPane(pane);
            }
        }
    }
    // Detach every attached pane outside the current tab and
    // drop it to a placeholder, freeing its scrollback. Runs on
    // activation; background panes then receive no output and
    // cost no feed/paint -- status/unread still arrive via
    // overview/status.
    void detachBackgroundPanes() {
        for (int i = 0; i < tabPages_.size(); ++i) {
            if (i == tabs_->currentIndex()) continue;
            for (auto *pane : tabPages_[i]->panes) {
                if (lazy_attach::shouldDetach(false, pane->attached))
                    detachPane(pane);
                showPanePlaceholder(pane);
            }
        }
    }

    // Send openSession for a current-tab pane. Background panes
    // are refused here -- the single choke point every caller
    // (overview sync, reconnect, status-resume, restart, picker)
    // funnels through -- and left as placeholders instead.
    bool attachPane(SessionPane *pane) {
        if (!pane) return false;
        create_log::write(QStringLiteral(
            "attachPane host=%1 session=%2")
                              .arg(pane->host, pane->session.left(8)));
        const ChatInfo *chat = findChat(pane->host, pane->session);
        if (chat) {
            // Discriminator for the v0.23.12 dangling-findChat
            // crash: sane lengths here mean the pointer is live.
            create_log::write(QStringLiteral(
                "attachPane chat titleLen=%1 cwdLen=%2 kind=%3")
                                  .arg(chat->title.size())
                                  .arg(chat->cwd.size())
                                  .arg(chat->kind));
            pane->status = chat->status;
            pane->unread = unread_logic::merge(pane->unread,
                                               chat->unread,
                                               isPaneViewed(pane));
            pane->isShell = chat->isShell();
            pane->term->setSuppressBold(pane->isShell);
            pane->agentTitle = chat->title;
            pane->title = displayTitle(pane->host, pane->session,
                                       chat->title);
            pane->term->setPathContext(pane->host == "local", chat->cwd,
                                       chat->title, chat->runtime,
                                       chat->isShell());
        }
        if (!lazy_attach::shouldAttach(paneInCurrentTab(pane),
                                       pane->status.toStdString())) {
            // Attached-but-backgrounded (should not happen --
            // activation detaches first): close properly rather
            // than just dropping the flag.
            if (pane->attached && !paneInCurrentTab(pane))
                detachPane(pane);
            pane->attached = false;
            showPanePlaceholder(pane);
            return false;
        }
        // Full scrollback allowance back before the snapshot
        // arrives (a stopped placeholder was on the reduced
        // pool; activation already rebalanced the common case).
        rebalanceScrollback();
        // Grid must match the laid-out widget before attach:
        // a snapshot made for the 80x24 default, then resized,
        // leaves pwsh prompts/cursor split across grids.
        pane->term->syncGrid();
        // Even if the host channel is not up yet, the hostState
        // "connected" handler re-attaches; send now for the common
        // already-connected case.
        sendCommand({{"cmd", "openSession"}, {"host", pane->host},
                     {"session", pane->session},
                     {"cols", pane->term->cols()},
                     {"rows", pane->term->rows()}});
        pane->attached = true;
        pane->snapshotSeen = false;
        pane->attachSentAt = QDateTime::currentMSecsSinceEpoch();
        if (perf_log::enabled()) {
            ++perfAttachCount_;
            perf_log::write(QStringLiteral(
                "attach host=%1 session=%2 cols=%3 rows=%4")
                .arg(pane->host, pane->session.left(8))
                .arg(pane->term->cols()).arg(pane->term->rows()));
        }
        return true;
    }
    void detachPane(SessionPane *pane) {
        if (!pane || !pane->attached) return; // lazy: nothing to close
        pane->attached = false;
        pane->snapshotSeen = false;
        sendCommand({{"cmd", "closeSession"}, {"host", pane->host},
                     {"session", pane->session}});
        if (perf_log::enabled()) {
            ++perfDetachCount_;
            perf_log::write(QStringLiteral(
                "detach host=%1 session=%2")
                .arg(pane->host, pane->session.left(8)));
        }
    }

    // ---- perf summary (only while perf_log is enabled) ----
    void applyPerfEnabled() {
        if (perf_log::enabled()) {
            if (!perfTimer_) {
                perfTimer_ = new QTimer(this);
                connect(perfTimer_, &QTimer::timeout, this,
                        [this] { writePerfSummary(); });
            }
            perfTimer_->start(5000);
            perf_log::write(QStringLiteral(
                "perf enabled path=%1").arg(perf_log::logPath()));
        } else if (perfTimer_) {
            perfTimer_->stop();
        }
    }
    // One summary line per interval (deltas since the last),
    // plus a per-pane line: feed/paint timings, grid, scrollback
    // rows and memory estimate, attached vs placeholder.
    void writePerfSummary() {
        if (!perf_log::enabled()) return;
        int panes = 0, attached = 0, placeholders = 0;
        qint64 memTotal = 0, memAttached = 0, memBackground = 0;
        TerminalWidget::PerfStats delta;
        QStringList paneLines;
        QSet<QString> liveKeys;
        for (int i = 0; i < tabPages_.size(); ++i) {
            for (auto *pane : tabPages_[i]->panes) {
                ++panes;
                const bool isAttached = pane->attached;
                if (isAttached) ++attached;
                if (pane->placeholderShown) ++placeholders;
                const qint64 mem =
                    pane->term->estimatedMemoryBytes();
                memTotal += mem;
                if (i == tabs_->currentIndex()) memAttached += mem;
                else memBackground += mem;
                const QString key = pane->host + "|" + pane->session;
                liveKeys.insert(key);
                const auto cur = pane->term->perfStats();
                const auto last = perfLastByPane_.value(key);
                perfLastByPane_[key] = cur;
                delta.feedCalls += cur.feedCalls - last.feedCalls;
                delta.feedBytes += cur.feedBytes - last.feedBytes;
                delta.feedNs += cur.feedNs - last.feedNs;
                delta.paintCalls += cur.paintCalls - last.paintCalls;
                delta.paintNs += cur.paintNs - last.paintNs;
                delta.updateRequests +=
                    cur.updateRequests - last.updateRequests;
                paneLines.append(QStringLiteral(
                    "pane host=%1 session=%2 tab=%3 current=%4 "
                    "attached=%5 placeholder=%6 status=%7 "
                    "grid=%8x%9 scrollRows=%10 scrollCap=%17 "
                    "memEstBytes=%11 "
                    "feedCalls=%12 feedBytes=%13 feedMs=%14 "
                    "paintCalls=%15 paintMs=%16")
                    .arg(pane->host, pane->session.left(8))
                    .arg(i).arg(i == tabs_->currentIndex() ? 1 : 0)
                    .arg(isAttached ? 1 : 0)
                    .arg(pane->placeholderShown ? 1 : 0)
                    .arg(pane->status)
                    .arg(pane->term->cols()).arg(pane->term->rows())
                    .arg(pane->term->scrollbackRows()).arg(mem)
                    .arg(cur.feedCalls - last.feedCalls)
                    .arg(cur.feedBytes - last.feedBytes)
                    .arg((cur.feedNs - last.feedNs) / 1e6, 0, 'f', 3)
                    .arg(cur.paintCalls - last.paintCalls)
                    .arg((cur.paintNs - last.paintNs) / 1e6, 0, 'f', 3)
                    .arg(pane->term->effectiveScrollbackLines()));
            }
        }
        for (auto it = perfLastByPane_.begin();
             it != perfLastByPane_.end();) {
            if (!liveKeys.contains(it.key()))
                it = perfLastByPane_.erase(it);
            else
                ++it;
        }
        perf_log::write(QStringLiteral(
            "summary tabs=%1 panes=%2 attached=%3 placeholders=%4 "
            "memEstBytes=%5 memCurrentBytes=%6 memBackgroundBytes=%7 "
            "feedCalls=%8 feedBytes=%9 feedMs=%10 paintCalls=%11 "
            "paintMs=%12 updateRequests=%13 overviewCount=%14 "
            "overviewMs=%15 attachCount=%16 detachCount=%17 "
            "snapshotCount=%18 glyphEntries=%19 glyphEstBytes=%20 "
            "glyphHits=%21 glyphMisses=%22")
            .arg(tabPages_.size()).arg(panes).arg(attached)
            .arg(placeholders).arg(memTotal).arg(memAttached)
            .arg(memBackground)
            .arg(delta.feedCalls).arg(delta.feedBytes)
            .arg(delta.feedNs / 1e6, 0, 'f', 3)
            .arg(delta.paintCalls)
            .arg(delta.paintNs / 1e6, 0, 'f', 3)
            .arg(delta.updateRequests)
            .arg(perfOverviewCount_ - perfLastOverviewCount_)
            .arg((perfOverviewNs_ - perfLastOverviewNs_) / 1e6,
                 0, 'f', 3)
            .arg(perfAttachCount_ - perfLastAttachCount_)
            .arg(perfDetachCount_ - perfLastDetachCount_)
            .arg(perfSnapshotCount_ - perfLastSnapshotCount_)
            .arg(glyphcache::shared().stats().entries)
            .arg(glyphcache::shared().stats().estBytes)
            .arg(glyphcache::shared().stats().hits)
            .arg(glyphcache::shared().stats().misses));
        for (const QString &line : paneLines) perf_log::write(line);
        perfLastOverviewCount_ = perfOverviewCount_;
        perfLastOverviewNs_ = perfOverviewNs_;
        perfLastAttachCount_ = perfAttachCount_;
        perfLastDetachCount_ = perfDetachCount_;
        perfLastSnapshotCount_ = perfSnapshotCount_;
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
        for (auto *pane : tab->panes) {
            pane->refreshHeader(flashOn_);
            pane->setVisualState(tab->panes.size() == 2,
                                 tab->panes.indexOf(pane) == tab->focused);
        }
        refreshTitleTabs();
    }
    void refreshAllTabs() {
        for (int i = 0; i < tabPages_.size(); ++i) refreshTab(i);
    }

    TabPage *addTab(SessionPane *pane) {
        auto *tab = new TabPage;
        tab->page = new QWidget(tabs_);
        tab->panes.append(pane);
        tab->pinned = sessionPinned(pane->host, pane->session);
        std::vector<bool> existing;
        for (auto *t : tabPages_) existing.push_back(t->pinned);
        int at = tab_prefs_logic::insertIndex(tab->pinned, existing);
        tabPages_.insert(at, tab);
        rebuildTabPage(tab);
        tabs_->insertTab(at, tab->page, pane->title);
        refreshTab(at);
        centerStack_->setCurrentWidget(tabs_);
        return tab;
    }

    // ---- tab pin + colour label (v0.22.0) ----
    static QString prefKey(const QString &host,
                           const QString &session) {
        return host + "|" + session;
    }
    bool sessionPinned(const QString &host,
                       const QString &session) const {
        return tabPrefs_.value(prefKey(host, session))
            .toObject()["pinned"]
            .toBool();
    }
    QString sessionLabelColor(const QString &host,
                              const QString &session) const {
        return QString::fromUtf8(tab_prefs_logic::normalizeColor(
                                     tabPrefs_
                                         .value(prefKey(host, session))
                                         .toObject()["color"]
                                         .toString()
                                         .toStdString())
                                     .c_str());
    }
    QString manualTitle(const QString &host,
                        const QString &session) const {
        return tabPrefs_.value(prefKey(host, session))
            .toObject()["title"]
            .toString();
    }
    // Display title for a session: manual override > agent
    // title > session id prefix (session_title_logic).
    QString displayTitle(const QString &host, const QString &session,
                         const QString &agentTitle) const {
        return QString::fromUtf8(
            session_title_logic::resolveTitle(
                manualTitle(host, session).toStdString(),
                agentTitle.toStdString(),
                session.left(8).toStdString())
                .c_str());
    }
    void setManualTitle(const QString &host, const QString &session,
                        const QString &manual) {
        QString value = QString::fromUtf8(
            session_title_logic::manualFromRenameInput(
                manual.toStdString())
                .c_str());
        updatePref(host, session, [value](QJsonObject &pref) {
            if (value.isEmpty())
                pref.remove("title");
            else
                pref["title"] = value;
        });
        if (SessionPane *pane = paneFor(host, session)) {
            pane->title =
                displayTitle(host, session, pane->agentTitle);
            pane->refreshHeader(flashOn_);
            if (!pane->attached) showPanePlaceholder(pane);
        }
        refreshTitleTabs();
        if (picker_) refreshPicker();
        saveLayout();
    }
    void saveTabPrefs() {
        QSettings settings;
        settings.setValue(
            "tabs/prefs",
            QString::fromUtf8(QJsonDocument(tabPrefs_).toJson(
                QJsonDocument::Compact)));
        if (!syncSettings(settings))
            showError("标签偏好保存失败，重启后可能丢失。");
    }
    void updatePref(const QString &host, const QString &session,
                    const std::function<void(QJsonObject &)> &fn) {
        QJsonObject pref =
            tabPrefs_.value(prefKey(host, session)).toObject();
        fn(pref);
        if (pref.isEmpty())
            tabPrefs_.remove(prefKey(host, session));
        else
            tabPrefs_[prefKey(host, session)] = pref;
        saveTabPrefs();
    }
    // Restore the pinned-prefix invariant after pin/unpin,
    // split moves or restore: stable partition, QTabWidget
    // order rebuilt to match, current tab preserved.
    void enforcePinOrder() {
        std::vector<bool> pinned;
        for (auto *t : tabPages_) pinned.push_back(t->pinned);
        auto order = tab_prefs_logic::pinOrder(pinned);
        bool sorted = true;
        for (int i = 0; i < int(order.size()); ++i)
            if (order[i] != i) sorted = false;
        if (sorted) return;
        TabPage *current = activeTab();
        QVector<TabPage *> reordered;
        for (int i : order) reordered.append(tabPages_[i]);
        tabPages_ = reordered;
        QSignalBlocker blocker(tabs_);
        while (tabs_->count() > 0) tabs_->removeTab(0);
        for (auto *t : tabPages_)
            tabs_->addTab(t->page,
                          t->panes.isEmpty() ? QString()
                                             : t->panes.first()->title);
        int at = tabPages_.indexOf(current);
        if (at >= 0) tabs_->setCurrentIndex(at);
        refreshTitleTabs();
    }
    void setSessionPinned(const QString &host,
                          const QString &session, bool pinned) {
        SessionPane *pane = paneFor(host, session);
        TabPage *tab = nullptr;
        if (pane) {
            int idx = tabIndexOfPane(pane);
            if (idx >= 0) tab = tabPages_[idx];
        }
        if (tab) {
            tab->pinned = pinned;
            for (auto *p : tab->panes)
                updatePref(p->host, p->session,
                           [pinned](QJsonObject &pref) {
                               if (pinned)
                                   pref["pinned"] = true;
                               else
                                   pref.remove("pinned");
                           });
        } else {
            updatePref(host, session, [pinned](QJsonObject &pref) {
                if (pinned)
                    pref["pinned"] = true;
                else
                    pref.remove("pinned");
            });
        }
        enforcePinOrder();
        refreshTitleTabs();
        if (picker_) refreshPicker();
        saveLayout();
    }
    void setSessionLabelColor(const QString &host,
                              const QString &session,
                              const QString &hex) {
        QString color = QString::fromUtf8(
            tab_prefs_logic::normalizeColor(hex.toStdString()).c_str());
        updatePref(host, session, [color](QJsonObject &pref) {
            if (color.isEmpty())
                pref.remove("color");
            else
                pref["color"] = color;
        });
        if (SessionPane *pane = paneFor(host, session))
            pane->labelColor = color;
        refreshTitleTabs();
        if (picker_) refreshPicker();
        saveLayout();
    }

    // Make `pane` the focused pane of its tab (activating the tab)
    // and sync current session + titlebar tab state.
    // Activation entry point (tab switch, picker, notification,
    // close-neighbor, split focus): lazy attach swaps here --
    // background panes detach to placeholders, the newly current
    // tab's panes attach and repaint from snapshot. markViewed
    // fires only from here / window activation, never from
    // background overview or attach.
    void focusPane(SessionPane *pane, bool grabFocus) {
        ++tabSwitchGen_; // cancel any pending deferred switch
        int index = tabIndexOfPane(pane);
        if (index < 0) return;
        create_log::write(QStringLiteral(
            "focusPane tab=%1 host=%2 session=%3")
                              .arg(index)
                              .arg(pane->host, pane->session.left(8)));
        TabPage *tab = tabPages_[index];
        tab->focused = int(tab->panes.indexOf(pane));
        const int fromIndex = tabs_->currentIndex();
        if (fromIndex != index) {
            switchingTabs_ = true;
            tabs_->setCurrentIndex(index);
            switchingTabs_ = false;
        }
        centerStack_->setCurrentWidget(tabs_);
        currentHost_ = pane->host;
        currentSession_ = pane->session;
        const QString recentKey = pane->host + "|" + pane->session;
        recentSessions_.removeAll(recentKey);
        recentSessions_.prepend(recentKey);
        // Scrollback roles first: the newly current tab is back
        // at the full user setting before attach/snapshot, the
        // rest drop to the background pool.
        rebalanceScrollback();
        // Startup restore (layoutRestored_ still false): panes
        // are placeholders already and the core is not up yet;
        // the first overview/connect attaches the active tab.
        if (layoutRestored_) {
            detachBackgroundPanes();
            attachVisiblePanes();
            if (perf_log::enabled() && fromIndex != index)
                perf_log::write(QStringLiteral(
                    "tab-switch from=%1 to=%2 panes=%3 "
                    "memEstBytes=%4")
                    .arg(fromIndex).arg(index)
                    .arg(tab->panes.size())
                    .arg(totalPaneMemoryBytes()));
        }
        refreshTab(index);
        // Visible panes may have resized while hidden: re-send
        // their viewports once layout settles.
        QPointer<SessionPane> focusGuard(pane);
        QTimer::singleShot(0, this, [this, index, focusGuard] {
            if (!focusGuard || index != tabs_->currentIndex() ||
                index < 0 || index >= tabPages_.size() ||
                tabIndexOfPane(focusGuard) != index)
                return;
            for (auto *p : tabPages_[index]->panes)
                if (p->attached)
                    sendCommand({{"cmd", "resize"}, {"host", p->host},
                                 {"session", p->session},
                                 {"cols", p->term->cols()},
                                 {"rows", p->term->rows()}});
        });
        if (grabFocus) pane->term->setFocus();
        markActiveTabViewed();
        saveLayout();
    }

    void onTabChanged(int index) {
        if (switchingTabs_ || index < 0 || index >= tabPages_.size())
            return;
        // Coalesce rapid Alt+1/2/3/4 switching (boss crash):
        // defer attach/detach churn one event-loop turn; only
        // the latest switch in a burst runs focusPane, earlier
        // ones are dropped by generation. The tab strip itself
        // already switched visually.
        const int gen = ++tabSwitchGen_;
        create_log::write(QStringLiteral("tabChanged tab=%1 gen=%2")
                              .arg(index)
                              .arg(gen));
        QTimer::singleShot(0, this, [this, index, gen] {
            if (gen != tabSwitchGen_ ||
                index != tabs_->currentIndex() || index < 0 ||
                index >= tabPages_.size())
                return;
            TabPage *tab = tabPages_[index];
            if (!tab->panes.isEmpty())
                focusPane(tab->panes.value(
                              qBound(0, tab->focused,
                                     int(tab->panes.size()) - 1)),
                          true);
        });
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

    // Picker / notification entry: open a tab for the
    // session, or focus its existing pane.
    void openChat(const ChatInfo &chat) {
        create_log::write(QStringLiteral(
            "openChat host=%1 session=%2 status=%3")
                              .arg(chat.host, chat.session.left(8),
                                   chat.status));
        if (SessionPane *pane = paneFor(chat.host, chat.session)) {
            pane->agentTitle = chat.title;
            pane->title =
                displayTitle(chat.host, chat.session, chat.title);
            pane->status = chat.status;
            // Activation attaches (lazy placeholder -> snapshot);
            // attaching before focusing would be refused as a
            // background pane.
            focusPane(pane, true);
            if (chat.status == "stopped")
                showToast("会话已停止，右键标签可恢复");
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
        pane->term->setSuppressBold(pane->isShell);
        pane->term->setPathContext(pane->host == "local", chat.cwd,
                                   chat.title, chat.runtime,
                                   chat.isShell());
        addTab(pane);
        focusPane(pane, true); // attaches, or stopped placeholder
        if (chat.status == "stopped")
            showToast("会话已停止，右键标签可恢复");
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
        pane->term->setSuppressBold(pane->isShell);
        pane->term->setPathContext(pane->host == "local", chat.cwd,
                                   chat.title, chat.runtime,
                                   chat.isShell());
        insertPaneIntoSplit(tab, pane, orientation);
        focusPane(pane, true); // visible split pane attaches
    }

    void insertPaneIntoSplit(TabPage *tab, SessionPane *pane,
                             Qt::Orientation orientation) {
        if (tab->panes.size() >= 2) {
            SessionPane *victim = tab->panes[1 - tab->focused];
            detachPane(victim);
            tab->panes.removeOne(victim);
            victim->deleteLater();
            showToast("已替换未聚焦分屏（原会话仍在运行，可从 + 选择器重开）");
        }
        tab->orientation = orientation;
        if (sessionPinned(pane->host, pane->session) &&
            !tab->pinned) {
            tab->pinned = true;
            for (auto *p : tab->panes)
                updatePref(p->host, p->session,
                           [](QJsonObject &pref) {
                               pref["pinned"] = true;
                           });
            enforcePinOrder();
        }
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
        // was inside the removed one (closing must not strand it,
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
                refreshTitleTabs();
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
        refreshTitleTabs();
        rebalanceScrollback();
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
            showToast("先打开一个会话，再分屏");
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
                QString label =
                    displayTitle(chat.host, chat.session, chat.title) +
                    (chat.isMissionMember()
                         ? "（Mission：" + chat.missionTitle + "）"
                         : "") +
                    (existing ? "（移入分屏）" : "") +
                    (chat.status == "stopped" ? "（已停止）" : "");
                addDeferredAction(
                    menu,
                    QIcon(tintedPixmap(chat.isShell() ? "terminal.svg"
                                                      : "bot.svg",
                                       statusColor(chat.status, chat.unread,
                                                   flashOn_))),
                    label, [this, chat, orientation] {
                        openInSplit(chat, orientation);
                    });
                any = true;
            }
        }
        if (!any) {
            QAction *none = menu.addAction("无其他会话（先在 + 选择器新建）");
            none->setEnabled(false);
        }
        QPoint pos = mapToGlobal(QPoint(qMax(0, width() - 260), 38));
        execMenu(menu, pos);
    }

    void onTabContextMenu(int index, const QPoint &global) {
        if (index < 0 || index >= tabPages_.size()) return;
        // No setCurrentIndex: right-clicking a background tab
        // must not switch to it (that cleared its unread).
        // Split actions act on the current tab, so only offer
        // them when the menu tab IS current (below).
        QMenu menu(this);
        TabPage *tab = tabPages_[index];
        SessionPane *pane = tab->panes.value(
            qBound(0, tab->focused, int(tab->panes.size()) - 1));
        const ChatInfo *found =
            pane ? findChat(pane->host, pane->session) : nullptr;
        if (found) {
            addSessionActions(menu, *found, false);
            menu.addSeparator();
        }
        if (index == tabs_->currentIndex()) {
            addDeferredAction(menu, "向右分屏…",
                           [this] { splitCurrentWithChooser(Qt::Horizontal); });
            addDeferredAction(menu, "向下分屏…",
                           [this] { splitCurrentWithChooser(Qt::Vertical); });
        }
        if (tab->panes.size() == 2)
            addDeferredAction(menu, "取消分屏（保留聚焦分屏）",
                           [this, index] { unsplitTab(index); });
        menu.addSeparator();
        addDeferredAction(menu, "关闭标签 (Alt+F)",
                       [this, index] { closeTab(index); });
        if (tabPages_.size() > 1)
            addDeferredAction(menu, "关闭其他标签", [this, index] {
                for (int i = int(tabPages_.size()) - 1; i >= 0; --i)
                    if (i != index) closeTab(i);
            });
        execMenu(menu, global);
    }

    // Overview is authoritative for a host: update its panes'
    // title/status, attach resumed/unattached current-tab ones,
    // keep background ones as placeholders, and prune
    // panes whose session no longer exists (archived elsewhere, or
    // a restored tab for a deleted session).
    void syncPanesWithOverview(
            const QString &host, const QVector<ChatInfo> &chats,
            const overview_diff::ChatsDiff &diff) {
        QVector<SessionPane *> mine;
        for (auto *tab : tabPages_)
            for (auto *pane : tab->panes)
                if (pane->host == host) mine.append(pane);
        // Tabs whose panes were actually touched (header/style
        // refresh at the end); a prune shifts indices, so it
        // falls back to refreshing every tab.
        QVector<SessionPane *> touched;
        bool pruned = false;
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        for (auto *pane : mine) {
            const ChatInfo *chat = nullptr;
            for (const auto &c : chats)
                if (c.session == pane->session) { chat = &c; break; }
            if (!chat) {
                // Restart retarget: a stale overview may not know
                // the new session id yet; keep the pane briefly.
                qint64 guard = pruneGuard_.value(
                    host + "|" + pane->session, 0);
                if (guard > QDateTime::currentMSecsSinceEpoch())
                    continue;
                pruneGuard_.remove(host + "|" + pane->session);
                closePane(pane);
                pruned = true;
                continue;
            }
            // Incremental skip (v0.20.0): session unchanged since
            // the last overview and the pane needs nothing --
            // no title/status/unread rewrite, no path-context
            // reset, no header/style churn. The exceptions keep
            // the old tick-driven behaviours exact: attach retry
            // for a lost attach (current tab, unattached or
            // snapshot stale >5s), stopped panes dropping their
            // attached flag, and unread-while-viewed markViewed.
            const bool needsAttachRetry =
                chat->status != "stopped" && paneInCurrentTab(pane) &&
                (!pane->attached ||
                 (!pane->snapshotSeen && now - pane->attachSentAt > 5000));
            if (!diff.touches(pane->session) && !needsAttachRetry &&
                !(chat->status == "stopped" && pane->attached) &&
                !(chat->unread && isPaneViewed(pane)))
                continue;
            touched.append(pane);
            pane->agentTitle = chat->title;
            pane->title = displayTitle(pane->host, pane->session,
                                       chat->title);
            pane->status = chat->status;
            // Sticky unread: overview refresh (incl. the one after
            // background attach) never clears it; only viewing does.
            pane->unread = unread_logic::merge(pane->unread,
                                               chat->unread,
                                               isPaneViewed(pane));
            if (chat->unread) markPaneViewed(pane, true);
            pane->isShell = chat->isShell();
            pane->term->setSuppressBold(pane->isShell);
            pane->term->setPathContext(pane->host == "local", chat->cwd,
                                       chat->title, chat->runtime,
                                       chat->isShell());
            // Attached-but-no-snapshot means the attach was lost
            // (sent before the local pipe connected) or the
            // snapshot failed: retry throttled instead of leaving
            // a blank pane forever. Current tab only (lazy
            // attach): background panes keep title/status/unread
            // from this overview and stay placeholders.
            if (chat->status != "stopped" && paneInCurrentTab(pane) &&
                (!pane->attached ||
                 (!pane->snapshotSeen &&
                  QDateTime::currentMSecsSinceEpoch() -
                          pane->attachSentAt > 5000)))
                attachPane(pane);
            if (chat->status == "stopped") pane->attached = false;
            if (!pane->attached) showPanePlaceholder(pane);
        }
        if (pruned) {
            refreshAllTabs();
        } else {
            QSet<int> dirtyTabs;
            for (auto *pane : touched) {
                const int index = tabIndexOfPane(pane);
                if (index >= 0) dirtyTabs.insert(index);
            }
            for (int index : dirtyTabs) refreshTab(index);
        }
    }

    QString tabsLayoutJson() {
        QJsonArray tabs;
        for (auto *tab : tabPages_) {
            QJsonArray panes;
            for (auto *pane : tab->panes)
                panes.append(QJsonObject{{"host", pane->host},
                                         {"session", pane->session},
                                         {"title", pane->title},
                                         {"color", pane->labelColor}});
            QJsonObject entry{{"vertical",
                               tab->orientation == Qt::Vertical},
                              {"focused", tab->focused},
                              {"pinned", tab->pinned},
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
        if (!QSettings().value("window/restoreTabs", true).toBool())
            return;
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
                pane->showPlaceholder(lazyPlaceholderNote());
                if (!tab) {
                    tab = addTab(pane);
                } else {
                    tab->panes.append(pane);
                }
            }
            if (!tab) continue;
            // Layout carries pin/colour as a fallback; prefs
            // (tabs/prefs) win when present.
            QJsonArray layoutTabs = root["tabs"].toArray();
            QJsonObject entry = i < layoutTabs.size()
                                    ? layoutTabs.at(i).toObject()
                                    : QJsonObject();
            if (entry["pinned"].toBool() && !tab->pinned) {
                tab->pinned = true;
                for (auto *pane : tab->panes)
                    if (!sessionPinned(pane->host, pane->session))
                        updatePref(pane->host, pane->session,
                                   [](QJsonObject &pref) {
                                       pref["pinned"] = true;
                                   });
            }
            tab->orientation = clean[i].vertical ? Qt::Vertical
                                                 : Qt::Horizontal;
            tab->focused = clean[i].focused;
            rebuildTabPage(tab, wantedSizes.value(i));
        }
        if (tabPages_.isEmpty()) return;
        enforcePinOrder();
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

    // ---- session actions (fork/restart/stop/restore) ----
    // Availability from session_actions_logic (protocol facts);
    // destructive stop always confirms, restart confirms while
    // work is in flight.
    session_actions_logic::Actions actionsFor(const ChatInfo &chat) {
        session_actions_logic::SessionFacts facts;
        facts.kind = chat.kind.toStdString();
        facts.status = chat.status.toStdString();
        facts.archived = chat.archived;
        facts.missionMember = chat.isMissionMember();
        facts.hasTab = !chat.tab.isEmpty();
        facts.localHost = chat.host == "local";
        facts.forkable = chat.forkable;
        return session_actions_logic::availableActions(facts);
    }
    void forkSession(const ChatInfo &chat) {
        if (!ensureConnected(chat.host)) return;
        sendCommand({{"cmd", "forkSession"}, {"host", chat.host},
                     {"session", chat.session},
                     {"cols", newSessionCols()},
                     {"rows", newSessionRows()}});
        showToast("正在派生「" + chat.title + "」…");
    }
    void restartSession(const ChatInfo &chat) {
        if (!ensureConnected(chat.host)) return;
        if (actionsFor(chat).confirmRestart &&
            framelessMessage(
                this, "重启会话",
                "重启「" + chat.title +
                    "」？当前运行将被终止，之后以新进程继续该会话。",
                {"重启", "取消"}) != 0)
            return;
        pendingRestartHost_ = chat.host;
        pendingRestartSession_ = chat.session;
        sendCommand({{"cmd", "restartSession"}, {"host", chat.host},
                     {"session", chat.session},
                     {"cols", newSessionCols()},
                     {"rows", newSessionRows()}});
    }
    void stopSession(const ChatInfo &chat) {
        if (!ensureConnected(chat.host)) return;
        QString text = "停止「" + chat.title +
                       "」？当前运行将被终止；会话保留，可之后恢复。";
        if (chat.isMissionMember())
            text += "\n这是 Mission「" + chat.missionTitle +
                    "」的成员，停止可能影响该 Mission。";
        if (framelessMessage(this, "停止会话", text,
                             {"停止", "取消"}) != 0)
            return;
        sendCommand({{"cmd", "stopSession"}, {"host", chat.host},
                     {"session", chat.session}});
    }
    void restoreArchived(const ChatInfo &chat) {
        if (!ensureConnected(chat.host)) return;
        pendingOpenHost_ = chat.host;
        pendingOpenSession_ = chat.session;
        sendCommand({{"cmd", "unarchiveSession"}, {"host", chat.host},
                     {"session", chat.session}});
        showToast("正在恢复「" + chat.title + "」…");
    }
    // Shared action block for picker + tab context menus.
    // `openActions` adds 打开/分屏 (picker); tab menu has its own
    // split/close block instead.
    void addSessionActions(QMenu &menu, const ChatInfo &chat,
                           bool openActions) {
        auto actions = actionsFor(chat);
        if (chat.archived) {
            if (actions.restoreArchived)
                addDeferredAction(menu, runnerIcon("play.svg"),
                               "恢复归档并打开",
                               [this, chat] {
                                   closePicker(false);
                                   restoreArchived(chat);
                               });
            else {
                QAction *none = menu.addAction(
                    "远程节点不支持恢复归档");
                none->setEnabled(false);
            }
            return;
        }
        if (openActions) {
            addDeferredAction(menu, "打开", [this, chat] {
                closePicker(false);
                openChat(chat);
            });
            addDeferredAction(menu, runnerIcon("split-right.svg"),
                           "在右侧分屏打开", [this, chat] {
                               closePicker(false);
                               openInSplit(chat, Qt::Horizontal);
                           });
            addDeferredAction(menu, runnerIcon("split-down.svg"),
                           "在下方分屏打开", [this, chat] {
                               closePicker(false);
                               openInSplit(chat, Qt::Vertical);
                           });
            menu.addSeparator();
        }
        if (actions.resume)
            addDeferredAction(menu, runnerIcon("play.svg"), "恢复会话",
                           [this, chat] {
                closePicker(false);
                if (!ensureConnected(chat.host)) return;
                if (SessionPane *pane =
                        paneFor(chat.host, chat.session)) {
                    pane->status = "starting";
                    pane->clearPlaceholder();
                    refreshSessionUi();
                }
                sendCommand({{"cmd", "resumeSession"},
                             {"host", chat.host},
                             {"session", chat.session},
                             {"cols", newSessionCols()},
                             {"rows", newSessionRows()}});
            });
        if (actions.fork)
            addDeferredAction(menu, "Fork（派生新会话）",
                           [this, chat] {
                               closePicker(false);
                               forkSession(chat);
                           });
        if (actions.restart)
            addDeferredAction(menu, runnerIcon("refresh-cw.svg"),
                           "重启会话…", [this, chat] {
                               closePicker(false);
                               restartSession(chat);
                           });
        if (actions.stop)
            addDeferredAction(menu, "停止会话…", [this, chat] {
                closePicker(false);
                stopSession(chat);
            });
        {
            bool pinned = sessionPinned(chat.host, chat.session);
            addDeferredAction(menu, pinned ? "取消固定标签" : "固定标签",
                           [this, chat, pinned] {
                               setSessionPinned(chat.host,
                                                chat.session, !pinned);
                           });
            QMenu *colorMenu = menu.addMenu("颜色标签");
            QString current =
                sessionLabelColor(chat.host, chat.session);
            for (const auto &c : tab_prefs_logic::labelColors()) {
                QString hex = QString::fromUtf8(c.first.c_str());
                QPixmap swatch(12, 12);
                swatch.fill(QColor(hex));
                QAction *act = addDeferredAction(*colorMenu,
                    QIcon(swatch), QString::fromUtf8(c.second.c_str()),
                    [this, chat, hex] {
                        setSessionLabelColor(chat.host, chat.session,
                                             hex);
                    });
                act->setCheckable(true);
                act->setChecked(current == hex);
            }
            colorMenu->addSeparator();
            QAction *clear = addDeferredAction(*colorMenu,
                "清除颜色", [this, chat] {
                    setSessionLabelColor(chat.host, chat.session,
                                         QString());
                });
            clear->setEnabled(!current.isEmpty());
            menu.addSeparator();
        }
        if (actions.rename) {
            // Manual rename = local override (v0.23.0): sticks
            // over agent title updates, persisted per session;
            // clearing it returns to following the agent title.
            // Not sent to the host (that would overwrite the
            // agent title and make clearing meaningless).
            addDeferredAction(menu, runnerIcon("pencil.svg"), "重命名…",
                           [this, chat] {
                bool ok = false;
                QString name = framelessInput(
                    this, "重命名",
                    "新名称（留空恢复跟随会话标题）：",
                    displayTitle(chat.host, chat.session, chat.title),
                    &ok);
                if (ok)
                    setManualTitle(chat.host, chat.session, name);
            });
            if (!manualTitle(chat.host, chat.session).isEmpty())
                addDeferredAction(menu, "恢复跟随会话标题", [this, chat] {
                    setManualTitle(chat.host, chat.session, QString());
                });
        }
        if (actions.archive)
            addDeferredAction(menu, "删除（归档）…", [this, chat] {
                if (framelessMessage(this, "删除",
                        "归档「" + chat.title + "」？",
                        {"归档", "取消"}) == 0 && ensureConnected(chat.host))
                    sendCommand({{"cmd", "deleteChat"},
                                 {"host", chat.host},
                                 {"tab", chat.tab},
                                 {"session", chat.session}});
            });
    }

    void showSessionContextMenu(const ChatInfo &chat,
                                const QPoint &global) {
        QMenu menu(this);
        addSessionActions(menu, chat, true);
        execMenu(menu, global);
    }
};

static void eventCallback(const char *json, void *ctx) {
    auto *window = static_cast<MainWindow *>(ctx);
    QJsonObject ev = QJsonDocument::fromJson(QByteArray(json)).object();
    QMetaObject::invokeMethod(window, [window, ev] { window->onEvent(ev); },
                              Qt::QueuedConnection);
}

int main(int argc, char *argv[]) {
    QElapsedTimer startupTimer;
    startupTimer.start();
    QApplication app(argc, argv);
    // Fusion base: the Windows native style ignores QSS subcontrol
    // heights and paints combo/spin button strips over the frame
    // border; Fusion honours the explicit inset geometry in
    // kLightStyle identically on every platform.
    if (QStyle *fusion = QStyleFactory::create("Fusion"))
        app.setStyle(fusion);
    QApplication::setApplicationName("RunnerQt");
    QApplication::setOrganizationName("syrr");
    // Minidump + create.log crash line (v0.23.7): a create-flow
    // crash must leave evidence, not just a vanished window.
    create_log::installCrashHandler();
    create_log::write(QStringLiteral("startup pid=%1")
                          .arg(QCoreApplication::applicationPid()));
    perf_log::init(); // env RUNNER_QT_PERF / perf/enabled, default off
    if (perf_log::enabled())
        perf_log::write(QStringLiteral("startup begin pid=%1 ms=%2")
                            .arg(QCoreApplication::applicationPid())
                            .arg(startupTimer.elapsed()));
    // Single instance (v0.20.0): a second launch wakes the
    // existing window and exits before building anything (no
    // duplicate enrollment / session fight). The update-restart
    // launch (--rq-restarted, applyUpdate) instead waits for the
    // old process to release the pipe, then takes over; if it
    // never does, proceed unguarded rather than lose the update.
    // Any other failure to wake/listen also proceeds unguarded:
    // the guard is a convenience, never a startup blocker.
    SingleInstance singleInstance(SingleInstance::defaultName());
    const bool restarted =
        app.arguments().contains(QStringLiteral("--rq-restarted"));
    // Toast activation argument (percent-encoded host<US>session).
    QString launchPayload;
    for (const QString &arg : app.arguments().mid(1))
        if (arg.contains(QStringLiteral("%1F"), Qt::CaseInsensitive))
            launchPayload = arg;
    if (restarted) {
        for (int i = 0; i < 50 && !singleInstance.isPrimary(); ++i) {
            if (singleInstance.listen() ==
                SingleInstance::ListenResult::Primary)
                break;
            QThread::msleep(100);
        }
    } else if (singleInstance.tryWakeExisting(400, false, launchPayload)) {
        return 0;
    } else {
        const auto result = singleInstance.listen();
        if (result == SingleInstance::ListenResult::AlreadyPrimary) {
            // A primary owns the mutex but its wake pipe did
            // not answer (still starting, or transport hiccup):
            // retry the wake, then exit either way -- a second
            // window/enrollment is worse than a missed focus.
            singleInstance.tryWakeExisting(2000, true, launchPayload);
            return 0;
        }
        if (result == SingleInstance::ListenResult::Failed &&
            singleInstance.tryWakeExisting(400, false, launchPayload)) {
            // Lost the listen race against a simultaneous
            // launch: wake the winner instead of duplicating it.
            return 0;
        }
        if (!singleInstance.isPrimary()) {
            // Nobody answered and the name is taken: a crashed
            // instance's stale socket. Clear it and take over;
            // if even that fails, proceed unguarded.
            singleInstance.listen(true);
        }
    }
    if (perf_log::enabled())
        perf_log::write(QStringLiteral(
            "startup singleInstance pid=%1 primary=%2 ms=%3")
            .arg(QCoreApplication::applicationPid())
            .arg(singleInstance.isPrimary() ? 1 : 0)
            .arg(startupTimer.elapsed()));
    app.setWindowIcon(runnerIcon("app-icon.png"));
    app.setStyleSheet(kLightStyle); // refined by window.applyTheme()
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
    QObject::connect(&singleInstance, &SingleInstance::wakeRequested,
                     &window, [&window](const QString &payload) {
                         window.handleLaunchPayload(payload);
                     });
    if (!launchPayload.isEmpty())
        QTimer::singleShot(0, &window, [&window, launchPayload] {
            window.handleLaunchPayload(launchPayload);
        });
    if (perf_log::enabled())
        perf_log::write(QStringLiteral(
            "startup windowCtorMs=%1 primary=%2 restarted=%3 pid=%4")
            .arg(startupTimer.elapsed())
            .arg(singleInstance.isPrimary() ? 1 : 0)
            .arg(restarted ? 1 : 0)
            .arg(QCoreApplication::applicationPid()));
    QFont termFont(settings.value("font/termFamily", "Cascadia Mono").toString(),
                   settings.value("font/termSize", 11).toInt());
    window.applyTerminalFont(termFont);
    window.applyTheme();
#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
    QObject::connect(
        QApplication::styleHints(),
        &QStyleHints::colorSchemeChanged, &window,
        [&window](Qt::ColorScheme) { window.applyTheme(); });
#endif
    // Enrollment gate: core emits enrollment/none or nodes; main
    // window shows only once enrolled (dialog first otherwise).
    rq_init(eventCallback, &window);
    QTimer::singleShot(1500, &window, [&window] {
        if (!window.enrolledKnown_ && !window.isVisible())
            window.show(); // never trap user on a silent core
    });
    return app.exec();
}
