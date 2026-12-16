#include "terminal.h"
#include <QFontMetrics>
#include <QGuiApplication>
#include <QInputMethod>
#include <QKeyEvent>
#include <QPainter>
#include <QWheelEvent>

// Light terminal palette: upstream Runner Light pairs with the
// Rosé Pine Dawn terminal palette (runner-terminal palette.rs).
static const QColor kBg(0xf5, 0xf1, 0xeb);
static const QColor kFg(0x57, 0x52, 0x79);
static const QColor kCursor(0x57, 0x52, 0x79);

TerminalWidget::TerminalWidget(QWidget *parent) : QWidget(parent) {
    setFocusPolicy(Qt::StrongFocus);
    setAttribute(Qt::WA_InputMethodEnabled, true);
    font_ = QFont("Cascadia Mono", 11);
    font_.setStyleHint(QFont::Monospace);
    font_.setFixedPitch(true);
    updateCellSize();
    ensureScreen();
}

void TerminalWidget::updateCellSize() {
    QFontMetrics fm(font_);
    cellW_ = qMax(1, fm.horizontalAdvance('M'));
    cellH_ = qMax(1, fm.height());
}

TerminalWidget::Line TerminalWidget::blankLine() const {
    Line line(cols_);
    for (auto &c : line) { c.bg = pen_.bg; }
    return line;
}

void TerminalWidget::ensureScreen() {
    while (screen_.size() < rows_) screen_.append(blankLine());
    screen_.resize(rows_);
    for (auto &line : screen_) line.resize(cols_);
    scrollBottom_ = qMin(scrollBottom_, rows_ - 1);
}

void TerminalWidget::resetTerminal() {
    pen_ = Cell();
    inverse_ = false;
    altActive_ = false;
    mouseReporting_ = mouseSgr_ = appCursorKeys_ = false;
    wheelAccum_ = 0;
    altScreen_.clear();
    scrollback_.clear();
    screen_.clear();
    cx_ = cy_ = 0;
    scrollTop_ = 0;
    scrollBottom_ = rows_ - 1;
    wrapPending_ = false;
    scrollOffset_ = 0;
    preceding_.clear();
    parse_ = Parse::Ground;
    pendingUtf8_.clear();
    ensureScreen();
    update();
}

void TerminalWidget::setGridSize(int cols, int rows) {
    cols = qBound(20, cols, 512);
    rows = qBound(8, rows, 256);
    if (cols == cols_ && rows == rows_) return;
    cols_ = cols; rows_ = rows;
    ensureScreen();
    cx_ = qMin(cx_, cols_ - 1);
    cy_ = qMin(cy_, rows_ - 1);
    scrollTop_ = 0; scrollBottom_ = rows_ - 1;
    update();
}

void TerminalWidget::resizeEvent(QResizeEvent *) {
    int cols = qMax(20, width() / cellW_);
    int rows = qMax(8, height() / cellH_);
    if (cols != cols_ || rows != rows_) {
        setGridSize(cols, rows);
        emit gridSizeChanged(cols_, rows_);
    }
}

int TerminalWidget::charWidth(const QString &ch) {
    if (ch.isEmpty()) return 0;
    uint cp = ch.unicode()->unicode();
    if (ch.size() > 1) cp = ch.toUcs4().value(0);
    // East Asian Wide / Fullwidth ranges (approximation).
    if ((cp >= 0x1100 && cp <= 0x115F) || (cp >= 0x2E80 && cp <= 0xA4CF) ||
        (cp >= 0xAC00 && cp <= 0xD7A3) || (cp >= 0xF900 && cp <= 0xFAFF) ||
        (cp >= 0xFE30 && cp <= 0xFE6F) || (cp >= 0xFF00 && cp <= 0xFF60) ||
        (cp >= 0x1F300 && cp <= 0x1F9FF) || (cp >= 0x20000 && cp <= 0x3FFFD))
        return 2;
    return 1;
}

void TerminalWidget::scrollUp(int n, bool toScrollback) {
    for (int i = 0; i < n; ++i) {
        if (toScrollback && scrollTop_ == 0 && !altActive_) {
            scrollback_.append(screen_[scrollTop_]);
            if (scrollback_.size() > 3000) scrollback_.removeFirst();
        }
        screen_.remove(scrollTop_);
        screen_.insert(scrollBottom_, blankLine());
    }
}

