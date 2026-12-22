// Hyprland's ways of naming a window, a workspace or a monitor in a config, and finding the window
// that lies in a direction.
#include "Log.hpp"
#include "WindowManager.hpp"
#include <algorithm>
#include <cmath>
#include <map>
#include <regex>
#include <set>

namespace hm {

bool truthy(const std::string& v) { return v == "1" || v == "true" || v == "on" || v == "yes"; }

static bool isNumber(const std::string& s) {
    size_t i = !s.empty() && (s[0] == '-' || s[0] == '+') ? 1 : 0;
    return i < s.size() && std::ranges::all_of(s.begin() + (long)i, s.end(), [](unsigned char c) { return std::isdigit(c); });
}

// Hyprland matches with RE2, and always the whole text. (?i) is the one RE2 spelling that configs use
// and std::regex doesn't know.
bool regexFull(const std::string& pattern, const std::string& text) {
    static std::map<std::string, std::optional<std::regex>> cache;
    auto it = cache.find(pattern);
    if (it == cache.end()) {
        std::string p = pattern;
        auto flags = std::regex::ECMAScript;
        for (size_t at; (at = p.find("(?i)")) != std::string::npos;) { p.erase(at, 4); flags |= std::regex::icase; }
        std::optional<std::regex> re;
        try { re.emplace(p, flags); } catch (const std::regex_error&) { log(LogLevel::Warn, "bad regex: {}", pattern); }
        it = cache.emplace(pattern, std::move(re)).first;
    }
    return it->second && std::regex_match(text, *it->second);
}

static bool matchAny(const std::string& pattern, const std::vector<std::string>& candidates) {
    const bool negate = pattern.starts_with("negative:");
    const std::string p = negate ? pattern.substr(9) : pattern;
    return std::ranges::any_of(candidates, [&](const std::string& c) { return regexFull(p, c); }) != negate;
}

bool WindowManager::hasTag(const Window& w, const std::string& tag) { return w.tags.contains(tag) || w.tags.contains(tag + "*"); }

bool WindowManager::matchProp(std::string prop, const std::string& val, const Window& w) const {
    std::erase(prop, '_');
    std::ranges::transform(prop, prop.begin(), [](unsigned char c) { return std::tolower(c); });
    if (prop == "class" || prop == "initialclass") {
        std::vector<std::string> names = {prop == "class" ? w.cls : w.initialClass, w.bundleID, w.appName};
        for (auto& a : linuxClassesFor(w.bundleID)) names.push_back(a);
        return matchAny(val, names);
    }
    if (prop == "title") return matchAny(val, {w.title});
    if (prop == "initialtitle") return matchAny(val, {w.initialTitle});
    if (prop == "tag") return val.starts_with("negative:") ? !hasTag(w, val.substr(9)) : hasTag(w, val);
    if (prop == "float" || prop == "floating") return truthy(val) == w.floating;
    if (prop == "fullscreen") return truthy(val) == (w.fullscreen != 0);
    if (prop == "pin" || prop == "pinned") return truthy(val) == w.pinned;
    if (prop == "xwayland") return !truthy(val);
    if (prop == "focus") return truthy(val) == (w.id == m_focused);
    if (prop == "group") return truthy(val) == (w.group != 0);
    if (prop == "modal") return truthy(val) == w.modal;
    if (prop == "workspace" || prop == "onworkspace") return matchesWorkspace(val, w.workspace);
    if (prop == "fullscreenstateinternal") return val == "*" || std::atoi(val.c_str()) == w.fullscreen;
    if (prop == "fullscreenstateclient") return val == "*" || std::atoi(val.c_str()) == w.fullscreenClient;
    if (prop == "fullscreenstate") { // internal client
        auto a = splitArgs(val, ' ');
        return (a[0] == "*" || std::atoi(a[0].c_str()) == w.fullscreen) && (a.size() < 2 || a[1] == "*" || std::atoi(a[1].c_str()) == w.fullscreenClient);
    }
    return false; // content, xdg_tag: Wayland only
}

Window* WindowManager::selectWindow(const std::string& in) {
    const std::string s = trim(in);
    if (s.starts_with("active")) return focused();
    if (s.starts_with("floating") || s.starts_with("tiled")) { // the first one on this workspace
        const Window*  f  = focused();
        const Monitor* m  = focusedMonitor();
        const int      ws = f ? f->workspace : m ? m->activeWorkspace : 0;
        for (auto& [id, w] : m_windows) if (w.workspace == ws && w.floating == s.starts_with("floating") && !w.behind) return &w;
        return nullptr;
    }
    const auto  c    = s.find(':');
    std::string prop = c == std::string::npos ? "" : s.substr(0, c), val = c == std::string::npos ? s : s.substr(c + 1);
    std::ranges::transform(prop, prop.begin(), [](unsigned char ch) { return std::tolower(ch); });
    if (prop == "address" || prop == "pid") {
        try {
            if (prop == "address") return window((WindowID)std::stoul(val.starts_with("0x") ? val.substr(2) : val, nullptr, 16));
            const long pid = std::stol(val);
            for (auto& [id, w] : m_windows) if (w.pid == pid && !w.behind) return &w;
        } catch (...) {}
        return nullptr;
    }
    if (prop != "class" && prop != "initialclass" && prop != "title" && prop != "initialtitle" && prop != "tag") { prop = "class"; val = s; }
    for (auto& [id, w] : m_windows) if (matchProp(prop, val, w)) return &w;
    return nullptr;
}

// ------------------------------------------------------------------ monitors
char dirOf(const std::string& s) { // Hyprland also knows t and b, and Lua configs spell them out
    if (s.empty()) return 0;
    switch (s[0]) {
        case 'l': case 'r': case 'u': case 'd': return s[0];
        case 't': return 'u';
        case 'b': return 'd';
        default: return 0;
    }
}

Monitor* WindowManager::monitorInDirection(const Monitor& from, char dir) {
    Monitor* best = nullptr;
    double   bestScore = 1e18;
    const Box& a = from.full;
    for (auto& m : m_monitors) {
        if (m.id == from.id) continue;
        const Box&   b    = m.full;
        const bool   side = dir == 'l' || dir == 'r';
        const double gap  = dir == 'l' ? a.x - b.right() : dir == 'r' ? b.x - a.right() : dir == 'u' ? a.y - b.bottom() : b.y - a.bottom();
        const double shared = side ? std::min(a.bottom(), b.bottom()) - std::max(a.y, b.y) : std::min(a.right(), b.right()) - std::max(a.x, b.x);
        if (gap < -1 || shared <= 0) continue;
        if (const double score = gap * 1e4 - shared; score < bestScore) { bestScore = score; best = &m; }
    }
    return best;
}

Monitor* WindowManager::selectMonitor(const std::string& in) {
    const std::string s = trim(in);
    Monitor* cur = focusedMonitor();
    if (!cur || s.empty()) return nullptr;
    if (s == "current") return cur;
    if (s.size() == 1 && dirOf(s)) return monitorInDirection(*cur, dirOf(s));
    if ((s[0] == '+' || s[0] == '-') && isNumber(s)) {
        const long n = (long)m_monitors.size(), at = cur - m_monitors.data();
        return &m_monitors[(size_t)(((at + std::atol(s.c_str())) % n + n) % n)];
    }
    if (isNumber(s)) return monitorById(std::atoi(s.c_str()));
    for (auto& m : m_monitors) if (s.starts_with("desc:") ? m.description.starts_with(trim(s.substr(5))) : m.name == s) return &m;
    return nullptr;
}

// ------------------------------------------------------------------ workspaces
int WindowManager::namedWorkspace(const std::string& name) {
    for (auto& [id, n] : m_names) if (n == name) return id;
    for (auto& [id, n] : m_specialNames) if (id <= NAMED_WORKSPACE_START && n == name) return id;
    int id = NAMED_WORKSPACE_START;
    while (m_specialNames.contains(id)) --id;
    m_specialNames[id] = name;
    return id;
}

// 0: there is no such workspace
int WindowManager::resolveWorkspace(const std::string& in, Monitor& m, bool* isSpecial) {
    const std::string s = trim(in);
    if (isSpecial) *isSpecial = false;
    if (s.empty()) return 0;
    if (s.starts_with("special")) {
        if (isSpecial) *isSpecial = true;
        return specialIdFor(s.size() > 8 ? s.substr(8) : "special");
    }
    if (s.starts_with("name:")) return s.size() > 5 ? namedWorkspace(s.substr(5)) : 0;
    const int cur = m.activeWorkspace;
    std::set<int> open, foreign; // foreign: showing on, living on or bound to another monitor
    for (auto& ws : workspaces()) if (!ws.special()) { open.insert(ws.id); if (ws.monitor != m.id) foreign.insert(ws.id); }
    if (s.starts_with("empty")) { // emptym: not one bound to another monitor; emptyn: from here on
        const std::string how = s.substr(5);
        const bool same = how.find('m') != std::string::npos;
        int id = how.find('n') != std::string::npos ? std::max(0, cur) : 0;
        auto used = [&](int ws) { return std::ranges::any_of(m_windows, [&](auto& p) { return p.second.workspace == ws; }); };
        do ++id; while (used(id) || (same && isForeign(id, m)));
        return id;
    }
    if (s.starts_with("prev")) {
        const auto it = m_previousOn.find(m.id);
        const int  id = s.ends_with("_per_monitor") ? (it == m_previousOn.end() ? 0 : it->second) : m_previousWorkspace;
        return id ? id : cur;
    }
    if (s == "next") return std::max(1, cur + 1);
    const bool relative = s.size() > 2 && (s[1] == '+' || s[1] == '-' || s[1] == '~') && isNumber(s.substr(2));
    if (relative && (s[0] == 'e' || s[0] == 'm')) { // among the open ones
        std::vector<int> v;
        for (int id : open) if (s[0] == 'e' || !foreign.contains(id)) v.push_back(id);
        if (v.empty()) return cur;
        const long n = (long)v.size(), at = std::ranges::find(v, cur) - v.begin();
        if (s[1] == '~') return v[(size_t)std::clamp(std::atol(s.c_str() + 2) - 1, 0L, n - 1)];
        return v[(size_t)(((at + std::atol(s.c_str() + 1)) % n + n) % n)];
    }
    if (relative && s[0] == 'r') { // also ones that don't exist yet, but not another monitor's
        std::vector<int> named;
        for (int id : open) if (id < 0 && !foreign.contains(id)) named.push_back(id);
        auto valid = [&](int id) { return !foreign.contains(id) && !isForeign(id, m); };
        auto up    = [&](int id) { do ++id; while (!valid(id)); return id; };
        long n     = std::atol(s.c_str() + (s[1] == '~' ? 2 : 1));
        if (s[1] == '~') {
            if (n >= 1 && n <= (long)named.size()) return named[(size_t)n - 1];
            int id = 0;
            for (long i = (long)named.size(); i < std::min(n, 10000L); ++i) id = up(id);
            return std::max(1, id);
        }
        int id = cur;
        for (long i = 0; i < std::min(std::abs(n), 10000L); ++i) {
            const auto at = std::ranges::find(named, id);
            if (n > 0) id = id > 0 ? up(id) : at != named.end() && at + 1 != named.end() ? *(at + 1) : up(0);
            else if (id < 0) { if (at == named.begin() || at == named.end()) break; id = *(at - 1); }
            else {
                int j = id - 1;
                while (j > 0 && !valid(j)) --j;
                if (j > 0) id = j;
                else if (!named.empty()) id = named.back();
                else break;
            }
        }
        return id;
    }
    if (isNumber(s)) return s[0] == '+' || s[0] == '-' ? std::max(1, cur + std::atoi(s.c_str())) : std::max(1, std::atoi(s.c_str()));
    return 0;
}

// ------------------------------------------------------------------ directions
// The tile without its gaps. Neighbouring tiles share an edge.
Box WindowManager::tileOf(const Window& w) {
    if (w.floating || w.fullscreen) return w.target;
    if (auto t = layoutFor(w.workspace)->tile(w.id)) return *t;
    const auto   gin    = gapsIn(w.workspace);
    const double border = borderOn(w.workspace);
    return w.target.inset(-gin[0] - border, -gin[1] - border, -gin[2] - border, -gin[3] - border);
}

Window* WindowManager::inDirection(const Box& a, int ws, int monitor, char dir, WindowID ignore, bool floating) {
    const bool history = m_cfg.getInt("binds:focus_preferred_method") == 0, others = m_cfg.getInt("binds:window_direction_monitor_fallback");
    const bool fs = std::ranges::any_of(m_windows, [&](auto& p) { return p.second.workspace == ws && p.second.fullscreen; });
    Window *best = nullptr, *near = nullptr, *here = nullptr; // here: on the same workspace, which goes first when the scrolling layout reaches past the screen
    double  hereScore = -1;
    double  bestScore = -1, nearScore = 1e18, bestAngle = 7;
    for (auto& [id, w] : m_windows) {
        if (id == ignore || !shows(w) || (!w.fullscreen && w.floating != floating)) continue;
        if (w.monitor == monitor && w.workspace != ws) continue;
        if (fs && w.workspace == ws && !w.fullscreen) continue;
        if (!others && w.monitor != monitor) continue;
        if (w.away && w.workspace != ws) continue;
        const Box b = tileOf(w);
        if (floating) { // by angle and distance
            const double dx = b.cx() - a.cx(), dy = b.cy() - a.cy(), dist = std::hypot(dx, dy);
            const double along = dir == 'l' ? -dx : dir == 'r' ? dx : dir == 'u' ? -dy : dy;
            const double angle = dist < 1e-6 ? 0 : std::acos(std::clamp(along / dist, -1.0, 1.0));
            constexpr double LIMIT = 0.3 * M_PI;
            if (angle > M_PI_2) continue;
            if (!best || (bestAngle < LIMIT && dist < bestScore && angle < LIMIT) || (angle < bestAngle && bestAngle > LIMIT)) { bestScore = dist; bestAngle = angle; best = &w; }
            continue;
        }
        const bool   side   = dir == 'l' || dir == 'r';
        const double gap    = dir == 'l' ? a.x - b.right() : dir == 'r' ? b.x - a.right() : dir == 'u' ? a.y - b.bottom() : b.y - a.bottom();
        const double shared = side ? std::min(a.bottom(), b.bottom()) - std::max(a.y, b.y) : std::min(a.right(), b.right()) - std::max(a.x, b.x);
        const double slack  = w.monitor == monitor ? 2 : 140; // between monitors lie menu bar and Dock
        if (std::abs(gap) <= slack && shared > 0) {
            const double score = history ? (double)w.focusSerial : shared;
            if (!best || score > bestScore) { bestScore = score; best = &w; }
            if (w.workspace == ws && (!here || score > hereScore)) { hereScore = score; here = &w; }
        }
        // An app that wouldn't shrink lies over its neighbours; then the nearest on that side will do.
        const bool beyond = dir == 'l' ? b.cx() < a.cx() - 1 : dir == 'r' ? b.cx() > a.cx() + 1 : dir == 'u' ? b.cy() < a.cy() - 1 : b.cy() > a.cy() + 1;
        if (!beyond || shared <= 0 || gap < -(side ? a.w : a.h) / 2) continue;
        if (const double score = std::max(gap, 0.0) * 10 - shared; score < nearScore) { nearScore = score; near = &w; }
    }
    return here ? here : best ? best : near;
}

Window* WindowManager::neighbour(const Window& from, char dir) { return inDirection(tileOf(from), from.workspace, from.monitor, dir, from.id, from.floating); }

} // namespace hm
