// Which windows get a coloured border, how thick and in what colours. Drawing it is the platform's job.
#include "WindowManager.hpp"
#include <algorithm>

namespace hm {

// rgba(33ccffee), rgb(33ccff), rgba(51, 204, 255, 0.9), 0xAARRGGBB, or that as a plain number (from Lua)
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

// "COLOR [COLOR...] [45deg]"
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

// A rule's border_color: one gradient for both, two colours (active, inactive), or two gradients that each end in an angle.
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

double WindowManager::borderSizeOf(const Window& w) const {
    const auto rule = ruleFor(w.workspace).border;
    return w.borderSize >= 0 ? w.borderSize : rule && !*rule ? 0 : borderOn(w.workspace);
}

Gradient WindowManager::borderColorOf(const Window& w) const { return borderColorOf(w, w.id == m_focused); }
Gradient WindowManager::borderColorOf(const Window& w, bool active) const {
    if (!w.borderColor.empty()) if (auto g = ruleColor(w.borderColor, active); !g.colors.empty()) return g;
    std::string key = active ? "general:col.active_border" : "general:col.inactive_border";
    if (auto g = m_groups.find(w.group); g != m_groups.end()) key = std::string("group:col.border_") + (g->second.locked || m_groupsLocked ? "locked_" : "") + (active ? "active" : "inactive");
    return parseGradient(m_cfg.getStr(key.c_str()));
}

void WindowManager::updateBorders() {
    std::vector<Border> want;
    if (m_cfg.getInt("hyprmac:borders"))
        for (auto& [id, w] : m_windows) {
            const double size = borderSizeOf(w);
            if (size <= 0 || w.behind || w.away || w.hidden || w.fullscreen == 2 || !(w.pinned || laidOut(w.workspace))) continue;
            if (Border b{.id = id, .size = size, .color = borderColorOf(w), .outOfSight = !visible(w)}; !b.color.colors.empty()) want.push_back(std::move(b));
        }
    if (want == m_borders) return;
    m_borders = want;
    m_backend.showBorders(want, m_cfg.animation("border"));
}

} // namespace hm
