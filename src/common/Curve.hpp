#pragma once
// easing curve sampled at even steps from 0 to 1
// springs can go past 1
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
