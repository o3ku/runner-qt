// Runner Qt client: three-pane layout (nodes+chats | terminal | side panel),
// mirroring the original client's left/center/right arrangement.
// Left lists every node with its chats (accordion, like the iOS client,
// but with create/delete/rename). Crew/mission UI is out of scope for now.
#include <QApplication>
#include <QLabel>
#include <QMainWindow>
#include <QSplitter>
#include <QStatusBar>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <QWidget>

#include "runner_qt_core.h"

static QWidget *placeholder(const QString &text) {
    auto *label = new QLabel(text);
    label->setAlignment(Qt::AlignCenter);
    label->setStyleSheet("color: #888;");
    auto *box = new QWidget;
    auto *layout = new QVBoxLayout(box);
    layout->addWidget(label);
    return box;
}

int main(int argc, char *argv[]) {
    QApplication app(argc, argv);
    QApplication::setApplicationName("RunnerQt");
    QApplication::setOrganizationName("syrr");

    QMainWindow window;
    window.setWindowTitle("Runner (Qt)");

    auto *splitter = new QSplitter(Qt::Horizontal, &window);

    // Left: all nodes and their chats.
    auto *tree = new QTreeWidget(splitter);
    tree->setHeaderHidden(true);
    tree->setRootIsDecorated(true);
    auto *node = new QTreeWidgetItem(tree, {"This computer"});
    new QTreeWidgetItem(node, {"(no chats yet — connect a node)"});
    node->setExpanded(true);

    // Center: terminal.
    QWidget *terminal = placeholder("Terminal");
    splitter->addWidget(terminal);

    // Right: side panel (session info / files, later).
    splitter->addWidget(placeholder("Side panel"));

    splitter->setStretchFactor(0, 0);
    splitter->setStretchFactor(1, 1);
    splitter->setStretchFactor(2, 0);
    splitter->setSizes({280, 760, 280});

    window.setCentralWidget(splitter);
    window.resize(1320, 820);
    window.statusBar()->showMessage(
        QString("core %1 · abi %2")
            .arg(rq_core_version())
            .arg(rq_abi_version()));
    window.show();
    return app.exec();
}
