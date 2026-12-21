#include "Bezier.hpp"
#include <algorithm>
#include <cmath>

namespace hm {

double Bezier::value(double x) const {
    x = std::clamp(x, 0.0, 1.0);
    if (x <= 0) return 0;
    if (x >= 1) return 1;
    // Solve X(s) = x. Newton first, bisection fallback. X is monotonic for
    // control x values in [0,1], which hyprlang/Hyprland expect.
    double s = x;
    for (int i = 0; i < 8; ++i) {
        const double err = cubic(m_x0, m_x1, s) - x;
        if (std::abs(err) < 1e-7) return cubic(m_y0, m_y1, s);
        const double u = 1 - s;
        const double d = 3 * u * u * m_x0 + 6 * u * s * (m_x1 - m_x0) + 3 * s * s * (1 - m_x1);
        if (std::abs(d) < 1e-6) break;
        s = std::clamp(s - err / d, 0.0, 1.0);
    }
    double lo = 0, hi = 1;
    s = x;
    for (int i = 0; i < 40; ++i) {
        const double v = cubic(m_x0, m_x1, s);
        if (std::abs(v - x) < 1e-7) break;
        (v < x ? lo : hi) = s;
        s = (lo + hi) / 2;
    }
    return cubic(m_y0, m_y1, s);
}

void BezierTable::reset() {
    m_curves.clear();
    m_curves["default"] = Bezier{0.0, 0.75, 0.15, 1.0}; // Hyprland's built-in default
    m_curves["linear"]  = Bezier{0.0, 0.0, 1.0, 1.0};
}

const Bezier& BezierTable::get(const std::string& name) const {
    if (auto it = m_curves.find(name); it != m_curves.end()) return it->second;
    return m_curves.at("default");
}

} // namespace hm
