// Integration test (batch B item 5): path Ctrl+click (remote ->
// copy, honest), clipboard file paste and drag-drop inserting
// shell-quoted paths, bracketed paste respected.
#include <QApplication>
#include <QClipboard>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QKeyEvent>
#include <QMimeData>
#include <QMouseEvent>
#include <QtPlugin>
#if defined(RQ_HAVE_OFFSCREEN_PLUGIN) && defined(_WIN32)
Q_IMPORT_PLUGIN(QOffscreenIntegrationPlugin)
#endif
#include <cstdio>
#include "terminal.h"

static int failures = 0;
#define CHECK(cond)                                                     \
    do {                                                                \
        if (!(cond)) {                                                  \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++failures;                                                 \
        }                                                               \
    } while (0)

int main(int argc, char **argv) {
    QApplication app(argc, argv);
    TerminalWidget term;
    term.resize(900, 500);
    term.show();
    QApplication::processEvents();
    QByteArray sent;
    QObject::connect(&term, &TerminalWidget::inputBytes,
                     [&](const QByteArray &d) { sent += d; });

    // Remote pane: Ctrl+click a Unix path copies it (no guessing).
    term.setPathContext(false, QStringLiteral("/home/u/proj"),
                        QStringLiteral("pi"), QStringLiteral("pi"), false);
    term.feed("see /home/u/proj/src/main.rs:42 end\r\n");
    QApplication::processEvents();
    QGuiApplication::clipboard()->clear();
    QPoint pos(6 * term.cellWidthPx(), term.cellHeightPx() / 2);
    QMouseEvent click(QEvent::MouseButtonPress, pos,
                      term.mapToGlobal(pos), Qt::LeftButton,
                      Qt::LeftButton, Qt::ControlModifier);
    QApplication::sendEvent(&term, &click);
    CHECK(QGuiApplication::clipboard()->text() ==
          QStringLiteral("/home/u/proj/src/main.rs"));

    // Clipboard files -> quoted paths (PowerShell session).
    term.setPathContext(true, QStringLiteral("C:\\work"),
                        QStringLiteral("PowerShell"),
                        QStringLiteral("shell"), true);
    auto *mime = new QMimeData;
    mime->setUrls({QUrl::fromLocalFile(
                       QStringLiteral("C:/Program Files/a b.txt")),
                   QUrl::fromLocalFile(QStringLiteral("C:/work/c.txt"))});
    QGuiApplication::clipboard()->setMimeData(mime);
    sent.clear();
    QKeyEvent paste(QEvent::KeyPress, Qt::Key_V,
                    Qt::ControlModifier | Qt::ShiftModifier);
    QApplication::sendEvent(&term, &paste);
#ifdef Q_OS_WIN
    CHECK(sent == "'C:\\Program Files\\a b.txt' C:\\work\\c.txt ");
#else
    CHECK(sent == "'/C:/Program Files/a b.txt' /C:/work/c.txt ");
#endif

    // Drag-drop files -> quoted paths (POSIX shell), bracketed
    // paste when the program enabled mode 2004.
    term.setPathContext(false, QStringLiteral("/home/u"),
                        QStringLiteral("bash"), QStringLiteral("shell"),
                        true);
    term.feed("\x1b[?2004h");
    auto *dropMime = new QMimeData;
    dropMime->setUrls({QUrl::fromLocalFile(
        QStringLiteral("/home/u/my dir/f.txt"))});
    sent.clear();
    QDragEnterEvent enter(QPoint(10, 10), Qt::CopyAction, dropMime,
                          Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(&term, &enter);
    QDropEvent drop(QPointF(10, 10), Qt::CopyAction, dropMime,
                    Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(&term, &drop);
    CHECK(sent == "\x1b[200~'/home/u/my dir/f.txt' \x1b[201~");

    if (!failures)
        std::printf("terminal_path_test: all checks passed\n");
    return failures ? 1 : 0;
}
