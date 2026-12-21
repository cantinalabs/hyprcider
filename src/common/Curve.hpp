#pragma once
// An easing curve sampled at even time steps: s[0] = 0 at t = 0, s.back() = 1 at t = 1.
// Beziers and Hyprland 0.57's springs are both sent this way, so the daemon and the
// Dock payload need no curve maths of their own. Springs can overshoot past 1.
#include <cstddef>
#include <vector>

namespace hm {
inline double sampleCurve(const std::vector<double>& s, double t) {
    if (s.empty()) return t < 0 ? 0 : (t > 1 ? 1 : t);
    if (t <= 0) return s.front();
    if (t >= 1) return s.back();
    const double x = t * (double)(s.size() - 1);
    const size_t i = (size_t)x;
    const double f = x - (double)i;
    return i + 1 < s.size() ? s[i] + (s[i + 1] - s[i]) * f : s.back();
}
} // namespace hm
