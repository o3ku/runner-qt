// Incremental overview diff (v0.20.0): an overview tick used to
// re-synthesize every chat/mission/archived list and then churn
// the whole UI (pane sync for every pane, titlebar rebuild, picker
// model rebuild, notification observe for every session) even
// when nothing had changed -- the common case for a periodic
// overview. The synthesis itself stays (it is the authoritative
// parse), but everything downstream is now driven by this diff:
// only added/changed sessions are observed for notifications,
// only panes whose session changed/was removed (or that need an
// attach retry / prune-guard expiry) are touched, and the
// titlebar/picker rebuild only when a visible field changed.
//
// Pure value logic over session_info.h types; unit-tested in
// tests/overview_diff_test.cpp.
#pragma once

#include <QHash>
#include <QSet>
#include <QString>
#include <QVector>

#include "session_info.h"

namespace overview_diff {

struct ChatsDiff {
    QSet<QString> added;    // session ids only in `next`
    QSet<QString> removed;  // session ids only in `prev`
    QSet<QString> changed;  // in both, some field differs
    bool orderChanged = false; // relative order of common ids
    bool any() const {
        return !added.isEmpty() || !removed.isEmpty() ||
               !changed.isEmpty() || orderChanged;
    }
    // Sessions whose downstream state (pane, notification
    // baseline) may need work: added + changed. Removed sessions
    // only need pane pruning / tracker retention.
    bool touches(const QString &session) const {
        return added.contains(session) || changed.contains(session);
    }
};

inline ChatsDiff diffChats(const QVector<ChatInfo> &prev,
                           const QVector<ChatInfo> &next) {
    ChatsDiff diff;
    QHash<QString, const ChatInfo *> prevById;
    prevById.reserve(prev.size());
    for (const ChatInfo &chat : prev) prevById.insert(chat.session, &chat);
    QSet<QString> nextIds;
    nextIds.reserve(next.size());
    for (const ChatInfo &chat : next) {
        nextIds.insert(chat.session);
        auto it = prevById.constFind(chat.session);
        if (it == prevById.constEnd())
            diff.added.insert(chat.session);
        else if (**it != chat)
            diff.changed.insert(chat.session);
    }
    for (const ChatInfo &chat : prev)
        if (!nextIds.contains(chat.session))
            diff.removed.insert(chat.session);
    // Order of the sessions present in both (picker order is
    // re-sorted downstream, but mission member order and the
    // synthesis order feed grouping, so treat a reshuffle as a
    // visible change).
    QStringList prevCommon, nextCommon;
    for (const ChatInfo &chat : prev)
        if (nextIds.contains(chat.session))
            prevCommon.append(chat.session);
    for (const ChatInfo &chat : next)
        if (prevById.contains(chat.session))
            nextCommon.append(chat.session);
    diff.orderChanged = prevCommon != nextCommon;
    return diff;
}

// Mission/archived lists have no per-item downstream work besides
// picker/tooltip rendering, so a whole-list equality check is
// enough to decide whether the UI rebuild can be skipped.
inline bool missionsEqual(const QVector<MissionInfo> &a,
                          const QVector<MissionInfo> &b) {
    return a == b;
}
inline bool archivedEqual(const QVector<ChatInfo> &a,
                          const QVector<ChatInfo> &b) {
    return a == b;
}

}  // namespace overview_diff
