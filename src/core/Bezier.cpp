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

// One step of a damped spring towards 1, the closed form hyprutils uses.
static void springStep(double& value, double& velocity, const Spring& s, double dt) {
    const double m = std::max(s.mass, 0.0001), k = std::max(s.stiffness, 0.0001), c = std::max(s.damping, 0.0);
    const double x = value - 1, w0 = std::sqrt(k / m), g = c / (2 * m);
    if (g < w0) {
        const double wd = std::sqrt(w0 * w0 - g * g), e = std::exp(-g * dt), sn = std::sin(wd * dt), cs = std::cos(wd * dt);
        const double nx = e * (x * cs + ((velocity + g * x) / wd) * sn);
        velocity = e * (velocity * cs - ((g * velocity + w0 * w0 * x) / wd) * sn);
        value = 1 + nx;
    } else if (std::abs(g - w0) <= std::max(w0, 1.0) * 0.0001) {
        const double e = std::exp(-g * dt), b = velocity + g * x;
        value = 1 + e * (x + b * dt);
        velocity = e * (velocity - g * b * dt);
    } else {
        const double r = std::sqrt(g * g - w0 * w0), r1 = -g + r, r2 = -g - r;
        const double a = (velocity - r2 * x) / (r1 - r2), b = x - a, e1 = std::exp(r1 * dt), e2 = std::exp(r2 * dt);
        value = 1 + a * e1 + b * e2;
        velocity = a * r1 * e1 + b * r2 * e2;
    }
}

static std::vector<double> simulate(const Spring& s) {
    std::vector<double> v{0.0};
    double value = 0, vel = 0;
    for (int ms = 1; ms <= 5000; ++ms) {
        springStep(value, vel, s, 0.001);
        v.push_back(value);
        if (std::abs(1 - value) <= 0.001 && std::abs(vel) <= 0.001) break;
    }
    v.back() = 1.0;
    return v;
}

double Spring::settleMs() const { return (double)simulate(*this).size() - 1; }

std::vector<double> Spring::samples(size_t n) const {
    auto raw = simulate(*this);
    std::vector<double> out(n);
    for (size_t i = 0; i < n; ++i) {
        const double x = (double)i / (n - 1) * (raw.size() - 1);
        const size_t j = std::min((size_t)x, raw.size() - 1);
        out[i] = j + 1 < raw.size() ? raw[j] + (raw[j + 1] - raw[j]) * (x - j) : raw.back();
    }
    return out;
}

void BezierTable::reset() {
    m_curves.clear();
    m_springs.clear();
    m_curves["default"] = Bezier{0.0, 0.75, 0.15, 1.0}; // Hyprland's built-in default
    m_curves["linear"]  = Bezier{0.0, 0.0, 1.0, 1.0};
}

const Bezier& BezierTable::get(const std::string& name) const {
    if (auto it = m_curves.find(name); it != m_curves.end()) return it->second;
    return m_curves.at("default");
}

} // namespace hm
