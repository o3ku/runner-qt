#pragma once
// Runtime light/dark switch for custom-painted surfaces
// (titlebar tabs, picker/palette delegates). Stylesheet-driven
// widgets switch via kLightStyle/kDarkStyle (light_style.h);
// painters read these tokens so both channels stay in sync.
// Dark surfaces derive from boss's One Half Dark background
// #40434B; brand amber frame/underline retained in both.
#include <QColor>

namespace uitheme {
inline bool &darkRef() {
    static bool dark = false;
    return dark;
}
inline bool dark() { return darkRef(); }
inline void setDark(bool on) { darkRef() = on; }

inline QColor fg() { return dark() ? QColor(0xdc, 0xdf, 0xe4) : QColor(0x1c, 0x1d, 0x22); }
inline QColor fg2() { return dark() ? QColor(0xa7, 0xad, 0xb8) : QColor(0x3c, 0x3e, 0x47); }
inline QColor muted() { return dark() ? QColor(0x8b, 0x91, 0x9d) : QColor(0x8a, 0x8d, 0x99); }
inline QColor faint() { return dark() ? QColor(0x6e, 0x74, 0x80) : QColor(0xc3, 0xc6, 0xcf); }
inline QColor selBg() { return dark() ? QColor(0x4b, 0x4f, 0x59) : QColor(0xd6, 0xd9, 0xe0); }
inline QColor hoverBg() { return dark() ? QColor(0x45, 0x49, 0x54) : QColor(0xee, 0xf0, 0xf3); }
inline QColor titleBg() { return dark() ? QColor(0x40, 0x43, 0x4b) : QColor(0xf3, 0xe7, 0xd7); }
inline QColor titleLine() { return dark() ? QColor(0x55, 0x58, 0x61) : QColor(0xe3, 0xc9, 0xa8); }
inline QColor activeTabBg() { return dark() ? QColor(0x4b, 0x4f, 0x59) : QColor(0xff, 0xfa, 0xf2); }
inline QColor tabHoverBg() { return dark() ? QColor(0x45, 0x49, 0x54) : QColor(0xef, 0xe0, 0xcb); }
inline QColor sep() { return dark() ? QColor(0x55, 0x58, 0x61) : QColor(0xb9, 0xbc, 0xc6); }
inline QColor accent() { return dark() ? QColor(0x98, 0xc3, 0x79) : QColor(0x00, 0xa6, 0x6a); }
inline QColor amber() { return QColor(0xd9, 0x77, 0x06); }
inline QColor needsYou() { return dark() ? QColor(0xe5, 0xc0, 0x7b) : QColor(0xe0, 0x7b, 0x00); }
}  // namespace uitheme
