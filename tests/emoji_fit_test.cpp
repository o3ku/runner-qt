// Emoji/symbol cell fitting (boss 2026-12-28: pi status
// "⚡0.3M", lightning ink overpainted the 0): classification,
// fit math, and rendered digit position after a symbol.
#include <QApplication>
#include <QtPlugin>
#if defined(RQ_HAVE_OFFSCREEN_PLUGIN) && defined(_WIN32)
Q_IMPORT_PLUGIN(QOffscreenIntegrationPlugin)
#endif
#include <cmath>
#include <cstdio>
#include "emoji_fit_logic.h"
#include "terminal.h"

static int failures = 0;
#define CHECK(cond)                                                     \
    do {                                                                \
        if (!(cond)) {                                                  \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++failures;                                                 \
        }                                                               \
    } while (0)

static bool sym(std::initializer_list<uint32_t> cps) {
    return emojifit::isSymbolGrapheme(cps.begin(), cps.size());
}

int main(int argc, char **argv) {
    // Symbols that must be isolated + fitted.
    CHECK(sym({0x26A1}));          // ⚡
    CHECK(sym({0x2764, 0xFE0F}));  // ❤️
    CHECK(sym({0x1F600}));         // 😀
    CHECK(sym({0x2B50}));          // ⭐
    CHECK(sym({0x23F0}));          // ⏰
    CHECK(sym({0x2714}));          // ✔
    CHECK(sym({0x0031, 0xFE0F, 0x20E3})); // 1️⃣ keycap
    // Text that must keep the normal merged path.
    CHECK(!sym({0x4E2D}));  // 中
    CHECK(!sym({0x3042}));  // あ
    CHECK(!sym({'a'}));
    CHECK(!sym({'0'}));
    CHECK(!sym({0x2500}));  // ─ box drawing (procedural)
    CHECK(!sym({0x2588}));  // █ block (procedural)
    CHECK(!sym({0xE0B0}));  // Nerd Font powerline (PUA)

    // Fit math: fits / ordinary overhang unscaled, overflow
    // scales to the tighter dimension.
    CHECK(emojifit::fitScale(9, 9, 18, 16) == 1.0);
    CHECK(emojifit::fitScale(9, 9.1, 18, 18.2) == 1.0);
    CHECK(std::abs(emojifit::fitScale(9, 18, 18, 18) - 0.5) < 1e-9);
    CHECK(std::abs(emojifit::fitScale(18, 18, 18, 36) - 0.5) < 1e-9);
    CHECK(emojifit::fitScale(0, 18, 18, 18) == 1.0);

    QApplication app(argc, argv);
    // The digit after ⚡ must sit at its grid column, the same
    // column a plain narrow char leaves it in. Before the fix
    // the merged run positioned it by the emoji font's advance.
    TerminalWidget term;
    term.resize(900, 500);
    term.show();
    QApplication::processEvents();
    auto grabLine = [&](const QString &line) {
        term.feed(QStringLiteral("\x1b[2J\x1b[H").toUtf8());
        term.feed((line + QStringLiteral("\r\n")).toUtf8());
        QApplication::processEvents();
        term.repaint();
        QApplication::processEvents();
        return term.grab().toImage();
    };
    // Digit ink position = first column where "prefix+0"
    // differs from "prefix+ " in row 0.
    auto digitLeft = [&](const QString &prefix) {
        QImage withDigit = grabLine(prefix + QStringLiteral("0"));
        QImage blank = grabLine(prefix + QStringLiteral(" "));
        const int ch = term.cellHeightPx();
        for (int x = 0; x < withDigit.width(); ++x)
            for (int y = 0; y < ch; ++y)
                if (withDigit.pixelColor(x, y) !=
                    blank.pixelColor(x, y))
                    return x;
        return -1;
    };
    // Warm-up: the first grabs on Windows offscreen can come
    // back blank before the frame cache settles.
    (void)grabLine(QStringLiteral("warmup"));
    (void)grabLine(QStringLiteral("warmup"));
    const int plain = digitLeft(QStringLiteral("X"));
    const int bolt = digitLeft(QStringLiteral("⚡"));
    std::printf("digit ink left: plain=%d bolt=%d cw=%d ch=%d\n",
                plain, bolt, term.cellWidthPx(),
                term.cellHeightPx());
    CHECK(plain > 0 && bolt > 0);
    // ⚡ may allocate 1 or 2 cells depending on the VT width
    // table; the digit must start at that grid column, never
    // pulled left under the glyph or pushed right by the
    // emoji font's advance.
    const int cw = term.cellWidthPx();
    CHECK(bolt >= plain - 1);
    CHECK(bolt <= plain + cw + 1);
    std::printf(failures ? "%d failures\n" : "all ok\n", failures);
    return failures ? 1 : 0;
}
