#pragma once
#include <QString>
#include <QVector>
#include <cstdint>

// Double-click word-selection delimiters (Settings -> 终端,
// like Windows Terminal's wordDelimiters). libghostty-vt 1.0.2
// takes the set natively: selection gesture events accept
// GHOSTTY_SELECTION_GESTURE_EVENT_OPT_WORD_BOUNDARY_CODEPOINTS
// (GhosttyCodepoints), copied into event-owned storage. An
// empty set leaves the option unset, so the library's own
// defaults apply.
namespace worddelimiters {

// Boss's habitual set: ASCII space/brackets/quotes plus CJK
// punctuation (fullwidth comma/period/semicolon/colon and
// ｛｝（）, curly quotes “”).
inline QString defaultDelimiters() {
return QStringLiteral("\u0020,(){}[]'\"\uFF0C\u3002\u201C\u201D;\uFF1A\uFF1B\u3010\u3011\uFF5B\uFF5D\uFF08\uFF09");
}

// Unicode scalar values of the delimiter string, de-duplicated,
// order preserved. Surrogate pairs collapse to one scalar via
// toUcs4, matching the uint32_t codepoints the library wants.
inline QVector<uint32_t> codepoints(const QString &delimiters) {
QVector<uint32_t> out;
for (uint32_t cp: delimiters.toUcs4())
if (!out.contains(cp)) out.append(cp);
return out;
}

} // namespace worddelimiters
