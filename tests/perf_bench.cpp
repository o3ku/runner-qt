// Performance harness (batch B item 7): background-pane attach /
// redraw CPU with pi-like output streams. Not a pass/fail test —
// prints numbers; run manually (offscreen):
//   QT_QPA_PLATFORM=offscreen ./build/perf-bench
// Scenarios:
//  A background: 8 hidden panes (QTabWidget non-current pages, the
//    app layout) each fed streaming chunks; paints must stay 0.
//  B visible: 1 shown pane, processEvents after every chunk (worst
//    case: a paint per chunk) vs coalesced (events once per burst).
//  C burst: 8 hidden panes each fed a 1 MiB log dump in 64 KiB
//    chunks (attach/replay shape).
//  D attach: 1 hidden pane fed 512 KiB in one feed() (snapshot-ish
//    VT replay; GhosttyBinary restore itself is library decode).
// Rates are extrapolated to "% of one core at N chunks/s/pane".
#include <QApplication>
#include <QElapsedTimer>
#include <QTabWidget>
#include <QTimer>
#include <QtPlugin>
#include <cstdio>
#if defined(RQ_HAVE_OFFSCREEN_PLUGIN) && defined(_WIN32)
Q_IMPORT_PLUGIN(QOffscreenIntegrationPlugin)
#endif
#include "terminal.h"

// One pi-like streaming chunk: spinner/status line rewritten in
// place plus a coloured assistant/tool line (~200 bytes).
static QByteArray piChunk(int i) {
    static const char *spin[] = {"⠋", "⠙", "⠹", "⠸", "⠼", "⠴"};
    return QStringLiteral(
               "\r\x1b[2K\x1b[36m%1\x1b[0m Working… %2s  "
               "\x1b[2mread app/terminal.cpp:%3\x1b[0m\r\n"
               "\x1b[32m●\x1b[0m chunk %4: streaming tokens with "
               "\x1b[1mbold\x1b[0m and \x1b[38;5;208mcolour\x1b[0m "
               "and some 中文文本 to wrap around the line end here\r\n")
        .arg(QString::fromUtf8(spin[i % 6]))
        .arg(i / 10)
        .arg(100 + i)
        .arg(i)
        .toUtf8();
}
static QByteArray logDump(int bytes) {
    QByteArray out;
    int i = 0;
    while (out.size() < bytes) {
        out += QStringLiteral(
                   "\x1b[2m12:00:%1\x1b[0m \x1b[33mWARN\x1b[0m "
                   "module%2 message with a path C:\\work\\src\\file%2.cpp "
                   "and numbers %3 %4\r\n")
                   .arg(i % 60, 2, 10, QLatin1Char('0'))
                   .arg(i % 97)
                   .arg(i * 7)
                   .arg(i * 13)
                   .toUtf8();
        ++i;
    }
    return out.left(bytes);
}

static void report(const char *name, double wallMs, qint64 chunks,
                   qint64 bytes, const TerminalWidget::PerfStats &sum,
                   int panes) {
    std::printf(
        "%-28s wall %8.1f ms  chunks %6lld  %6.2f MiB  "
        "feed %7.1f ms  paints %5lld (%6.1f ms)  updates %6lld\n",
        name, wallMs, (long long)chunks, bytes / 1048576.0,
        sum.feedNs / 1e6, (long long)sum.paintCalls, sum.paintNs / 1e6,
        (long long)sum.updateRequests);
    if (chunks > 0 && panes > 0) {
        double perChunkUs = wallMs * 1000.0 / double(chunks);
        std::printf(
            "  per chunk %.1f us -> at 20/s/pane x%d panes: %.2f%% core; "
            "60/s: %.2f%%; 240/s: %.2f%%\n",
            perChunkUs, panes, perChunkUs * 20 * panes / 10000.0,
            perChunkUs * 60 * panes / 10000.0,
            perChunkUs * 240 * panes / 10000.0);
    }
    std::fflush(stdout);
}
// Let the 16 ms feed-update coalescing timer fire, then drain.
static void flushPaints() {
    QTimer::singleShot(50, qApp, &QCoreApplication::quit);
    qApp->exec();
}
static TerminalWidget::PerfStats sumStats(QVector<TerminalWidget *> terms) {
    TerminalWidget::PerfStats s;
    for (auto *t : terms) {
        auto p = t->perfStats();
        s.feedCalls += p.feedCalls; s.feedBytes += p.feedBytes;
        s.feedNs += p.feedNs; s.paintCalls += p.paintCalls;
        s.paintNs += p.paintNs; s.updateRequests += p.updateRequests;
    }
    return s;
}

