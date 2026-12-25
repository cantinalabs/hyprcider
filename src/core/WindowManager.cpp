#include "WindowManager.hpp"
#include "Log.hpp"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <set>
#include <utility>

namespace hm {

Box parkedFrame(const Monitor& m, const std::vector<Monitor>& all, const Box& size) {
    bool left = false, right = false;
    for (auto& o : all) {
        if (o.id == m.id) continue;
        right |= o.full.x >= m.full.right() - 1;
        left |= o.full.right() <= m.full.x + 1;
    }
    const bool useLeft = right && !left;
    return {useLeft ? m.full.x + 1 - size.w : m.full.right() - 1, m.full.bottom() - 1, size.w, size.h};
}

WindowManager::WindowManager(Config& cfg, IBackend& backend) : m_cfg(cfg), m_backend(backend) {
    m_cfg.dispatchHook = [this](const std::string& n, const std::string& a, const std::string& window) { return dispatchOn(window, n, a); };
    m_cfg.attach(this);
}

WindowManager::~WindowManager() {
    if (m_cfg.wm != this) return;
    m_cfg.attach(nullptr);
    m_cfg.dispatchHook = nullptr;
}

// lookups
Window* WindowManager::window(WindowID id) {
    auto it = m_windows.find(id);
    return it == m_windows.end() ? nullptr : &it->second;
}
Window* WindowManager::focused() { return window(m_focused); }
Monitor* WindowManager::monitorById(int id) {
    for (auto& m : m_monitors) if (m.id == id) return &m;
    return nullptr;
}
Monitor* WindowManager::focusedMonitor() {
    if (auto* m = monitorById(m_focusedMonitor)) return m;
    return m_monitors.empty() ? nullptr : &m_monitors.front();
}
Monitor& WindowManager::monitorFor(int ws) {
    if (auto it = m_workspaceMonitor.find(ws); it != m_workspaceMonitor.end())
        if (auto* m = monitorById(it->second)) return *m;
    Monitor* m = boundMonitor(ws);
    if (!m) m = focusedMonitor();
    m_workspaceMonitor[ws] = m->id;
    return *m;
}
Box WindowManager::areaFor(const Monitor& m) const { return m.usable; }

Layout* WindowManager::layoutFor(int ws) {
    std::string name = ruleFor(ws).layout;
    if (name.empty()) name = m_cfg.getStr("general:layout");
    Layout* want = m_dwindle.get(); // hyprland falls back to this too
    for (auto* l : allLayouts()) if (name == l->name()) want = l;
    Layout*& now = m_layoutOf[ws];
    if (!now) now = want;
    if (now == want) return want;
    // layout changed so hand the windows over
    std::vector<Window*> moving;
    for (WindowID id : now->order(ws)) if (auto* w = window(id); w && w->workspace == ws && !w->floating) moving.push_back(w);
    for (auto* w : moving) now->remove(*this, *w);
    now = want;
    m_gapsFor = ws;
    Window* last = nullptr;
    for (auto* w : moving) {
        want->arrange(*this, ws, layoutArea(ws));
        want->add(*this, *w, last);
        w->away = false;
        last = w;
    }
    return want;
}

std::string WindowManager::layoutOption(int ws, const std::string& key, const std::string& option) const {
    const auto r = ruleFor(ws);
    auto it = r.layoutOpts.find(key);
    return it != r.layoutOpts.end() && !it->second.empty() ? it->second : m_cfg.getStr(option.c_str());
}

Box WindowManager::layoutArea(int ws) {
    Box area = areaFor(monitorFor(ws));
    if (isSpecialId(ws)) {
        const double f = std::clamp(m_cfg.getFloat(m_layoutOf[ws] == m_master.get() ? "master:special_scale_factor" : "dwindle:special_scale_factor"), 0.1, 1.0);
        area = Box{area.cx() - area.w * f / 2, area.cy() - area.h * f / 2, area.w * f, area.h * f};
    }
    return area;
}

Strip WindowManager::stripOf(const Monitor& m, const Box& from, const Box& to) const {
    Strip s{.from = from, .to = to, .screen = m.full, .corner = parkedFrame(m, m_monitors, to)};
    for (auto& o : m_monitors) {
        if (o.id == m.id || o.full.y >= to.bottom() || o.full.bottom() <= to.y) continue;
        s.right |= o.full.x >= m.full.right() - 1;
        s.left  |= o.full.right() <= m.full.x + 1;
    }
    return s;
}

Box WindowManager::inView(const Box& b, Window& w) {
    const Monitor& m = monitorFor(w.workspace);
    const Box&     f = m.full;
    bool left = false, right = false, below = false; // is there a monitor on that side
    for (auto& o : m_monitors) {
        if (o.id == m.id) continue;
        const bool sameRow = o.full.y < b.bottom() && o.full.bottom() > b.y, sameColumn = o.full.x < b.right() && o.full.right() > b.x;
        right |= sameRow && o.full.x >= f.right() - 1;
        left  |= sameRow && o.full.right() <= f.x + 1;
        below |= o.full.y >= f.bottom() - 1 && (sameColumn || b.y >= f.bottom());
    }
    const double seenW = std::min(b.right(), f.right()) - std::max(b.x, f.x), seenH = std::min(b.bottom(), f.bottom()) - std::max(b.y, m.usable.y);
    w.away = seenW < 4 || seenH < 4;
    if (b.y >= m.usable.y - 1 && b.bottom() <= f.bottom() + 1) w.strip = b;
    if (w.away) { // wait just outside so it can slide back in
        if (seenW < 4 && b.x > f.x && !right) return Box{f.right() - 1, b.y, b.w, b.h};
        if (seenW < 4 && b.x <= f.x && !left) return Box{f.x + 1 - b.w, b.y, b.w, b.h};
        if (seenH < 4 && b.y > f.y && !below) return Box{b.x, f.bottom() - 1, b.w, b.h};
        return parkedFrame(m, m_monitors, b);
    }
    // cut it off if a monitor is next to it
    Box o = b;
    if (right && o.right() > f.right()) o.w = f.right() - o.x;
    if (left && o.x < f.x) { o.w -= f.x - o.x; o.x = f.x; }
    if (below && o.bottom() > f.bottom()) o.h = f.bottom() - o.y;
    if (o.y < m.usable.y) { o.h -= m.usable.y - o.y; o.y = m.usable.y; }
    const auto [minW, minH] = leastSize(w);
    if ((o.w < b.w && o.w < std::max(minW, 100.0)) || (o.h < b.h && o.h < std::max(minH, 60.0))) { w.away = true; return parkedFrame(m, m_monitors, b); }
    if (!w.strip.empty()) w.strip = o;
    return o;
}

bool WindowManager::scrollTo(Window& w) {
    if (w.floating || w.behind || !laidOut(w.workspace)) return false;
    if (m_paused) { // nothing scrolls so bring it here instead
        if (!w.away) return false;
        w.away = false;
        w.rest = Box{-1e6, 0, w.target.w, w.target.h}; // off every screen so it gets centered
        arrange(w.workspace);
        return true;
    }
    if (!layoutFor(w.workspace)->focused(*this, w, m_focusHow)) return false;
    arrange(w.workspace);
    return true;
}

void WindowManager::focusFromLayout(WindowID id, Layout::Focus how, bool warp) {
    const auto before = std::exchange(m_focusHow, how);
    focus(window(id), warp);
    m_focusHow = before;
}

std::vector<Window*> WindowManager::tiledOn(int ws) {
    std::vector<Window*> out;
    for (auto& [id, w] : m_windows) if (w.workspace == ws && !w.floating && !w.behind) out.push_back(&w);
    return out;
}

std::string WindowManager::workspaceName(int id) const {
    if (isSpecialId(id)) {
        auto it = m_specialNames.find(id);
        return "special:" + (it == m_specialNames.end() ? std::string("special") : it->second);
    }
    if (auto it = m_names.find(id); it != m_names.end()) return it->second;
    if (id <= NAMED_WORKSPACE_START) {
        auto it = m_specialNames.find(id);
        return it == m_specialNames.end() ? std::to_string(id) : it->second;
    }
    return std::to_string(id);
}

std::vector<Workspace> WindowManager::workspaces() const {
    std::set<int> ids;
    for (auto& [id, w] : m_windows) ids.insert(w.workspace);
    for (auto& r : m_cfg.workspaceRules()) if (r.enabled && r.persistent.value_or(false)) if (const int id = ruleTarget(r)) ids.insert(id);
    for (auto& m : m_monitors) { ids.insert(m.activeWorkspace); if (m.activeSpecial) ids.insert(m.activeSpecial); }
    std::vector<Workspace> out;
    for (int id : ids) {
        Workspace w{.id = id, .name = workspaceName(id)};
        auto it = m_workspaceMonitor.find(id);
        if (it != m_workspaceMonitor.end()) w.monitor = it->second;
        else if (auto* m = const_cast<WindowManager*>(this)->boundMonitor(id)) w.monitor = m->id;
        else w.monitor = m_monitors.empty() ? 0 : m_monitors.front().id;
        out.push_back(w);
    }
    return out;
}

bool WindowManager::visible(const Window& w) const {
    if (w.pinned) return true;
    for (auto& m : m_monitors)
        if (w.workspace == m.activeWorkspace || (m.activeSpecial && w.workspace == m.activeSpecial)) return true;
    return false;
}

Box WindowManager::applyGaps(const Box& n, const Box& area) const {
    const auto   gin = gapsIn(m_gapsFor), gout = gapsOut(m_gapsFor);
    const double border = borderOn(m_gapsFor);
    auto edge = [](double a, double b) { return std::abs(a - b) < 2.0; };
    const double t = (edge(n.y, area.y) ? gout[0] : gin[0]) + border;
    const double r = (edge(n.right(), area.right()) ? gout[1] : gin[1]) + border;
    const double b = (edge(n.bottom(), area.bottom()) ? gout[2] : gin[2]) + border;
    const double l = (edge(n.x, area.x) ? gout[3] : gin[3]) + border;
    return n.inset(t, r, b, l).round();
}

std::pair<double, double> WindowManager::minTile(WindowID id, Edges e) {
    auto* w = window(id);
    if (!w) return {0, 0};
    const auto [minW, minH] = leastSize(*w);
    if (minW <= 0 && minH <= 0) return {0, 0};
    const auto   gin = gapsIn(w->workspace), gout = gapsOut(w->workspace);
    const double border = borderOn(w->workspace);
    const double h = (e.t ? gout[0] : gin[0]) + (e.b ? gout[2] : gin[2]) + 2 * border;
    const double v = (e.r ? gout[1] : gin[1]) + (e.l ? gout[3] : gin[3]) + 2 * border;
    return {minW > 0 ? minW + v : 0, minH > 0 ? minH + h + (w->group ? barHeight() : 0) : 0};
}

std::pair<double, double> WindowManager::mostSize(const Window& w) const {
    if (w.group || w.floating) return {0, 0};
    return {std::abs(w.room.h - w.mostWAt) <= 2 ? w.mostW : 0, std::abs(w.room.w - w.mostHAt) <= 2 ? w.mostH : 0};
}

Box WindowManager::fitMost(const Box& room, Window& w) {
    w.room = room;
    const auto [mw, mh] = mostSize(w);
    Box b = room;
    if (mw > 0 && mw < b.w) { b.x += (b.w - mw) / 2; b.w = mw; }
    if (mh > 0 && mh < b.h) { b.y += (b.h - mh) / 2; b.h = mh; }
    return b;
}

std::vector<double> shareOut(double total, const std::vector<double>& weights, const std::vector<double>& mins) {
    const size_t n = weights.size();
    double sumMin = 0;
    for (double m : mins) sumMin += m;
    std::vector<double> out(n);
    if (sumMin > total) {
        for (size_t i = 0; i < n; ++i) out[i] = total * mins[i] / sumMin;
        // keep enough of it visible
        const double floor = total * 0.1;
        double fixed = 0, rest = 0;
        for (size_t i = 0; i < n; ++i) (out[i] < floor ? fixed : rest) += out[i] < floor ? floor : out[i];
        if (fixed < total && rest > 0) for (auto& o : out) o = o < floor ? floor : o * (total - fixed) / rest;
        else for (auto& o : out) o = total / (double)n;
        return out;
    }
    std::vector<bool> pinned(n, false);
    while (true) {
        double left = total, w = 0;
        for (size_t i = 0; i < n; ++i) if (pinned[i]) left -= mins[i]; else w += weights[i];
        bool again = false;
        for (size_t i = 0; i < n; ++i) {
            out[i] = pinned[i] ? mins[i] : left * weights[i] / w;
            if (!pinned[i] && out[i] < mins[i] - 1e-6) { pinned[i] = true; again = true; }
        }
        if (!again) return out;
    }
}

// monitors
void WindowManager::setMonitors(std::vector<Monitor> mons) {
    if (mons.empty()) return; // asleep
    const bool first = m_monitors.empty();
    std::set<int> used;
    std::vector<WindowID> shown;
    for (auto& [id, w] : m_windows) if (visible(w)) shown.push_back(id);
    const bool changed = !std::ranges::equal(mons, m_monitors, [](auto& a, auto& b) { return a.id == b.id && a.full == b.full && a.scale == b.scale; });
    carryOver(mons);
    for (auto& nm : mons) if (nm.activeWorkspace) used.insert(nm.activeWorkspace);
    std::vector<int> fresh;
    for (auto& nm : mons) if (!nm.activeWorkspace) fresh.push_back(nm.id);
    m_monitors = std::move(mons);
    displaysChanged(first);
    if (!monitorById(m_focusedMonitor) && !m_monitors.empty()) m_focusedMonitor = m_monitors.front().id;
    applyWorkspaceNames();
    applyReserved();
    for (int id : fresh) { // default workspace from the rules or the first free one
        Monitor& m = *monitorById(id);
        int ws = welcomeBack(m, used);
        for (auto& r : m_cfg.workspaceRules()) {
            const int t = r.enabled && r.isDefault.value_or(false) && !r.monitor.empty() ? ruleTarget(r) : 0;
            const Monitor* on = t && !used.contains(t) ? selectMonitor(r.monitor) : nullptr;
            if (!ws && on && on->id == id) ws = t;
        }
        auto busy = [&](int n) { auto it = m_workspaceMonitor.find(n); return it != m_workspaceMonitor.end() && it->second != id && std::ranges::any_of(m_windows, [&](auto& p) { return p.second.workspace == n; }); };
        for (int n = 1; !ws; ++n) if (!used.contains(n) && !isForeign(n, m) && !busy(n)) ws = n;
        m.activeWorkspace = ws;
        used.insert(ws);
        emit("monitoradded", m.name);
        emit("monitoraddedv2", std::format("{},{},{}", m.id, m.name, m.description));
    }
    for (auto& m : m_monitors) m_workspaceMonitor[m.activeWorkspace] = m.id;
    if (!monitorById(m_focusedMonitor) && !m_monitors.empty()) m_focusedMonitor = m_monitors.front().id;
    for (auto& [id, w] : m_windows) w.monitor = monitorFor(w.workspace).id;
    for (WindowID id : shown) if (Window& w = m_windows.at(id); !visible(w) && !elsewhere(w.workspace)) m_backend.hideWindow(id, monitorFor(w.workspace));
    for (auto& [id, w] : m_windows) if (visible(w) && std::ranges::find(shown, id) == shown.end()) w.frame = Box{};
    for (auto& m : m_monitors) arrangeMonitor(m, false);
    for (auto& [where, what] : std::map(m_shownOn)) if (what.first && elsewhere(what.first)) arrange(what.first, false);
    if (changed) m_cfg.luaEvent("monitor.layout_changed", nullptr);
}

// rules
double parseLen(const std::string& s, double ref) {
    if (s.ends_with("%")) return ref * std::atof(s.c_str()) / 100.0;
    return std::atof(s.c_str());
}

// arranging
void WindowManager::arrangeMonitor(Monitor& m, bool animate) {
    arrange(m.activeWorkspace, animate);
    if (m.activeSpecial) arrange(m.activeSpecial, animate);
}

// some apps refuse to shrink so let them overlap but keep them on screen
void WindowManager::growToMinimum(int ws, const Monitor& m) {
    constexpr double STEP = 32; // title bar height
    std::vector<Box>     taken;
    std::vector<Window*> grown;
    for (auto& [id, w] : m_windows) {
        if (w.workspace != ws || w.floating || w.fullscreen || w.behind) continue;
        const auto [mw, mh] = leastSize(w);
        (mw > w.target.w || mh > w.target.h ? (void)grown.push_back(&w) : (void)taken.push_back(w.target));
    }
    for (Window* w : grown) {
        Box&         t  = w->target;
        const auto [mw, mh] = leastSize(*w);
        Box room = m.usable;
        if (w->group) { room.y += barHeight(); room.h -= barHeight(); }
        const double tw = std::max(t.w, mw), th = std::max(t.h, mh);
        const double maxX = std::max(room.x, room.right() - tw), maxY = std::max(room.y, room.bottom() - th);
        t = {std::clamp(t.x, room.x, maxX), std::clamp(t.y, room.y, maxY), tw, th};
        auto place = [&](double x, double y) {
            if (x < room.x || y < room.y || x > maxX || y > maxY) return false;
            if (std::ranges::any_of(taken, [&](const Box& o) { return std::abs(o.x - x) < STEP - 1 && std::abs(o.y - y) < STEP - 1; })) return false;
            t.x = x; t.y = y;
            return true;
        };
        const double x0 = t.x, y0 = t.y;
        bool done = false;
        for (int i = 0; !done && i < 200; ++i) done = place(x0 - STEP * i, y0 - STEP * i); // cascade up and left
        for (double y = maxY; !done && y >= room.y; y -= STEP)                              // anywhere free
            for (double x = maxX; !done && x >= room.x; x -= STEP) done = place(x, y);
        taken.push_back(t);
    }
}

// tiled windows keep the place they have
void WindowManager::stayPut(int ws, const Monitor& m) {
    const Box& u = m.usable;
    for (auto& [id, w] : m_windows) {
        if (w.workspace != ws || w.floating) continue;
        if (w.rest.empty()) w.rest = !w.frame.empty() ? w.frame : Box{0, 0, w.openW > 0 ? w.openW : u.w / 2, w.openH > 0 ? w.openH : u.h / 2};
        const double seenW = std::min(w.rest.right(), m.full.right()) - std::max(w.rest.x, m.full.x), seenH = std::min(w.rest.bottom(), m.full.bottom()) - std::max(w.rest.y, m.full.y);
        if (!w.away && (seenW < 4 || seenH < 4)) { // the display is gone or it moved to another
            w.rest.w = std::min(w.rest.w, u.w); w.rest.h = std::min(w.rest.h, u.h);
            w.rest.x = u.cx() - w.rest.w / 2; w.rest.y = u.cy() - w.rest.h / 2;
        }
        w.target = w.rest = w.rest.round();
        w.isNew  = false;
    }
}

void WindowManager::pause(bool on) {
    if (on == m_paused) return;
    if (m_drag.id) endDrag();
    if (on) for (auto& [id, w] : m_windows) {
        const auto at = visible(w) && !w.behind ? m_backend.frameNow(id) : std::nullopt;
        w.rest = w.fullscreen || !at || w.away ? w.target : *at;
    }
    m_paused = on;
    if (!on) {
        for (auto& [id, w] : m_windows) {
            w.rest = Box{};
            if (visible(w) && !w.floating) if (const auto at = m_backend.frameNow(id)) w.frame = *at;
        }
        for (auto& [ws, l] : std::map(m_layoutOf)) if (laidOut(ws)) arrange(ws);
    }
    log(LogLevel::Info, "tiling {}", on ? "paused" : "resumed");
    emit("pausetiling", on ? "1" : "0");
}

void WindowManager::arrange(int ws, bool animate, const char* moveAnim) {
    if (m_switching) return; // switchSetup does it
    Monitor& m = monitorFor(ws);
    const bool shown = ws == m.activeWorkspace || ws == m.activeSpecial;
    if (!shown && !laidOut(ws)) return;
    m_gapsFor = ws;
    animate = animate && shown; // no animation on hidden desktops
    Layout* const layout = layoutFor(ws);
    const Box     area   = layoutArea(ws);
    std::map<WindowID, bool> wasAway;
    std::map<WindowID, Box>  stripWas;
    for (auto& [id, w] : m_windows) {
        if (w.workspace != ws) continue;
        wasAway[id] = w.away; w.away = false;
        const bool there = std::abs(w.frame.x - w.target.x) <= 2 && std::abs(w.frame.y - w.target.y) <= 2;
        stripWas[id] = there ? w.strip : Box{}; w.strip = Box{};
    }
    if (m_paused) {
        for (auto& [id, was] : wasAway) m_windows.at(id).away = was;
        stayPut(ws, m);
    } else layout->arrange(*this, ws, area);
    // single_window_aspect_ratio
    if (const auto alone = tiledOn(ws); alone.size() == 1 && !m_paused) {
        const auto [rw, rh] = m_cfg.getVec2("layout:single_window_aspect_ratio");
        Box& t = alone[0]->target;
        if (rw > 0 && rh > 0) {
            const double ratio = rw / rh, tol = m_cfg.getFloat("layout:single_window_aspect_ratio_tolerance");
            const double padH = ratio > area.w / area.h ? area.h - area.w / ratio : 0, padW = ratio < area.w / area.h ? area.w - area.h * ratio : 0;
            if (padH / 2 > tol * area.h) t = Box{t.x, t.y + padH / 2, t.w, t.h - padH}.round();
            if (padW / 2 > tol * area.w) t = Box{t.x + padW / 2, t.y, t.w - padW, t.h}.round();
        }
    }

    if (layout == m_dwindle.get() && !m_paused) // pseudo keeps its size
        for (auto& [id, w] : m_windows)
            if (w.workspace == ws && w.pseudo && !w.floating && w.openW > 0) {
                const double pw = std::min(w.openW, w.target.w), ph = std::min(w.openH, w.target.h);
                w.target = Box{w.target.cx() - pw / 2, w.target.cy() - ph / 2, pw, ph}.round();
            }
    if (!m_paused) for (auto& [id, g] : m_groups)
        if (auto* f = window(g.front); f && f->workspace == ws && !f->floating && (!f->away || (!f->strip.empty() && f->target.y < m.full.bottom() - 2))) { f->target.y += barHeight(); f->target.h = std::max(40.0, f->target.h - barHeight()); }
    if (!layout->fitsMinimums() && !m_paused) {
        growToMinimum(ws, m);
        for (auto* w : tiledOn(ws)) w->target = fitMost(w->target, *w).round();
    }
    for (auto& [id, w] : m_windows) {
        if (w.workspace != ws || !w.floating || w.behind) continue;
        if (!w.hasFloatBox) {
            Box b = w.frame.empty() ? Box{0, 0, area.w * 0.5, area.h * 0.5} : w.frame;
            b.x = area.cx() - b.w / 2; b.y = area.cy() - b.h / 2;
            w.floatBox = b.round(); w.hasFloatBox = true;
        }
        if (w.maxSize.first > 0) { w.floatBox.w = std::min(w.floatBox.w, w.maxSize.first); w.floatBox.h = std::min(w.floatBox.h, w.maxSize.second); }
        if (w.minSize.first > 0) { w.floatBox.w = std::max(w.floatBox.w, w.minSize.first); w.floatBox.h = std::max(w.floatBox.h, w.minSize.second); }
        w.target = w.floatBox;
    }
    for (auto& [id, g] : m_groups)
        if (auto* f = window(g.front); f && f->workspace == ws) for (auto* o : fellows(*f)) { o->target = f->target; o->away = f->away; o->strip = f->strip; }
    std::vector<FrameChange> moves, opens, jumps;
    for (auto& [id, w] : m_windows) {
        if (w.workspace != ws) continue;
        w.monitor = m.id;
        if (w.fullscreen == 2) w.target = m.usable;
        else if (w.fullscreen == 1) w.target = applyGaps(area, area);
        if (w.fullscreen || w.floating) w.strip = Box{};
        if (!w.strip.empty()) {
            if (!w.away) w.strip = w.target;
            else if (w.target.y < m.full.bottom() - 2) { w.strip.y = w.target.y; w.strip.h = w.target.h; }
        }
        const Box was = stripWas[id].empty() ? w.frame : stripWas[id];
        if (!w.isNew && w.arriving.empty() && w.target.near(w.frame) && (w.strip.empty() || w.strip.near(was))) continue;

        FrameChange c{.id = w.id, .from = w.frame, .to = w.target};
        if (!w.isNew && w.arriving.empty() && !w.strip.empty()) c.strip = stripOf(m, was, w.strip);
        if (!w.arriving.empty()) { // slides in with its workspace
            c.from = w.target;
            c.from.x += w.arriving.x; c.from.y += w.arriving.y;
            w.arriving = Box{};
            w.isNew = false;
        }
        if (w.isNew) {
            const auto spec = m_cfg.animation("windowsIn");
            auto st = splitArgs(spec.style, ' ');
            if (st[0] == "slide") {
                c.from = c.to;
                c.from.x = (c.to.cx() < m.full.cx()) ? m.full.x - c.to.w : m.full.right();
            } else { // popin
                double perc = st.size() > 1 ? std::atof(st[1].c_str()) / 100.0 : 0.8;
                perc = std::clamp(perc, 0.0, 1.0);
                c.from = Box{c.to.cx() - c.to.w * perc / 2, c.to.cy() - c.to.h * perc / 2, c.to.w * perc, c.to.h * perc};
            }
            (w.noAnim ? moves : opens).push_back(c);
        } else // nothing to see on the way to the corner
            (c.strip ? moves : w.away && wasAway[id] ? jumps : w.away != wasAway[id] && (w.away ? w.target : w.frame).y >= m.full.bottom() - 2 ? jumps : moves).push_back(c);
        w.frame = w.target;
        w.isNew = false;
    }
    auto run = [&](std::vector<FrameChange>& list, const char* anim) {
        if (list.empty()) return;
        AnimationSpec spec = m_cfg.animation(anim);
        if (!animate) spec.enabled = false;
        spec.interim = !spec.enabled && m_drag.id && m_drag.started && m_drag.resize;
        m_backend.applyFrames(list, spec);
    };
    if (!jumps.empty()) { AnimationSpec now; now.enabled = false; m_backend.applyFrames(jumps, now); }
    run(moves, moveAnim);
    run(opens, "windowsIn");
    AnimationSpec bars = m_cfg.animation(moveAnim);
    if (!animate) bars.enabled = false;
    updateGroups(bars);
    updateBorders();
}

// opening and closing
WindowID WindowManager::admit(Window w, bool found) {
    if (m_windows.contains(w.id) || m_monitors.empty()) return 0;
    w.cls          = preferredClassFor(w.bundleID, w.appName);
    w.initialClass = w.cls;
    w.initialTitle = w.title;
    w.openW = w.frame.w; w.openH = w.frame.h;
    auto* mon      = focusedMonitor();
    w.workspace    = mon->activeSpecial ? mon->activeSpecial : mon->activeWorkspace;
    if (!found) {
        for (auto& [name, val] : takeExecRules(w)) {
            if (plainName(name) == "tag") applyTag(w, val);
            else w.props.emplace_back(plainName(name), val);
        }
    }
    applyRules(w);
    if (w.unmanaged) { m_unmanaged.insert(w.id); return 0; }
    // rules cant move windows to another desktop
    if (elsewhere(w.workspace)) w.workspace = mon->activeWorkspace;
    const Monitor* on = found ? monitorById(w.monitor) : nullptr;
    if (on && w.desktop && on->desktop != w.desktop) {
        w.workspace = workspaceForDesktop(on->id, w.desktop);
        m_desktopOf[w.workspace] = w.desktop;
        m_workspaceMonitor[w.workspace] = on->id;
        m_shownOn[{on->id, w.desktop}].first = w.workspace;
    } else if (on) {
        w.workspace = on->activeWorkspace;
        settleOnDesktop(w.workspace);
    } else settleOnDesktop(w.workspace);
    const WindowID id = w.id;
    auto& ref = m_windows[id] = std::move(w);
    ref.monitor = monitorFor(ref.workspace).id;
    if (!ref.floating && found) {
        // split the biggest tile so they dont spiral
        Window* biggest = nullptr;
        layoutFor(ref.workspace)->arrange(*this, ref.workspace, areaFor(monitorFor(ref.workspace)));
        for (auto* t : tiledOn(ref.workspace))
            if (t->id != id && (!biggest || t->target.w * t->target.h > biggest->target.w * biggest->target.h + 1)) biggest = t;
        layoutFor(ref.workspace)->add(*this, ref, layoutFor(ref.workspace) == m_dwindle.get() ? biggest : nullptr);
    } else if (Window* f = focused(); !ref.floating && f && f->group && !f->floating && !f->fullscreen && f->workspace == ref.workspace && m_cfg.getInt("group:auto_group") && takesNew(*f, ref)) {
        addToGroup(ref, *f); // new windows join the focused group
    } else if (!ref.floating) {
        auto [cx, cy] = m_backend.cursorPos();
        const Layout::Cursor cursor{cx, cy};
        layoutFor(ref.workspace)->add(*this, ref, focused(), &cursor);
    }
    if (ref.groupRule & Window::GROUP_SET && !ref.group) makeGroup(ref, true);
    if (ref.groupRule & Window::GROUP_LOCK && ref.group) m_groups[ref.group].locked = true;
    emit("openwindow", std::format("{},{},{},{}", hexAddr(id), workspaceName(ref.workspace), ref.cls, ref.title));
    return id;
}

void WindowManager::windowsFound(std::vector<Window> found) {
    std::set<int> touched;
    std::vector<WindowID> in;
    for (auto& w : found) if (const WindowID id = admit(std::move(w), true)) in.push_back(id);
    if (m_session) {
        std::vector<size_t> back;
        for (WindowID id : in) if (const auto i = returning(m_windows.at(id))) back.push_back(*i);
        const bool start = !std::exchange(m_sessionBegun, true);
        if (start || !back.empty()) takeBack(back, start);
    }
    for (WindowID id : in) {
        Window& w = m_windows.at(id);
        touched.insert(w.workspace);
        if (!laidOut(w.workspace) && !w.pinned) { w.isNew = false; m_backend.hideWindow(id, monitorFor(w.workspace)); }
    }
    for (int ws : touched) arrange(ws, false);
}

void WindowManager::windowOpened(Window opened) {
    const WindowID id = admit(std::move(opened), false);
    if (!id) return;
    Window& ref = m_windows[id];
    if (const auto back = returning(ref)) { takeBack({*back}, false); ref.goThere = false; }
    if (ref.goThere && !visible(ref)) { // a rule moved it and not silently
        Monitor& m = monitorFor(ref.workspace);
        if (isSpecialId(ref.workspace)) toggleSpecial(m, ref.workspace);
        else switchWorkspace(m, ref.workspace);
        return;
    }
    if (!visible(ref)) {
        ref.isNew = false;
        m_backend.hideWindow(id, monitorFor(ref.workspace));
        return;
    }
    arrange(ref.workspace);
    if (!ref.noInitialFocus) focus(&ref);
}

void WindowManager::windowClosed(WindowID id) {
    m_unmanaged.erase(id);
    if (m_loose == id) m_loose = 0;
    auto* w = window(id);
    if (!w) return;
    const int ws = w->workspace;
    if (m_drag.id == id) { m_drag = {}; m_backend.showDrop({}); }
    if (m_hover == id) m_hover = 0;
    const auto rest = fellows(*w);
    const Box  was  = tileOf(*w);
    const bool floated = w->floating;
    if (w->persistentSize && w->floating) m_sizes[w->cls] = {w->floatBox.w, w->floatBox.h};
    detach(*w);
    m_gone = *w;
    m_windows.erase(id);
    emit("closewindow", hexAddr(id));
    if (m_focused == id) {
        m_focused = 0;
        Window* next = nullptr;
        // 0 next tile 1 under the cursor 2 last used
        const auto how = m_cfg.getInt("input:focus_on_close");
        if (laidOut(ws) && how != 2 && !floated) {
            arrange(ws);
            if (how == 1) { auto [x, y] = m_backend.cursorPos(); next = windowUnder(x, y); }
            else if (auto o = layoutFor(ws)->order(ws); layoutFor(ws) == m_master.get() && m_cfg.getInt("master:focus_master_on_close") && !o.empty()) next = window(o.front());
            else {
                double best = 0;
                for (auto* t : tiledOn(ws)) {
                    const Box b = tileOf(*t);
                    const double dx = std::max({b.x - was.cx(), was.cx() - b.right(), 0.0}), dy = std::max({b.y - was.cy(), was.cy() - b.bottom(), 0.0}), d = dx * dx + dy * dy;
                    if (!next || d < best - 1 || (d < best + 1 && t->focusSerial > next->focusSerial)) { next = t; best = d; }
                }
            }
        }
        if (!next) for (auto& [i, o] : m_windows)
            if (o.workspace == ws && visible(o) && (!next || o.focusSerial > next->focusSerial)) next = &o;
        for (auto* o : rest) if (!o->behind && visible(*o)) next = o; // the tab that takes over
        if (next) focus(next);
        else emitActive();
    }
    arrange(ws);
}

void WindowManager::leaveAlone(const std::string& bundle) {
    std::vector<WindowID> ids;
    for (auto& [id, w] : m_windows) if (w.bundleID == bundle) ids.push_back(id);
    for (WindowID id : ids) {
        const Window& w = m_windows.at(id);
        const Box u = monitorFor(w.workspace).usable;
        if (!visible(w) || w.away) { // nobody would bring it back later
            const double bw = std::min(w.openW > 0 ? w.openW : u.w / 2, u.w), bh = std::min(w.openH > 0 ? w.openH : u.h / 2, u.h);
            AnimationSpec now;
            now.enabled = false;
            m_backend.applyFrames({{.id = id, .from = w.frame, .to = Box{u.cx() - bw / 2, u.cy() - bh / 2, bw, bh}.round()}}, now);
        }
        const bool had = m_focused == id;
        if (had) m_focused = 0; // keep the focus there
        windowClosed(id);
        m_unmanaged.insert(id);
        if (had) { m_loose = id; emitActive(); }
    }
}

// native tabs are separate windows so the front one takes the tile
void WindowManager::windowReplaced(WindowID old, WindowID now, const std::string& title, const Box& frame) {
    if (!m_windows.contains(old) || m_windows.contains(now)) return;
    if (m_drag.id == old) m_drag = {};
    m_gone = m_windows.at(old);
    auto node  = m_windows.extract(old);
    node.key() = now;
    Window& w  = m_windows.insert(std::move(node)).position->second;
    w.id       = now;
    w.title    = title;
    w.frame    = frame;
    renamed(old, now);
    if (w.group) {
        auto& g = m_groups[w.group];
        std::ranges::replace(g.members, old, now);
        if (g.front == old) g.front = now;
    }
    if (m_hover == old) m_hover = now;
    emit("closewindow", hexAddr(old));
    emit("openwindow", std::format("{},{},{},{}", hexAddr(now), workspaceName(w.workspace), w.cls, w.title));
    if (m_focused == old) { m_focused = now; emitActive(); }
    if (!laidOut(w.workspace)) m_backend.hideWindow(now, monitorFor(w.workspace));
    else arrange(w.workspace, false);
}

void WindowManager::windowFocused(WindowID id) {
    auto* w = window(id);
    m_loose = !w && m_unmanaged.contains(id) ? id : 0;
    if (m_loose && m_focused) { m_focused = 0; emitActive(); } // binds shouldnt act on the last one
    if (!w || id == m_focused) return;
    if (w->behind) setFront(*w);
    // focused from the dock or cmd tab so go to its workspace
    if (elsewhere(w->workspace)) { // desktopChanged handles the rest
        prepareDesktop(w->workspace);
        return;
    }
    if (!visible(*w)) {
        Monitor& m = monitorFor(w->workspace);
        if (isSpecialId(w->workspace)) { m.activeSpecial = w->workspace; arrangeMonitor(m); }
        else switchWorkspace(m, w->workspace);
    }
    m_focused      = id;
    w->focusSerial = ++m_focusSerial;
    m_focusedMonitor = w->monitor;
    // macos raises the whole app so fix the stack order
    bool raised = false;
    for (auto& [gid, g] : m_groups) {
        const Window* f = window(g.front);
        if (!f || !visible(*f) || f->pid == w->pid) continue;
        if (std::ranges::any_of(g.members, [&](WindowID m) { auto* o = window(m); return o && o->pid == w->pid; })) { m_backend.raiseWindow(g.front); raised = true; }
    }
    if (raised) raiseFloating(*w);
    if (!m_drag.id && !m_press.button) { const auto before = std::exchange(m_focusHow, Layout::Focus::Click); scrollTo(*w); m_focusHow = before; }
    emitActive();
    updateGroups();
}

void WindowManager::windowTitleChanged(WindowID id, const std::string& t) {
    if (auto* w = window(id); w && w->title != t) {
        w->title = t;
        applyDynamicRules(*w);
        emit("windowtitle", hexAddr(id));
        emit("windowtitlev2", std::format("{},{}", hexAddr(id), t));
        if (id == m_focused) emitActive();
        if (w->group) updateGroups();
    }
}

void WindowManager::windowFrameChanged(WindowID id, const Box& b, bool byUser) {
    auto* w = window(id);
    if (!w) return;
    if (m_drag.id == id) return; // its our own move
    if (w->floating) { w->frame = b; w->floatBox = b; w->hasFloatBox = true; if (w->group) arrange(w->workspace, false); return; }
    if (m_paused) { w->rest = w->frame = w->target = b; updateBorders(); return; }
    if (byUser && !b.near(w->target, 2)) {
        // snap tiled windows back
        if (b.w < w->minW - 2) w->minW = 0;
        if (b.h < w->minH - 2) w->minH = 0;
        if (b.w > w->mostW + 2) w->mostW = 0; // turned or got another size
        if (b.h > w->mostH + 2) w->mostH = 0;
        w->frame = b;
        arrange(w->workspace);
    }
}

void WindowManager::windowRefused(WindowID id, double minW, double minH) {
    auto* w = window(id);
    if (!w || (minW <= w->minW && minH <= w->minH)) return;
    w->minW = std::max(w->minW, minW);
    w->minH = std::max(w->minH, minH);
    if (m_paused) return;
    log(LogLevel::Info, "{} won't go below {:.0f}x{:.0f}; making room", w->cls, w->minW, w->minH);
    if (!w->floating && laidOut(w->workspace)) arrange(w->workspace);
}

void WindowManager::windowSettled(WindowID id, const Box& got) {
    auto* w = window(id);
    if (!w || got.empty() || !(w->pinned || laidOut(w->workspace)) || m_drag.id) return; // sizes mid drag are already old
    if (got.w < w->minW - 2) w->minW = 0; // it can go smaller after all
    if (got.h < w->minH - 2) w->minH = 0;
    if (w->floating) {
        // keep this in sync or left edge resizes creep
        if (got.w > w->floatBox.w + 2) w->minW = w->floatBox.w = got.w;
        if (got.h > w->floatBox.h + 2) w->minH = w->floatBox.h = got.h;
        w->frame = w->target = w->floatBox;
        return;
    }
    if (m_paused) { w->rest = w->frame = w->target = got; return; }
    bool learned = false;
    if (got.w > w->target.w + 2 && got.w > w->minW) { w->minW = got.w; learned = true; }
    if (got.h > w->target.h + 2 && got.h > w->minH) { w->minH = got.h; learned = true; }
    if (!learned) return;
    log(LogLevel::Info, "{} won't go below {:.0f}x{:.0f}; making room", w->cls, w->minW, w->minH);
    w->frame = got;
    arrange(w->workspace);
}

// like a simulator or the system settings
void WindowManager::windowLimited(WindowID id, const Box& asked, const Box& got, bool fixed) {
    auto* w = window(id);
    if (!w || got.w < 60 || got.h < 60 || w->floating || w->fullscreen || w->group || (w->away && !fixed) || m_paused || m_drag.id || !laidOut(w->workspace)) return;
    if (!asked.near(w->target, 2)) return; // already wants something else
    const Box& u = monitorFor(w->workspace).usable; // macos ignores resizes past the edge
    if (!fixed && (asked.x < u.x - 1 || asked.y < u.y - 1 || asked.right() > u.right() + 1 || asked.bottom() > u.bottom() + 1)) return;
    const double least = fixed ? 2 : STAYS_SMALL;
    const bool narrow = got.w < asked.w - least, low = got.h < asked.h - least;
    if (!narrow && !low) return;
    if (narrow) { w->mostW = got.w; w->mostWAt = w->room.h; }
    if (low) { w->mostH = got.h; w->mostHAt = w->room.w; }
    log(LogLevel::Info, "{} won't go above {:.0f}x{:.0f}; closing the gap", w->cls, got.w, got.h);
    if (!w->away) w->frame = got;
    if (!w->strip.empty()) { w->strip.w = got.w; w->strip.h = got.h; }
    if (auto* f = focused(); f && f->workspace == w->workspace && !f->floating && !f->behind) layoutFor(w->workspace)->focused(*this, *f, Layout::Focus::Hard);
    arrange(w->workspace);
}

// focus and events
void WindowManager::wantsAttention(pid_t pid) {
    if (const auto* f = focused(); f && f->pid == pid) return;
    Window* best = nullptr; // macos only names the app
    for (auto& [id, w] : m_windows) if (w.pid == pid && (!best || w.focusSerial > best->focusSerial)) best = &w;
    if (!best || best->urgent) return;
    best->urgent = true;
    m_urgent     = best->id;
    emit("urgent", hexAddr(best->id));
}

void WindowManager::emitActive() {
    auto* w = focused();
    if (w) seen(*w);
    emit("activewindow", w ? std::format("{},{}", w->cls, w->title) : ",");
    emit("activewindowv2", w ? hexAddr(w->id) : "");
    updateBorders();
}

void WindowManager::focus(Window* w, bool warp, bool keepHistory) {
    if (!w) return;
    if (const Window* f = focused(); f && f != w && f->stayFocused && visible(*f)) return;
    const bool turned = w->behind;
    if (turned) setFront(*w);
    m_focused      = w->id;
    m_loose        = 0;
    if (!keepHistory) w->focusSerial = ++m_focusSerial;
    if (m_focusedMonitor != w->monitor) {
        m_focusedMonitor = w->monitor;
        if (auto* m = monitorById(w->monitor)) {
            emit("focusedmon", std::format("{},{}", m->name, workspaceName(m->activeWorkspace)));
            emit("focusedmonv2", std::format("{},{}", m->name, m->activeWorkspace));
        }
    }
    scrollTo(*w);
    m_backend.focusWindow(w->id);
    if (!w->fullscreen) raiseFloating(*w);
    if (warp && !m_cfg.getInt("cursor:no_warps")) m_backend.warpCursor(w->target.cx(), w->target.cy());
    emitActive();
    if (turned && laidOut(w->workspace)) arrange(w->workspace, false); // updates the tabs too
    else updateGroups();
}

// desktops
bool WindowManager::elsewhere(int ws) const {
    const uint64_t d = desktopOf(ws);
    if (!d || std::ranges::any_of(m_monitors, [&](auto& m) { return m.desktop == d; })) return false;
    return std::ranges::any_of(m_windows, [&](auto& p) { return p.second.workspace == ws; });
}

void WindowManager::settleOnDesktop(int ws) {
    if (!elsewhere(ws)) if (const auto d = monitorFor(ws).desktop) m_desktopOf[ws] = d;
}

bool WindowManager::laidOut(int ws) const {
    if (std::ranges::any_of(m_monitors, [&](auto& m) { return ws == m.activeWorkspace || (m.activeSpecial && ws == m.activeSpecial); })) return true;
    return std::ranges::any_of(m_shownOn, [&](auto& p) {
        return p.second.first == ws && std::ranges::none_of(m_monitors, [&](auto& m) { return m.desktop == p.first.second; });
    });
}

// lay it out before macos gets there
void WindowManager::prepareDesktop(int ws) {
    const uint64_t d = desktopOf(ws);
    m_wantedOn.clear();
    if (isSpecialId(ws)) { m_wantedOn[d] = ws; return; }
    const Monitor& m = monitorFor(ws);
    int& shown = m_shownOn[{m.id, d}].first;
    if (shown == ws) return;
    for (auto& [i, w] : m_windows) if (shown && w.workspace == shown && !w.pinned) m_backend.hideWindow(i, m);
    shown = ws;
    for (auto& [i, w] : m_windows) if (w.workspace == ws) { w.frame = Box{}; w.isNew = false; }
    arrange(ws, false);
}

bool WindowManager::goToDesktopOf(int ws) {
    if (!elsewhere(ws)) return false;
    Window* best = nullptr;
    for (auto& [i, w] : m_windows) if (w.workspace == ws && (!best || w.focusSerial > best->focusSerial)) best = &w;
    prepareDesktop(ws);
    m_backend.focusWindow(best->id);
    return true;
}

// last shown workspace then one with windows then a new one
int WindowManager::workspaceForDesktop(int monitor, uint64_t desktop) {
    auto empty = [&](int ws) { return std::ranges::none_of(m_windows, [&](auto& p) { return p.second.workspace == ws; }); };
    auto taken = [&](int ws) { return std::ranges::any_of(m_monitors, [&](auto& m) { return m.id != monitor && m.activeWorkspace == ws; }); };
    if (auto it = m_shownOn.find({monitor, desktop}); it != m_shownOn.end()) {
        const int ws = it->second.first;
        if (!taken(ws) && (empty(ws) || desktopOf(ws) == desktop)) return ws;
    }
    for (auto& [ws, d] : m_desktopOf) if (d == desktop && !isSpecialId(ws) && !taken(ws) && !empty(ws)) return ws;
    int ws = 1;
    auto shownElsewhere = [&](int id) { return std::ranges::any_of(m_shownOn, [&](auto& p) { return p.first.second != desktop && p.second.first == id; }); };
    while (taken(ws) || !empty(ws) || shownElsewhere(ws)) ++ws;
    return ws;
}

void WindowManager::desktopChanged(int monitor, uint64_t desktop) {
    Monitor* m = monitorById(monitor);
    if (!m || !desktop || m->desktop == desktop) return;
    if (const uint64_t own = desktopOf(m->activeWorkspace); !m->desktop && (!own || own == desktop)) { // first time we see desktops
        m->desktop = desktop;
        for (int ws : {m->activeWorkspace, m->activeSpecial}) if (ws && !desktopOf(ws)) m_desktopOf[ws] = desktop;
        return;
    }
    if (m_drag.id) endDrag();
    const int old = m->activeWorkspace;
    if (m->desktop) m_shownOn[{monitor, m->desktop}] = {old, m->activeSpecial};
    const int ws = workspaceForDesktop(monitor, desktop);
    // macos already switched so dont animate
    m->desktop         = desktop;
    m->activeWorkspace = ws;
    auto it = m_shownOn.find({monitor, desktop});
    m->activeSpecial = it != m_shownOn.end() && desktopOf(it->second.second) == desktop ? it->second.second : 0;
    m_workspaceMonitor[ws] = monitor;
    m_desktopOf[ws]        = desktop;
    if (ws != old) {
        m_previousWorkspace = m_previousOn[monitor] = old;
        emit("workspace", workspaceName(ws));
        emit("workspacev2", std::format("{},{}", ws, workspaceName(ws)));
    }
    if (auto* f = focused(); f && !visible(*f)) { // macos picks the next one
        m_focused = 0;
        Window* best = nullptr;
        for (auto& [i, w] : m_windows) if (visible(w) && (!best || w.focusSerial > best->focusSerial)) best = &w;
        if (best) m_focused = best->id;
        emitActive();
    }
    arrangeMonitor(*m, false);
    if (auto want = m_wantedOn.find(desktop); want != m_wantedOn.end() && monitorFor(want->second).id == monitor) {
        const int id = want->second;
        m_wantedOn.clear();
        if (m->activeSpecial != id) toggleSpecial(*m, id);
    }
}

void WindowManager::windowOnDesktop(WindowID id, int monitor, uint64_t desktop) {
    Window*  w = window(id);
    Monitor* m = monitorById(monitor);
    if (!w || !m || !desktop || desktopOf(w->workspace) == desktop || m_drag.id == id) return;
    const int ws = m->desktop == desktop ? m->activeWorkspace : workspaceForDesktop(monitor, desktop), old = w->workspace;
    detach(*w);
    w->workspace = ws;
    w->monitor   = monitor;
    m_workspaceMonitor.try_emplace(ws, monitor);
    m_desktopOf[ws] = desktop;
    if (m->desktop != desktop) m_shownOn[{monitor, desktop}].first = ws;
    if (!w->floating) layoutFor(ws)->add(*this, *w, nullptr);
    emit("movewindow", std::format("{},{}", hexAddr(id), workspaceName(ws)));
    emit("movewindowv2", std::format("{},{},{}", hexAddr(id), ws, workspaceName(ws)));
    arrange(old);
    arrange(ws);
}

// workspaces
int WindowManager::specialIdFor(const std::string& name) {
    for (auto& [id, n] : m_specialNames) if (isSpecialId(id) && n == name) return id;
    int id = SPECIAL_WORKSPACE_START + 1;
    while (m_specialNames.contains(id)) ++id;
    m_specialNames[id] = name;
    return id;
}

// how far windows slide in from
// glide up a bit if a monitor is in the way
Box WindowManager::slideOffset(const Monitor& m, const AnimationSpec& spec, int dir) const {
    auto st = splitArgs(spec.style, ' ');
    const std::string kind = st.empty() || st[0].empty() ? "slide" : st[0];
    const bool   vert = kind.ends_with("vert"), fade = kind == "fade" || kind.starts_with("slidefade");
    const double perc = st.size() > 1 && st[1].ends_with("%") ? std::clamp(std::atof(st[1].c_str()) / 100.0, 0.0, 1.0) : kind == "fade" ? 0.0 : 1.0;
    const Box glide{0, std::round(m.full.h * 0.06), 1, 1};
    if (kind == "fade" || (fade && perc < 0.02)) return glide;
    for (auto& o : m_monitors) { // is there a monitor in the way
        if (o.id == m.id) continue;
        const bool overlapY = o.full.y < m.full.bottom() && o.full.bottom() > m.full.y, overlapX = o.full.x < m.full.right() && o.full.right() > m.full.x;
        if (vert ? overlapX : overlapY) return glide;
    }
    return vert ? Box{0, std::round(m.full.h * perc), 1, 1} : Box{std::round(dir * m.full.w * perc), 0, 1, 1}; // cant go under the menu bar so use the bottom
}

void WindowManager::switchWorkspace(Monitor& asked, int id) {
    // opens on its own monitor
    const auto known = workspaces();
    const bool exists = std::ranges::any_of(known, [&](auto& w) { return w.id == id; });
    Monitor* bound = exists ? &monitorFor(id) : boundMonitor(id);
    Monitor& m     = bound ? *bound : asked;
    if (m.activeSpecial && m_cfg.getInt("binds:hide_special_on_workspace_change")) toggleSpecial(m, m.activeSpecial);
    if (id == m.activeWorkspace) {
        if (m.id != asked.id) { m_previousWorkspace = asked.activeWorkspace; focusMonitor(m); return; }
        if (!m_cfg.getInt("binds:workspace_back_and_forth") || !m_previousWorkspace) return;
        id = m_previousWorkspace;
    }
    if (goToDesktopOf(id)) return;
    if (m.desktop) m_desktopOf[id] = m.desktop;
    const int old = m.activeWorkspace;
    const bool existed = std::ranges::any_of(m_windows, [&](auto& p) { return p.second.workspace == id; });
    const auto out = m_cfg.animation("workspacesOut"), in = m_cfg.animation("workspacesIn");
    const int  dir = id > old ? 1 : -1;
    const bool full = !splitArgs(out.style, ' ')[0].starts_with("fade"); // with fade only the new one moves
    for (auto& [i, w] : m_windows)
        if (w.workspace == old && !w.pinned) {
            const Box off = slideOffset(m, out, dir);
            Box to = w.target;
            to.x -= off.x; to.y += off.y;
            if (full && out.enabled && !w.noAnim && !w.away && !to.empty() && (off.x != 0 || off.y > m.full.h * 0.5)) m_backend.slideOut(w.id, m, to, out);
            else m_backend.hideWindow(w.id, m);
        }
    m_previousWorkspace = m_previousOn[m.id] = old;
    m.activeWorkspace   = id;
    m_workspaceMonitor[id] = m.id;
    m_focusedMonitor    = m.id;
    if (!existed) {
        emit("createworkspace", workspaceName(id));
        emit("createworkspacev2", std::format("{},{}", id, workspaceName(id)));
    }
    for (auto& [i, w] : m_windows)
        if (w.workspace == id) {
            w.frame    = Box{};
            w.arriving = in.enabled && !w.noAnim && !w.away ? slideOffset(m, in, dir) : Box{};
        }
    for (auto& [i, w] : m_windows) if (w.pinned && w.monitor == m.id) w.workspace = id; // pinned windows come along
    arrange(id, in.enabled, "workspacesIn");
    emit("workspace", workspaceName(id));
    emit("workspacev2", std::format("{},{}", id, workspaceName(id)));
    if (!std::ranges::any_of(m_windows, [&](auto& p) { return p.second.workspace == old; })) {
        emit("destroyworkspace", workspaceName(old));
        emit("destroyworkspacev2", std::format("{},{}", old, workspaceName(old)));
    }
    Window* best = nullptr;
    for (auto& [i, w] : m_windows) if (w.workspace == id && (!best || w.focusSerial > best->focusSerial)) best = &w;
    if (!existed) createdEmpty(id);
    if (best) focus(best, m.id != asked.id || m_cfg.getInt("cursor:warp_on_change_workspace") > 0);
    else {
        m_focused = 0;
        if (m.id != asked.id && !m_cfg.getInt("cursor:no_warps")) m_backend.warpCursor(m.usable.cx(), m.usable.cy());
        emitActive();
    }
}

void WindowManager::moveToWorkspace(Window& w, int id, bool follow) {
    if (w.workspace == id) return;
    if (elsewhere(id)) {
        m_backend.notify(std::format("Workspace {} is on another Desktop. macOS doesn't let Hyprcider move windows there; drag it over in Mission Control.", workspaceName(id)), 5000);
        return;
    }
    settleOnDesktop(id);
    const int old = w.workspace;
    if (w.behind) setFront(w);
    if (!w.floating) layoutFor(old)->remove(*this, w);
    w.workspace = id;
    w.monitor   = monitorFor(id).id;
    for (auto* o : fellows(w)) { o->workspace = id; o->monitor = w.monitor; } // groups move as one
    if (!w.floating) layoutFor(id)->add(*this, w, nullptr);
    emit("movewindow", std::format("{},{}", hexAddr(w.id), workspaceName(id)));
    emit("movewindowv2", std::format("{},{},{}", hexAddr(w.id), id, workspaceName(id)));
    arrange(old);
    if (Monitor& om = monitorFor(old); isSpecialId(old) && follow && om.activeSpecial == old) toggleSpecial(om, old);
    if (follow) {
        Monitor& m = monitorFor(id);
        if (!isSpecialId(id)) switchWorkspace(m, id);
        else if (m.activeSpecial != id) toggleSpecial(m, id);
        else arrange(id);
        if (!isSpecialId(id)) arrange(id);
        focus(&w, true);
        return;
    }
    if (visible(w)) arrange(id);
    else {
        m_backend.hideWindow(w.id, monitorFor(id));
        for (auto* o : fellows(w)) m_backend.hideWindow(o->id, monitorFor(id));
        updateGroups();
    }
    if (m_focused == w.id) { // focus stays behind
        m_focusedMonitor = monitorFor(old).id;
        if (Window* o = lastFocusedOn(old)) focus(o);
        else { m_focused = 0; emitActive(); }
    }
}

// mouse
Monitor* WindowManager::monitorAt(double x, double y) {
    for (auto& m : m_monitors) if (x >= m.full.x && x < m.full.right() && y >= m.full.y && y < m.full.bottom()) return &m;
    return nullptr;
}

Window* WindowManager::windowUnder(double x, double y) {
    if (auto id = m_backend.windowAt(x, y)) { auto* w = window(*id); return w && visible(*w) ? w : nullptr; }
    Window* best = nullptr; // floating first then most recent
    for (auto& [id, w] : m_windows) {
        if (!shows(w) || x < w.target.x || x >= w.target.right() || y < w.target.y || y >= w.target.bottom()) continue;
        if (!best || std::pair(w.floating, w.focusSerial) > std::pair(best->floating, best->focusSerial)) best = &w;
    }
    return best;
}

// only focus when the mouse enters a window
void WindowManager::handleHover(double x, double y) {
    if (m_cfg.getInt("input:follow_mouse") != 1 || m_drag.id) return;
    bool any = false, other = false;
    for (auto& [id, w] : m_windows) {
        if (x < w.target.x || x >= w.target.right() || y < w.target.y || y >= w.target.bottom() || !shows(w)) continue;
        any = true;
        other |= id != m_hover;
    }
    if (!any) return; // keep focus over gaps
    if (!other) return;
    if (m_backend.menuOpen()) return;
    Window* w = windowUnder(x, y);
    if (!w || w->id == m_hover || w->noFocus || w->noFollowMouse) return;
    if (const auto at = m_backend.frameNow(w->id); at && (std::abs(at->x - w->target.x) > 8 || std::abs(at->y - w->target.y) > 8)) return; // only passing by
    m_hover = w->id;
    if (w->id != m_focused) focusFromLayout(w->id, Layout::Focus::Soft, false);
}

// macos raises what gets focus so put floating ones back on top
void WindowManager::raiseFloating(const Window& above) {
    if (above.floating) return;
    std::vector<Window*> fl;
    for (auto& [id, w] : m_windows) if (w.floating && shows(w) && w.monitor == above.monitor) fl.push_back(&w);
    std::ranges::sort(fl, {}, &Window::focusSerial);
    for (auto* w : fl) m_backend.raiseWindow(w->id);
}

void WindowManager::beginDrag(bool resize) {
    if (!m_press.button || m_drag.id) return;
    Window* w = windowUnder(m_press.x, m_press.y);
    if (!w) { // gaps count as the tile next to them
        double best = 1e9;
        for (auto& [id, o] : m_windows) {
            if (!shows(o) || o.floating) continue;
            const Box& t = o.target;
            const double dx = std::max({t.x - m_press.x, m_press.x - t.right(), 0.0}), dy = std::max({t.y - m_press.y, m_press.y - t.bottom(), 0.0});
            const double d = std::max(dx, dy);
            if (d == 0) { w = nullptr; break; } // something else is on top
            if (d < best && d <= 60) { best = d; w = &o; }
        }
    }
    if (!w || w->fullscreen) return;
    focus(w);
    const Box& t = w->target;
    m_drag = Drag{.id = w->id, .resize = resize, .button = m_press.button, .x0 = m_press.x, .y0 = m_press.y, .x = m_press.x, .y = m_press.y, .box = t};
    m_drag.left = m_press.x < t.cx(); // nearest corner follows the cursor
    m_drag.top  = m_press.y < t.cy();
    if (const auto c = m_cfg.getInt("general:resize_corner"); c >= 1 && c <= 4 && w->floating) { // clockwise from top left
        m_drag.left = c == 1 || c == 4;
        m_drag.top  = c == 1 || c == 2;
    }
}

void WindowManager::placeNow(Window& w) {
    AnimationSpec now;
    now.enabled = false;
    now.interim = m_drag.id == w.id;
    w.target = w.floatBox.round();
    std::vector<FrameChange> all{{.id = w.id, .from = w.frame, .to = w.target}};
    w.frame = w.target;
    for (auto* o : fellows(w)) { o->target = w.target; all.push_back({.id = o->id, .from = o->frame, .to = o->target}); o->frame = o->target; }
    m_backend.applyFrames(all, now);
    if (w.group) updateGroups();
}

void WindowManager::handleMotion(double x, double y) {
    Window* w = window(m_drag.id);
    if (!w) return;
    if (!m_drag.started) {
        // a shaky click isnt a drag
        if (std::hypot(x - m_drag.x0, y - m_drag.y0) < std::max<double>(3, (double)m_cfg.getInt("binds:drag_threshold"))) return;
        m_drag.started  = true;
        m_drag.wasTiled = !w->floating && !m_paused;
        if (m_drag.wasTiled && !m_drag.resize) {
            m_drag.oldFloatBox = w->floatBox;
            m_drag.hadFloatBox = w->hasFloatBox;
            layoutFor(w->workspace)->remove(*this, *w);
            w->floating = w->hasFloatBox = true;
            // shrink it a bit while carried
            const double fw = std::max(w->target.w * 0.85, w->minW), fh = std::max(w->target.h * 0.85, w->minH);
            m_drag.box  = Box{m_drag.x0 - fw / 2, m_drag.y0 - fh / 2, fw, fh}.round();
            w->floatBox = m_drag.box;
            placeNow(*w);
            arrange(w->workspace); // close the gap
        }
    }
    const double dx = x - m_drag.x0, dy = y - m_drag.y0, sx = x - m_drag.x, sy = y - m_drag.y;
    if (sx == 0 && sy == 0) return;
    m_drag.x = x; m_drag.y = y;
    if (m_paused && !w->floating) { // like any mac window
        const Box& b    = m_drag.box;
        const Box  keep = w->floatBox;
        const double nw = std::max({60.0, w->minW, b.w + (m_drag.left ? -dx : dx)}), nh = std::max({60.0, w->minH, b.h + (m_drag.top ? -dy : dy)});
        w->floatBox = m_drag.resize ? Box{m_drag.left ? b.right() - nw : b.x, m_drag.top ? b.bottom() - nh : b.y, nw, nh} : Box{b.x + dx, b.y + dy, b.w, b.h};
        placeNow(*w);
        w->rest     = w->target;
        w->floatBox = keep;
        updateBorders();
        return;
    }
    if (!m_drag.resize) {
        w->floatBox.x = m_drag.box.x + dx;
        w->floatBox.y = m_drag.box.y + dy;
        placeNow(*w);
        if (m_drag.wasTiled && m_cfg.getInt("hyprcider:drop_preview")) m_backend.showDrop(landing(*w, x, y).value_or(Box{}));
    } else if (w->floating) {
        const Box& b = m_drag.box;
        const double nw = std::max({20.0, w->minW, b.w + (m_drag.left ? -dx : dx)}), nh = std::max({20.0, w->minH, b.h + (m_drag.top ? -dy : dy)});
        w->floatBox = {m_drag.left ? b.right() - nw : b.x, m_drag.top ? b.bottom() - nh : b.y, nw, nh};
        placeNow(*w);
    } else {
        layoutFor(w->workspace)->dragEdges(*this, *w, m_drag.left, m_drag.top, sx, sy);
        arrange(w->workspace, m_cfg.getInt("misc:animate_manual_resizes"));
    }
}

void WindowManager::endDrag() {
    const Drag d = m_drag;
    m_drag = {};
    m_backend.showDrop({});
    Window* w = window(d.id);
    if (!w || !d.started || (m_paused && !w->floating)) return;
    if (d.resize) { // now check the final sizes
        std::vector<FrameChange> all;
        for (auto& [id, o] : m_windows) if (o.workspace == w->workspace && !o.target.empty()) all.push_back({.id = id, .from = o.target, .to = o.target});
        AnimationSpec now;
        now.enabled = false;
        m_backend.applyFrames(all, now);
        return;
    }
    // drop on the workspace under the cursor
    const int old = w->workspace;
    if (Monitor* m = monitorAt(d.x, d.y); m && m->id != w->monitor && !w->pinned) {
        w->monitor   = m->id;
        w->workspace = m->activeSpecial ? m->activeSpecial : m->activeWorkspace;
        m_focusedMonitor = m->id;
        emit("movewindow", std::format("{},{}", hexAddr(w->id), workspaceName(w->workspace)));
        emit("movewindowv2", std::format("{},{},{}", hexAddr(w->id), w->workspace, workspaceName(w->workspace)));
    }
    if (d.wasTiled) {
        w->floating    = false;
        w->floatBox    = d.oldFloatBox;
        w->hasFloatBox = d.hadFloatBox;
        const Layout::Cursor cursor{d.x, d.y, true};
        layoutFor(w->workspace)->add(*this, *w, nullptr, &cursor);
    }
    for (auto* o : fellows(*w)) { o->workspace = w->workspace; o->monitor = w->monitor; }
    if (old != w->workspace) arrange(old);
    arrange(w->workspace);
}

// config
void WindowManager::quitting() {
    m_cfg.luaEventNow("config.unload");
    m_cfg.luaEventNow("hyprland.shutdown");
    for (auto& c : m_cfg.shutdownExecs()) execute(c);
}

void WindowManager::reloadConfig() {
    m_longPress++; // its lua function is gone after a reload
    for (auto& h : m_held) h.special.clear();
    auto errs = m_cfg.load();
    m_backend.showErrorBar(errs);
    applyConfig();
    emit("configreloaded", "");
}

void WindowManager::reloadAndRetile() {
    // arrange skips windows it thinks are in place so look where they really are
    if (!m_paused) for (auto& [id, w] : m_windows) {
        if (!visible(w) || w.floating || w.away || m_drag.id == id) continue;
        if (const auto at = m_backend.frameNow(id); at && !at->near(w.target, 2)) w.frame = *at;
    }
    reloadConfig();
}

void WindowManager::applyConfig() {
    m_applyPending = false;
    if (const auto on = m_cfg.displays(); !m_switching && m_cfg.setupFor(on) != m_cfg.setupInUse()) m_cfg.setDisplays(on);
    for (auto& [i, w] : m_windows) applyDynamicRules(w);
    applyWorkspaceNames();
    applyReserved();
    retileAll();
}

void WindowManager::startup() {
    for (auto& e : m_cfg.execs())
        if (e.skippedBecause.empty()) execute(e.cmd);
    m_cfg.starting = true;
    m_cfg.luaEventNow("hyprland.start");
    m_cfg.starting = false;
    flushPending();
}

} // namespace hm
