#pragma once
#include <QFont>
#include <QPoint>
#include <QRect>
#include <QString>
#include <QVector>
#include <QWidget>

class QLineEdit;
class QLabel;
class QTimer;
class QToolButton;

// Opaque libghostty-vt handles (vendor/libghostty-vt/include).
struct GhosttyTerminalImpl;
struct GhosttyRenderStateImpl;
struct GhosttyRenderStateRowIteratorImpl;
struct GhosttyRenderStateRowCellsImpl;
struct GhosttyKeyEncoderImpl;
struct GhosttyKeyEventImpl;
struct GhosttyMouseEncoderImpl;
struct GhosttyMouseEventImpl;
struct GhosttySelectionGestureImpl;
struct GhosttySearchImpl;

// Terminal widget backed by libghostty-vt 1.0.2 (static): VT parsing,
// scrollback, alt screen, render-state snapshots, selection gestures,
// search, and key/mouse/paste/focus encoders come from the library.
// This widget owns rendering (Rosé Pine Dawn), the find bar, clipboard,
// plain-text URL detection, and Ctrl+click link opening.
class TerminalWidget : public QWidget {
    Q_OBJECT
public:
    explicit TerminalWidget(QWidget *parent = nullptr);
    ~TerminalWidget() override;
    void feed(const QByteArray &data);
    void resetTerminal();
    void setGridSize(int cols, int rows);
    int cols() const { return cols_; }
    int rows() const { return rows_; }
    // Snapshot restore: the host reports the last printed char before
    // the unfinished tail (for REP). libghostty-vt tracks the preceding
    // grapheme itself for everything fed through feed(), so this is
    // only kept for API compatibility / diagnostics.
    void setPrecedingChar(const QString &ch) { preceding_ = ch; }
    QString precedingChar() const { return preceding_; }
    void setTerminalFont(const QFont &font);
    QFont terminalFont() const { return font_; }
    void setAutoCopy(bool on) { autoCopy_ = on; }
    int cellWidthPx() const { return cellW_; }
    int cellHeightPx() const { return cellH_; }
    bool autoCopy() const { return autoCopy_; }
signals:
    void inputBytes(const QByteArray &data);
    void gridSizeChanged(int cols, int rows);
protected:
    void paintEvent(QPaintEvent *) override;
    void keyPressEvent(QKeyEvent *) override;
    void keyReleaseEvent(QKeyEvent *) override;
    void resizeEvent(QResizeEvent *) override;
    void wheelEvent(QWheelEvent *) override;
    void mousePressEvent(QMouseEvent *) override;
    void mouseMoveEvent(QMouseEvent *) override;
    void mouseReleaseEvent(QMouseEvent *) override;
    void mouseDoubleClickEvent(QMouseEvent *) override;
    void leaveEvent(QEvent *) override;
    void contextMenuEvent(QContextMenuEvent *) override;
    bool event(QEvent *) override;
    bool eventFilter(QObject *watched, QEvent *event) override;
    QVariant inputMethodQuery(Qt::InputMethodQuery query) const override;
    void focusInEvent(QFocusEvent *) override;
    void focusOutEvent(QFocusEvent *) override;
private:
    struct LinkSpan {
        int row = -1, startCol = 0, endCol = 0; // viewport coords, end excl.
        QString url;
    };

    int cols_ = 80, rows_ = 24;
    int cellW_ = 9, cellH_ = 18;
    QFont font_;
    QString preceding_;
    QString preedit_;
    bool autoCopy_ = false;

    GhosttyTerminalImpl *term_ = nullptr;
    GhosttyRenderStateImpl *render_ = nullptr;
    GhosttyRenderStateRowIteratorImpl *rowIter_ = nullptr;
    GhosttyRenderStateRowCellsImpl *rowCells_ = nullptr;
    GhosttyKeyEncoderImpl *keyEnc_ = nullptr;
    GhosttyKeyEventImpl *keyEvent_ = nullptr;
    GhosttyMouseEncoderImpl *mouseEnc_ = nullptr;
    GhosttyMouseEventImpl *mouseEvent_ = nullptr;
    GhosttySelectionGestureImpl *gesture_ = nullptr;
    GhosttySearchImpl *search_ = nullptr;

    // Cursor cell (viewport coords) from the last render snapshot,
    // for the IME candidate rectangle. -1 when not in the viewport.
    int cursorCol_ = 0, cursorRow_ = 0;
    bool cursorInViewport_ = true;

    // Mouse interaction state.
    bool selecting_ = false;     // local selection drag in progress
    bool mouseForward_ = false;  // forwarding press/drag/release to the app
    int wheelAccum_ = 0;
    QTimer *autoscrollTimer_ = nullptr;

    // Hover link (OSC 8 or plain-text URL) under the pointer.
    LinkSpan hoverLink_;
    bool ctrlHeld_ = false;

    // Find bar (child overlay, top-right).
    QWidget *findBar_ = nullptr;
    QLineEdit *findEdit_ = nullptr;
    QLabel *findCount_ = nullptr;
    bool findOpen_ = false;

    void createTerminal();
    void applyTheme();
    void updateCellSize();
    void syncGridToWidget();
    void scrollToBottom();
    bool viewportPinned() const;
    bool mouseTracking() const;
    bool altScreen() const;
    bool modeEnabled(int mode) const;

    // Input encoding (library encoders; false = nothing to send).
    bool encodeKey(QKeyEvent *event, bool release, QByteArray *out);
    bool encodeMouse(int action, int button, Qt::KeyboardModifiers mods,
                     const QPointF &pos, QByteArray *out);
    void sendFocus(bool gained);

    // Selection / clipboard / paste.
    void gesturePress(const QPoint &pos);
    void gestureDrag(const QPoint &pos);
    void gestureRelease(const QPoint &pos);
    bool hasSelection() const;
    QString selectionText() const;
    void copySelection();
    void clearSelection();
    void pasteClipboard();

    // Links.
    QString rowText(int viewportRow, QVector<int> *colOfChar) const;
    LinkSpan linkAt(const QPoint &pos) const;
    void updateHover(const QPoint &pos, Qt::KeyboardModifiers mods);

    // Find bar.
    void buildFindBar();
    void openFind();
    void closeFind();
    void runSearch(bool selectFirst);
    void searchStep(bool next);
    void refreshSearchMatches();
    QVector<QRect> searchHighlightRects(bool *selectedOut,
                                        QRect *selectedRect) const;

    QPoint cellAt(const QPoint &pos) const;
    bool gridRefAt(const QPoint &pos, void *outRef) const; // GhosttyGridRef*
};