void TerminalWidget::scrollDown(int n) {
    for (int i = 0; i < n; ++i) {
        screen_.remove(scrollBottom_);
        screen_.insert(scrollTop_, blankLine());
    }
}

void TerminalWidget::lineFeed() {
    wrapPending_ = false;
    if (cy_ == scrollBottom_) scrollUp(1, true);
    else if (cy_ < rows_ - 1) cy_++;
}

void TerminalWidget::putChar(const QString &ch) {
    int w = charWidth(ch);
    if (w == 0) return;
    if (wrapPending_) { cx_ = 0; lineFeed(); }
    if (cx_ + w > cols_) { cx_ = 0; lineFeed(); }
    Cell cell = pen_;
    cell.text = ch;
    cell.wide = (w == 2);
    if (inverse_) std::swap(cell.fg, cell.bg);
    screen_[cy_][cx_] = cell;
    if (w == 2 && cx_ + 1 < cols_) {
        Cell spacer = cell;
        spacer.text = "";
        spacer.spacer = true;
        screen_[cy_][cx_ + 1] = spacer;
    }
    preceding_ = ch;
    cx_ += w;
    if (cx_ >= cols_) { cx_ = cols_ - 1; wrapPending_ = true; }
    scrollOffset_ = 0;
}

QColor TerminalWidget::color256(int n) const {
    static const QColor base[16] = {
        {0xf2,0xe9,0xe1},{0xb4,0x63,0x7a},{0x28,0x69,0x83},{0xea,0x9d,0x34},
        {0x56,0x94,0x9f},{0x90,0x7a,0xa9},{0xd7,0x82,0x7e},{0x57,0x52,0x79},
        {0x98,0x93,0xa5},{0xb4,0x63,0x7a},{0x28,0x69,0x83},{0xea,0x9d,0x34},
        {0x56,0x94,0x9f},{0x90,0x7a,0xa9},{0xd7,0x82,0x7e},{0x57,0x52,0x79}};
    if (n < 16) return base[n];
    if (n >= 232) { int v = 8 + (n - 232) * 10; return QColor(v, v, v); }
    n -= 16;
    auto c = [](int v) { return v == 0 ? 0 : 55 + v * 40; };
    return QColor(c(n / 36), c((n / 6) % 6), c(n % 6));
}

void TerminalWidget::applySgr(const QVector<int> &params) {
    QVector<int> p = params.isEmpty() ? QVector<int>{0} : params;
    for (int i = 0; i < p.size(); ++i) {
        int v = p[i];
        if (v == 0) { pen_ = Cell(); inverse_ = false; }
        else if (v == 1) pen_.bold = true;
        else if (v == 7) inverse_ = true;
        else if (v == 22) pen_.bold = false;
        else if (v == 27) inverse_ = false;
        else if (v >= 30 && v <= 37) pen_.fg = color256(v - 30);
        else if (v == 39) pen_.fg = kFg;
        else if (v >= 40 && v <= 47) pen_.bg = color256(v - 40);
        else if (v == 49) pen_.bg = kBg;
        else if (v >= 90 && v <= 97) pen_.fg = color256(v - 90 + 8);
        else if (v >= 100 && v <= 107) pen_.bg = color256(v - 100 + 8);
        else if ((v == 38 || v == 48) && i + 1 < p.size()) {
            QColor color;
            if (p[i + 1] == 5 && i + 2 < p.size()) { color = color256(p[i + 2]); i += 2; }
            else if (p[i + 1] == 2 && i + 4 < p.size()) {
                color = QColor(p[i + 2], p[i + 3], p[i + 4]); i += 4;
            } else continue;
            if (v == 38) pen_.fg = color; else pen_.bg = color;
        }
    }
}

