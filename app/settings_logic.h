#pragma once

// Settings navigation shape (v0.21.0 simplification, terminal
// types moved to the Terminal page in v0.23.6; nav reordered
// v0.23.9): Appearance and terminal types live on the Terminal
// page, 智能体 stands alone, nav is 5 entries in boss order:
// 终端 / 智能体 / 账户 / 通知 / 关于.
// Pure data, unit-tested (tests/settings_logic_test.cpp); the
// dialog in app/main.cpp builds its nav/pages from this list so
// the two can never drift apart.
#include <string>
#include <utility>
#include <vector>

namespace settings_logic {

// Page indices, in nav order.
inline constexpr int kTerminalPage = 0; // 终端 + 终端类型 + 外观与启动
inline constexpr int kAgentsPage = 1;   // 智能体 only
inline constexpr int kAccountPage = 2;
inline constexpr int kNotifyPage = 3;
inline constexpr int kAboutPage = 4;

inline std::vector<std::string> categories() {
    return {"终端", "智能体", "账户", "通知", "关于"};
}

// Clamp a requested page (palette / deep link) into range; a
// stale index from the old 7-page layout lands on 关于, never
// past the end.
inline int resolvePage(int requested) {
    const int count = int(categories().size());
    if (requested < 0) return 0;
    return requested >= count ? count - 1 : requested;
}

// The About page shows only the common shortcuts; the full
// table lives in README.md (linked from About). Keep this list
// short -- it is a reminder, not the reference.
inline std::vector<std::pair<std::string, std::string>>
commonShortcuts() {
    return {
        {"Ctrl+Shift+P", "命令面板"},
        {"Ctrl+Shift+K", "切换会话（全部电脑）"},
        {"Alt+1…9 / Ctrl+1…9", "跳到第 1…9 个标签"},
        {"Ctrl+Tab / Ctrl+Shift+Tab", "下一个 / 上一个标签"},
        {"Alt+F", "关闭当前标签（仅分离，不结束会话）"},
        {"Ctrl+Shift+\\ / Ctrl+Shift+-", "向右 / 向下分屏"},
        {"Ctrl+,", "设置"},
        {"Ctrl+Shift+F", "终端查找"},
        {"Ctrl+Shift+C / Ctrl+Shift+V", "终端复制 / 粘贴"},
    };
}

} // namespace settings_logic
