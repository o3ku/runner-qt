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
#include <algorithm>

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

// Markdown links [text](url): whole construct is the span
// (hover underline covers it, Ctrl+click opens url), agent
// output prints these literally. Supports <url> and an
// optional "title" after the url.
inline QVector<Match> findMarkdownLinks(const QString &text) {
    QVector<Match> out;
    for (int i = 0; i + 3 < text.size(); ++i) {
        if (text[i] != '[') continue;
        if (i > 0 && text[i - 1] == '\\') continue;
        int close = text.indexOf(QStringLiteral("]("), i + 1);
        if (close < 0 || close == i + 1) continue;
        int j = close + 2;
        while (j < text.size() && text[j] == ' ') ++j;
        QString url;
        int end = -1;
        if (j < text.size() && text[j] == '<') {
            int gt = text.indexOf('>', j + 1);
            if (gt < 0) continue;
            url = text.mid(j + 1, gt - j - 1);
            int paren = text.indexOf(')', gt + 1);
            if (paren < 0) continue;
            end = paren + 1;
        } else {
            int depth = 0, k = j;
            while (k < text.size()) {
                QChar c = text[k];
                if (c == '(') ++depth;
                else if (c == ')') {
                    if (depth == 0) break;
                    --depth;
                } else if (c == ' ' && depth == 0) break;
                ++k;
            }
            if (k >= text.size()) continue;
            url = text.mid(j, k - j);
            int paren = text.indexOf(')', k);
            if (paren < 0) continue;
            end = paren + 1;
        }
        QString lower = url.toLower();
        bool ok = lower.startsWith(QStringLiteral("https://")) ||
                  lower.startsWith(QStringLiteral("http://")) ||
                  lower.startsWith(QStringLiteral("ftp://")) ||
                  lower.startsWith(QStringLiteral("file://")) ||
                  lower.startsWith(QStringLiteral("www."));
        if (!ok || url.contains(' ')) continue;
        Match m;
        m.start = i;
        m.end = end;
        m.url = lower.startsWith(QStringLiteral("www."))
                    ? QStringLiteral("https://") + url
                    : url;
        out.append(m);
        i = end - 1;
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
    // Markdown links win over the plain URL inside them.
    QVector<Match> md = findMarkdownLinks(text);
    if (!md.isEmpty()) {
        QVector<Match> merged = md;
        for (const Match &m : out) {
            bool inside = false;
            for (const Match &d : md)
                if (m.start >= d.start && m.end <= d.end) inside = true;
            if (!inside) merged.append(m);
        }
        std::sort(merged.begin(), merged.end(),
                  [](const Match &a, const Match &b) {
                      return a.start < b.start;
                  });
        return merged;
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
