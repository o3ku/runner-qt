#pragma once
// iTerm2 inline image protocol (OSC 1337;File=...) parsing and sizing.
//
// libghostty-vt 1.0.2 implements the Kitty graphics protocol natively
// (render-state image iterator + kitty graphics storage), but its image
// protocol enum has no iTerm2 entry: OSC 1337 File= sequences are not
// turned into placements by the library. So the terminal widget scans
// the incoming byte stream for OSC 1337;File=...;inline=1 sequences
// itself, decodes them with QImage, and anchors them to absolute
// scrollback rows. Everything else (including OSC 1337 CurrentDir /
// Copy, and File= without inline=1, which is a download request) is
// passed through to libghostty-vt untouched.
//
// This header is pure logic (QtCore only) and unit-tested in
// tests/inline_image_test.cpp. The scanner is stateful: a sequence may
// be split across feed() chunks at any byte boundary.
#include <QByteArray>
#include <QMap>
#include <QSize>
#include <QString>
#include <QVector>

namespace inlineimage {

// One parsed OSC 1337;File= sequence (inline=1 only; others pass
// through as raw bytes).
struct Parsed {
    QMap<QString, QString> args; // lower-cased keys
    QByteArray base64;           // image payload, still encoded
    QString arg(const QString &key, const QString &fallback = QString()) const {
        return args.value(key, fallback);
    }
    bool preserveAspectRatio() const {
        return arg(QStringLiteral("preserveaspectratio"), QStringLiteral("1")) !=
               QStringLiteral("0");
    }
    bool doNotMoveCursor() const {
        return arg(QStringLiteral("donotmovecursor")) == QStringLiteral("1");
    }
};

// A chunk of the input stream, in order: either raw bytes for the VT
// parser, or one inline image to place at the current cursor.
struct Segment {
    bool isImage = false;
    QByteArray bytes; // when !isImage
    Parsed image;     // when isImage
};

class Scanner {
public:
    // Upper bound on one held sequence. A larger File= payload is
    // flushed through as raw bytes (libghostty-vt ignores it) rather
    // than buffered without limit. 48 MiB of base64 is ~36 MiB image.
    static constexpr int kMaxSequenceBytes = 48 * 1024 * 1024;

    QVector<Segment> feed(const QByteArray &data) {
        buffer_ += data;
        QVector<Segment> out;
        static const QByteArray kPrefix = QByteArrayLiteral("\x1b]1337;File=");
        while (true) {
            int at = buffer_.indexOf(kPrefix);
            if (at < 0) {
                // Emit everything except a suffix that could still
                // grow into the prefix with the next chunk.
                int hold = heldSuffix(buffer_, kPrefix);
                emitBytes(&out, buffer_.left(buffer_.size() - hold));
                buffer_ = buffer_.right(hold);
                break;
            }
            if (at > 0) {
                emitBytes(&out, buffer_.left(at));
                buffer_.remove(0, at);
                continue;
            }
            // Buffer starts with the prefix: find the terminator,
            // BEL or ST (ESC \).
            int bel = buffer_.indexOf('\x07', kPrefix.size());
            int st = buffer_.indexOf(QByteArrayLiteral("\x1b\\"), kPrefix.size());
            int end = -1, termLen = 0;
            if (bel >= 0 && (st < 0 || bel < st)) { end = bel; termLen = 1; }
            else if (st >= 0) { end = st; termLen = 2; }
            if (end < 0) {
                if (buffer_.size() > kMaxSequenceBytes) {
                    // Give up holding it; the library ignores the
                    // sequence and the layout simply has no image.
                    emitBytes(&out, buffer_);
                    buffer_.clear();
                }
                break; // wait for more bytes
            }
            QByteArray whole = buffer_.left(end + termLen);
            QByteArray content =
                buffer_.mid(kPrefix.size(), end - kPrefix.size());
            buffer_.remove(0, end + termLen);
            Parsed parsed;
            if (parseContent(content, &parsed) &&
                parsed.arg(QStringLiteral("inline")) == QStringLiteral("1")) {
                Segment seg;
                seg.isImage = true;
                seg.image = parsed;
                out.append(seg);
            } else {
                // Download request (no inline=1) or malformed: hand
                // the original sequence to the library untouched.
                emitBytes(&out, whole);
            }
        }
        return out;
    }