void TerminalWidget::handleCsi(char finalByte) {
    QVector<int> params;
    for (const auto &part : QString::fromLatin1(csiParams_).split(';'))
        params.append(part.isEmpty() ? -1 : part.toInt());
    auto param = [&](int idx, int def) {
        return idx < params.size() && params[idx] > 0 ? params[idx] : def;
    };
    if (csiPrivate_) {
        bool set = finalByte == 'h';
        for (int v : params) {
            if (v == 1049 || v == 47 || v == 1047) {
                if (set && !altActive_) {
                    altScreen_ = screen_;
                    screen_.clear(); ensureScreen();
                    altActive_ = true;
                } else if (!set && altActive_) {
                    screen_ = altScreen_;
                    altScreen_.clear();
                    altActive_ = false;
                    ensureScreen();
                }
            } else if (v == 25) cursorVisible_ = set;
            else if (v == 1) appCursorKeys_ = set;
            else if (v == 1000 || v == 1002 || v == 1003) mouseReporting_ = set;
            else if (v == 1006) mouseSgr_ = set;
        }
        return;
    }
    switch (finalByte) {
    case 'A': cy_ = qMax(0, cy_ - param(0, 1)); wrapPending_ = false; break;
    case 'B': cy_ = qMin(rows_ - 1, cy_ + param(0, 1)); wrapPending_ = false; break;
    case 'C': cx_ = qMin(cols_ - 1, cx_ + param(0, 1)); wrapPending_ = false; break;
    case 'D': cx_ = qMax(0, cx_ - param(0, 1)); wrapPending_ = false; break;
    case 'E': cy_ = qMin(rows_ - 1, cy_ + param(0, 1)); cx_ = 0; break;
    case 'F': cy_ = qMax(0, cy_ - param(0, 1)); cx_ = 0; break;
    case 'G': cx_ = qBound(0, param(0, 1) - 1, cols_ - 1); break;
    case 'd': cy_ = qBound(0, param(0, 1) - 1, rows_ - 1); break;
    case 'H': case 'f':
        cy_ = qBound(0, param(0, 1) - 1, rows_ - 1);
        cx_ = qBound(0, param(1, 1) - 1, cols_ - 1);
        wrapPending_ = false;
        break;
    case 'J': {
        int mode = params.value(0, 0); if (mode < 0) mode = 0;
        if (mode == 0) {
            for (int x = cx_; x < cols_; ++x) screen_[cy_][x] = Cell();
            for (int y = cy_ + 1; y < rows_; ++y) screen_[y] = blankLine();
        } else if (mode == 1) {
            for (int y = 0; y < cy_; ++y) screen_[y] = blankLine();
            for (int x = 0; x <= cx_; ++x) screen_[cy_][x] = Cell();
        } else {
            for (int y = 0; y < rows_; ++y) screen_[y] = blankLine();
            if (mode == 3) scrollback_.clear();
        }
        break;
    }
    case 'K': {
        int mode = params.value(0, 0); if (mode < 0) mode = 0;
        int from = mode == 1 ? 0 : (mode == 2 ? 0 : cx_);
        int to = mode == 1 ? cx_ : cols_ - 1;
        for (int x = from; x <= to; ++x) { screen_[cy_][x] = Cell(); screen_[cy_][x].bg = pen_.bg; }
        break;
    }
    case 'L': // insert lines
        if (cy_ >= scrollTop_ && cy_ <= scrollBottom_) {
            int saveTop = scrollTop_; scrollTop_ = cy_;
            scrollDown(param(0, 1)); scrollTop_ = saveTop;
        }
        break;
    case 'M': // delete lines
        if (cy_ >= scrollTop_ && cy_ <= scrollBottom_) {
            int saveTop = scrollTop_; scrollTop_ = cy_;
            scrollUp(param(0, 1), false); scrollTop_ = saveTop;
        }
        break;
    case 'P': { // delete chars
        int n = param(0, 1);
        auto &line = screen_[cy_];
        for (int x = cx_; x < cols_; ++x)
            line[x] = x + n < cols_ ? line[x + n] : Cell();
        break;
    }
    case '@': { // insert blank chars
        int n = param(0, 1);
        auto &line = screen_[cy_];
        for (int x = cols_ - 1; x >= cx_; --x)
            line[x] = x - n >= cx_ ? line[x - n] : Cell();
        break;
    }
    case 'X':
        for (int x = cx_; x < qMin(cols_, cx_ + param(0, 1)); ++x) screen_[cy_][x] = Cell();
        break;
    case 'S': scrollUp(param(0, 1), true); break;
    case 'T': scrollDown(param(0, 1)); break;
    case 'r':
        scrollTop_ = qBound(0, param(0, 1) - 1, rows_ - 1);
        scrollBottom_ = qBound(scrollTop_, param(1, rows_) - 1, rows_ - 1);
        cx_ = cy_ = 0;
        break;
    case 's': savedX_ = cx_; savedY_ = cy_; break;
    case 'u': cx_ = savedX_; cy_ = savedY_; break;
    case 'm': {
        QVector<int> clean;
        for (int v : params) clean.append(v < 0 ? 0 : v);
        applySgr(clean);
        break;
    }
    case 'b': // REP: repeat preceding graphic char
        if (!preceding_.isEmpty()) {
            int n = qMin(param(0, 1), 100000);
            QString ch = preceding_;
            for (int i = 0; i < n; ++i) putChar(ch);
        }
        break;
    default: break;
    }
}

