#pragma once
// easing curve sampled at even steps from 0 to 1
// springs can go past 1
#include <algorithm>
#include <cmath>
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

// speed left over from the last move that fades out during the next one
// so a new target halfway doesnt stop everything first
struct Glide {
    double v = 0, ms = 0; // pixels per ms and how long it lasts
    double at(double t) const {
        if (t <= 0 || t >= ms) return 0;
        const double u = 1 - t / ms;
        return v * t * u * u * u;
    }
    // had is the speed it had and gets is what the new move starts with
    static Glide from(double had, double gets, double distance, double durationMs) {
        const double more = had - gets;
        if (had * more <= 0) return {}; // the new move is already as fast
        constexpr double PEAK = 0.10547; // furthest it gets for v and ms of 1
        const double most = std::max(24.0, std::abs(distance) / 2);
        return {more, std::min({durationMs, 240.0, most / (std::abs(more) * PEAK)})};
    }
};
} // namespace hm
