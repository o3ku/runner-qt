// Integration test: inline images actually render in the terminal
// widget. Feeds Kitty graphics (raw RGBA + PNG) and iTerm2 OSC 1337
// escape sequences into a real TerminalWidget (offscreen), grabs the
// painted pixmap, and checks pixels. Also covers Kitty delete and
// scrolling a placement out of the viewport.
#include <QApplication>
#include <QtPlugin>
#ifdef RQ_HAVE_OFFSCREEN_PLUGIN
Q_IMPORT_PLUGIN(QOffscreenIntegrationPlugin)
#endif
#ifdef RQ_HAVE_JPEG_PLUGIN
Q_IMPORT_PLUGIN(QJpegPlugin)
#endif
#ifdef RQ_HAVE_GIF_PLUGIN
Q_IMPORT_PLUGIN(QGifPlugin)
#endif
#ifdef RQ_HAVE_WEBP_PLUGIN
Q_IMPORT_PLUGIN(QWebpPlugin)
#endif
#include <QBuffer>
#include <QImage>
#include <cstdio>

static void step(const char *name) {
    std::printf("step: %s\n", name);
    std::fflush(stdout);
}

#include "terminal.h"

static int failures = 0;
#define CHECK(cond)                                                     \
    do {                                                                \
        if (!(cond)) {                                                  \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++failures;                                                 \
        }                                                               \
    } while (0)

static bool nearColor(QColor got, int r, int g, int b) {
    bool ok = qAbs(got.red() - r) < 24 && qAbs(got.green() - g) < 24 &&
              qAbs(got.blue() - b) < 24;
    if (!ok)
        std::printf("  pixel got #%02x%02x%02x want #%02x%02x%02x\n",
                    got.red(), got.green(), got.blue(), r, g, b);
    return ok;
}

static QImage grab(TerminalWidget &term) {
    QApplication::processEvents();
    return term.grab().toImage().convertToFormat(QImage::Format_RGBA8888);
}

static QByteArray pngBase64(QColor color, int w = 8, int h = 8) {
    QImage image(w, h, QImage::Format_RGBA8888);
    image.fill(color);
    QByteArray png;
    QBuffer buffer(&png);
    buffer.open(QIODevice::WriteOnly);
    image.save(&buffer, "PNG");
    return png.toBase64();
}

int main(int argc, char **argv) {
    step("start");
    QApplication app(argc, argv);
    step("app-created");

    step("kitty-rgba");
    // --- Kitty raw RGBA (f=32), 2x2 red, placed over 4x2 cells ---
    {
        TerminalWidget term;
        term.resize(800, 480);
        term.show();
        QByteArray rgba;
        for (int i = 0; i < 4; ++i) rgba += QByteArray("\xff\x00\x00\xff", 4);
        QByteArray seq = QByteArrayLiteral("\x1b_Ga=T,f=32,s=2,v=2,c=4,r=2;") +
                         rgba.toBase64() + QByteArrayLiteral("\x1b\\");
        term.feed(seq);
        QImage shot = grab(term);
        int cx = term.cellWidthPx() * 2, cy = term.cellHeightPx();
        CHECK(nearColor(shot.pixelColor(cx, cy), 255, 0, 0));
        // Below the placement stays background (Rosé Pine Dawn bg).
        CHECK(nearColor(shot.pixelColor(cx, term.cellHeightPx() * 4),
                        0xf5, 0xf1, 0xeb));

        // Delete all placements (a=d,d=A): image gone.
        term.feed(QByteArrayLiteral("\x1b_Ga=d,d=A\x1b\\"));
        shot = grab(term);
        CHECK(nearColor(shot.pixelColor(cx, cy), 0xf5, 0xf1, 0xeb));
    }

    step("kitty-png");
    // --- Kitty PNG (f=100) via the sys PNG decode callback ---
    {
        TerminalWidget term;
        term.resize(800, 480);
        term.show();
        QByteArray seq = QByteArrayLiteral("\x1b_Ga=T,f=100,c=4,r=2;") +
                         pngBase64(QColor(0, 200, 0)) +
                         QByteArrayLiteral("\x1b\\");
        term.feed(seq);
        QImage shot = grab(term);
        CHECK(nearColor(
            shot.pixelColor(term.cellWidthPx() * 2, term.cellHeightPx()),
            0, 200, 0));

        // Scrolling far past it moves the placement out of view.
        QByteArray lines;
        for (int i = 0; i < 60; ++i) lines += "line\r\n";
        term.feed(lines);
        shot = grab(term);
        CHECK(nearColor(
            shot.pixelColor(term.cellWidthPx() * 12, term.cellHeightPx()),
            0xf5, 0xf1, 0xeb));
    }

    step("osc1337");
    // --- iTerm2 OSC 1337 inline PNG, 4x2 cells, blue ---
    {
        TerminalWidget term;
        term.resize(800, 480);
        term.show();
        QByteArray seq = QByteArrayLiteral(
                  "\x1b]1337;File=inline=1;width=4;height=2:") +
              pngBase64(QColor(0, 0, 255)) + QByteArrayLiteral("\x07");
        term.feed("before\r\n");
        term.feed(seq);
        QImage shot = grab(term);
        std::printf("  osc1337: widget %dx%d grab %dx%d cell %dx%d "
                    "grid %dx%d\n",
                    term.width(), term.height(), shot.width(),
                    shot.height(), term.cellWidthPx(),
                    term.cellHeightPx(), term.cols(), term.rows());
        int blue = 0, minX = 1 << 30, minY = 1 << 30, maxX = -1, maxY = -1;
        for (int y = 0; y < shot.height(); ++y)
            for (int x = 0; x < shot.width(); ++x) {
                QColor c = shot.pixelColor(x, y);
                if (c.blue() > 200 && c.red() < 60 && c.green() < 60) {
                    ++blue;
                    minX = qMin(minX, x); maxX = qMax(maxX, x);
                    minY = qMin(minY, y); maxY = qMax(maxY, y);
                }
            }
        std::printf("  osc1337: blue px %d bbox x %d..%d y %d..%d\n",
                    blue, minX, maxX, minY, maxY);
        // Image top is row 1 (after "before"), spans rows 1-2.
        CHECK(nearColor(shot.pixelColor(term.cellWidthPx() * 2,
                                        term.cellHeightPx() * 2),
                        0, 0, 255));
        // Text after the image lands below it (cursor reserved rows).
        term.feed("after");
        shot = grab(term);
        CHECK(nearColor(shot.pixelColor(term.cellWidthPx() * 2,
                                        term.cellHeightPx() * 2),
                        0, 0, 255));
    }

    step("osc1337-chunked");
    // --- Chunked delivery: sequence split mid-base64 ---
    {
        TerminalWidget term;
        term.resize(800, 480);
        term.show();
        QByteArray seq = QByteArrayLiteral(
                             "\x1b]1337;File=inline=1;width=4;height=2:") +
                         pngBase64(QColor(255, 165, 0)) +
                         QByteArrayLiteral("\x07");
        term.feed(seq.left(20));
        term.feed(seq.mid(20));
        QImage shot = grab(term);
        CHECK(nearColor(
            shot.pixelColor(term.cellWidthPx() * 2, term.cellHeightPx()),
            255, 165, 0));
    }

    if (failures == 0)
        std::printf("terminal_image_test: all checks passed\n");
    return failures == 0 ? 0 : 1;
}
