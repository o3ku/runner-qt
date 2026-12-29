#pragma once
// Viewport-size controller banner (iOS Runner15 parity): the
// host grid size is owned by one controller; when it is not us,
// show who holds it plus a take-over button instead of silently
// rendering at a foreign size. Pure logic, unit-tested.
#include <string>

namespace controller_logic {

// kind: you | desktop | browser | none | "" (unknown/absent).
// Companion "desktop" = host desktop; local/delegate core
// already normalizes our own control to "you".
inline bool showBanner(const std::string &kind) {
    return kind == "desktop" || kind == "browser" ||
           kind == "none";
}

// Input rejected because another controller holds the
// terminal: the banner (who + 接管尺寸) already says it, so
// the raw daemon message must not also toast -- automatic
// DA/focus replies during snapshot load would surface it
// before the user typed anything. Only suppress when the
// pane's known controller explains it; unknown state still
// surfaces (translated by the caller).
inline bool suppressControlledElsewhereError(
        const std::string &tag, const std::string &message,
        const std::string &kind) {
    return tag == "input" &&
           message == "terminal is controlled elsewhere" &&
           showBanner(kind);
}

inline std::string bannerText(const std::string &kind,
                              const std::string &name) {
    if (kind == "desktop")
        return "终端尺寸由主机桌面控制";
    if (kind == "browser")
        return "终端尺寸由 " +
               (name.empty() ? std::string("其他设备") : name) +
               " 控制";
    if (kind == "none")
        return "终端尺寸无人控制";
    return "";
}

} // namespace controller_logic
