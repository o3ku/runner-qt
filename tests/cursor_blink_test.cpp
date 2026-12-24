// Cursor blink setting must be effective even when the program
// set a steady DECSCUSR (pi/pwsh do at startup) — boss report:
// the Settings toggle appeared dead. Blink on + steady program
// => cursor alternates; blink off + blinking program => steady.
#include <QApplication>
#include <QElapsedTimer>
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
            std::printf("FAIL %d: %s\n", __LINE__, #cond);              \
            ++failures;                                                 \
        }                                                               \
    } while (0)

static void pump(int ms) {
    QElapsedTimer t;
    t.start();
    while (t.elapsed() < ms)
        QApplication::processEvents(QEventLoop::AllEvents, 20);
}

int main(int argc, char **argv) {
    QApplication app(argc, argv);
    TerminalWidget term;
    term.resize(720, 432);
    term.show();
    term.setFocus();
    QApplication::processEvents();
    CHECK(term.hasFocus());

    auto cursorCell = [&] {
        QApplication::processEvents();
        QImage img = term.grab().toImage();
        // Cursor sits after "hi" at col 2, row 0 (block style).
        return img.pixelColor(2 * term.cellWidthPx() + 2, 2);
    };

    // Blink ON, program asked steady block (CSI 2 q): must blink.
    auto settings = term.settings();
    settings.cursorBlink = true;
    settings.cursorStyle = 0;
    term.applySettings(settings);
    term.feed("hi\x1b[2 q");
    pump(50);
    QColor onPhase = cursorCell();
    pump(600); // > 530ms blink interval: phase flips
    QColor offPhase = cursorCell();
    CHECK(onPhase != offPhase);

    // Blink ON but keyboard focus elsewhere in the window (real
    // app: titlebar/MainWindow holds it): must still blink.
    term.clearFocus();
    QApplication::processEvents();
    pump(50);
    QColor unfocusedOn = cursorCell();
    pump(600);
    QColor unfocusedOff = cursorCell();
    CHECK(unfocusedOn != unfocusedOff);
    term.setFocus();
    QApplication::processEvents();

    // Blink OFF, program asked blinking block (CSI 1 q): steady.
    settings.cursorBlink = false;
    term.applySettings(settings);
    term.feed("\x1b[1 q");
    pump(50);
    QColor a = cursorCell();
    pump(600);
    QColor b = cursorCell();
    CHECK(a == b);
    CHECK(a == onPhase); // cursor drawn in both steady frames

    // Agent TUI (pi): hardware cursor hidden, fake cursor =
    // inverse space at the parked position. Blink ON must
    // alternate that cell too (boss report v0.23.7).
    settings.cursorBlink = true;
    term.applySettings(settings);
    term.feed("\x1b[2J\x1b[Hhi\x1b[7m \x1b[27m\x1b[?25l\x1b[1;3H");
    pump(50);
    QColor fakeOn = cursorCell();
    pump(600);
    QColor fakeOff = cursorCell();
    CHECK(fakeOn != fakeOff);

    // Hidden cursor over plain text is not a fake cursor:
    // the cell must not blink (less/htop hide the cursor).
    term.feed("\x1b[2J\x1b[Hhi \x1b[?25l\x1b[1;3H");
    pump(50);
    QColor plainA = cursorCell();
    pump(600);
    QColor plainB = cursorCell();
    CHECK(plainA == plainB);

    // SGR 2 faint (pwsh PSReadLine inline prediction): the faint
    // full-block cell must be clearly lighter than the normal
    // one on the light palette (boss: hint indistinguishable).
    term.feed("\x1b[?25h\x1b[2J\x1b[H\xe2\x96\x88\x1b[2m\xe2\x96\x88\x1b[0m");
    pump(50);
    {
        QApplication::processEvents();
        QImage img = term.grab().toImage();
        int cw = term.cellWidthPx();
        QColor normal = img.pixelColor(cw / 2, 4);
        QColor faint = img.pixelColor(cw + cw / 2, 4);
        auto lum = [](const QColor &c) {
            return 0.2126 * c.redF() + 0.7152 * c.greenF() +
                   0.0722 * c.blueF();
        };
        CHECK(lum(faint) - lum(normal) > 0.25);
    }

    // Shell sessions suppress SGR bold (boss: bold keywords in
    // terminal pages; agent pages keep bold): same bold W must
    // paint less ink with suppression on.
    term.feed("\x1b[2J\x1b[H\x1b[1mWWWW\x1b[0m");
    pump(50);
    auto ink = [&] {
        QApplication::processEvents();
        QImage img = term.grab().toImage();
        double dark = 0;
        for (int y = 0; y < 24 && y < img.height(); ++y)
            for (int x = 0; x < 4 * term.cellWidthPx() && x < img.width(); ++x)
                dark += 1.0 - img.pixelColor(x, y).lightnessF();
        return dark;
    };
    double boldInk = ink();
    term.setSuppressBold(true);
    pump(50);
    double plainInk = ink();
    std::printf("boldInk=%.2f plainInk=%.2f\n", boldInk, plainInk);
    CHECK(plainInk < boldInk);
    term.setSuppressBold(false);

    std::printf(failures ? "%d failures\n" : "all ok\n", failures);
    return failures ? 1 : 0;
}
