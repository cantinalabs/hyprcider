#pragma once
#include <cstdint>
#include <string>
#include <cmath>
#include <format>

namespace hm {

using WindowID = uint32_t; // CGWindowID on macOS

struct Box {
    double x = 0, y = 0, w = 0, h = 0;
    double right() const { return x + w; }
    double bottom() const { return y + h; }
    double cx() const { return x + w / 2; }
    double cy() const { return y + h / 2; }
    bool   empty() const { return w <= 0 || h <= 0; }
    Box    inset(double t, double r, double b, double l) const { return {x + l, y + t, w - l - r, h - t - b}; }
    Box    round() const { return {std::round(x), std::round(y), std::round(w), std::round(h)}; }
    bool   near(const Box& o, double eps = 1.0) const {
        return std::abs(x - o.x) <= eps && std::abs(y - o.y) <= eps && std::abs(w - o.w) <= eps && std::abs(h - o.h) <= eps;
    }
    bool operator==(const Box&) const = default;
    std::string str() const { return std::format("{:.0f},{:.0f} {:.0f}x{:.0f}", x, y, w, h); }
};

inline Box lerp(const Box& a, const Box& b, double t) {
    return {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.w + (b.w - a.w) * t, a.h + (b.h - a.h) * t};
}

// Hyprland-style address string, e.g. "0x1a2b".
inline std::string addressOf(WindowID id) { return std::format("0x{:x}", id); }

inline std::string hexAddr(WindowID id) { return std::format("{:x}", id); } // socket2 leaves out the 0x

} // namespace hm