void TerminalWidget::feed(const QByteArray &data) {
    QByteArray buf = pendingUtf8_ + data;
    pendingUtf8_.clear();
    int i = 0;
    while (i < buf.size()) {
        unsigned char byte = buf[i];
        switch (parse_) {
        case Parse::Ground:
            if (byte == 0x1B) { parse_ = Parse::Esc; i++; }
            else if (byte == '\r') { cx_ = 0; wrapPending_ = false; i++; }
            else if (byte == '\n' || byte == 0x0B || byte == 0x0C) { lineFeed(); i++; }
            else if (byte == '\b') { cx_ = qMax(0, cx_ - 1); wrapPending_ = false; i++; }
            else if (byte == '\t') { cx_ = qMin(cols_ - 1, (cx_ / 8 + 1) * 8); i++; }
            else if (byte < 0x20 || byte == 0x7F) { i++; }
            else {
                int len = byte < 0x80 ? 1 : byte >= 0xF0 ? 4 : byte >= 0xE0 ? 3 : byte >= 0xC0 ? 2 : 0;
                if (len == 0) { i++; continue; }
                if (i + len > buf.size()) { pendingUtf8_ = buf.mid(i); i = buf.size(); break; }
                putChar(QString::fromUtf8(buf.mid(i, len)));
                i += len;
            }
            break;
        case Parse::Esc:
            if (byte == '[') { parse_ = Parse::Csi; csiParams_.clear(); csiPrivate_ = false; i++; }
            else if (byte == ']' || byte == 'P' || byte == 'X' || byte == '^' || byte == '_') {
                parse_ = Parse::Osc; i++;
            } else if (byte == '(' || byte == ')' || byte == '*' || byte == '+' || byte == '#') {
                parse_ = Parse::Charset; i++;
            } else if (byte == '7') { savedX_ = cx_; savedY_ = cy_; parse_ = Parse::Ground; i++; }
            else if (byte == '8') { cx_ = savedX_; cy_ = savedY_; parse_ = Parse::Ground; i++; }
            else if (byte == 'M') { // reverse index
                if (cy_ == scrollTop_) scrollDown(1); else cy_ = qMax(0, cy_ - 1);
                parse_ = Parse::Ground; i++;
            } else if (byte == 'D') { lineFeed(); parse_ = Parse::Ground; i++; }
            else if (byte == 'E') { cx_ = 0; lineFeed(); parse_ = Parse::Ground; i++; }
            else if (byte == 'c') { resetTerminal(); i++; }
            else { parse_ = Parse::Ground; i++; }
            break;
        case Parse::Charset:
            parse_ = Parse::Ground; i++;
            break;
        case Parse::Osc:
            if (byte == 0x07) { parse_ = Parse::Ground; i++; }
            else if (byte == 0x1B && i + 1 < buf.size() && buf[i + 1] == '\\') {
                parse_ = Parse::Ground; i += 2;
            } else if (byte == 0x1B && i + 1 >= buf.size()) {
                pendingUtf8_ = buf.mid(i); i = buf.size();
            } else i++;
            break;
        case Parse::Csi:
            if (byte >= 0x40 && byte <= 0x7E) {
                handleCsi(char(byte));
                parse_ = Parse::Ground;
                i++;
            } else {
                if (byte == '?') csiPrivate_ = true;
                else if (byte >= 0x30 && byte <= 0x3F) csiParams_.append(char(byte));
                i++;
            }
            break;
        }
    }
    update();
    if (hasFocus())
        QGuiApplication::inputMethod()->update(Qt::ImCursorRectangle);
}

