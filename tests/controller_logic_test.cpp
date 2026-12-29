#include "../app/controller_logic.h"
#include <cassert>
#include <iostream>
int main() {
    using namespace controller_logic;
    assert(!showBanner("you"));
    assert(!showBanner(""));
    assert(showBanner("desktop") && showBanner("browser") &&
           showBanner("none"));
    assert(bannerText("desktop", "") == "终端尺寸由主机桌面控制");
    assert(bannerText("browser", "iPhone") ==
           "终端尺寸由 iPhone 控制");
    assert(bannerText("browser", "") ==
           "终端尺寸由 其他设备 控制");
    assert(bannerText("none", "") == "终端尺寸无人控制");
    assert(bannerText("you", "").empty());
    // Controlled-elsewhere toast suppression: only when the
    // banner already explains it.
    assert(suppressControlledElsewhereError(
        "input", "terminal is controlled elsewhere", "browser"));
    assert(suppressControlledElsewhereError(
        "input", "terminal is controlled elsewhere", "none"));
    assert(!suppressControlledElsewhereError(
        "input", "terminal is controlled elsewhere", "you"));
    assert(!suppressControlledElsewhereError(
        "input", "terminal is controlled elsewhere", ""));
    assert(!suppressControlledElsewhereError(
        "attach", "terminal is controlled elsewhere", "browser"));
    assert(!suppressControlledElsewhereError(
        "input", "some other error", "browser"));
    std::cout << "controller_logic ok\n";
}
