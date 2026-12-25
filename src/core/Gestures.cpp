// trackpad swipes and pinches
#include "Gestures.hpp"
#include "Log.hpp"
#include "WindowManager.hpp"
#include <algorithm>
#include <cmath>

namespace hm {

constexpr double SWIPE = 45, PINCH = 0.28; // points and share of the spread

std::optional<GestureTracker::Found> GestureTracker::feed(const std::vector<Touch>& now) {
    if (now.size() < 2) { m_from.clear(); if (now.empty()) m_done = false; return std::nullopt; }
    if (m_done) return std::nullopt;
    if (now.size() != m_from.size() || std::ranges::any_of(now, [&](auto& t) { return !m_from.contains(t.id); })) { // start over when a finger joins
        m_from.clear();
        for (auto& t : now) m_from[t.id] = {t.x, t.y};
        return std::nullopt;
    }
    const double n = (double)now.size();
    double x0 = 0, y0 = 0, x1 = 0, y1 = 0, r0 = 0, r1 = 0;
    for (auto& t : now) { auto [x, y] = m_from[t.id]; x0 += x / n; y0 += y / n; x1 += t.x / n; y1 += t.y / n; }
    for (auto& t : now) { auto [x, y] = m_from[t.id]; r0 += std::hypot(x - x0, y - y0) / n; r1 += std::hypot(t.x - x1, t.y - y1) / n; }
    const double dx = x1 - x0, dy = y1 - y0, spread = r0 > 1 ? r1 / r0 - 1 : 0;
    char dir = 0;
    if (std::hypot(dx, dy) >= SWIPE) {
        if (std::max(std::abs(dx), std::abs(dy)) < 1.5 * std::min(std::abs(dx), std::abs(dy))) return std::nullopt; // too diagonal to tell
        dir = std::abs(dx) > std::abs(dy) ? (dx < 0 ? 'l' : 'r') : (dy > 0 ? 'u' : 'd');
    } else if (std::abs(spread) >= PINCH && std::abs(r1 - r0) > 20) dir = spread < 0 ? 'i' : 'o';
    if (!dir) return std::nullopt;
    m_done = true;
    return Found{(int)now.size(), dir};
}

bool Gesture::fits(int count, char dir, uint32_t held) const {
    if (count != fingers || held != mods) return false;
    const bool pinch = dir == 'i' || dir == 'o', side = dir == 'l' || dir == 'r';
    if (pinch) return direction == "pinch" || direction == (dir == 'i' ? "pinchin" : "pinchout");
    return direction == "swipe" || direction == (side ? "horizontal" : "vertical") || direction == (dir == 'l' ? "left" : dir == 'r' ? "right" : dir == 'u' ? "up" : "down");
}

std::optional<std::string> Config::addGesture(Gesture g) {
    static const std::pair<const char*, const char*> SHORT[] = {{"l", "left"}, {"r", "right"}, {"u", "up"}, {"d", "down"}, {"t", "up"}, {"b", "down"}, {"horiz", "horizontal"}, {"vert", "vertical"}, {"zoomin", "pinchout"}, {"zoomout", "pinchin"}};
    for (auto& [a, b] : SHORT) if (g.direction == a) g.direction = b;
    static const char* DIRS[] = {"swipe", "horizontal", "vertical", "left", "right", "up", "down", "pinch", "pinchin", "pinchout"};
    if (std::ranges::find(DIRS, g.direction) == std::end(DIRS)) return std::format("invalid gesture direction \"{}\"", g.direction);
    if (g.fingers < 2 || g.fingers > 9) return std::format("invalid value {} for gesture finger count", g.fingers);
    std::erase_if(m_gestures, [&](auto& o) { return o.fingers == g.fingers && o.direction == g.direction && o.mods == g.mods; }); // the last one wins
    if (g.action == "unset") return std::nullopt;
    static const char* ACTIONS[] = {"workspace", "special", "close", "fullscreen", "float", "dispatcher", "lua"};
    static const char* LINUX[]   = {"move", "resize", "cursorZoom", "scroll_move"};
    if (std::ranges::find(LINUX, g.action) != std::end(LINUX)) { warn(std::format("the gesture action {} isn't available on macOS", g.action)); return std::nullopt; }
    if (std::ranges::find(ACTIONS, g.action) == std::end(ACTIONS)) return std::format("invalid gesture \"{}\"", g.action);
    if (g.fingers == 2) { warn("gestures with two fingers aren't available on macOS: they scroll and zoom"); return std::nullopt; }
    m_gestures.push_back(std::move(g));
    return std::nullopt;
}

// fingers direction then mod and scale then the action
std::optional<std::string> Config::onGesture(const std::string& v) {
    auto p = splitArgs(v, ',');
    if (p.size() < 3) return "gesture: expected FINGERS, DIRECTION, ACTION";
    Gesture g{.fingers = std::atoi(p[0].c_str()), .direction = p[1]};
    size_t i = 2;
    for (; i < p.size() && (p[i].starts_with("mod:") || p[i].starts_with("scale:")); ++i) if (p[i][0] == 'm') g.mods = parseMods(p[i].substr(4));
    if (i >= p.size()) return "gesture: the action is missing";
    g.action = p[i++];
    for (; i < p.size(); ++i) g.arg += (g.arg.empty() ? "" : ",") + p[i];
    return addGesture(std::move(g));
}

// like hyprland it stops at the ends
void WindowManager::swipeWorkspace(Monitor& m, int by) {
    std::vector<int> open;
    for (auto& w : workspaces()) if (!w.special() && w.monitor == m.id) open.push_back(w.id);
    const auto at = std::ranges::find(open, m.activeWorkspace);
    if (at == open.end()) return;
    if (by < 0) { if (at != open.begin()) switchWorkspace(m, *(at - 1)); return; }
    if (at + 1 != open.end()) { switchWorkspace(m, *(at + 1)); return; }
    const bool bare = std::ranges::none_of(m_windows, [&](auto& p) { return p.second.workspace == m.activeWorkspace; });
    if (!bare && m_cfg.getInt("gestures:workspace_swipe_create_new")) dispatch("workspace", "r+1");
}

bool WindowManager::gesture(int fingers, char dir, uint32_t mods, bool run) {
    mods &= ~(uint32_t)MOD_CAPS & ~(uint32_t)MOD_MOD2;
    const auto& all = m_cfg.gestures();
    const auto  it  = std::ranges::find_if(all, [&](auto& g) { return g.fits(fingers, dir, mods); });
    if (it == all.end()) return false;
    if (!run) return true;
    const Gesture g = *it; // it can reload the config
    std::string r = "ok";
    if (g.luaRef >= 0) r = m_cfg.runLuaRef(g.luaRef);
    else if (g.action == "workspace") {
        const bool forward = dir == 'l' || dir == 'u' || dir == 'o';
        if (auto* m = focusedMonitor()) swipeWorkspace(*m, forward == (m_cfg.getInt("gestures:workspace_swipe_invert") != 0) ? 1 : -1);
    }
    else if (g.action == "special") r = dispatch("togglespecialworkspace", g.arg);
    else if (g.action == "close") r = dispatch("killactive", "");
    else if (g.action == "fullscreen") r = dispatch("fullscreen", g.arg.starts_with("max") ? "1" : "0");
    else if (g.action == "float") r = dispatch(g.arg == "float" ? "setfloating" : g.arg == "tile" ? "settiled" : "togglefloating", "");
    else {
        const auto p = splitArgs(g.arg, ',', 2);
        r = dispatch(p[0], p.size() > 1 ? p[1] : "");
    }
    if (r != "ok") log(LogLevel::Info, "gesture {}: {}", g.action, r);
    flushPending();
    return true;
}

} // namespace hm