int main(int argc, char **argv) {
    QApplication app(argc, argv);
    const int kPanes = 8, kChunks = 600; // 600 = 30 s at 20 chunks/s
    QTabWidget tabs;
    tabs.resize(1100, 700);
    QVector<TerminalWidget *> terms;
    for (int i = 0; i < kPanes; ++i) {
        auto *t = new TerminalWidget;
        t->setGridSize(120, 40);
        tabs.addTab(t, QStringLiteral("pane%1").arg(i));
        terms.append(t);
    }
    tabs.setCurrentIndex(0);
    tabs.show();
    QApplication::processEvents();
    // Prefill scrollback so paints/render-state are realistic.
    QByteArray prefill = logDump(200 * 1024);
    for (auto *t : terms) t->feed(prefill);
    QApplication::processEvents();

    // A: background panes only (1..7 hidden), round-robin chunks.
    for (auto *t : terms) t->resetPerfStats();
    {
        QElapsedTimer wall; wall.start();
        for (int i = 0; i < kChunks; ++i)
            for (int p = 1; p < kPanes; ++p) terms[p]->feed(piChunk(i));
        QApplication::processEvents();
        auto bg = QVector<TerminalWidget *>(terms.begin() + 1, terms.end());
        report("A background x7 hidden", wall.elapsed(),
               qint64(kChunks) * (kPanes - 1),
               sumStats(bg).feedBytes, sumStats(bg), kPanes - 1);
    }
    // E: forced full repaint cost (per-paint, no coalescing).
    terms[0]->resetPerfStats();
    {
        QElapsedTimer wall; wall.start();
        for (int i = 0; i < 200; ++i) terms[0]->repaint();
        report("E repaint x200 visible", wall.elapsed(), 200, 0,
               terms[0]->perfStats(), 1);
    }
    // B1: visible pane, paint per chunk (processEvents each feed).
    terms[0]->resetPerfStats();
    {
        QElapsedTimer wall; wall.start();
        for (int i = 0; i < kChunks; ++i) {
            terms[0]->feed(piChunk(i));
            QApplication::processEvents();
        }
        double b1Wall = wall.elapsed();
        flushPaints();
        report("B1 visible paint/chunk", b1Wall, kChunks,
               terms[0]->perfStats().feedBytes, terms[0]->perfStats(), 1);
    }
    // B2: visible pane, coalesced (events once at end of burst).
    terms[0]->resetPerfStats();
    {
        QElapsedTimer wall; wall.start();
        for (int i = 0; i < kChunks; ++i) terms[0]->feed(piChunk(i));
        double b2Wall = wall.elapsed();
        flushPaints();
        report("B2 visible coalesced", b2Wall, kChunks,
               terms[0]->perfStats().feedBytes, terms[0]->perfStats(), 1);
    }
    // C: burst log dump into hidden panes, 64 KiB chunks.
    for (auto *t : terms) t->resetPerfStats();
    {
        QByteArray dump = logDump(1024 * 1024);
        QElapsedTimer wall; wall.start();
        for (int off = 0; off < dump.size(); off += 65536)
            for (int p = 1; p < kPanes; ++p)
                terms[p]->feed(dump.mid(off, 65536));
        QApplication::processEvents();
        auto bg = QVector<TerminalWidget *>(terms.begin() + 1, terms.end());
        report("C burst 1MiB x7 hidden", wall.elapsed(),
               qint64(dump.size() / 65536) * (kPanes - 1),
               sumStats(bg).feedBytes, sumStats(bg), kPanes - 1);
    }
    // D: attach replay, single 512 KiB feed into a hidden pane.
    terms[1]->resetPerfStats();
    {
        QByteArray dump = logDump(512 * 1024);
        QElapsedTimer wall; wall.start();
        terms[1]->feed(dump);
        QApplication::processEvents();
        report("D attach 512KiB x1", wall.elapsed(), 1, dump.size(),
               terms[1]->perfStats(), 1);
    }
    return 0;
}
