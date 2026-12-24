#pragma once
#include <QRect>
#include <QString>
#include <QtGlobal>

// Single IME state machine for a terminal pane (v0.23.3).
//
// History: candidate-window bugs arrived one at a time and were
// patched one at a time -- anchor clamped inside the widget
// (right-edge jump), anchor frozen during composition (streaming
// flash), palette moved from Qt::Popup to a child overlay +
// terminal IME suspended (composition committing into the
// session), anchor following pi's parked hidden cursor (drift
// to top-left). Each patch added a flag (preedit_, imeSuspended_,
// imeFrozenValid_/Rect, imeGoodCol_/Row) and its own update
// sites, and the flags could disagree: a pixel-frozen rect went
// stale on resize/font change, reset/snapshot cleared preedit
// without telling the IME, scroll/show/tab-switch never
// re-queried, and "visible cursor" gating left the anchor at
// (0,0) for pi, which hides the hardware cursor permanently.
//
// This struct is the one owner of IME state. States:
//   Idle       no composition; anchor tracks the cursor cell
//   Composing  preedit live; anchor frozen at the start cell
//   Suspended  palette/picker overlay owns text input;
//              composition dropped, events swallowed
// The anchor is a CELL, never pixels: the query rect is derived
// from the cell + current cell/widget size, so resize, font and
// DPI changes are correct by construction. Cursor visibility is
// irrelevant (pi parks its hidden cursor at the input line);
// only in-viewport + not-wrap-pending samples move the anchor,
// and never while Composing (streaming output must not drag the
// candidate window) or Suspended.
//
// TerminalWidget feeds events in (cursorSample from feed/paint,
// composition* from QInputMethodEvent, suspend/resume from the
// overlay, reset on snapshot/reset) and asks two questions:
// anchorRect() for Qt::ImCursorRectangle, and whether an event
// transitioned state (log + notify IME). Notifications happen
// only on transitions and on anchor movement while Idle --
// never from feed/paint during composition.
namespace imestate {

enum class State { Idle, Composing, Suspended };

struct ImeState {
    State state = State::Idle;
    QString preedit;
    // Anchor cell (viewport coords) + validity. Invalid until
    // the first usable cursor sample; query then falls back to
    // the widget origin cell (0,0) -- logged, so a drift report
    // shows whether a sample ever arrived.
    int anchorCol = 0, anchorRow = 0;
    bool anchorValid = false;
    // Latest sampled cursor cell, tracked even while Composing
    // so the anchor can snap to it on commit/cancel.
    int latestCol = 0, latestRow = 0;
    bool latestValid = false;

    bool composing() const { return state == State::Composing; }
    bool suspended() const { return state == State::Suspended; }

    // Cursor sample from render state. Returns true when the
    // anchor moved (caller may notify the IME if Idle+focused).
    bool cursorSample(int col, int row, bool inViewport,
                      bool wrapPending) {
        if (!inViewport || wrapPending) return false;
        latestCol = col;
        latestRow = row;
        latestValid = true;
        if (state != State::Idle) return false;
        if (anchorValid && anchorCol == col && anchorRow == row)
            return false;
        anchorCol = col;
        anchorRow = row;
        anchorValid = true;
        return true;
    }

    // Composition lifecycle. start() freezes the anchor at the
    // latest sampled cell (caller re-samples immediately before,
    // so a tab switch / overlay close cannot freeze a stale
    // cell). Returns false when Suspended (event swallowed).
    bool compositionStart(const QString &text) {
        if (state == State::Suspended) return false;
        if (state == State::Idle && latestValid) {
            anchorCol = latestCol;
            anchorRow = latestRow;
            anchorValid = true;
        }
        state = State::Composing;
        preedit = text;
        return true;
    }
    bool compositionUpdate(const QString &text) {
        if (state == State::Suspended) return false;
        if (state == State::Idle) return compositionStart(text);
        preedit = text;
        return true;
    }
    // Commit or cancel: back to Idle, anchor snaps to latest.
    bool compositionEnd() {
        if (state == State::Suspended) return false;
        state = State::Idle;
        preedit.clear();
        if (latestValid) {
            anchorCol = latestCol;
            anchorRow = latestRow;
            anchorValid = true;
        }
        return true;
    }

    void suspend() {
        state = State::Suspended;
        preedit.clear();
    }
    void resume() {
        if (state == State::Suspended) state = State::Idle;
        preedit.clear();
        if (latestValid) {
            anchorCol = latestCol;
            anchorRow = latestRow;
            anchorValid = true;
        }
    }
    // Snapshot restore / terminal reset: composition cannot
    // survive it; anchor validity is kept (same pane/geometry)
    // but the caller must reset+notify the IME.
    void reset() {
        if (state == State::Composing) state = State::Idle;
        preedit.clear();
    }

    QRect anchorRect(int cols, int rows, qreal cellW, int cellH,
                     int widgetW, int widgetH, int padX = 0) const {
        int col = qBound(0, anchorCol, qMax(0, cols - 1));
        int row = qBound(0, anchorRow, qMax(0, rows - 1));
        cellW = qMax<qreal>(1, cellW);
        cellH = qMax(1, cellH);
        int w = qMax(1, int(qRound(cellW)));
        int x = qBound(0, padX + int(qRound(col * cellW)),
                       qMax(0, widgetW - w));
        int y = qBound(0, row * cellH, qMax(0, widgetH - cellH));
        return QRect(x, y, w, cellH);
    }
};

inline const char *stateName(State s) {
    switch (s) {
    case State::Idle: return "idle";
    case State::Composing: return "composing";
    case State::Suspended: return "suspended";
    }
    return "?";
}

} // namespace imestate
