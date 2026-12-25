// decides which windows get a border and its color
#include "WindowManager.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

namespace hm {

// rgba rgb hex or a plain number from lua
std::optional<uint32_t> parseColor(const std::string& in) {
    const std::string s = trim(in);
    try {
        const bool a = s.starts_with("rgba(");
        if (a || s.starts_with("rgb(")) {
            const std::string v = trim(s.substr(a ? 5 : 4, s.find(')') - (a ? 5 : 4)));
            if (v.find(',') != std::string::npos) {
                const auto p = splitArgs(v, ',');
                if (p.size() != (a ? 4u : 3u)) return std::nullopt;
                uint32_t c = a ? (uint32_t)std::lround(std::clamp(std::stod(p[3]), 0.0, 1.0) * 255) : 255;
                for (int i = 0; i < 3; ++i) c = c << 8 | (uint32_t)std::clamp(std::stoi(p[(size_t)i]), 0, 255);
                return c;
            }
            if (v.size() != (a ? 8u : 6u)) return std::nullopt;
            const auto n = (uint32_t)std::stoul(v, nullptr, 16);
            return a ? n >> 8 | n << 24 : n | 0xff000000;
        }
        size_t end = 0;
        const auto n = std::stoull(s, &end, s.starts_with("0x") ? 16 : 10);
        if (end == s.size()) return (uint32_t)n;
    } catch (const std::exception&) {}
    return std::nullopt;
}

// colors with an optional angle
Gradient parseGradient(const std::string& in) {
    Gradient g;
    std::string word;
    int depth = 0;
    auto take = [&] {
        if (word.ends_with("deg")) g.angle = std::atof(word.c_str());
        else if (auto c = parseColor(word)) g.colors.push_back(*c);
        word.clear();
    };
    for (char c : in + " ") {
        depth += c == '(' ? 1 : c == ')' ? -1 : 0;
        if (c == ' ' && !depth) { if (!word.empty()) take(); }
        else word += c;
    }
    return g;
}

// one gradient for both or active and inactive
static Gradient ruleColor(const std::string& in, bool active) {
    const Gradient all = parseGradient(in);
    const size_t   deg = in.find("deg"), again = deg == std::string::npos ? deg : in.find("deg", deg + 3);
    if (again != std::string::npos) return parseGradient(active ? in.substr(0, deg + 3) : in.substr(deg + 3));
    if (deg == std::string::npos && all.colors.size() == 2) return {{all.colors[active ? 0 : 1]}, 0};
    return all;
}

std::string to_string(const Gradient& g) {
    std::string out;
    for (uint32_t c : g.colors) out += std::format("{:x} ", c);
    return out + std::format("{:.0f}deg", g.angle);
}

// hue from 0 to 1
static uint32_t fromHsv(double h, double s, double v, uint32_t alpha) {
    uint32_t out = alpha;
    for (double n : {5.0, 3.0, 1.0}) {
        const double k = std::fmod(n + h * 6, 6);
        out = out << 8 | (uint32_t)std::lround(255 * (v - v * s * std::clamp(std::min(k, 4 - k), 0.0, 1.0)));
    }
    return out;
}

PictureColors colorsFrom(const std::vector<uint32_t>& pixels) {
    constexpr int BINS = 24;
    struct Bin { double weight = 0, x = 0, y = 0, s = 0, v = 0; };
    std::array<Bin, BINS> bins{};
    double total = 0;
    for (uint32_t p : pixels) {
        const double r = (p >> 16 & 255) / 255.0, g = (p >> 8 & 255) / 255.0, b = (p & 255) / 255.0;
        const double hi = std::max({r, g, b}), d = hi - std::min({r, g, b}), s = hi > 0 ? d / hi : 0;
        if (hi < 0.12 || s < 0.12) continue; // no color to speak of
        double h = hi == r ? (g - b) / d : hi == g ? 2 + (b - r) / d : 4 + (r - g) / d;
        h = std::fmod(h / 6 + 1, 1);
        const double w = s * hi, a = h * 2 * std::numbers::pi;
        Bin& to = bins[(size_t)(h * BINS) % BINS];
        to.weight += w; to.x += w * std::cos(a); to.y += w * std::sin(a); to.s += w * s; to.v += w * hi;
        total += w;
    }
    if (total <= (double)pixels.size() * 0.01) return {{{0xeed8d8d8, 0xee9a9a9a}, 45}, {{0xaa595959}, 0}};
    // count the bins next to it too so one color isnt split in two
    auto around = [&](int i) {
        Bin sum;
        for (int k : {-1, 0, 1}) {
            const Bin& b = bins[(size_t)((i + k + BINS) % BINS)];
            sum.weight += b.weight; sum.x += b.x; sum.y += b.y; sum.s += b.s; sum.v += b.v;
        }
        return sum;
    };
    auto strongest = [&](int awayFrom) {
        int best = -1;
        for (int i = 0; i < BINS; ++i) {
            const int far = std::abs(i - awayFrom);
            if (awayFrom >= 0 && std::min(far, BINS - far) < 3) continue;
            if (best < 0 || around(i).weight > around(best).weight) best = i;
        }
        return best;
    };
    auto hue = [](const Bin& b) { return std::fmod(std::atan2(b.y, b.x) / (2 * std::numbers::pi) + 1, 1); };
    // bright enough to see on any window
    auto lively = [&](const Bin& b, double h) { return fromHsv(h, std::clamp(b.s / b.weight, 0.55, 0.9), std::max(b.v / b.weight, 0.88), 0xee); };
    const int    main  = strongest(-1);
    const Bin    first = around(main), other = around(strongest(main));
    const bool   two   = other.weight > first.weight * 0.12;
    const double h     = hue(first);
    return {{{lively(first, h), two ? lively(other, hue(other)) : lively(first, std::fmod(h + 0.09, 1))}, 45}, {{fromHsv(h, 0.25, 0.4, 0xaa)}, 0}};
}

void WindowManager::wallpaperChanged(int monitor, const std::vector<uint32_t>& pixels) {
    if (pixels.empty()) m_wallpaper.erase(monitor);
    else m_wallpaper[monitor] = colorsFrom(pixels);
    updateBorders();
}

// these draw a phone and not a window so a border floats around it
static bool drawsDevice(const Window& w) {
    return w.bundleID == "com.apple.iphonesimulator" || w.bundleID == "com.apple.ScreenContinuity" || w.bundleID == "com.google.android.emulator" || w.appName.starts_with("qemu-system-");
}

double WindowManager::borderSizeOf(const Window& w) const {
    if (w.borderSize < 0 && drawsDevice(w)) return 0; // a rule can still give it one
    const auto rule = ruleFor(w.workspace).border;
    return w.borderSize >= 0 ? w.borderSize : rule && !*rule ? 0 : borderOn(w.workspace);
}

Gradient WindowManager::borderColorOf(const Window& w) const { return borderColorOf(w, w.id == m_focused); }
Gradient WindowManager::borderColorOf(const Window& w, bool active) const {
    if (!w.borderColor.empty()) if (auto g = ruleColor(w.borderColor, active); !g.colors.empty()) return g;
    const auto group = m_groups.find(w.group);
    const bool locked = group != m_groups.end() && (group->second.locked || m_groupsLocked);
    if (!locked && !m_wallpaper.empty() && m_cfg.getStr("hyprcider:border_colors") == "wallpaper") {
        auto it = m_wallpaper.find(w.monitor);
        if (it == m_wallpaper.end()) it = m_wallpaper.begin(); // couldnt read this one
        return active ? it->second.active : it->second.inactive;
    }
    std::string key = active ? "general:col.active_border" : "general:col.inactive_border";
    if (group != m_groups.end()) key = std::string("group:col.border_") + (locked ? "locked_" : "") + (active ? "active" : "inactive");
    return parseGradient(m_cfg.getStr(key.c_str()));
}

std::pair<Gradient, Gradient> WindowManager::colors() const {
    Window any; // no rules or stack
    any.monitor = m_focusedMonitor;
    return {borderColorOf(any, true), borderColorOf(any, false)};
}

void WindowManager::updateBorders() {
    if (auto now = colors(); now != m_colors) { m_colors = std::move(now); emit("bordercolors", ""); } // only we have this event
    std::vector<Border> want;
    if (m_cfg.getInt("hyprcider:borders"))
        for (auto& [id, w] : m_windows) {
            const double size = borderSizeOf(w);
            if (size <= 0 || w.behind || (w.away && w.strip.empty()) || w.hidden || w.fullscreen == 2 || !(w.pinned || laidOut(w.workspace))) continue;
            if (Border b{.id = id, .size = size, .color = borderColorOf(w), .outOfSight = !visible(w)}; !b.color.colors.empty()) want.push_back(std::move(b));
        }
    if (want == m_borders) return;
    m_borders = want;
    m_backend.showBorders(want, m_cfg.animation("border"));
}

} // namespace hm
