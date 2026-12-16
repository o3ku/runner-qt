// Runner Qt client prototype: left nodes+chats, center terminal,
// right session info. Rust core speaks the companion protocol;
// this UI only exchanges JSON with it.
#include <QApplication>
#include <QDesktopServices>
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
#include <QToolBar>
#include <QTreeWidget>
#include <QUrl>
#include <QVBoxLayout>

#include "runner_qt_core.h"
#include "terminal.h"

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
        auto *splitter = new QSplitter(Qt::Horizontal, this);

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

        splitter->setStretchFactor(0, 0);
        splitter->setStretchFactor(1, 1);
        splitter->setStretchFactor(2, 0);
        splitter->setSizes({300, 780, 260});
        setCentralWidget(splitter);
        resize(1340, 840);

        auto *toolbar = addToolBar("main");
        toolbar->setMovable(false);
        auto *newChat = toolbar->addAction("新建 Chat");
        connect(newChat, &QAction::triggered, this, [this] { createChat(QString()); });
        auto *refresh = toolbar->addAction("刷新节点");
        connect(refresh, &QAction::triggered, this, [] {
            sendCommand({{"cmd", "refreshNodes"}});
        });
        auto *enroll = toolbar->addAction("注册本机");
        connect(enroll, &QAction::triggered, this, [] {
            sendCommand({{"cmd", "enroll"}});
        });

        statusBar()->showMessage(QString("core %1").arg(rq_core_version()));

        auto *flash = new QTimer(this);
        connect(flash, &QTimer::timeout, this, [this] {
            flashOn_ = !flashOn_;
            refreshTreeColors();
        });
        flash->start(600);
    }

    void onEvent(const QJsonObject &ev) {
        QString type = ev["event"].toString();
        QString host = ev["host"].toString();
        if (type == "enrollment") {
            QString state = ev["state"].toString();
            if (state == "none") {
                statusBar()->showMessage("尚未注册：点工具栏「注册本机」");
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
    QTreeWidget *tree_;
    TerminalWidget *terminal_;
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
    MainWindow window;
    window.show();
    rq_init(eventCallback, &window);
    return app.exec();
}
