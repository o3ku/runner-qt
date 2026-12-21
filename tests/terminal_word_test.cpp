// Integration test: double-click word selection honours the
// configured delimiters (libghostty-vt boundary codepoints),
// incl. CJK punctuation; triple-click still selects the line.
#include <QApplication>
#include <QClipboard>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QThread>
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

// Click `count` times at cell (col,row); gesture repeat timing
// makes 2 = word, 3 = line. Then Ctrl+Shift+C and return the
// clipboard text.
static QString clickAndCopy(TerminalWidget &term, int col, int row,
                            int count) {
    // Let the previous click sequence expire so repeat-click
    // counting starts fresh (2 = word, 3 = line).
    QThread::msleep(500);
    QPoint pos(col * term.cellWidthPx() + term.cellWidthPx() / 2,
               row * term.cellHeightPx() + term.cellHeightPx() / 2);
    for (int i = 0; i < count; ++i) {
        QMouseEvent press(QEvent::MouseButtonPress, pos,
                          term.mapToGlobal(pos), Qt::LeftButton,
                          Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(&term, &press);
        QMouseEvent release(QEvent::MouseButtonRelease, pos,
                            term.mapToGlobal(pos), Qt::LeftButton,
                            Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(&term, &release);
    }
    QApplication::processEvents();
    QGuiApplication::clipboard()->clear();
    QKeyEvent copy(QEvent::KeyPress, Qt::Key_C,
                   Qt::ControlModifier | Qt::ShiftModifier);
    QApplication::sendEvent(&term, &copy);
    return QGuiApplication::clipboard()->text();
}

int main(int argc, char **argv) {
    QApplication app(argc, argv);
    TerminalWidget term;
    term.resize(900, 500);
    term.show();
    QApplication::processEvents();

    auto settings = term.settings();
    settings.wordDelimiters = worddelimiters::defaultDelimiters();
    term.applySettings(settings);

    // foo(bar)，baz。qux — parentheses and CJK punctuation split.
    term.feed(QStringLiteral("foo(bar)，baz。qux\r\n").toUtf8());
    QApplication::processEvents();
    CHECK(clickAndCopy(term, 5, 0, 2) == QStringLiteral("bar"));
    // baz starts after ，(wide, 2 cells): cols foo(0-2) ((3) bar(4-6)
    // )(7) ，(8-9) baz(10-12) 。(13-14) qux(15-17)
    CHECK(clickAndCopy(term, 11, 0, 2) == QStringLiteral("baz"));
    CHECK(clickAndCopy(term, 16, 0, 2) == QStringLiteral("qux"));

    // Triple-click: whole line, unchanged by delimiters.
    QString line = clickAndCopy(term, 5, 0, 3);
    CHECK(line.contains(QStringLiteral("foo(bar)")));
    CHECK(line.contains(QStringLiteral("qux")));

    // Custom set without parentheses: foo(bar) is one word.
    settings.wordDelimiters = QStringLiteral(" ，。");
    term.applySettings(settings);
    CHECK(clickAndCopy(term, 5, 0, 2) == QStringLiteral("foo(bar)"));

    if (!failures)
        std::printf("terminal_word_test: all checks passed\n");
    return failures ? 1 : 0;
}
