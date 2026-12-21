// Glyph-run cache (v0.19.0): cached QGlyphRuns must render
// pixel-identically to drawText (CJK, emoji/ZWJ, combining
// marks, ligatures, bold/italic, fractional DPR), admission is
// two-hit for partial paints, bounds evict LRU, and font/theme/
// DPR changes invalidate. Box drawing stays procedural and is
// covered by box-drawing-test / dirty-paint-test.
#include <QApplication>
#include <QPainter>
#include <QtPlugin>
#include <cstdio>
#if defined(RQ_HAVE_OFFSCREEN_PLUGIN) && defined(_WIN32)
Q_IMPORT_PLUGIN(QOffscreenIntegrationPlugin)
#endif
#include "glyph_cache.h"

static int failures = 0;
#define CHECK(cond)                                                     \
    do {                                                                \
        if (!(cond)) {                                                  \
            std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #cond);  \
            ++failures;                                                 \
        }                                                               \
    } while (0)

static QImage renderDrawText(const QString &text, const QFont &font,
                             qreal dpr) {
    QImage img(int(640 * dpr), int(48 * dpr),
               QImage::Format_ARGB32_Premultiplied);
    img.setDevicePixelRatio(dpr);
    img.fill(QColor(0xf5, 0xf1, 0xeb));
    QPainter p(&img);
    p.setFont(font);
    p.setPen(QColor(0x57, 0x52, 0x79));
    p.drawText(8, 32, text);
    return img;
}
static QImage renderCached(const glyphcache::Entry *entry, qreal dpr) {
    QImage img(int(640 * dpr), int(48 * dpr),
               QImage::Format_ARGB32_Premultiplied);
    img.setDevicePixelRatio(dpr);
    img.fill(QColor(0xf5, 0xf1, 0xeb));
    QPainter p(&img);
    p.setPen(QColor(0x57, 0x52, 0x79));
    for (const QGlyphRun &gr : entry->runs)
        p.drawGlyphRun(QPointF(8, 32 - entry->ascent), gr);
    return img;
}

int main(int argc, char **argv) {
    QApplication app(argc, argv);
    glyphcache::Cache cache;
    QFont normal(QStringLiteral("Cascadia Mono"), 11);
    normal.setStyleHint(QFont::Monospace);
    normal.setFixedPitch(true);
    QFont bold = normal;
    bold.setBold(true);
    QFont italic = normal;
    italic.setItalic(true);
    const QFont fonts[3] = {normal, bold, italic};
    const QString texts[] = {
        QStringLiteral("plain ascii run 12345"),
        QString::fromUtf8("中文文本测试日本語テスト"),
        QString::fromUtf8("emoji 😀 family 👨‍👩‍👧 flag"),
        QString::fromUtf8("ligatures != -> => ==="),
        QString::fromUtf8("combining é ä õ"),
        QString::fromUtf8("mixed 中文 ascii ● spinner ⠋"),
    };
    for (int kind = 0; kind < 3; ++kind) {
        for (const QString &text : texts) {
            const glyphcache::Entry *e =
                cache.insert(text, kind, fonts[kind]);
            CHECK(e != nullptr);
            if (!e) continue;
            for (qreal dpr : {1.0, 1.25, 2.0})
                CHECK(renderCached(e, dpr) ==
                      renderDrawText(text, fonts[kind], dpr));
            // Same text+kind hits; different kind is its own entry.
            CHECK(cache.find(text, kind) != nullptr);
        }
    }
    CHECK(cache.stats().hits == 18);
    CHECK(cache.find(QStringLiteral("never inserted"), 0) == nullptr);

    // Two-hit admission (partial paints): first sighting only
    // records, second admits. Full paints insert directly and
    // do not need noteSeen (terminal paint path).
    glyphcache::Cache admit;
    CHECK(!admit.noteSeen(QStringLiteral("stream 1"), 0));
    CHECK(admit.noteSeen(QStringLiteral("stream 1"), 0));
    CHECK(!admit.noteSeen(QStringLiteral("stream 2"), 0));

    // Bounds: entry cap evicts least-recently-used.
    glyphcache::Cache bounded;
    bounded.setLimits(4, glyphcache::kMaxEstBytes);
    for (int i = 0; i < 6; ++i)
        bounded.insert(QStringLiteral("run %1").arg(i), 0, normal);
    CHECK(bounded.stats().entries == 4);
    CHECK(bounded.stats().evictions == 2);
    CHECK(bounded.find(QStringLiteral("run 0"), 0) == nullptr);
    CHECK(bounded.find(QStringLiteral("run 5"), 0) != nullptr);
    // Touching run 2 makes run 3 the next eviction victim.
    CHECK(bounded.find(QStringLiteral("run 2"), 0) != nullptr);
    bounded.insert(QStringLiteral("run 6"), 0, normal);
    CHECK(bounded.find(QStringLiteral("run 2"), 0) != nullptr);
    CHECK(bounded.find(QStringLiteral("run 3"), 0) == nullptr);

    // Byte cap: estimated bytes never exceed the budget.
    glyphcache::Cache byteBounded;
    byteBounded.setLimits(glyphcache::kMaxEntries, 4096);
    for (int i = 0; i < 40; ++i)
        byteBounded.insert(
            QStringLiteral("a longer run of text number %1 abcdefghij")
                .arg(i),
            0, normal);
    CHECK(byteBounded.stats().estBytes <= 4096);
    CHECK(byteBounded.stats().entries > 0);

    // Invalidation: font, theme, DPR each drop the generation;
    // re-reporting the same font/DPR keeps it.
    glyphcache::Cache gen;
    gen.noteFont(normal);
    gen.noteDpr(1.0);
    gen.insert(QStringLiteral("keep me"), 0, normal);
    gen.noteFont(normal);
    gen.noteDpr(1.0);
    CHECK(gen.find(QStringLiteral("keep me"), 0) != nullptr);
    QFont bigger = normal;
    bigger.setPointSize(13);
    gen.noteFont(bigger);
    CHECK(gen.stats().entries == 0);
    gen.insert(QStringLiteral("keep me"), 0, bigger);
    gen.invalidateTheme();
    CHECK(gen.stats().entries == 0);
    gen.insert(QStringLiteral("keep me"), 0, bigger);
    gen.noteDpr(1.5);
    CHECK(gen.stats().entries == 0);

    // Disabled cache stores nothing (bench A/B switch).
    glyphcache::Cache off;
    off.setEnabled(false);
    CHECK(off.insert(QStringLiteral("x"), 0, normal) == nullptr);
    CHECK(off.find(QStringLiteral("x"), 0) == nullptr);
    CHECK(!off.noteSeen(QStringLiteral("x"), 0));

    if (failures == 0) std::printf("all ok\n");
    return failures ? 1 : 0;
}
