// SidebarModel diff test: refreshes must be incremental —
// status ticks emit dataChanged only, no insert/remove/reset.
#include <QCoreApplication>
#include <cstdio>

#include "sidebar.h"

static int failures = 0;
#define CHECK(cond)                                                        \
    do {                                                                   \
        if (!(cond)) {                                                     \
            std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #cond);     \
            ++failures;                                                    \
        }                                                                  \
    } while (0)

static ChatInfo chat(const char *host, const char *session,
                     const char *status) {
    ChatInfo c;
    c.host = host;
    c.session = session;
    c.title = session;
    c.status = status;
    c.kind = "chat";
    return c;
}
static SidebarNode node(const char *id, bool online) {
    SidebarNode n;
    n.id = id;
    n.name = id;
    n.online = online;
    return n;
}

int main(int argc, char *argv[]) {
    QCoreApplication app(argc, argv);
    SidebarModel model;
    int inserts = 0, removes = 0, moves = 0, changes = 0, resets = 0;
    QObject::connect(&model, &QAbstractItemModel::rowsInserted,
                     [&](const QModelIndex &, int f, int l) {
                         inserts += l - f + 1;
                     });
    QObject::connect(&model, &QAbstractItemModel::rowsRemoved,
                     [&](const QModelIndex &, int f, int l) {
                         removes += l - f + 1;
                     });
    QObject::connect(&model, &QAbstractItemModel::rowsMoved,
                     [&](const QModelIndex &, int, int, const QModelIndex &,
                         int) { ++moves; });
    QObject::connect(&model, &QAbstractItemModel::dataChanged,
                     [&](const QModelIndex &, const QModelIndex &) {
                         ++changes;
                     });
    QObject::connect(&model, &QAbstractItemModel::modelReset,
                     [&] { ++resets; });

    SidebarNode a = node("a", true);
    a.sessions = {chat("a", "s1", "idle"), chat("a", "s2", "working")};
    SidebarNode b = node("b", false);
    model.sync({a, b});
    CHECK(model.rowCount() == 2);
    CHECK(model.rowCount(model.index(0, 0)) == 2);
    CHECK(resets == 0);

    // Persistent index (selection) survives a status tick, and
    // the tick is dataChanged-only.
    QPersistentModelIndex sel = model.indexForSession("a", "s2");
    CHECK(sel.isValid());
    inserts = removes = moves = changes = 0;
    a.sessions[1].status = "needsYou";
    a.sessions[1].unread = true;
    model.sync({a, b});
    CHECK(inserts == 0 && removes == 0 && moves == 0 && resets == 0);
    CHECK(changes == 1);
    CHECK(sel.isValid() && sel.row() == 1);
    CHECK(model.chatAt(sel)->status == "needsYou");

    // Identical snapshot: no signals at all.
    inserts = removes = moves = changes = 0;
    model.sync({a, b});
    CHECK(inserts == 0 && removes == 0 && moves == 0 && changes == 0);

    // Reorder (b comes online+paired ahead of a): one move.
    inserts = removes = moves = changes = 0;
    b.online = true;
    model.sync({b, a});
    CHECK(moves == 1 && inserts == 0 && removes == 0);
    CHECK(model.nodeAt(model.index(0, 0))->id == "b");
    CHECK(sel.isValid() && sel.parent().row() == 1);

    // Session removed + node removed.
    inserts = removes = moves = changes = 0;
    a.sessions.removeAt(0);
    model.sync({a});
    CHECK(removes == 2); // s1 and node b
    CHECK(model.rowCount() == 1);
    CHECK(model.rowCount(model.index(0, 0)) == 1);
    CHECK(sel.isValid() && sel.row() == 0);

    // New node with sessions inserts once.
    inserts = removes = 0;
    SidebarNode c = node("c", true);
    c.sessions = {chat("c", "s9", "starting")};
    model.sync({a, c});
    CHECK(inserts == 1);
    CHECK(model.rowCount(model.index(1, 0)) == 1);

    // Route tag: relay -> direct is a header dataChanged only,
    // and the tooltip spells the route out.
    inserts = removes = moves = changes = 0;
    a.route = "relay";
    model.sync({a, c});
    CHECK(changes == 1 && inserts == 0 && removes == 0 && moves == 0);
    CHECK(model.data(model.index(0, 0), Qt::ToolTipRole).toString()
              .contains(QString::fromUtf8("中继")));
    a.route = "lan";
    a.routeEndpoint = "192.168.1.42:41920";
    model.sync({a, c});
    CHECK(model.data(model.index(0, 0), Qt::ToolTipRole).toString()
              .contains("192.168.1.42:41920"));
    CHECK(routeShortLabel("lan") == QString::fromUtf8("直连"));
    CHECK(routeShortLabel("tailscale") == QString::fromUtf8("直连"));
    CHECK(routeShortLabel("relay") == QString::fromUtf8("中继"));
    CHECK(routeShortLabel("").isEmpty());

    if (failures == 0) std::printf("sidebar model test OK\n");
    return failures ? 1 : 0;
}
