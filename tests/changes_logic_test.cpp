// Logic test for app/changes_logic.h — porcelain v2 -z parsing,
// badges/labels, diff line kinds, same-machine heuristics.
#include <cstdio>
#include <string>

#include "changes_logic.h"

using namespace changes_logic;

static int failures = 0;
#define CHECK(cond)                                                     \
    do {                                                                \
        if (!(cond)) {                                                  \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++failures;                                                 \
        }                                                               \
    } while (0)

static std::string field(const std::string &s) { return s + '\0'; }

int main() {
    // Full sample mirroring real `git status --porcelain=v2 --branch
    // -z --untracked-files=all` output (paths with spaces included).
    std::string data;
    data += field("# branch.oid 4a071e58ace7b7cf3d835ed79f20765960ac9f38");
    data += field("# branch.head main");
    data += field("# branch.upstream origin/main");
    data += field("# branch.ab +2 -1");
    data += field("1 .D N... 100644 100644 000000 f2ad6c7 f2ad6c7 del.txt");
    data += field("1 .M N... 100644 100644 100644 6178079 6178079 mod.txt");
    data += field("2 R. N... 100644 100644 100644 7898192 7898192 R100 "
                  "new name.txt");
    data += field("old name.txt");
    data += field("1 A. N... 000000 100644 100644 0000000 19d9cc8 staged.txt");
    data += field("1 AM N... 000000 100644 100644 0000000 19d9cc8 both.txt");
    data += field("u UU N... 100644 100644 100644 100644 aaa bbb ccc conf.txt");
    data += field("? sub/inner.txt");
    data += field("? untracked file.txt");

    Status st = parseStatus(data);
    CHECK(st.branch == "main");
    CHECK(st.oid == "4a071e58ace7b7cf3d835ed79f20765960ac9f38");
    CHECK(st.upstream == "origin/main");
    CHECK(st.ahead == 2 && st.behind == 1);
    CHECK(st.changes.size() == 8);
    if (st.changes.size() == 8) {
        CHECK(st.changes[0].path == "del.txt" && badge(st.changes[0]) == "D");
        CHECK(st.changes[1].path == "mod.txt" && badge(st.changes[1]) == "M");
        CHECK(label(st.changes[1]) == "已修改");
        CHECK(st.changes[2].path == "new name.txt");
        CHECK(st.changes[2].origPath == "old name.txt");
        CHECK(badge(st.changes[2]) == "R");
        CHECK(st.changes[3].path == "staged.txt" && badge(st.changes[3]) == "A");
        CHECK(badge(st.changes[4]) == "AM");
        CHECK(label(st.changes[4]) == "已暂存新增 · 已修改");
        CHECK(st.changes[5].conflicted() && badge(st.changes[5]) == "U");
        CHECK(st.changes[6].untracked() && st.changes[6].path == "sub/inner.txt");
        CHECK(st.changes[7].path == "untracked file.txt");
        CHECK(badge(st.changes[7]) == "??" && label(st.changes[7]) == "未跟踪");
    }

    // Clean tree, detached HEAD, unborn branch, no upstream.
    Status clean = parseStatus(field("# branch.oid abcdef1234567") +
                               field("# branch.head (detached from abcdef1)"));
    CHECK(clean.branch.empty() && clean.changes.empty());
    CHECK(clean.upstream.empty() && clean.ahead == 0 && clean.behind == 0);
    Status unborn = parseStatus(field("# branch.oid (initial)") +
                                field("# branch.head main") +
                                field("? first.txt"));
    CHECK(unborn.oid.empty() && unborn.branch == "main");
    CHECK(unborn.changes.size() == 1);

    // Garbage / empty input never crashes and yields no changes.
    CHECK(parseStatus("").changes.empty());
    CHECK(parseStatus("nonsense\0more nonsense").changes.empty());

    // Diff line classification.
    CHECK(diffLineKind("@@ -1,2 +1,3 @@") == DiffLine::Hunk);
    CHECK(diffLineKind("diff --git a/x b/x") == DiffLine::Header);
    CHECK(diffLineKind("--- a/x") == DiffLine::Header);
    CHECK(diffLineKind("+++ b/x") == DiffLine::Header);
    CHECK(diffLineKind("Binary files a/x and b/x differ") == DiffLine::Header);
    CHECK(diffLineKind("+added") == DiffLine::Add);
    CHECK(diffLineKind("-removed") == DiffLine::Remove);
    CHECK(diffLineKind(" context") == DiffLine::Context);
    CHECK(diffLineKind("") == DiffLine::Context);

    // Same-machine heuristics.
    CHECK(sameMachineName("DESKTOP-ABC", "desktop-abc"));
    CHECK(sameMachineName("DESKTOP-ABC.local", "desktop-abc"));
    CHECK(!sameMachineName("DESKTOP-ABC", "laptop-xyz"));
    CHECK(!sameMachineName("", "desktop-abc"));
    CHECK(commitMatches("4a071e58", "4a071e58ace7b7cf3d835ed79f20765960ac9f38"));
    CHECK(commitMatches("4A071E58ACE7", "4a071e58ace7b7cf"));
    CHECK(!commitMatches("4a071e", "4a071e58ace7")); // too short (<7)
    CHECK(!commitMatches("deadbeefcafe", "4a071e58ace7"));
    CHECK(!commitMatches("", "4a071e58ace7"));

    if (failures == 0) std::printf("changes_logic_test: all ok\n");
    return failures ? 1 : 0;
}
