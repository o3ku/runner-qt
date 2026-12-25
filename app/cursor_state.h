#pragma once
#include <QtGlobal>

// Cursor render latch (boss 2026-12-25: during agent streaming
// the input cursor flickered between the user's bar style and
// pi's inverse block, faster than the idle blink).
//
// Root shape: the fake (app-drawn) cursor was re-detected from
// scratch on every paint, and any paint that missed it -- a
// mid-redraw frame split across feed chunks (cell momentarily
// plain, hardware cursor momentarily visible elsewhere), a
// dirty band that collected the cursor row without painting it,
// a scroll that moved the parked position before re-detection
// -- skipped the style overlay and exposed the inverse block
// baked into the frame cache. Idle frames detect cleanly, so
// the flicker rate tracked the streaming redraw rate, not the
// blink timer.
//
// This latch is the one owner of "an app-drawn cursor lives
// here": once detected it holds through transient misses and
// transient hardware-cursor excursions, following the parked
// hidden-cursor position, and only releases on sustained
// evidence (plain cell / visible cursor for kHoldMs across
// kMissLimit collected frames) -- a real transition to a pager
// or back to the shell prompt. Release is time-boxed and the
// caller schedules a recheck paint at the deadline, so a
// genuine transition settles within ~kHoldMs even if output
// stops. DECSCUSR never enters: style/blink are the user's
// settings alone (paint applies them to whichever render this
// state machine picks).
namespace cursorstate {

inline constexpr qint64 kHoldMs = 260;
inline constexpr int kMissLimit = 4;

enum class Render { None, Hardware, Fake };
enum class Event { None, Latched, HeldMiss, HeldVisible, Released };

struct Decision {
    Render render = Render::None;
    int x = 0, y = 0, cols = 1;
    Event event = Event::None;
    // Caller should repaint after this many ms to re-evaluate
    // a held latch (0 = no recheck needed).
    int recheckMs = 0;
};

struct CursorLatch {
    bool latched = false;
    int x = 0, y = 0, cols = 1;
    qint64 lastSeenMs = 0;
    int misses = 0;
    qint64 visibleSinceMs = -1;

    void reset() { *this = CursorLatch(); }

    // One paint's observation. detectedKnown=false when the
    // cursor cell was not collected this paint (detection
    // unknown, not negative evidence).
    Decision observe(qint64 nowMs, bool visible, bool inViewport,
                     int curX, int curY, bool detectedKnown,
                     bool detectedFake, int detectedCols) {
        Decision d;
        if (!visible && inViewport && detectedKnown && detectedFake) {
            d.event = latched ? Event::None : Event::Latched;
            latched = true;
            x = curX;
            y = curY;
            cols = qMax(1, detectedCols);
            lastSeenMs = nowMs;
            misses = 0;
            visibleSinceMs = -1;
            d.render = Render::Fake;
            d.x = x; d.y = y; d.cols = cols;
            return d;
        }
        if (!latched) {
            if (visible && inViewport) {
                d.render = Render::Hardware;
                d.x = curX; d.y = curY;
            }
            return d;
        }
        // Latched from here.
        if (!inViewport) {
            // Scrolled away: draw nothing, keep the latch for
            // the return to the bottom (re-detection refreshes
            // it; a stale latch releases on the next in-viewport
            // sustained miss/visible run).
            return d;
        }
        if (visible) {
            if (visibleSinceMs < 0) visibleSinceMs = nowMs;
            const qint64 heldFor = nowMs - visibleSinceMs;
            if (heldFor >= kHoldMs) {
                reset();
                d.event = Event::Released;
                d.render = Render::Hardware;
                d.x = curX; d.y = curY;
                return d;
            }
            // Transient excursion (mid-redraw) or the first
            // frames back at a shell prompt: keep rendering
            // the fake cursor at its latched cell, suppress
            // the hardware cursor wherever it is.
            d.event = Event::HeldVisible;
            d.render = Render::Fake;
            d.x = x; d.y = y; d.cols = cols;
            d.recheckMs = int(kHoldMs - heldFor) + 10;
            return d;
        }
        visibleSinceMs = -1;
        // Follow the parked hidden-cursor position: typing and
        // streaming scroll move the input cell before the next
        // clean detection, and the style must move with it.
        x = curX;
        y = curY;
        if (detectedKnown && !detectedFake) {
            ++misses;
            const qint64 sinceSeen = nowMs - lastSeenMs;
            if (misses >= kMissLimit && sinceSeen >= kHoldMs) {
                reset();
                d.event = Event::Released;
                return d; // plain cell, no cursor (pager)
            }
            d.event = Event::HeldMiss;
            d.recheckMs = int(qMax<qint64>(10, kHoldMs - sinceSeen)) + 10;
        }
        d.render = Render::Fake;
        d.x = x; d.y = y; d.cols = cols;
        return d;
    }
};

inline const char *eventName(Event e) {
    switch (e) {
    case Event::None: return "none";
    case Event::Latched: return "latched";
    case Event::HeldMiss: return "held-miss";
    case Event::HeldVisible: return "held-visible";
    case Event::Released: return "released";
    }
    return "?";
}

} // namespace cursorstate
