// Regression: titlebar + -> node + -> cmd/PowerShell/agent
// crashed on every node, twice. v0.23.6 parented the menu to
// the main window and deferred the create with singleShot(0),
// but menu.exec()'s nested event loop PUMPS that timer (and
// the picker's WA_DeleteOnClose deferred delete) before exec()
// returns -- while the picker list's clicked() emission is
// still on the stack below. The picker/list were destroyed
// under their own signal: use-after-free (reproduced offscreen
// 2026-12-22: picker destroyed before exec returned, then
// touching the list segfaulted).
//
// Fix (v0.23.7): menu actions only record the chosen work
// (addDeferredAction); execMenu runs it after exec() returns,
// via singleShot so the opening signal stack has unwound.
// Menu-opening signals (picker clicked/context, tab-bar mouse)
// also defer opening the menu. All menus go through execMenu:
// new-session popup, session context, tab context, split
// chooser. Plus create.log step logging + minidump handler
// (create_log.h) so any future crash leaves evidence.
//
// The widget simulation runs only with RQ_MENU_SIM=1 (menu
// exec hangs under Windows offscreen in CI); source guards +
// create_log rotation run everywhere.
#include <QApplication>
#include <QDir>
#include <QFile>
#include <QFrame>
#include <QListView>
#include <QMenu>
#include <QStandardItemModel>
#include <QTemporaryDir>
#include <QTimer>
#include <cstdio>
#include <fstream>
#include <functional>
#include <sstream>
#include <string>

#include "create_log.h"

#ifdef RQ_HAVE_OFFSCREEN_PLUGIN
#include <QtPlugin>
Q_IMPORT_PLUGIN(QOffscreenIntegrationPlugin)
#endif

static int failures = 0;
#define CHECK(cond)                                                     \
    do {                                                                \
        if (!(cond)) {                                                  \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);  \
            ++failures;                                                 \
        }                                                               \
    } while (0)