    void reset() { buffer_.clear(); }
    bool hasPending() const { return !buffer_.isEmpty(); }

    static bool parseContent(const QByteArray &content, Parsed *out) {
        int colon = content.indexOf(':');
        if (colon < 0) return false;
        QByteArray argPart = content.left(colon);
        out->base64 = content.mid(colon + 1).trimmed();
        for (const QByteArray &pair : argPart.split(';')) {
            int eq = pair.indexOf('=');
            if (eq <= 0) continue;
            QString key = QString::fromLatin1(pair.left(eq)).trimmed().toLower();
            QString value = QString::fromLatin1(pair.mid(eq + 1)).trimmed();
            out->args.insert(key, value);
        }
        return !out->base64.isEmpty();
    }

private:
    QByteArray buffer_;

    static void emitBytes(QVector<Segment> *out, const QByteArray &bytes) {
        if (bytes.isEmpty()) return;
        if (!out->isEmpty() && !out->last().isImage) {
            out->last().bytes += bytes;
            return;
        }
        Segment seg;
        seg.bytes = bytes;
        out->append(seg);
    }

    // Length of the longest suffix of `data` that is a proper prefix
    // of `prefix` (so it might complete in the next chunk).
    static int heldSuffix(const QByteArray &data, const QByteArray &prefix) {
        int maxHold = qMin(data.size(), int(prefix.size()) - 1);
        for (int n = maxHold; n > 0; --n) {
            if (data.right(n) == prefix.left(n)) return n;
        }
        return 0;
    }
};

// Display size for an inline image, iTerm2 semantics:
//   width/height: "auto" | "<n>" (cells) | "<n>px" | "<n>%" (of grid)
//   preserveAspectRatio=1 (default): fit inside the requested box
//   both auto: natural size, scaled down to the grid width if wider
inline QSize displaySize(const Parsed &parsed, const QSize &naturalPx,
                         int cellW, int cellH, int cols, int rows) {
    auto resolve = [](const QString &spec, int cell, int gridPx) -> int {
        QString s = spec.trimmed().toLower();
        if (s.isEmpty() || s == QStringLiteral("auto")) return -1;
        bool ok = false;
        if (s.endsWith(QStringLiteral("px"))) {
            int v = s.chopped(2).toInt(&ok);
            return ok && v > 0 ? v : -1;
        }
        if (s.endsWith(QLatin1Char('%'))) {
            int v = s.chopped(1).toInt(&ok);
            return ok && v > 0 ? qMax(1, gridPx * v / 100) : -1;
        }
        int v = s.toInt(&ok); // cells
        return ok && v > 0 ? v * cell : -1;
    };
    int wantW = resolve(parsed.arg(QStringLiteral("width")), cellW, cols * cellW);
    int wantH =
        resolve(parsed.arg(QStringLiteral("height")), cellH, rows * cellH);
    int natW = qMax(1, naturalPx.width());
    int natH = qMax(1, naturalPx.height());
    bool preserve = parsed.preserveAspectRatio();
    QSize out;
    if (wantW < 0 && wantH < 0) {
        out = QSize(natW, natH);
        int gridW = cols * cellW;
        if (out.width() > gridW)
            out = QSize(gridW, qMax(1, natH * gridW / natW));
    } else if (wantW >= 0 && wantH < 0) {
        out = QSize(wantW, preserve ? qMax(1, natH * wantW / natW) : natH);
    } else if (wantW < 0 && wantH >= 0) {
        out = QSize(preserve ? qMax(1, natW * wantH / natH) : natW, wantH);
    } else if (preserve) {
        // Fit inside the box, keeping the aspect ratio.
        if (wantW * natH <= wantH * natW)
            out = QSize(wantW, qMax(1, natH * wantW / natW));
        else
            out = QSize(qMax(1, natW * wantH / natH), wantH);
    } else {
        out = QSize(wantW, wantH);
    }
    return QSize(qMax(1, out.width()), qMax(1, out.height()));
}

} // namespace inlineimage
