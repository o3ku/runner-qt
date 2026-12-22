// Resize debounce/coalesce (v0.20.0): a drag burst applies the
// grid once at the exact final size (one gridSizeChanged, so
// one host resize -- no prompt/grid mismatch), a long drag
// still tracks at a throttled rate, syncGrid() flushes
// immediately (attach/snapshot exactness), and dragging back
// to the applied grid cancels the pending change.
#include <QApplication>
#include <QElapsedTimer>
#include <QtPlugin>
#if defined(RQ_HAVE_OFFSCREEN_PLUGIN) && defined(_WIN32)
Q_IMPORT_PLUGIN(QOffscreenIntegrationPlugin)
#endif
#include <cstdio>
#include "terminal.h"

static int failures = 0;
#define CHECK(cond)                                                     \
    do {                                                                \
        if (!(cond)) {                                                  \
            std::printf("FAIL %d: %s\n", __LINE__, #cond);              \
            ++failures;                                                 \
        }                                                               \
    } while (0)

static void pump(int ms) {
    QElapsedTimer t;
    t.start();
    while (t.elapsed() < ms)
        QApplication::processEvents(QEventLoop::AllEvents, 10);
}

int main(int argc, char **argv) {
    QApplication app(argc, argv);
    TerminalWidget term;
    term.resize(900, 640);
    term.show();
    QApplication::processEvents();
    term.syncGrid();
    const int cols0 = term.cols(), rows0 = term.rows();
    CHECK(cols0 > 20 && rows0 > 8);

    int emissions = 0, lastCols = 0, lastRows = 0;
    QObject::connect(&term, &TerminalWidget::gridSizeChanged,
                     [&](int c, int r) {
                         ++emissions;
                         lastCols = c;
                         lastRows = r;
                     });

    // Drag burst: many resizes in quick succession coalesce --
    // grid does not move during the burst, then lands exactly
    // on the final widget size with a single emission.
    for (int i = 1; i <= 10; ++i) {
        term.resize(900 + i * 37, 640 + i * 23);
        QApplication::processEvents();
    }
    CHECK(term.resizePending());
    CHECK(term.cols() == cols0 && term.rows() == rows0);
    CHECK(emissions == 0);
    pump(200); // trailing 60ms fires
    CHECK(!term.resizePending());
    CHECK(emissions == 1);
    CHECK(term.cols() == qMax(20, int(term.width() / term.cellWidthExactPx())));
    CHECK(term.rows() == qMax(8, term.height() / term.cellHeightPx()));
    CHECK(lastCols == term.cols() && lastRows == term.rows());

    // syncGrid() flushes immediately (attach/snapshot path):
    // no waiting for the trailing timer, exact final grid.
    emissions = 0;
    term.resize(700, 500);
    QApplication::processEvents();
    CHECK(term.resizePending());
    term.syncGrid();
    CHECK(!term.resizePending());
    CHECK(emissions == 1);
    CHECK(term.cols() == qMax(20, int(term.width() / term.cellWidthExactPx())));
    CHECK(term.rows() == qMax(8, term.height() / term.cellHeightPx()));
    pump(150);
    CHECK(emissions == 1); // trailing timer was cancelled

    // Drag away and back to the applied grid: pending cancels,
    // nothing is emitted.
    emissions = 0;
    const QSize settled = term.size();
    term.resize(settled.width() + 200, settled.height() + 120);
    QApplication::processEvents();
    CHECK(term.resizePending());
    term.resize(settled);
    QApplication::processEvents();
    CHECK(!term.resizePending());
    pump(150);
    CHECK(emissions == 0);

    // Long drag: coalesce window applies mid-drag (throttled),
    // and the trailing application still lands exact.
    emissions = 0;
    QElapsedTimer drag;
    drag.start();
    int step = 0;
    while (drag.elapsed() < 400) {
        ++step;
        term.resize(settled.width() + step * 11,
                    settled.height() + step * 7);
        pump(20);
    }
    CHECK(emissions >= 1); // tracked during the drag, not frozen
    pump(200);
    CHECK(!term.resizePending());
    CHECK(term.cols() == qMax(20, int(term.width() / term.cellWidthExactPx())));
    CHECK(term.rows() == qMax(8, term.height() / term.cellHeightPx()));
    CHECK(lastCols == term.cols() && lastRows == term.rows());
    std::printf("long-drag emissions=%d steps=%d\n", emissions, step);
    CHECK(emissions < step); // coalesced, not per-move

    if (failures == 0) std::printf("resize-coalesce ok\n");
    return failures ? 1 : 0;
}
