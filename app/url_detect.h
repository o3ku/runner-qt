#pragma once
// Plain-text URL detection over one terminal row's text (pure logic,
// unit-tested in tests/url_detect_test.cpp). OSC 8 hyperlinks are
// handled separately through libghostty-vt grid refs; this covers
// URLs printed as plain text.
//
// A match is a scheme (http://, https://, ftp://, file://) or a
// bare www. host, extended over URL characters and then trimmed of
// trailing punctuation that is almost never part of the URL
// (sentence punctuation, unbalanced closing brackets/quotes).
#include <QString>
#include <QVector>

namespace urldetect {

struct Match {
    int start = 0; // char index into the row text
    int end = 0;   // exclusive
    QString url;   // normalized (www. gains https://)
};

inline bool isUrlChar(QChar ch) {
    if (ch.isLetterOrNumber()) return true;
    switch (ch.unicode()) {
    case '-': case '.': case '_': case '~': case ':': case '/':
    case '?': case '#': case '[': case ']': case '@': case '!':
    case '$': case '&': case '\'': case '(': case ')': case '*':
    case '+': case ',': case ';': case '=': case '%':
        return true;
    default:
        return false;
    }
}

inline QString trimTrailing(const QString &s) {
    QString out = s;
    while (!out.isEmpty()) {
        QChar last = out.back();
        if (QStringLiteral(".,;:!?").contains(last)) { out.chop(1); continue; }
        if (last == '\'' || last == '"') { out.chop(1); continue; }
        // Unbalanced closing bracket: "(see https://x.y/a)" -> drop ")".
        if (last == ')' || last == ']' || last == '}') {
            QChar open = last == ')' ? '(' : last == ']' ? '[' : '{';
            if (out.count(open) < out.count(last)) { out.chop(1); continue; }
        }
        break;
    }
    return out;
}

inline QVector<Match> findUrls(const QString &text) {
    static const QStringList schemes = {
        QStringLiteral("https://"), QStringLiteral("http://"),
        QStringLiteral("ftp://"), QStringLiteral("file://"),
        QStringLiteral("www.")};
    QVector<Match> out;
    const QString lower = text.toLower();
    int i = 0;
    while (i < text.size()) {
        int bestPos = -1;
        QString bestScheme;
        for (const QString &scheme : schemes) {
            int pos = lower.indexOf(scheme, i);
            if (pos < 0) continue;
            // www. must start at a word boundary (not "awww.").
            if (scheme == QStringLiteral("www.") && pos > 0 &&
                (text[pos - 1].isLetterOrNumber() || text[pos - 1] == '.'))
                continue;
            if (bestPos < 0 || pos < bestPos ||
                (pos == bestPos && scheme.size() > bestScheme.size())) {
                bestPos = pos;
                bestScheme = scheme;
            }
        }
        if (bestPos < 0) break;
        int end = bestPos;
        while (end < text.size() && isUrlChar(text[end])) ++end;
        QString raw = trimTrailing(text.mid(bestPos, end - bestPos));
        // Require something after the scheme / a dot in a www host.
        bool ok = raw.size() > bestScheme.size();
        if (ok && bestScheme == QStringLiteral("www."))
            ok = raw.mid(4).contains('.');
        if (ok) {
            Match m;
            m.start = bestPos;
            m.end = bestPos + raw.size();
            m.url = bestScheme == QStringLiteral("www.")
                        ? QStringLiteral("https://") + raw
                        : raw;
            out.append(m);
            i = m.end;
        } else {
            i = bestPos + bestScheme.size();
        }
    }
    return out;
}

// Match containing char index `pos`, or nullptr-equivalent (start<0).
inline Match urlAt(const QString &text, int pos) {
    for (const Match &m : findUrls(text))
        if (pos >= m.start && pos < m.end) return m;
    return Match{-1, -1, QString()};
}

} // namespace urldetect
