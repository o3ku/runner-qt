#pragma once
// Glyph-run cache (v0.19.0): terminal text runs are shaped once
// with QTextLayout and the resulting QGlyphRuns are cached, so a
// repaint of the same run skips HarfBuzz shaping / font fallback
// and draws the cached glyphs directly (QPainter::drawGlyphRun).
// Measured on the Linux VM (tests/perf_bench.cpp scenario K):
// shaping is the part drawText repeats every paint; glyph raster
// itself stays with Qt's own glyph cache, so cached runs render
// pixel-identically to drawText (verified incl. CJK, emoji/ZWJ,
// combining marks, ligatures, bold/italic, DPR 1.25/2 in
// tests/glyph_cache_test.cpp). An alpha-atlas/strip blit would be
// faster still but loses Qt's gamma-corrected text blending
// against the cell background, so it was not used.
//
// Admission: a cold layout build costs more than one drawText, so
// runs are only cached when likely to repeat -- immediately on a
// full paint (scroll/resize/tab-switch repaint the same content),
// or on the second sighting during partial (dirty-row) paints.
// Streaming text that changes every paint (counters, spinners)
// therefore stays on the drawText path and never churns the cache.
//
// Bounds: one shared cache for all panes (same terminal font),
// LRU-evicted at kMaxEntries / kMaxEstBytes, whichever hits
// first. Invalidation: terminal font change, palette/theme change
// (colours are not baked into glyph runs -- the pen still applies
// -- but the generation is dropped conservatively so no stale
// shaping survives a theme swap), and device-pixel-ratio change.
// Box/block drawing never enters the cache: it stays procedural
// (box_drawing.h) for continuous borders.
#include <QFont>
#include <QGlyphRun>
#include <QHash>
#include <QString>
#include <QTextLayout>
#include <QVector>
#include <QtGlobal>
#include <list>

namespace glyphcache {

inline constexpr int kMaxEntries = 4096;
inline constexpr qint64 kMaxEstBytes = 8 * 1024 * 1024;
inline constexpr int kMaxGhostEntries = 8192;

struct Entry {
    QVector<QGlyphRun> runs;
    qreal ascent = 0; // line ascent: draw at baseline - ascent
    qint64 estBytes = 0;
};

struct Stats {
    qint64 hits = 0, misses = 0, inserts = 0, evictions = 0;
    int entries = 0;
    qint64 estBytes = 0;
};

class Cache {
public:
    // Look up a shaped run; touches LRU order on hit. The pointer
    // stays valid until the next insert/clear on this cache.
    const Entry *find(const QString &text, int fontKind) {
        if (!enabled_) return nullptr;
        auto it = map_.find(Key{text, fontKind});
        if (it == map_.end()) {
            ++stats_.misses;
            return nullptr;
        }
        ++stats_.hits;
        lru_.splice(lru_.begin(), lru_, it->lruIt);
        return &it->entry;
    }

    // Shape `text` in `font` and cache its glyph runs. Returns
    // nullptr (caller falls back to drawText) when disabled or a
    // single entry would exceed the byte budget on its own.
    const Entry *insert(const QString &text, int fontKind,
                        const QFont &font) {
        if (!enabled_ || text.isEmpty()) return nullptr;
        Key key{text, fontKind};
        if (auto it = map_.find(key); it != map_.end()) {
            lru_.splice(lru_.begin(), lru_, it->lruIt);
            return &it->entry;
        }
        QTextLayout layout(text, font);
        layout.beginLayout();
        QTextLine line = layout.createLine();
        line.setPosition(QPointF(0, 0));
        layout.endLayout();
        Entry entry;
        entry.runs = line.glyphRuns();
        entry.ascent = line.ascent();
        qint64 glyphs = 0;
        for (const QGlyphRun &run : entry.runs)
            glyphs += run.glyphIndexes().size();
        // Estimate: UTF-16 key + per-glyph index/position +
        // per-run raw-font overhead. Deliberately generous; the
        // cap is a budget guard, not an exact heap measure.
        entry.estBytes = 128 + qint64(text.size()) * 2 + glyphs * 32 +
                         qint64(entry.runs.size()) * 160;
        if (entry.estBytes > kMaxEstBytes) return nullptr;
        lru_.push_front(key);
        Node node;
        node.entry = std::move(entry);
        node.lruIt = lru_.begin();
        auto it = map_.insert(key, std::move(node));
        stats_.estBytes += it->entry.estBytes;
        ++stats_.inserts;
        evict();
        // Eviction may have dropped the entry just inserted only
        // if limits were set below one entry; re-check.
        auto found = map_.find(key);
        return found == map_.end() ? nullptr : &found->entry;
    }