static std::string readFile(const std::string &path) {
    std::ifstream in(path);
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

int main(int argc, char **argv) {
    QApplication app(argc, argv);
    QApplication::setOrganizationName("syrr-test");
    QApplication::setApplicationName("RunnerQtTest");

    std::string code;
    for (const char *f : {"/app/main.cpp", "/app/main_window.h", "/app/settings.cpp",
        "/app/picker.cpp", "/app/palette.cpp", "/app/tabs.cpp"})
        code += readFile(std::string(RQ_SOURCE_DIR) + f);
    CHECK(!code.empty());

    // Only execMenu may call menu.exec().
    size_t execCount = 0, pos = 0;
    while ((pos = code.find("\n    menu.exec(", pos)) != std::string::npos) {
        ++execCount;
        ++pos;
    }
    CHECK(execCount == 1);
    CHECK(code.find("void MainWindow::execMenu(QMenu &menu") != std::string::npos);
    CHECK(code.find("menuChosen_ = fn") != std::string::npos);

    // New-session popup: record-only actions + execMenu, and no
    // singleShot-deferred create inside the action handler.
    const auto fn = code.find("void MainWindow::showNewPopup");
    CHECK(fn != std::string::npos);
    const std::string popup = code.substr(fn, 4500);
    CHECK(popup.find("QMenu menu(this);") != std::string::npos);
    CHECK(popup.find("addDeferredAction(") != std::string::npos);
    CHECK(popup.find("execMenu(menu,") != std::string::npos);
    CHECK(popup.find("QTimer::singleShot(0, this, [this, fn]") ==
          std::string::npos);

    // Every other menu is deferred too.
    const auto sa = code.find("void MainWindow::addSessionActions");
    const auto sc = code.find("void MainWindow::showSessionContextMenu");
    CHECK(sa != std::string::npos && sc != std::string::npos);
    const std::string sessionActions = code.substr(sa, sc - sa);
    CHECK(sessionActions.find("menu.addAction(\"") ==
          std::string::npos);
    CHECK(code.find("execMenu(menu, global)") != std::string::npos);
    // Split chooser reuses the + picker (no menu of its own).
    CHECK(code.find("showPicker(true, orientation)") !=
          std::string::npos);

    // Create-flow diagnostics wired: handler installed, steps
    // logged from picker through result/open/attach.
    CHECK(code.find("create_log::installCrashHandler()") !=
          std::string::npos);
    for (const char *step :
         {"picker activate", "new popup chosen", "createTerminal",
          "send createShell", "send createChat", "result %1",
          "pendingOpen", "openChat", "attachPane"})
        CHECK(code.find(step) != std::string::npos);

    // Agent enable toggle crash (v0.23.12): refresh function is
    // shared-owned (not a dangling block-local reference) and the
    // table rebuild is deferred out of the checkbox's toggled()
    // signal (rebuilding synchronously deleted the checkbox).
    CHECK(code.find("make_shared<std::function<void()>>()") !=
          std::string::npos);
    CHECK(code.find("[runtime, &refreshDetected]") == std::string::npos);
    CHECK(code.find("agent toggle runtime=%1") != std::string::npos);

    // Rapid tab-switch coalescing (Alt+1/2/3/4 crash): deferred
    // focusPane guarded by generation + current index.
    CHECK(code.find("tabSwitchGen_") != std::string::npos);
    CHECK(code.find("gen != tabSwitchGen_") != std::string::npos);
    CHECK(code.find("tabChanged tab=%1") != std::string::npos);

    // Shell bold suppression wired: paint fontKind + box weight
    // honour suppressBold_, panes set it from isShell.
    CHECK(code.find("setSuppressBold(pane->isShell)") !=
          std::string::npos);
    {
        const std::string term =
            readFile(std::string(RQ_SOURCE_DIR) + "/app/terminal.cpp");
        CHECK(term.find("!suppressBold_ &&") != std::string::npos);
    }

    // create_log capped append + rotation (QtCore only).
    {
        QTemporaryDir tmp;
        CHECK(tmp.isValid());
        const QString path = tmp.path() + "/create.log";
        CHECK(create_log::appendCapped(path, "step one", 64));
        for (int i = 0; i < 20; ++i)
            create_log::appendCapped(
                path, QStringLiteral("step filler %1").arg(i), 64);
        CHECK(QFile::exists(path));
        CHECK(QFile::exists(path + ".1")); // rotated at cap
        QFile f(path);
        CHECK(f.open(QIODevice::ReadOnly));
        CHECK(QString::fromUtf8(f.readAll()).contains("step filler"));
    }

    // Widget simulation of the FIXED pattern (opt-in; see header).
    if (qEnvironmentVariableIsSet("RQ_MENU_SIM")) {
        QFrame main;
        main.resize(400, 300);
        main.show();
        auto *picker = new QFrame(&main);
        picker->setAttribute(Qt::WA_DeleteOnClose);
        auto *model = new QStandardItemModel(picker);
        model->appendRow(new QStandardItem("node"));
        auto *list = new QListView(picker);
        list->setModel(model);
        picker->show();
        bool pickerGone = false, created = false;
        bool aliveDuringExec = false, createdAfterExec = false;
        QObject::connect(picker, &QObject::destroyed,
                         [&] { pickerGone = true; });
        std::function<void()> chosen;
        QObject::connect(
            list, &QListView::clicked, &main,
            [&](const QModelIndex &) {
                // Defer opening the menu past clicked().
                QTimer::singleShot(0, &main, [&] {
                    QMenu menu(&main);
                    QAction *cmd = menu.addAction("cmd");
                    QObject::connect(cmd, &QAction::triggered, &main,
                                     [&] {
                                         chosen = [&] {
                                             picker->close();
                                             created = true;
                                         };
                                     });
                    QTimer::singleShot(0, &menu, [cmd] {
                        cmd->trigger();
                    });
                    QTimer::singleShot(50, &menu, &QMenu::close);
                    chosen = nullptr;
                    menu.exec(QPoint(0, 0));
                    // The v0.23.6 pattern had already destroyed
                    // the picker by this point.
                    aliveDuringExec = !pickerGone && !created;
                    createdAfterExec = !created;
                    if (chosen)
                        QTimer::singleShot(0, &main,
                                           [chosen] { chosen(); });
                });
            });
        QTimer::singleShot(0, &main, [&] {
            emit list->clicked(model->index(0, 0));
        });
        for (int i = 0; i < 100 && !created; ++i)
            QApplication::processEvents(QEventLoop::AllEvents, 10);
        CHECK(aliveDuringExec);
        CHECK(createdAfterExec);
        CHECK(created);
        for (int i = 0; i < 100 && !pickerGone; ++i)
            QApplication::processEvents(QEventLoop::AllEvents, 10);
        CHECK(pickerGone);
    }

    if (failures == 0)
        std::printf("new_popup_lifetime_test: all checks passed\n");
    return failures == 0 ? 0 : 1;
}