void TerminalWidget::paintEvent(QPaintEvent *) {
    QPainter painter(this);
    painter.fillRect(rect(), kBg);
    painter.setFont(font_);
    QFont boldFont = font_;
    boldFont.setBold(true);
    int total = scrollback_.size() + rows_;
    int startLine = total - rows_ - scrollOffset_;
    QFontMetrics fm(font_);
    int baseline = fm.ascent();
    for (int row = 0; row < rows_; ++row) {
        int idx = startLine + row;
        const Line *line = nullptr;
        if (idx >= 0 && idx < scrollback_.size()) line = &scrollback_[idx];
        else if (idx >= scrollback_.size() && idx < total) line = &screen_[idx - scrollback_.size()];
        if (!line) continue;
        for (int x = 0; x < qMin(cols_, line->size()); ++x) {
            const Cell &cell = (*line)[x];
            QRect rect(x * cellW_, row * cellH_, cellW_ * (cell.wide ? 2 : 1), cellH_);
            if (cell.bg != kBg) painter.fillRect(rect, cell.bg);
            if (!cell.spacer && !cell.text.trimmed().isEmpty()) {
                painter.setFont(cell.bold ? boldFont : font_);
                painter.setPen(cell.fg);
                painter.drawText(rect.x(), rect.y() + baseline, cell.text);
            }
        }
    }
    if (cursorVisible_ && scrollOffset_ == 0 && hasFocus()) {
        QRect rect(cx_ * cellW_, cy_ * cellH_, cellW_, cellH_);
        painter.fillRect(rect, kCursor);
        if (cy_ < screen_.size() && cx_ < screen_[cy_].size()) {
            painter.setPen(kBg);
            painter.setFont(font_);
            painter.drawText(rect.x(), rect.y() + baseline, screen_[cy_][cx_].text);
        }
    }
    if (!preedit_.isEmpty() && scrollOffset_ == 0) {
        int w = 0;
        for (const QChar &ch : preedit_) w += charWidth(QString(ch));
        QRect rect(cx_ * cellW_, cy_ * cellH_, qMax(cellW_, w * cellW_), cellH_);
        painter.fillRect(rect, QColor(0xdf, 0xda, 0xd9)); // selection
        painter.setPen(kFg);
        QFont underline = font_;
        underline.setUnderline(true);
        painter.setFont(underline);
        painter.drawText(rect.x(), rect.y() + baseline, preedit_);
    }
}

void TerminalWidget::wheelEvent(QWheelEvent *event) {
    // One notch (120) = 3 lines; carry sub-notch deltas (trackpads).
    int delta = event->angleDelta().y();
    if (delta == 0) delta = event->pixelDelta().y() * 2;
    if (delta == 0) { event->ignore(); return; }
    wheelAccum_ += delta;
    int lines = wheelAccum_ / 40;
    if (lines == 0) { event->accept(); return; }
    wheelAccum_ -= lines * 40;
    lines = qBound(-30, lines, 30);
    bool up = lines > 0;
    int count = qAbs(lines);
    bool shift = event->modifiers() & Qt::ShiftModifier;
    if (!shift && mouseReporting_) {
        // Agent TUIs (pi/Codex/Claude) enable mouse reporting and
        // scroll themselves: forward SGR wheel (64=up, 65=down)
        // at the pointer cell; X10 encoding if SGR not enabled.
        int col = qBound(1, int(event->position().x()) / cellW_ + 1, cols_);
        int row = qBound(1, int(event->position().y()) / cellH_ + 1, rows_);
        QByteArray out;
        for (int i = 0; i < count; ++i) {
            if (mouseSgr_) {
                out += QStringLiteral("\x1b[<%1;%2;%3M")
                           .arg(up ? 64 : 65).arg(col).arg(row).toLatin1();
            } else {
                out += "\x1b[M";
                out += char((up ? 64 : 65) + 32);
                out += char(qMin(col, 223) + 32);
                out += char(qMin(row, 223) + 32);
            }
        }
        scrollOffset_ = 0;
        emit inputBytes(out);
    } else if (!shift && altActive_) {
        // Alt-screen without mouse mode: arrow keys, like the
        // iOS client (DECCKM-aware).
        QByteArray key = appCursorKeys_ ? (up ? "\x1bOA" : "\x1bOB")
                                        : (up ? "\x1b[A" : "\x1b[B");
        QByteArray out;
        for (int i = 0; i < count; ++i) out += key;
        scrollOffset_ = 0;
        emit inputBytes(out);
    } else {
        // Normal screen (or Shift override): local scrollback.
        scrollOffset_ = qBound(0, scrollOffset_ + lines,
                               int(scrollback_.size()));
        update();
    }
    event->accept();
}

void TerminalWidget::mousePressEvent(QMouseEvent *) { setFocus(); }