    // Two-hit admission for partial paints: returns true from the
    // second sighting of the same (text, fontKind) on. Only a
    // hash is kept, so a collision can at worst admit a run one
    // paint early -- the cache key itself is the full text.
    bool noteSeen(const QString &text, int fontKind) {
        if (!enabled_) return false;
        const quint64 h = qHash(text, quint64(fontKind + 1) * 0x9e3779b9u);
        auto it = ghost_.find(h);
        if (it != ghost_.end()) return true;
        if (ghost_.size() >= kMaxGhostEntries) ghost_.clear();
        ghost_.insert(h, true);
        return false;
    }

    void clear() {
        map_.clear();
        lru_.clear();
        ghost_.clear();
        stats_.estBytes = 0;
    }

    // Generation guards: callers report the current font / DPR;
    // a change drops every shaped run. Theme has no value to
    // compare here, so it invalidates unconditionally.
    void noteFont(const QFont &font) {
        if (fontValid_ && font == font_) return;
        font_ = font;
        fontValid_ = true;
        clear();
    }
    void noteDpr(qreal dpr) {
        if (dprValid_ && qFuzzyCompare(dpr, dpr_)) return;
        dpr_ = dpr;
        dprValid_ = true;
        clear();
    }
    void invalidateTheme() { clear(); }

    void setEnabled(bool on) {
        enabled_ = on;
        if (!on) clear();
    }
    bool enabled() const { return enabled_; }
    // Test hooks: shrink the bounds without 4096 inserts.
    void setLimits(int maxEntries, qint64 maxEstBytes) {
        maxEntries_ = maxEntries;
        maxEstBytes_ = maxEstBytes;
        evict();
    }
    Stats stats() const {
        Stats s = stats_;
        s.entries = int(map_.size());
        return s;
    }

private:
    struct Key {
        QString text;
        int fontKind = 0;
        bool operator==(const Key &o) const {
            return fontKind == o.fontKind && text == o.text;
        }
    };
    friend size_t qHash(const Key &key, size_t seed) {
        return qHash(key.text, seed ^ size_t(key.fontKind + 1) * 2654435761u);
    }
    struct Node {
        Entry entry;
        std::list<Key>::iterator lruIt;
    };

    void evict() {
        while (!lru_.empty() &&
               (int(map_.size()) > maxEntries_ ||
                stats_.estBytes > maxEstBytes_)) {
            auto it = map_.find(lru_.back());
            if (it != map_.end()) {
                stats_.estBytes -= it->entry.estBytes;
                map_.erase(it);
                ++stats_.evictions;
            }
            lru_.pop_back();
        }
    }

    QHash<Key, Node> map_;
    std::list<Key> lru_; // front = most recently used
    QHash<quint64, bool> ghost_;
    Stats stats_;
    int maxEntries_ = kMaxEntries;
    qint64 maxEstBytes_ = kMaxEstBytes;
    bool enabled_ = true;
    QFont font_;
    bool fontValid_ = false;
    qreal dpr_ = 1;
    bool dprValid_ = false;
};

// One cache for every pane: panes share the terminal font, and a
// single bound caps total glyph memory no matter how many tabs
// are open. GUI thread only, like all painting.
inline Cache &shared() {
    static Cache cache;
    return cache;
}

} // namespace glyphcache
