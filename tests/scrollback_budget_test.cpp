// Adaptive scrollback budget (v0.19.0): pure plan math plus
// the real widget -- a reduced pane retains bounded scrollback
// even when fed, restoring the full user setting retains more,
// and applySettings keeps a reduced pane reduced while a full
// pane follows the user setting.
#include <QApplication>
#include <QtPlugin>
#include <cstdio>
#if defined(RQ_HAVE_OFFSCREEN_PLUGIN) && defined(_WIN32)
Q_IMPORT_PLUGIN(QOffscreenIntegrationPlugin)
#endif
#include "scrollback_budget.h"
#include "terminal.h"

static int failures = 0;
#define CHECK(cond)                                                     \
    do {                                                                \
        if (!(cond)) {                                                  \
            std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #cond);  \
            ++failures;                                                 \
        }                                                               \
    } while (0)

static QByteArray lines(int n, const char *tag) {
    QByteArray out;
    for (int i = 0; i < n; ++i)
        out += QByteArray(tag) + " line " + QByteArray::number(i) +
               " some scrollback content here\r\n";
    return out;
}

int main(int argc, char **argv) {
    QApplication app(argc, argv);
    using scrollback_budget::plan;

    // Default setting, one current pane, seven background.
    auto p = plan(10000, 1, 7);
    CHECK(p.currentLines == 10000);
    CHECK(p.backgroundLines == 256);
    CHECK(p.totalCap == 10000 + 7 * 256);

    // Split current tab: both visible panes full.
    p = plan(10000, 2, 6);
    CHECK(p.currentLines == 10000);
    CHECK(p.totalCap == 2 * 10000 + 6 * 256);

    // Maximum load: 20 tabs, split current, 38 background.
    // Pool cap binds: 8192 / 38 = 215 per background pane.
    p = plan(50000, 2, 38);
    CHECK(p.currentLines == 50000);
    CHECK(p.backgroundLines == 215);
    CHECK(p.totalCap <= 2LL * 50000 + 8192);

    // Small user setting: pool is the setting itself, shared.
    p = plan(1000, 1, 38);
    CHECK(p.currentLines == 1000);
    CHECK(p.backgroundLines == 26);
    CHECK(p.totalCap <= 1000 + 1000);

    // Tiny setting never inflates a background pane past it.
    p = plan(100, 1, 1);
    CHECK(p.backgroundLines == 100);
    // No background panes: background figure is the per-pane max.
    p = plan(10000, 1, 0);
    CHECK(p.backgroundLines == 256);
    CHECK(p.totalCap == 10000);
    // Total cap bound holds across the settings range.
    for (int user : {100, 1000, 10000, 50000, 200000})
        for (int bg : {0, 1, 7, 19, 38}) {
            auto q = plan(user, 2, bg);
            CHECK(q.currentLines == user);
            CHECK(q.backgroundLines <= 256);
            CHECK(q.totalCap <=
                  2LL * user + qMin(user, 8192) + bg /* floor of 1 */);
        }

    // Real widget: reduced budget bounds retained rows even
    // when output is fed (defence behind the placeholder
    // reset). libghostty-vt prunes at page granularity, so
    // retained rows may exceed the cap by dozens of lines.
    TerminalWidget term;
    term.setGridSize(80, 24);
    term.resize(720, 432);
    term.show();
    QApplication::processEvents();
    auto settings = term.settings();
    settings.scrollbackLines = 10000;
    term.applySettings(settings);
    CHECK(term.effectiveScrollbackLines() == 10000);
    term.setScrollbackBudget(256);
    CHECK(term.effectiveScrollbackLines() == 256);
    term.feed(lines(5000, "bg"));
    const qint64 reducedRows = term.scrollbackRows();
    std::printf("reduced cap 256: retained rows %lld\n",
                (long long)reducedRows);
    CHECK(reducedRows > 24);
    CHECK(reducedRows < 256 + 24 + 256); // cap + screen + page slack

    // applySettings (user lowers/raises) keeps a reduced pane
    // reduced; the main window rebalances roles after.
    settings.scrollbackLines = 20000;
    term.applySettings(settings);
    CHECK(term.effectiveScrollbackLines() == 256);
    settings.scrollbackLines = 128;
    term.applySettings(settings);
    CHECK(term.effectiveScrollbackLines() == 128);

    // Restore on activation: full setting back, retention grows.
    settings.scrollbackLines = 10000;
    term.applySettings(settings);
    term.setScrollbackBudget(10000);
    CHECK(term.effectiveScrollbackLines() == 10000);
    term.feed(lines(5000, "fg"));
    const qint64 fullRows = term.scrollbackRows();
    std::printf("restored cap 10000: retained rows %lld\n",
                (long long)fullRows);
    CHECK(fullRows > reducedRows + 1000);

    // A full pane follows the user setting down and up.
    settings.scrollbackLines = 3000;
    term.applySettings(settings);
    CHECK(term.effectiveScrollbackLines() == 3000);
    settings.scrollbackLines = 10000;
    term.applySettings(settings);
    CHECK(term.effectiveScrollbackLines() == 10000);

    // Budget is clamped to the user setting.
    term.setScrollbackBudget(999999);
    CHECK(term.effectiveScrollbackLines() == 10000);

    if (failures == 0) std::printf("all ok\n");
    return failures ? 1 : 0;
}
