#include "../app/dpi_logic.h"
#include <cassert>
#include <iostream>
int main() {
    using namespace dpi_logic;
    assert(changed(2.0, 1.0));   // remote 200% -> local 100%
    assert(changed(1.0, 2.0));
    assert(changed(1.25, 1.5));
    assert(!changed(1.0, 1.0));
    assert(!changed(2.0, 2.005));
    assert(changed(0, 1.0));
    assert(!changed(1.0, 0));
    std::cout << "dpi_logic ok\n";
}
