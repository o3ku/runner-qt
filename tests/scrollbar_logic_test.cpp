#include "../app/scrollbar_logic.h"
#include <cassert>
#include <iostream>

int main() {
    using namespace scrollbar_logic;
    // Pressing anywhere inside the thumb and keeping the pointer still
    // preserves the current scroll position.
    int top = 300, height = 24;
    int grab = grabOffset(310, top, height);
    assert(grab == 10);
    assert(rowForPointer(310, grab, 576, 100, 50) == 26);
    // Dragging keeps the original pointer-to-thumb offset.
    assert(rowForPointer(410, grab, 576, 100, 50) == 35);
    // Track clicks use the thumb center; clamp both ends.
    assert(rowForPointer(0, height / 2, 576, 100, 50) == 0);
    assert(rowForPointer(600, height / 2, 576, 100, 50) == 50);
    assert(rowForPointer(330, height / 2, 576, 100, 50) == 28);
    std::cout << "scrollbar_logic ok\n";
}
