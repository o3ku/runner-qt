// IME cursor-rect clamping (pure logic) + real-widget query:
// the candidate anchor must stay inside the widget even with a
// wrap-pending / hidden / stale cursor.
#include <QApplication>
#include <QKeyEvent>
#include <QtPlugin>
#if defined(RQ_HAVE_OFFSCREEN_PLUGIN) && defined(_WIN32)
Q_IMPORT_PLUGIN(QOffscreenIntegrationPlugin)
#endif
#include <cstdio>
#include "ime_cursor_logic.h"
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
    using imecursor::cursorRect;
    // Normal cell.
    CHECK(cursorRect(5, 2, 80, 24, 9, 18, 720, 432) == QRect(45, 36, 9, 18));
    // Wrap-pending: col == cols clamps to last cell, not right edge.
    QRect r = cursorRect(80, 0, 80, 24, 9, 18, 720, 432);
    CHECK(r.x() + r.width() <= 720);
    CHECK(r.x() == 79 * 9);
    // Stale position after pane shrink.
    r = cursorRect(120, 40, 40, 10, 9, 18, 360, 180);
    CHECK(r.x() + r.width() <= 360 && r.y() + r.height() <= 180);
    // Negative / degenerate inputs stay valid.
    r = cursorRect(-3, -1, 0, 0, 0, 0, 100, 100);
    CHECK(r.x() >= 0 && r.y() >= 0 && r.width() >= 1 && r.height() >= 1);

    QApplication app(argc, argv);
    struct TestTerm : TerminalWidget {
        using TerminalWidget::inputMethodQuery;
    } term;
    term.resize(720, 432);
    term.show();
    QApplication::processEvents();
    auto query = [&] {
        return term.inputMethodQuery(Qt::ImCursorRectangle).toRect();
    };
    // Fill the first line exactly: cursor wrap-pending at right.
    term.feed(QByteArray(term.cols(), 'x'));
    QApplication::processEvents();
    r = query();
    CHECK(r.x() + r.width() <= term.width());
    CHECK(r.y() + r.height() <= term.height());
    // Hide cursor (DECTCEM off) mid-typing: anchor stays put.
    term.feed("\r\nhello");
    QApplication::processEvents();
    QRect before = query();
    term.feed("\x1b[?25l");
    QApplication::processEvents();
    CHECK(query() == before);
    // Move cursor; feed refreshes anchor without waiting for paint.
    term.feed("\x1b[?25h\x1b[5;10H");
    r = query();
    CHECK(r.x() == 9 * term.cellWidthPx());
    CHECK(r.y() == 4 * term.cellHeightPx());

    // Attach regression: many lines, scrolled up, then pin to
    // bottom (snapshot path) -- cursor anchor at the last row.
    for (int i = 0; i < 60; ++i)
        term.feed(QByteArray("line ") + QByteArray::number(i) + "\r\n");
    term.feed("PS C:\\> ");
    QApplication::processEvents();
    QKeyEvent pgup(QEvent::KeyPress, Qt::Key_PageUp, Qt::ShiftModifier);
    QApplication::sendEvent(&term, &pgup);
    QApplication::processEvents();
    term.scrollToBottom();
    QApplication::processEvents();
    r = query();
    CHECK(r.y() >= (term.rows() - 2) * term.cellHeightPx());
    // Grid resize (host resized echo): cursor stays in bounds.
    term.setGridSize(40, 10);
    QApplication::processEvents();
    r = query();
    CHECK(r.x() + r.width() <= 40 * term.cellWidthPx());
    CHECK(r.y() + r.height() <= 10 * term.cellHeightPx());

    if (!failures)
        std::printf("ime_cursor_test: all checks passed\n");
    return failures ? 1 : 0;
}
