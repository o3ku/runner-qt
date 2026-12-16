#pragma once
#include <QColor>
#include <QString>
#include <QFont>
#include <QVector>
#include <QWidget>

// Minimal VT renderer for the prototype (not libghostty-vt):
// grid of cells, SGR colors (16/256/truecolor), alt screen,
// scroll region, scrollback, REP expansion. Enough for agent TUIs.
class TerminalWidget : public QWidget {
    Q_OBJECT
public:
    explicit TerminalWidget(QWidget *parent = nullptr);
    void feed(const QByteArray &data);
    void resetTerminal();
    void setGridSize(int cols, int rows);
    int cols() const { return cols_; }
    int rows() const { return rows_; }
    void setPrecedingChar(const QString &ch) { preceding_ = ch; }
    void setTerminalFont(const QFont &font);
    QFont terminalFont() const { return font_; }
    QString precedingChar() const { return preceding_; }
signals:
    void inputBytes(const QByteArray &data);
    void gridSizeChanged(int cols, int rows);
protected:
    void paintEvent(QPaintEvent *) override;
    void keyPressEvent(QKeyEvent *) override;
    void resizeEvent(QResizeEvent *) override;
    void wheelEvent(QWheelEvent *) override;
    void mousePressEvent(QMouseEvent *) override;
    bool event(QEvent *) override;
    QVariant inputMethodQuery(Qt::InputMethodQuery query) const override;
    void focusInEvent(QFocusEvent *) override;
private:
    struct Cell {
        QString text = " ";
        QColor fg = QColor(0x57, 0x52, 0x79);
        QColor bg = QColor(0xf5, 0xf1, 0xeb);
        bool bold = false;
        bool wide = false;
        bool spacer = false;
    };
    using Line = QVector<Cell>;
    int cols_ = 80, rows_ = 24;
    QVector<Line> screen_, altScreen_, scrollback_;
    bool altActive_ = false;
    bool mouseReporting_ = false; // DECSET 1000/1002/1003
    bool mouseSgr_ = false;       // DECSET 1006
    bool appCursorKeys_ = false;  // DECSET 1 (DECCKM)
    int wheelAccum_ = 0;          // sub-notch wheel delta carry
    int cx_ = 0, cy_ = 0, savedX_ = 0, savedY_ = 0;
    int scrollTop_ = 0, scrollBottom_ = 23;
    Cell pen_;
    bool inverse_ = false;
    bool wrapPending_ = false;
    bool cursorVisible_ = true;
    int scrollOffset_ = 0; // lines scrolled back
    QString preceding_;
    QString preedit_;
    QByteArray pendingUtf8_;
    // parser state
    enum class Parse { Ground, Esc, Csi, Osc, Charset } parse_ = Parse::Ground;
    QByteArray csiParams_;
    bool csiPrivate_ = false;
    int cellW_ = 9, cellH_ = 18;
    QFont font_;

    Line blankLine() const;
    void ensureScreen();
    void putChar(const QString &ch);
    void lineFeed();
    void scrollUp(int n, bool toScrollback);
    void scrollDown(int n);
    void handleCsi(char finalByte);
    void applySgr(const QVector<int> &params);
    QColor color256(int n) const;
    static int charWidth(const QString &ch);
    void updateCellSize();
};
