#pragma once
// Emoji/symbol cell fitting (boss 2026-12-28: pi status line
// "⚡0.3M" -- the lightning glyph's ink is far wider than the
// cell(s) libghostty allocated, so it overpainted the "0").
//
// The grid width is the contract: following text starts at its
// grid column no matter what the fallback emoji font's advance
// or ink width is. Symbol graphemes are therefore isolated into
// their own text run (never merged, so a fat advance cannot
// shift the rest of the run) and scaled down uniformly to fit
// their allocated cell width/height when they overflow.
//
// Scope is deliberately symbol ranges only. CJK/kana/hangul
// advances already match the grid, Nerd Font PUA icons are
// designed around one cell (shrinking powerline separators
// would open gaps), and box/block characters are drawn
// procedurally (box_drawing.h).
#include <cstddef>
#include <cstdint>

namespace emojifit {

inline bool isSymbolCodepoint(uint32_t cp) {
    // Block elements are procedural; never shrink them.
    if (cp >= 0x2580 && cp <= 0x259F) return false;
    if (cp == 0xFE0F || cp == 0x20E3) return true; // VS16, keycap
    if (cp >= 0x2190 && cp <= 0x21FF) return true; // arrows ↔↕
    if (cp >= 0x2300 && cp <= 0x23FF) return true; // ⌚⏰⏩
    if (cp >= 0x2460 && cp <= 0x24FF) return true; // ①Ⓜ
    if (cp >= 0x25A0 && cp <= 0x25FF) return true; // geometric ▶
    if (cp >= 0x2600 && cp <= 0x27BF) return true; // ⚡☀★✈✔❤
    if (cp >= 0x2900 && cp <= 0x297F) return true; // ⤴⤵
    if (cp >= 0x2B00 && cp <= 0x2BFF) return true; // ⭐⬛
    if (cp == 0x3030 || cp == 0x303D) return true; // 〰〽
    if (cp == 0x3297 || cp == 0x3299) return true; // ㊗㊙
    // Pictographic planes: emoticons, transport, supplemental,
    // extended-A, enclosed supplement, cards, alchemical, ...
    // CJK proper starts at 0x20000, well above this.
    if (cp >= 0x1F000 && cp <= 0x1FAFF) return true;
    return false;
}

inline bool isSymbolGrapheme(const uint32_t *cps, size_t len) {
    for (size_t i = 0; i < len; ++i)
        if (isSymbolCodepoint(cps[i])) return true;
    return false;
}

// Uniform scale to fit content (advance/ink) into the allocated
// cell box. A <=2% overflow is ordinary ink overhang and stays
// unscaled; anything larger scales to fit exactly.
inline double fitScale(double allocW, double contentW,
                       double allocH, double contentH) {
    if (allocW <= 0 || allocH <= 0 || contentW <= 0 ||
        contentH <= 0)
        return 1.0;
    if (contentW <= allocW * 1.02 && contentH <= allocH * 1.02)
        return 1.0;
    double s = allocW / contentW;
    double sh = allocH / contentH;
    if (sh < s) s = sh;
    return s < 1.0 ? s : 1.0;
}

} // namespace emojifit