bool TerminalWidget::event(QEvent *e) {
    if (e->type() == QEvent::InputMethod) {
        auto *ime = static_cast<QInputMethodEvent *>(e);
        preedit_ = ime->preeditString();
        if (!ime->commitString().isEmpty()) {
            preedit_.clear();
            emit inputBytes(ime->commitString().toUtf8());
        }
        update();
        return true;
    }
    return QWidget::event(e);
}

// The IME candidate window anchors to ImCursorRectangle; without
// this Qt reports the widget origin and candidates land top-left.
QVariant TerminalWidget::inputMethodQuery(Qt::InputMethodQuery query) const {
    switch (query) {
    case Qt::ImEnabled:
        return true;
    case Qt::ImCursorRectangle:
        return QRect(cx_ * cellW_, cy_ * cellH_, cellW_, cellH_);
    case Qt::ImFont:
        return font_;
    case Qt::ImCursorPosition:
        return 0;
    case Qt::ImSurroundingText:
        return QString();
    case Qt::ImCurrentSelection:
        return QString();
    default:
        return QWidget::inputMethodQuery(query);
    }
}

void TerminalWidget::focusInEvent(QFocusEvent *event) {
    QWidget::focusInEvent(event);
    QGuiApplication::inputMethod()->update(Qt::ImCursorRectangle);
    update();
}

void TerminalWidget::setTerminalFont(const QFont &font) {
    font_ = font;
    font_.setStyleHint(QFont::Monospace);
    font_.setFixedPitch(true);
    updateCellSize();
    int cols = qMax(20, width() / cellW_);
    int rows = qMax(8, height() / cellH_);
    if (cols != cols_ || rows != rows_) {
        setGridSize(cols, rows);
        emit gridSizeChanged(cols_, rows_);
    }
    QGuiApplication::inputMethod()->update(Qt::ImCursorRectangle);
    update();
}

void TerminalWidget::keyPressEvent(QKeyEvent *event) {
    scrollOffset_ = 0;
    QByteArray out;
    bool ctrl = event->modifiers() & Qt::ControlModifier;
    bool alt = event->modifiers() & Qt::AltModifier;
    switch (event->key()) {
    case Qt::Key_Return: case Qt::Key_Enter: out = "\r"; break;
    case Qt::Key_Backspace: out = "\x7f"; break;
    case Qt::Key_Tab: out = "\t"; break;
    case Qt::Key_Backtab: out = "\x1b[Z"; break;
    case Qt::Key_Escape: out = "\x1b"; break;
    case Qt::Key_Up: out = "\x1b[A"; break;
    case Qt::Key_Down: out = "\x1b[B"; break;
    case Qt::Key_Right: out = "\x1b[C"; break;
    case Qt::Key_Left: out = "\x1b[D"; break;
    case Qt::Key_Home: out = "\x1b[H"; break;
    case Qt::Key_End: out = "\x1b[F"; break;
    case Qt::Key_PageUp: out = "\x1b[5~"; break;
    case Qt::Key_PageDown: out = "\x1b[6~"; break;
    case Qt::Key_Delete: out = "\x1b[3~"; break;
    case Qt::Key_Insert: out = "\x1b[2~"; break;
    case Qt::Key_F1: out = "\x1bOP"; break;
    case Qt::Key_F2: out = "\x1bOQ"; break;
    case Qt::Key_F3: out = "\x1bOR"; break;
    case Qt::Key_F4: out = "\x1bOS"; break;
    case Qt::Key_F5: out = "\x1b[15~"; break;
    case Qt::Key_F6: out = "\x1b[17~"; break;
    case Qt::Key_F7: out = "\x1b[18~"; break;
    case Qt::Key_F8: out = "\x1b[19~"; break;
    case Qt::Key_F9: out = "\x1b[20~"; break;
    case Qt::Key_F10: out = "\x1b[21~"; break;
    case Qt::Key_F11: out = "\x1b[23~"; break;
    case Qt::Key_F12: out = "\x1b[24~"; break;
    default:
        if (ctrl && event->key() >= Qt::Key_A && event->key() <= Qt::Key_Z)
            out = QByteArray(1, char(event->key() - Qt::Key_A + 1));
        else if (ctrl && event->key() == Qt::Key_Space) out = QByteArray(1, '\0');
        else if (!event->text().isEmpty())
            out = event->text().toUtf8();
        break;
    }
    if (!out.isEmpty()) {
        if (alt && out.size() == 1) out.prepend('\x1b');
        emit inputBytes(out);
    }
}
