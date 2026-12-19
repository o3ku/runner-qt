#pragma once

// Pure logic for the right panel's local Files/Changes surfaces,
// kept free of Qt so it can be unit-tested (tests/changes_logic_test.cpp)
// like notify_logic.h. The UI feeds it `git status --porcelain=v2
// --branch -z` output read directly from the local checkout (same-
// machine node only; the companion protocol has no file-list/diff
// request, see yicheng47/runner#1778) plus hostname/commit strings
// used to recognise that a node is this machine.
#include <cctype>
#include <string>
#include <vector>

namespace changes_logic {

struct Change {
    char index = '.';    // staged status letter, '.' = unmodified
    char worktree = '.'; // unstaged status letter, '.' = unmodified
    std::string path;    // relative to the checkout top, '/'-separated
    std::string origPath; // rename/copy source, empty otherwise
    bool untracked() const { return index == '?' && worktree == '?'; }
    bool conflicted() const {
        return index == 'U' || worktree == 'U' ||
               (index == 'A' && worktree == 'A') ||
               (index == 'D' && worktree == 'D');
    }
};

struct Status {
    std::string branch;   // empty when detached
    std::string oid;      // HEAD commit, empty on an unborn branch
    std::string upstream; // empty when no upstream is configured
    int ahead = 0;
    int behind = 0;
    std::vector<Change> changes;
};

inline std::vector<std::string> splitNul(const std::string &data) {
    std::vector<std::string> fields;
    std::string::size_type start = 0;
    while (start < data.size()) {
        std::string::size_type nul = data.find('\0', start);
        if (nul == std::string::npos) {
            fields.push_back(data.substr(start));
            break;
        }
        fields.push_back(data.substr(start, nul - start));
        start = nul + 1;
    }
    return fields;
}

// Skip `count` space-separated tokens; returns the remainder (the
// path, which may itself contain spaces).
inline std::string afterTokens(const std::string &line, int count) {
    std::string::size_type pos = 0;
    for (int i = 0; i < count; ++i) {
        pos = line.find(' ', pos);
        if (pos == std::string::npos) return std::string();
        ++pos;
    }
    return line.substr(pos);
}

// Parse `git status --porcelain=v2 --branch -z --untracked-files=all`.
// With -z every entry (headers included) is NUL-terminated, paths are
// unquoted, and a rename/copy entry is followed by a bare NUL field
// holding the original path. Unknown lines are ignored, never fatal.
inline Status parseStatus(const std::string &data) {
    Status status;
    std::vector<std::string> fields = splitNul(data);
    for (std::size_t i = 0; i < fields.size(); ++i) {
        const std::string &line = fields[i];
        if (line.empty()) continue;
        if (line.rfind("# branch.oid ", 0) == 0) {
            std::string oid = line.substr(13);
            if (oid != "(initial)") status.oid = oid;
        } else if (line.rfind("# branch.head ", 0) == 0) {
            std::string head = line.substr(14);
            // "(detached from <ref>)" / "(no branch)": no branch name.
            if (head.empty() || head[0] != '(') status.branch = head;
        } else if (line.rfind("# branch.upstream ", 0) == 0) {
            status.upstream = line.substr(18);
        } else if (line.rfind("# branch.ab ", 0) == 0) {
            // "# branch.ab +<ahead> -<behind>"
            std::string rest = line.substr(12);
            std::string::size_type sp = rest.find(' ');
            if (sp != std::string::npos) {
                status.ahead = std::atoi(rest.substr(1, sp - 1).c_str());
                status.behind = std::atoi(rest.substr(sp + 2).c_str());
            }
        } else if ((line[0] == '1' || line[0] == '2' || line[0] == 'u') &&
                   line.size() > 4 && line[1] == ' ') {
            Change change;
            change.index = line[2];
            change.worktree = line[3];
            // Ordinary: 8 tokens before the path. Rename/copy: 9
            // (extra <X><score>). Unmerged: 10.
            int tokens = line[0] == '1' ? 8 : line[0] == '2' ? 9 : 10;
            change.path = afterTokens(line, tokens);
            if (line[0] == '2' && i + 1 < fields.size())
                change.origPath = fields[++i];
            if (!change.path.empty()) status.changes.push_back(change);
        } else if (line.rfind("? ", 0) == 0) {
            Change change;
            change.index = change.worktree = '?';
            change.path = line.substr(2);
            if (!change.path.empty()) status.changes.push_back(change);
        }
        // "! " (ignored) is never requested; anything else is skipped.
    }
    return status;
}

// One/two-letter badge for the changes list, e.g. "M", "A", "R",
// "??", "U". Staged letter wins, except a worktree deletion/modify
// after staging still shows both ("AM") so nothing is hidden.
inline std::string badge(const Change &change) {
    if (change.untracked()) return "??";
    if (change.conflicted()) return "U";
    std::string out;
    if (change.index != '.') out += change.index;
    if (change.worktree != '.' &&
        (out.empty() || change.worktree == 'M' || change.worktree == 'D'))
        out += change.worktree;
    return out.empty() ? std::string("·") : out;
}

// Human label (Chinese, matching the UI) for tooltip / diff header.
inline std::string label(const Change &change) {
    if (change.untracked()) return "未跟踪";
    if (change.conflicted()) return "冲突";
    std::string out;
    auto add = [&out](const char *text) {
        if (!out.empty()) out += " · ";
        out += text;
    };
    switch (change.index) {
    case 'A': add("已暂存新增"); break;
    case 'M': add("已暂存修改"); break;
    case 'D': add("已暂存删除"); break;
    case 'R': add("已暂存重命名"); break;
    case 'C': add("已暂存复制"); break;
    case 'T': add("已暂存类型变更"); break;
    default: break;
    }
    switch (change.worktree) {
    case 'M': add("已修改"); break;
    case 'D': add("已删除"); break;
    case 'T': add("类型变更"); break;
    default: break;
    }
    return out.empty() ? std::string("已变更") : out;
}

enum class DiffLine { Context, Add, Remove, Hunk, Header };

inline DiffLine diffLineKind(const std::string &line) {
    if (line.rfind("@@", 0) == 0) return DiffLine::Hunk;
    if (line.rfind("diff --git ", 0) == 0 ||
        line.rfind("index ", 0) == 0 ||
        line.rfind("--- ", 0) == 0 || line.rfind("+++ ", 0) == 0 ||
        line.rfind("new file", 0) == 0 ||
        line.rfind("deleted file", 0) == 0 ||
        line.rfind("rename ", 0) == 0 || line.rfind("copy ", 0) == 0 ||
        line.rfind("similarity ", 0) == 0 ||
        line.rfind("Binary files", 0) == 0 ||
        line.rfind("old mode", 0) == 0 || line.rfind("new mode", 0) == 0)
        return DiffLine::Header;
    if (!line.empty() && line[0] == '+') return DiffLine::Add;
    if (!line.empty() && line[0] == '-') return DiffLine::Remove;
    return DiffLine::Context;
}

// Node name vs this machine's hostname: case-insensitive, and only
// the first DNS label counts ("DESKTOP-ABC" == "desktop-abc.local").
inline bool sameMachineName(const std::string &a, const std::string &b) {
    auto firstLabel = [](const std::string &s) {
        std::string out;
        for (char c : s) {
            if (c == '.') break;
            out += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        }
        while (!out.empty() && (out.back() == ' ' || out.back() == '\t'))
            out.pop_back();
        return out;
    };
    std::string la = firstLabel(a), lb = firstLabel(b);
    return !la.empty() && la == lb;
}

// Overview commit (possibly abbreviated) vs a local HEAD: one must
// be a prefix of the other, at least 7 chars, so a coincidental
// short match cannot mark a remote checkout as local.
inline bool commitMatches(const std::string &a, const std::string &b) {
    std::size_t n = a.size() < b.size() ? a.size() : b.size();
    if (n < 7) return false;
    for (std::size_t i = 0; i < n; ++i)
        if (std::tolower(static_cast<unsigned char>(a[i])) !=
            std::tolower(static_cast<unsigned char>(b[i])))
            return false;
    return true;
}

} // namespace changes_logic
