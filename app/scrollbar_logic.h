#pragma once
#include <algorithm>
#include <cstddef>

namespace scrollbar_logic {

inline int grabOffset(int pointerY, int thumbTop, int thumbHeight) {
    return std::clamp(pointerY - thumbTop, 0, thumbHeight);
}

inline std::size_t rowForPointer(int pointerY, int grab, int trackHeight,
                            std::size_t total, std::size_t visible) {
    if (total <= visible) return 0;
    const double frac = std::clamp(
        double(pointerY - grab) / std::max(1, trackHeight), 0.0, 1.0);
    return std::size_t(frac * double(total - visible) + 0.5);
}

} // namespace scrollbar_logic
