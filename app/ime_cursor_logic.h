#pragma once
#include <QRect>
#include <QtGlobal>

// IME candidate-window anchor: the cursor cell rect reported via
// Qt::ImCursorRectangle must always lie inside the widget. A
// wrap-pending cursor sits one column past the last cell, a
// hidden/scrolled cursor leaves a stale position, and a pane
// resize can strand the last-known cell outside the new bounds;
// reporting any of those verbatim makes Windows IME clamp the
// candidate window to the main window's right edge, so it jumps
// between the cursor and the edge while typing.
namespace imecursor {

inline QRect cursorRect(int col, int row, int cols, int rows, int cellW,
                        int cellH, int widgetW, int widgetH) {
    col = qBound(0, col, qMax(0, cols - 1));
    row = qBound(0, row, qMax(0, rows - 1));
    cellW = qMax(1, cellW);
    cellH = qMax(1, cellH);
    int x = qBound(0, col * cellW, qMax(0, widgetW - cellW));
    int y = qBound(0, row * cellH, qMax(0, widgetH - cellH));
    return QRect(x, y, cellW, cellH);
}

} // namespace imecursor
