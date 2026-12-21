#pragma once
// Plain-text file-path detection over one terminal row + shell
// quoting for paste/drag-drop insertion (pure logic, unit-tested
// in tests/path_detect_test.cpp). Batch B item 5.
//
// Detected: Windows drive (C:\... / C:/...), UNC (\\srv\share\...),
// Unix absolute (/a/b...), ~/..., ./ ../ relative, and relative
// dir/file.ext. A trailing :line[:col] (compiler/agent output) is
// part of the span but stripped from `path`. Quoted paths may
// contain spaces; unquoted paths stop at whitespace (a space in an
// unquoted path is genuinely ambiguous). URLs are url_detect.h's
// job and win in the widget when both match.
#include <QRegularExpression>
#include <QString>
#include <QVector>

namespace pathdetect {

enum class Kind { Windows, Unc, Unix, Home, Relative };
enum class Shell { Unknown, PowerShell, Cmd, Posix };

struct Match {
    int start = -1; // char index into the row text
    int end = 0;    // exclusive, includes :line:col suffix
    QString path;   // suffix stripped
    Kind kind = Kind::Relative;
    bool isAbsolute() const {
        return kind == Kind::Windows || kind == Kind::Unc ||
               kind == Kind::Unix;
    }
};

inline bool isSep(QChar c) { return c == '/' || c == '\\'; }
// Characters allowed inside an unquoted path segment.
inline bool isPathChar(QChar c) {
    if (c.isLetterOrNumber()) return true;
    switch (c.unicode()) {
    case '.': case '_': case '-': case '~': case '+': case '@':
    case '#': case '%': case '=': case ',': case '(': case ')':
    case '[': case ']': case '{': case '}': case '!': case '$':
    case '&': case ';': // ; ends a path in practice; trimmed below
        return true;
    default:
        return c.unicode() >= 0x80; // CJK etc. in file names
    }
}
// A path may start after these (or at row start).
inline bool isBoundary(QChar c) {
    return c.isSpace() || c == '"' || c == '\'' || c == '(' ||
           c == '[' || c == '{' || c == '<' || c == '=' || c == ':' ||
           c == '|' || c == '`' || c == '>' || c == ',';
}

inline QString trimTrailing(QString s) {
    while (!s.isEmpty()) {
        QChar last = s.back();
        if (QStringLiteral(".,;:!?").contains(last)) { s.chop(1); continue; }
        if (last == ')' || last == ']' || last == '}') {
            QChar open = last == ')' ? '(' : last == ']' ? '[' : '{';
            if (s.count(open) < s.count(last)) { s.chop(1); continue; }
        }
        break;
    }
    return s;
}

// Split a trailing :line[:col]; returns path part, sets spanEnd
// adjustment via `suffixLen` (0 when none). Windows drive colon
// is at index 1 and never treated as a line suffix.
inline QString stripLineSuffix(const QString &s, int *suffixLen) {
    *suffixLen = 0;
    int i = s.size();
    for (int part = 0; part < 2; ++part) {
        int j = i;
        while (j > 0 && s[j - 1].isDigit()) --j;
        if (j == i || j == 0 || s[j - 1] != ':') break;
        if (j - 1 == 1 && s.size() > 2 && isSep(s[2])) break; // drive colon
        *suffixLen = s.size() - (j - 1);
        i = j - 1;
    }
    return s.left(s.size() - *suffixLen);
}

inline bool hasExtension(const QString &path) {
    int slash = qMax(path.lastIndexOf('/'), path.lastIndexOf('\\'));
    QString last = path.mid(slash + 1);
    int dot = last.lastIndexOf('.');
    return dot > 0 && dot < last.size() - 1 && last.size() - dot <= 11;
}

// Try to match a path starting exactly at `i` (boundary already
// checked by caller). Returns Match with start<0 on no match.
inline Match matchAt(const QString &text, int i) {
    Match m;
    const int n = text.size();
    Kind kind;
    int pos = i;
    auto segChar = [&](QChar c) { return isPathChar(c) && c != ';'; };
    if (i + 2 < n && text[i].isLetter() && text[i + 1] == ':' &&
        isSep(text[i + 2])) {
        kind = Kind::Windows;
        pos = i + 3;
    } else if (i + 1 < n && text[i] == '\\' && text[i + 1] == '\\') {
        kind = Kind::Unc;
        pos = i + 2;
    } else if (text[i] == '/' && i + 1 < n &&
               (segChar(text[i + 1]) || text[i + 1] == '~')) {
        kind = Kind::Unix;
        pos = i + 1;
    } else if (text[i] == '~' && i + 1 < n && isSep(text[i + 1])) {
        kind = Kind::Home;
        pos = i + 2;
    } else if ((text.mid(i, 2) == QStringLiteral("./") ||
                text.mid(i, 3) == QStringLiteral("../") ||
                text.mid(i, 2) == QStringLiteral(".\\") ||
                text.mid(i, 3) == QStringLiteral("..\\"))) {
        kind = Kind::Relative;
        pos = i + (text[i + 1] == '.' ? 3 : 2);
    } else if (segChar(text[i]) && text[i] != '.') {
        kind = Kind::Relative; // dir/file.ext, validated below
        pos = i;
    } else {
        return m;
    }
    // Extend over segments and separators (mixed / and \ allowed;
    // Windows tools print both). A ':' only continues the match as
    // a :line suffix, handled after.
    int end = pos;
    int seps = (kind == Kind::Windows || kind == Kind::Unc ||
                kind == Kind::Unix || kind == Kind::Home)
                   ? 1
                   : 0;
    while (end < n) {
        QChar c = text[end];
        if (isSep(c)) {
            // Separator must be followed by a segment char (or be
            // a trailing slash on a directory path).
            if (end + 1 < n && segChar(text[end + 1])) {
                ++seps;
                ++end;
                continue;
            }
            if (end + 1 == n || text[end + 1].isSpace())
                ++end; // trailing slash
            break;
        }
        if (segChar(c)) { ++end; continue; }
        break;
    }
    if (end <= pos && kind != Kind::Windows) return m;
    QString raw = trimTrailing(text.mid(i, end - i));
    end = i + raw.size();
    // Optional :line[:col] suffix.
    int suffixEnd = end;
    if (end < n && text[end] == ':') {
        int j = end + 1;
        while (j < n && text[j].isDigit()) ++j;
        if (j > end + 1) {
            suffixEnd = j;
            if (j < n && text[j] == ':') {
                int k = j + 1;
                while (k < n && text[k].isDigit()) ++k;
                if (k > j + 1) suffixEnd = k;
            }
        }
    }
    // Validation per kind (avoid matching prose: "and/or", "1/2",
    // dates, fractions, a lone "/").
    switch (kind) {
    case Kind::Windows:
        if (raw.size() < 4) return m; // C:\x minimum
        break;
    case Kind::Unc:
        if (seps < 2) return m; // \\server\share minimum
        break;
    case Kind::Unix:
        // /a/b, or /file.ext; not /word alone (could be a command
        // or prose) unless it has an extension.
        if (seps < 2 && !hasExtension(raw)) return m;
        break;
    case Kind::Home:
        if (raw.size() < 3) return m;
        break;
    case Kind::Relative:
        // dir/file.ext or ./anything; bare dir/file without an
        // extension is too prose-like ("and/or").
        if (seps < 1) return m;
        if (!raw.startsWith('.') && !hasExtension(raw) &&
            !raw.endsWith('/') && !raw.endsWith('\\'))
            return m;
        break;
    }
    m.start = i;
    m.end = suffixEnd;
    m.path = raw;
    m.kind = kind;
    return m;
}

inline QVector<Match> findPaths(const QString &text) {
    QVector<Match> out;
    const int n = text.size();
    int i = 0;
    while (i < n) {
        // Quoted path: "..." / '...' whose content is path-like;
        // spaces allowed inside. Span excludes the quotes.
        if ((text[i] == '"' || text[i] == '\'') &&
            (i == 0 || isBoundary(text[i - 1]))) {
            int close = text.indexOf(text[i], i + 1);
            if (close > i + 1) {
                QString inner = text.mid(i + 1, close - i - 1);
                // Quoted content is a path when its first token
                // matches and the rest is path chars/spaces (the
                // spaces are exactly why it was quoted).
                Match innerMatch = matchAt(inner, 0);
                bool restOk = innerMatch.start == 0;
                for (QChar c : inner)
                    if (!isPathChar(c) && !isSep(c) && c != ' ' &&
                        c != ':')
                        restOk = false;
                if (restOk) {
                    Match m = innerMatch;
                    m.start = i + 1;
                    m.end = close;
                    int dummy = 0;
                    m.path = stripLineSuffix(inner, &dummy);
                    out.append(m);
                    i = close + 1;
                    continue;
                }
            }
        }
        if (i == 0 || isBoundary(text[i - 1])) {
            Match m = matchAt(text, i);
            if (m.start >= 0) {
                out.append(m);
                i = m.end;
                continue;
            }
        }
        ++i;
    }
    return out;
}

inline Match pathAt(const QString &text, int pos) {
    for (const Match &m : findPaths(text))
        if (pos >= m.start && pos < m.end) return m;
    return Match();
}

// --- Quoting for insertion (paste / drag-drop) -------------------
// Bare when every char is shell-safe; otherwise quoted per shell.
// Unknown (agent TUI input): POSIX single quotes — pi/agent prompts
// accept them, and PowerShell accepts single-quoted literals too
// (embedded-quote escaping differs, hence the explicit kinds).
inline bool isBareSafe(const QString &path, Shell shell) {
    if (path.isEmpty()) return false;
    for (QChar c : path) {
        if (c.isLetterOrNumber()) continue;
        switch (c.unicode()) {
        case '.': case '_': case '-': case '/': case ':': case '~':
        case '+': case '@': case '%': case '=': case ',':
            continue;
        case '\\':
            if (shell == Shell::PowerShell || shell == Shell::Cmd ||
                shell == Shell::Unknown)
                continue;
            return false; // POSIX: backslash escapes
        default:
            return false;
        }
    }
    return true;
}

inline QString quotePath(const QString &path, Shell shell) {
    if (isBareSafe(path, shell)) return path;
    switch (shell) {
    case Shell::PowerShell: {
        QString out = path;
        out.replace('\'', QStringLiteral("''"));
        return '\'' + out + '\'';
    }
    case Shell::Cmd: {
        // Windows file names cannot contain '"', so plain double
        // quotes are exact. (%VAR% still expands in cmd — a known
        // cmd limitation, noted in README.)
        return '"' + path + '"';
    }
    case Shell::Posix:
    case Shell::Unknown: {
        QString out = path;
        out.replace('\'', QStringLiteral("'\\''"));
        return '\'' + out + '\'';
    }
    }
    return path;
}

inline QString quotePaths(const QStringList &paths, Shell shell) {
    QStringList out;
    for (const QString &p : paths) out.append(quotePath(p, shell));
    return out.join(' ');
}

// Guess the shell from session facts (title/runtime/kind + cwd
// shape). Unknown when nothing determinable — caller still quotes
// safely for agent input.
inline Shell guessShell(const QString &title, const QString &runtime,
                        bool isShell, const QString &cwd) {
    QString hay = (title + ' ' + runtime).toLower();
    if (hay.contains(QStringLiteral("powershell")) ||
        hay.contains(QStringLiteral("pwsh")))
        return Shell::PowerShell;
    QStringList words = hay.split(QRegularExpression(
        QStringLiteral("[^a-z0-9]+")), Qt::SkipEmptyParts);
    if (hay.contains(QStringLiteral("cmd.exe")) ||
        words.contains(QStringLiteral("cmd")) ||
        hay.contains(QStringLiteral("command prompt")))
        return Shell::Cmd;
    if (hay.contains(QStringLiteral("bash")) ||
        hay.contains(QStringLiteral("zsh")) ||
        hay.contains(QStringLiteral("fish")))
        return Shell::Posix;
    if (!isShell) return Shell::Unknown; // agent TUI
    // Shell session, unknown flavour: cwd shape decides the OS
    // family; Windows default shell for Runner hosts is
    // PowerShell, POSIX hosts get POSIX quoting.
    if (cwd.size() > 2 && cwd[1] == ':' &&
        (cwd[2] == '\\' || cwd[2] == '/'))
        return Shell::PowerShell;
    if (cwd.startsWith('/')) return Shell::Posix;
    return Shell::Unknown;
}

} // namespace pathdetect
