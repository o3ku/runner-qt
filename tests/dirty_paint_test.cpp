// Dirty-row rendering (v0.18.0): a partial paint (only rows
// libghostty-vt marked dirty, +-1 neighbour) must produce
// pixel-identical output to a forced full paint, across text,
// box drawing, streaming scroll, selection, search highlight,
// cursor blink, scrollback scroll, palette, resize, Kitty
// images and IME preedit. Stats assert partial paints really
// redraw few rows (not silently falling back to full).
#include <QApplication>
#include <QElapsedTimer>
#include <QInputMethodEvent>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QtPlugin>
#if defined(RQ_HAVE_OFFSCREEN_PLUGIN) && defined(_WIN32)
Q_IMPORT_PLUGIN(QOffscreenIntegrationPlugin)
#endif
#include <cstdio>
#include "perf_log.h"
#include "terminal.h"

static int failures = 0;
#define CHECK(cond)                                                     \
    do {                                                                \
        if (!(cond)) {                                                  \
            std::printf("FAIL %d: %s\n", __LINE__, #cond);              \
            ++failures;                                                 \
        }                                                               \
    } while (0)

static QImage grab(TerminalWidget &term) {
    QApplication::processEvents();
    return term.grab().toImage().convertToFormat(
        QImage::Format_RGBA8888);
}

// Partial (current cache state) vs forced-full must match.
static void checkMatchesFull(TerminalWidget &term, const char *what) {
    QImage partial = grab(term);
    term.invalidateFrameCache();
    term.repaint();
    QImage full = grab(term);
    if (partial.size() != full.size() || partial != full) {
        ++failures;
        std::printf("FAIL partial != full after %s\n", what);
        if (partial.size() == full.size()) {
            for (int y = 0; y < partial.height(); ++y)
                for (int x = 0; x < partial.width(); ++x)
                    if (partial.pixel(x, y) != full.pixel(x, y)) {
                        std::printf("  first diff at %d,%d: %08x vs %08x\n",
                                    x, y, partial.pixel(x, y),
                                    full.pixel(x, y));
                        return;
                    }
        }
    }
}

int main(int argc, char **argv) {
    QApplication app(argc, argv);
    perf_log::setEnabled(true);
    TerminalWidget term;
    term.resize(900, 640);
    term.show();
    term.activateWindow();
    term.setFocus();
    QApplication::processEvents();
    // Deterministic cursor: blink off (a phase flip between the
    // partial and full grabs is not a rendering difference),
    // focus settled before any comparison.
    {
        auto settings = term.settings();
        settings.cursorBlink = false;
        term.applySettings(settings);
    }
    QApplication::processEvents();

    // Fill the screen: colours, box drawing, wide CJK, underline.
    QByteArray fill;
    for (int i = 0; i < 60; ++i)
        fill += QStringLiteral(
                    "\x1b[36mline %1\x1b[0m \x1b[1mbold\x1b[0m "
                    "中文文本 \x1b[4munder\x1b[24m "
                    "┌─┬─┐│ │ │└─┴─┘ █▓▒░\r\n")
                    .arg(i)
                    .toUtf8();
    term.feed(fill);
    term.repaint();
    checkMatchesFull(term, "initial fill");

    // One-row rewrite (spinner/status shape): partial, <=3 rows
    // (the row plus glyph-overflow neighbours). Position the
    // cursor first so its old row is not part of the change.
    term.feed("\x1b[6;1H");
    term.repaint();
    term.resetPerfStats();
    term.feed("\r\x1b[2K\x1b[32m● changed row\x1b[0m "
              "┌────┐ 新内容");
    term.repaint();
    auto st = term.perfStats();
    CHECK(st.paintPartial >= 1);
    CHECK(st.paintFull == 0);
    CHECK(st.paintRows > 0 && st.paintRows <= 3);
    checkMatchesFull(term, "one-row rewrite");

    // Cursor-only move: at most the old/new cursor rows redraw
    // (cursor itself is an overlay).
    term.resetPerfStats();
    term.feed("\x1b[10;20H");
    term.repaint();
    st = term.perfStats();
    CHECK(st.paintFull == 0);
    CHECK(st.paintRows <= 6);
    checkMatchesFull(term, "cursor move");

    // Streaming output while pinned (screen scrolls): whatever
    // rows the library marks, pixels must match full paint.
    for (int i = 0; i < 12; ++i)
        term.feed(QStringLiteral("\x1b[999;1Hstream %1 中文\r\n")
                      .arg(i)
                      .toUtf8());
    term.repaint();
    checkMatchesFull(term, "streaming scroll");

    // Selection drag: full-paint fallback, pixels match.
    {
        QPoint a(3 * term.cellWidthPx(), 2 * term.cellHeightPx() + 2);
        QPoint b(20 * term.cellWidthPx(), 5 * term.cellHeightPx() + 2);
        QMouseEvent press(QEvent::MouseButtonPress, a, Qt::LeftButton,
                          Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(&term, &press);
        QMouseEvent move(QEvent::MouseMove, b, Qt::NoButton,
                         Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(&term, &move);
        QMouseEvent release(QEvent::MouseButtonRelease, b,
                            Qt::LeftButton, Qt::NoButton,
                            Qt::NoModifier);
        QApplication::sendEvent(&term, &release);
        term.resetPerfStats();
        term.repaint();
        CHECK(term.perfStats().paintFull >= 1);
        checkMatchesFull(term, "selection");
        // Typing clears the selection (full) then echoes partial.
        QKeyEvent key(QEvent::KeyPress, Qt::Key_X, Qt::NoModifier, "x");
        QApplication::sendEvent(&term, &key);
        term.feed("x");
        term.repaint();
        checkMatchesFull(term, "selection cleared by typing");
    }

    // Search highlight overlay over the cache.
    term.openFind();
    QApplication::processEvents();
    if (QWidget *focus = QApplication::focusWidget()) {
        QKeyEvent type(QEvent::KeyPress, Qt::Key_S, Qt::NoModifier,
                       "stream");
        QApplication::sendEvent(focus, &type);
    }
    QApplication::processEvents();
    term.repaint();
    checkMatchesFull(term, "search highlight");
    QKeyEvent esc(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
    if (QWidget *focus = QApplication::focusWidget())
        QApplication::sendEvent(focus, &esc);
    QApplication::processEvents();
    term.setFocus();
    term.repaint();
    checkMatchesFull(term, "search closed");

    // Scrollback scroll (Shift+PageUp): full fallback.
    QKeyEvent pageUp(QEvent::KeyPress, Qt::Key_PageUp,
                     Qt::ShiftModifier);
    QApplication::sendEvent(&term, &pageUp);
    term.resetPerfStats();
    term.repaint();
    CHECK(term.perfStats().paintFull >= 1);
    checkMatchesFull(term, "scrollback scroll");
    QKeyEvent pageDown(QEvent::KeyPress, Qt::Key_PageDown,
                       Qt::ShiftModifier);
    QApplication::sendEvent(&term, &pageDown);
    term.repaint();
    checkMatchesFull(term, "scroll back down");

    // Cursor blink: phase flip is a blit-only partial paint.
    {
        auto settings = term.settings();
        settings.cursorBlink = true;
        term.applySettings(settings);
        term.feed("\x1b[3;5H");
        term.repaint();
        QImage on = grab(term);
        term.resetPerfStats();
        QElapsedTimer t;
        t.start();
        while (t.elapsed() < 700)
            QApplication::processEvents(QEventLoop::AllEvents, 20);
        QImage off = grab(term);
        CHECK(on != off); // cursor actually blinked
        st = term.perfStats();
        CHECK(st.paintFull == 0);
        CHECK(st.paintRows == 0); // overlay only, no row redraw
        settings.cursorBlink = false;
        term.applySettings(settings);
        term.repaint();
    }

    // IME preedit overlay, then commit.
    {
        QInputMethodEvent preedit(QStringLiteral("nihao"),
                                  QList<QInputMethodEvent::Attribute>());
        QApplication::sendEvent(&term, &preedit);
        term.repaint();
        checkMatchesFull(term, "IME preedit");
        QInputMethodEvent commit;
        commit.setCommitString(QStringLiteral("你好"));
        QApplication::sendEvent(&term, &commit);
        term.feed(QStringLiteral("你好").toUtf8());
        term.repaint();
        checkMatchesFull(term, "IME commit");
    }

    // Kitty image present: full paint (layering), then delete
    // and a one-row change must not leave image residue.
    {
        QByteArray rgba;
        for (int i = 0; i < 4; ++i)
            rgba += QByteArray("\xff\x00\x00\xff", 4);
        term.feed(QByteArrayLiteral("\x1b[8;1H\x1b_Ga=T,f=32,s=2,v=2,"
                                    "c=4,r=2;") +
                  rgba.toBase64() + QByteArrayLiteral("\x1b\\"));
        term.resetPerfStats();
        term.repaint();
        CHECK(term.perfStats().paintFull >= 1);
        checkMatchesFull(term, "kitty image");
        term.feed("\x1b_Ga=d\x1b\\");
        term.feed("\x1b[9;1H\r\x1b[2Kafter delete");
        term.repaint();
        checkMatchesFull(term, "kitty deleted");
    }

    // Palette change + resize: full fallbacks.
    {
        session_actions_logic::Palette pal;
        pal.valid = true;
        pal.background = {0x1e, 0x1e, 0x2e};
        pal.foreground = {0xcd, 0xd6, 0xf4};
        pal.cursor = {0xf5, 0xc2, 0xe7};
        pal.cursorAccent = {0x1e, 0x1e, 0x2e};
        pal.selection = {0x45, 0x47, 0x5a};
        for (auto &c : pal.ansi) c = {0x89, 0xb4, 0xfa};
        term.setPalette(pal);
        term.resetPerfStats();
        term.repaint();
        CHECK(term.perfStats().paintFull >= 1);
        checkMatchesFull(term, "palette change");
        term.setPalette(session_actions_logic::Palette{});
        term.repaint();
        checkMatchesFull(term, "palette reset");
    }
    term.resize(700, 480);
    QApplication::processEvents();
    term.repaint();
    checkMatchesFull(term, "resize smaller");
    term.resize(900, 640);
    QApplication::processEvents();
    term.repaint();
    checkMatchesFull(term, "resize back");

    // Streaming while scrolled up: viewport rows must not
    // change under the reader; pixels match full paint.
    {
        QKeyEvent pgup(QEvent::KeyPress, Qt::Key_PageUp,
                       Qt::ShiftModifier);
        QApplication::sendEvent(&term, &pgup);
        term.repaint();
        for (int i = 0; i < 8; ++i)
            term.feed(QStringLiteral("bg stream %1\r\n").arg(i)
                          .toUtf8());
        term.repaint();
        checkMatchesFull(term, "streaming while scrolled up");
        term.scrollToBottom();
        term.repaint();
        checkMatchesFull(term, "back to bottom");
    }
    // Alt screen enter/exit (TUI shape).
    term.feed("\x1b[?1049h\x1b[Halt screen content ┌─┐");
    term.repaint();
    checkMatchesFull(term, "alt screen");
    term.feed("\x1b[?1049l");
    term.repaint();
    checkMatchesFull(term, "alt screen exit");

    // Hide drops the cache; show repaints correctly.
    term.hide();
    QApplication::processEvents();
    CHECK(term.estimatedMemoryBytes() >= 0);
    term.show();
    QApplication::processEvents();
    term.repaint();
    checkMatchesFull(term, "hide/show");

    std::printf(failures ? "%d failures\n" : "all ok\n", failures);
    return failures ? 1 : 0;
}
