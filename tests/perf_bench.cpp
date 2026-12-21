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
//  F lazy: memory estimate with all panes holding scrollback vs
//    background panes reset to placeholders (v0.17.0 lazy attach).
//  G perf off: feed/paint counters stay zero (zero-overhead gate).
//  H input bridge: old Qt JSON+base64 construction per key vs
//    the v0.18.0 raw rq_input path (Qt side builds nothing;
//    core half is benched by cargo test input_bench).
//  I dirty-row paint: one-row rewrite + repaint (partial) vs
//    same feed + forced full repaint.
//  J blink paint: repaint with nothing dirty (blit + overlay).
//  K glyph cache: forced full repaint of rich content, cache
//    disabled (drawText) vs warm cache (drawGlyphRun).
//  L scrollback budget: memory estimate, all panes at the full
//    user cap vs 1 current full + background pool (fed, worst
//    case) and vs placeholder reset (the app state).
// Rates are extrapolated to "% of one core at N chunks/s/pane".
#include <QApplication>
#include <QJsonDocument>
#include <QJsonObject>
#include <QElapsedTimer>
#include <QTabWidget>
#include <QTimer>
#include <QtPlugin>
#include <cstdio>
#if defined(RQ_HAVE_OFFSCREEN_PLUGIN) && defined(_WIN32)
Q_IMPORT_PLUGIN(QOffscreenIntegrationPlugin)
#endif
#include "glyph_cache.h"
#include "perf_log.h"
#include "scrollback_budget.h"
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
    // Counters/timings accumulate only while perf is enabled
    // (zero overhead when off, as in the shipped app).
    perf_log::setEnabled(true);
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
    // E: repaint with nothing dirty (was forced full repaint
    // before v0.18.0; now blit + overlays, see I for full cost).
    terms[0]->resetPerfStats();
    {
        QElapsedTimer wall; wall.start();
        for (int i = 0; i < 200; ++i) terms[0]->repaint();
        report("E repaint x200 visible", wall.elapsed(), 200, 0,
               terms[0]->perfStats(), 1);
    }
    // J: nothing-dirty repaint (cursor blink shape).
    {
        terms[0]->repaint();
        terms[0]->resetPerfStats();
        for (int i = 0; i < 200; ++i) terms[0]->repaint();
        auto js = terms[0]->perfStats();
        std::printf("J blink repaint x200         %.3f ms/paint "
                    "(%lld rows, %lld partial, %lld paints)\n",
                    js.paintNs / 1e6 / 200, (long long)js.paintRows,
                    (long long)js.paintPartial,
                    (long long)js.paintCalls);
    }
    // H: input bridge construction, old vs new (Qt side).
    {
        const QByteArray key = "a";
        const QByteArray paste(4096, 'x');
        for (const QByteArray &data : {key, paste}) {
            const int iters = data.size() > 1024 ? 20000 : 200000;
            qint64 sink = 0;
            QElapsedTimer wall; wall.start();
            for (int i = 0; i < iters; ++i) {
                QJsonObject cmd{{"cmd", "input"}, {"host", "h1"},
                                {"session", "s1"},
                                {"data", QString::fromLatin1(
                                             data.toBase64())}};
                sink += QJsonDocument(cmd)
                            .toJson(QJsonDocument::Compact).size();
            }
            double oldNs = wall.nsecsElapsed() / double(iters);
            wall.restart();
            for (int i = 0; i < iters; ++i) {
                // New path: cached host/session UTF-8 + raw bytes
                // into rq_input; nothing is constructed Qt-side.
                sink += data.size();
            }
            double newNs = wall.nsecsElapsed() / double(iters);
            std::printf("H input bridge Qt %5lld B    old %8.0f ns/op  "
                        "new %6.1f ns/op (sink %lld)\n",
                        (long long)data.size(), oldNs, newNs,
                        (long long)sink);
        }
    }
    // I: dirty-row paint vs forced full (visible pane, 120x40).
    {
        terms[0]->feed("\x1b[6;1H");
        terms[0]->update();
        QApplication::processEvents();
        terms[0]->resetPerfStats();
        QElapsedTimer wall; wall.start();
        for (int i = 0; i < 200; ++i) {
            // In-place status-row rewrite (spinner shape), not
            // appended lines: appending scrolls, which the
            // library rightly marks full-dirty.
            terms[0]->feed(QStringLiteral(
                               "\x1b[6;1H\r\x1b[2K\x1b[36m⠋\x1b[0m "
                               "Working… %1s \x1b[2mread "
                               "app/terminal.cpp:%2\x1b[0m")
                               .arg(i / 10).arg(100 + i).toUtf8());
            terms[0]->update();
            QApplication::processEvents();
        }
        double partialMs = wall.elapsed();
        auto ps = terms[0]->perfStats();
        terms[0]->resetPerfStats();
        wall.restart();
        for (int i = 0; i < 200; ++i) {
            terms[0]->feed(QStringLiteral(
                               "\x1b[6;1H\r\x1b[2K\x1b[36m⠋\x1b[0m "
                               "Working… %1s \x1b[2mread "
                               "app/terminal.cpp:%2\x1b[0m")
                               .arg(i / 10).arg(100 + i).toUtf8());
            terms[0]->invalidateFrameCache();
            terms[0]->update();
            QApplication::processEvents();
        }
        double fullMs = wall.elapsed();
        auto fs = terms[0]->perfStats();
        std::printf("I paint 1-row change x200    partial %.1f ms "
                    "(%.2f ms/paint, %lld rows, %lld full)  "
                    "full %.1f ms (%.2f ms/paint, %lld rows)\n",
                    partialMs, ps.paintNs / 1e6 / 200,
                    (long long)ps.paintRows, (long long)ps.paintFull,
                    fullMs, fs.paintNs / 1e6 / 200,
                    (long long)fs.paintRows);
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
    // F: lazy attach memory. All 8 panes hold scrollback (the
    // pre-v0.17.0 all-attached state); backgrounding 7 resets
    // them to placeholders, as detachBackgroundPanes does.
    {
        qint64 before = 0;
        for (auto *t : terms) before += t->estimatedMemoryBytes();
        QElapsedTimer wall; wall.start();
        for (int i = 1; i < kPanes; ++i) {
            terms[i]->resetTerminal();
            terms[i]->feed("\r\n  pane\r\n  lazy placeholder\r\n",
                           false);
        }
        const double resetMs = wall.elapsed();
        qint64 after = 0;
        for (auto *t : terms) after += t->estimatedMemoryBytes();
        std::printf(
            "F lazy placeholders x7       memEst %.2f -> %.2f MiB "
            "(saved %.2f MiB, reset %.1f ms); startup attach "
            "panes 8 -> 1 (split: 2)\n",
            before / 1048576.0, after / 1048576.0,
            (before - after) / 1048576.0, resetMs);
    }
    // K: glyph cache A/B. Rich static content (CJK, box, emoji,
    // ligatures, colours), forced full repaint x200 each way.
    {
        TerminalWidget rich;
        rich.setGridSize(120, 40);
        rich.resize(1080, 720);
        rich.show();
        QApplication::processEvents();
        QByteArray content;
        for (int y = 0; y < 40; ++y)
            content += QStringLiteral(
                           "\x1b[36m%1\x1b[0m \x1b[1mfunction\x1b[0m "
                           "render\x1b[33m(\x1b[0mrun\x1b[33m)\x1b[0m "
                           "中文文本テスト 😀 != -> => "
                           "\x1b[32m●\x1b[0m path/to/file%2.cpp "
                           "┌─ box ─┐ tail %3\r\n")
                           .arg(y, 2, 10, QLatin1Char('0'))
                           .arg(y % 97)
                           .arg(y * 13)
                           .toUtf8();
        rich.feed(content);
        QApplication::processEvents();
        auto fullPaints = [&rich](int n) {
            rich.resetPerfStats();
            for (int i = 0; i < n; ++i) {
                rich.invalidateFrameCache();
                rich.repaint();
            }
            return rich.perfStats().paintNs / 1e6 / n;
        };
        glyphcache::shared().setEnabled(false);
        const double coldMs = fullPaints(200);
        glyphcache::shared().setEnabled(true);
        fullPaints(5); // warm: full paint admits every run
        const auto before = glyphcache::shared().stats();
        const double warmMs = fullPaints(200);
        const auto after = glyphcache::shared().stats();
        std::printf(
            "K glyph cache full paint     drawText %.3f ms/paint  "
            "cached %.3f ms/paint (%.0f%% of drawText); entries %d "
            "est %.2f MiB hits +%lld misses +%lld\n",
            coldMs, warmMs, 100.0 * warmMs / coldMs, after.entries,
            after.estBytes / 1048576.0,
            (long long)(after.hits - before.hits),
            (long long)(after.misses - before.misses));
    }
    // L: scrollback budget memory. 8 panes fed the same dump:
    // all at the full 10000-line cap (pre-v0.19.0 latent cap on
    // every pane), then the v0.19.0 plan -- 1 current full, 7
    // background at the pool share -- first fed (worst case if
    // output reached them), then reset to placeholders (the
    // actual lazy-attach state). Caps are line budgets; the
    // memory figures are the libghostty-vt resident estimate.
    {
        QVector<TerminalWidget *> panes;
        for (int i = 0; i < 8; ++i) {
            auto *t = new TerminalWidget;
            t->setGridSize(120, 40);
            panes.append(t);
        }
        QByteArray dump = logDump(1024 * 1024);
        for (auto *t : panes) t->feed(dump, false);
        qint64 allFull = 0;
        for (auto *t : panes) allFull += t->estimatedMemoryBytes();
        const auto plan = scrollback_budget::plan(10000, 1, 7);
        for (int i = 1; i < 8; ++i)
            panes[i]->setScrollbackBudget(plan.backgroundLines);
        // Lowering the cap prunes history pages immediately.
        qint64 fedReduced = 0;
        for (auto *t : panes) fedReduced += t->estimatedMemoryBytes();
        for (int i = 1; i < 8; ++i) {
            panes[i]->resetTerminal();
            panes[i]->feed("\r\n  pane\r\n  lazy placeholder\r\n",
                           false);
        }
        qint64 placeholder = 0;
        for (auto *t : panes) placeholder += t->estimatedMemoryBytes();
        std::printf(
            "L scrollback budget x8       capLines all-full %d -> "
            "plan %lld (1x%d + 7x%d); memEst fed %.2f -> %.2f MiB, "
            "placeholder %.2f MiB\n",
            8 * 10000, (long long)plan.totalCap, plan.currentLines,
            plan.backgroundLines, allFull / 1048576.0,
            fedReduced / 1048576.0, placeholder / 1048576.0);
        for (auto *t : panes) delete t;
    }
    // G: perf off = no counters, no timing (zero overhead gate).
    perf_log::setEnabled(false);
    terms[0]->resetPerfStats();
    terms[0]->feed(piChunk(1));
    terms[0]->repaint();
    auto off = terms[0]->perfStats();
    std::printf("G perf off counters          feedCalls %lld "
                "paintCalls %lld (want 0/0)\n",
                (long long)off.feedCalls, (long long)off.paintCalls);
    return (off.feedCalls == 0 && off.paintCalls == 0) ? 0 : 1;
}
