#pragma once
// DPI-change refresh decision (boss 2026-12-29): returning
// from a 200% remote session left notification/UI font
// enlarged at the old scale. Any real DPR change must
// re-resolve fonts/metrics; identical reports (Qt sends
// several during a display switch) must not churn.
#include <cmath>

namespace dpi_logic {

inline bool changed(double oldDpr, double newDpr) {
    if (newDpr <= 0) return false;
    if (oldDpr <= 0) return true;
    return std::fabs(oldDpr - newDpr) > 0.01;
}

} // namespace dpi_logic
