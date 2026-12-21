// Box-drawing procedural rendering: table sanity + rendered
// continuity (boss bug: ─ borders showed as disconnected dashes
// because font glyph advance != cell width).
#include <QApplication>
#include <QtPlugin>
#if defined(RQ_HAVE_OFFSCREEN_PLUGIN) && defined(_WIN32)
Q_IMPORT_PLUGIN(QOffscreenIntegrationPlugin)
#endif
#include <cstdio>
#include "box_drawing.h"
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
    // Table spot checks.
    auto arms = [](uint32_t cp) { return boxdraw::kArms[cp - 0x2500]; };
    CHECK(arms(0x2500).left == 1 && arms(0x2500).right == 1 &&
          !arms(0x2500).up && !arms(0x2500).down);          // ─
    CHECK(arms(0x2502).up == 1 && arms(0x2502).down == 1);  // │
    CHECK(arms(0x250C).down == 1 && arms(0x250C).right == 1);// ┌
    CHECK(arms(0x253C).up && arms(0x253C).down &&
          arms(0x253C).left && arms(0x253C).right);          // ┼
    CHECK(arms(0x2550).left == 3 && arms(0x2550).right == 3);// ═
    CHECK(arms(0x2501).left == 2);                           // ━
    CHECK(arms(0x2574).left == 1 && !arms(0x2574).right);    // ╴
    CHECK(arms(0x2504).dash == 3);                           // ┄

    QApplication app(argc, argv);
    TerminalWidget term;
    term.resize(900, 500);
    term.show();
    QApplication::processEvents();
    term.feed(QStringLiteral(
                  "┌────────┬────────┐\r\n"
                  "│ status │ ok     │\r\n"
                  "├────────┼────────┤\r\n"
                  "└────────┴────────┘\r\n")
                  .toUtf8());
    QApplication::processEvents();
    QImage img = term.grab().toImage();
    CHECK(!img.isNull());
    const int cw = term.cellWidthPx(), ch = term.cellHeightPx();
    // Top border row: some y inside row 0 must be continuously
    // non-background from x=cw/2 to x=18*cw (no per-cell gaps).
    QColor bg = img.pixelColor(2, 4 * ch + 2);
    bool continuous = false;
    for (int y = 0; y < ch && !continuous; ++y) {
        bool ok = true;
        for (int x = cw / 2; x < 18 * cw; ++x) {
            if (img.pixelColor(x, y) == bg) { ok = false; break; }
        }
        continuous = ok;
    }
    CHECK(continuous);
    // Left border column: some x inside col 0 continuous over rows.
    bool vcont = false;
    for (int x = 0; x < cw && !vcont; ++x) {
        bool ok = true;
        for (int y = ch / 2; y < 3 * ch + ch / 2; ++y) {
            if (img.pixelColor(x, y) == bg) { ok = false; break; }
        }
        vcont = ok;
    }
    CHECK(vcont);
    std::printf(failures ? "%d failures\n" : "all ok\n", failures);
    return failures ? 1 : 0;
}
