// Regression: titlebar + -> local node + -> cmd crashed.
// showNewPopup parented its stack QMenu to the picker frame
// (WA_DeleteOnClose); the action handler closed the picker,
// deleting the menu and its actions while menu.exec() was
// still on the stack. Fix: menu parented to the main window
// and the create action deferred past exec() unwinding.
#include <QAction>
#include <QApplication>
#include <QFile>
#include <QFrame>
#include <QMenu>
#include <QTimer>
#include <cstdio>

static int failures = 0;
#define CHECK(cond)                                                     \
    do {                                                                \
        if (!(cond)) {                                                  \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);  \
            ++failures;                                                 \
        }                                                               \
    } while (0)

int main(int argc, char **argv) {
    QApplication app(argc, argv);

    // Source guard: the new-session menu must not be parented
    // to the picker again.
    QFile src(QStringLiteral(RQ_SOURCE_DIR) + "/app/main.cpp");
    CHECK(src.open(QIODevice::ReadOnly));
    const QString code = QString::fromUtf8(src.readAll());
    const int fn = code.indexOf("void showNewPopup");
    CHECK(fn >= 0);
    const QString body = code.mid(fn, 4000);
    CHECK(body.contains("QMenu menu(this);"));
    CHECK(!body.contains("QMenu menu(picker_"));
    CHECK(body.contains("QTimer::singleShot(0, this, [this, fn]"));

    // Lifetime simulation of the fixed pattern: picker frame
    // (WA_DeleteOnClose) closed from a deferred menu action;
    // menu parented to the main window survives exec().
    QFrame main;
    main.show();
    auto *picker = new QFrame(&main);
    picker->setAttribute(Qt::WA_DeleteOnClose);
    picker->show();
    bool created = false;
    bool pickerGone = false;
    QObject::connect(picker, &QObject::destroyed,
                     [&] { pickerGone = true; });
    {
        QMenu menu(&main);
        QAction *cmd = menu.addAction("cmd");
        QObject::connect(cmd, &QAction::triggered, &main, [&] {
            QTimer::singleShot(0, &main, [&] {
                picker->close();
                created = true;
            });
        });
        // popup(), not exec(): exec() can block indefinitely
        // under Windows offscreen; the lifetime pattern under
        // test does not need the modal loop.
        menu.popup(QPoint(0, 0));
        cmd->trigger();
        menu.close();
    } // menu destroyed normally, no double-free
    for (int i = 0; i < 20 && !created; ++i)
        QApplication::processEvents(QEventLoop::AllEvents, 10);
    CHECK(created);
    CHECK(pickerGone);

    if (failures == 0)
        std::printf("new_popup_lifetime_test: all checks passed\n");
    return failures == 0 ? 0 : 1;
}
