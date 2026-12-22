#include "WindowManager.hpp"
#include "Log.hpp"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <regex>
#include <set>

namespace hm {

static std::string hexAddr(WindowID id) { return std::format("{:x}", id); } // socket2 uses no 0x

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
    m_cfg.dispatchHook = [this](const std::string& n, const std::string& a) -> std::string {
        if (n == "reload") { m_reloadPending = true; return "ok"; }
        return dispatch(n, a);
    };
}

void WindowManager::runBind(const Bind& b) {
    if (b.luaRef >= 0) m_cfg.runLuaRef(b.luaRef);
    else if (b.mouse && (b.dispatcher == "movewindow" || b.dispatcher == "resizewindow")) dispatch("mouse", b.dispatcher); // bindm
    else dispatch(b.dispatcher, b.arg);
}

// ------------------------------------------------------------------ lookups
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
    auto* m = focusedMonitor();
    m_workspaceMonitor[ws] = m->id;
    return *m;
}
Box WindowManager::areaFor(const Monitor& m) const { return m.usable; }

Layout* WindowManager::layoutFor(int ws) {
    return m_cfg.getStr("general:layout") == "master" ? m_master.get() : m_dwindle.get();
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
    if (id <= NAMED_WORKSPACE_START) {
        auto it = m_specialNames.find(id);
        return it == m_specialNames.end() ? std::to_string(id) : it->second;
    }
    return std::to_string(id);
}

std::vector<Workspace> WindowManager::workspaces() const {
    std::set<int> ids;
    for (auto& [id, w] : m_windows) ids.insert(w.workspace);
    for (auto& m : m_monitors) { ids.insert(m.activeWorkspace); if (m.activeSpecial) ids.insert(m.activeSpecial); }
    std::vector<Workspace> out;
    for (int id : ids) {
        Workspace w{.id = id, .name = workspaceName(id)};
        auto it = m_workspaceMonitor.find(id);
        w.monitor = it == m_workspaceMonitor.end() ? 0 : it->second;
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
    auto gin  = m_cfg.getGaps("general:gaps_in");
    auto gout = m_cfg.getGaps("general:gaps_out");
    const double border = (double)m_cfg.getInt("general:border_size");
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
    auto gin  = m_cfg.getGaps("general:gaps_in"), gout = m_cfg.getGaps("general:gaps_out");
    const double border = (double)m_cfg.getInt("general:border_size");
    const double h = (e.t ? gout[0] : gin[0]) + (e.b ? gout[2] : gin[2]) + 2 * border;
    const double v = (e.r ? gout[1] : gin[1]) + (e.l ? gout[3] : gin[3]) + 2 * border;
    return {minW > 0 ? minW + v : 0, minH > 0 ? minH + h + (w->group ? barHeight() : 0) : 0};
}

std::vector<double> shareOut(double total, const std::vector<double>& weights, const std::vector<double>& mins) {
    const size_t n = weights.size();
    double sumMin = 0;
    for (double m : mins) sumMin += m;
    std::vector<double> out(n);
    if (sumMin > total) {
        for (size_t i = 0; i < n; ++i) out[i] = total * mins[i] / sumMin;
        // a window that never refused a size still needs to be seen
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

// ------------------------------------------------------------------ monitors
void WindowManager::setMonitors(std::vector<Monitor> mons) {
    std::set<int> used;
    for (auto& nm : mons)
        if (auto* old = monitorById(nm.id)) { nm.activeWorkspace = old->activeWorkspace; nm.activeSpecial = old->activeSpecial; nm.desktop = old->desktop; }
        else nm.activeWorkspace = 0;
    for (auto& nm : mons) if (nm.activeWorkspace) used.insert(nm.activeWorkspace);
    int next = 1;
    for (auto& nm : mons) {
        if (nm.activeWorkspace) continue;
        while (used.contains(next)) ++next;
        nm.activeWorkspace = next;
        used.insert(next);
        emit("monitoradded", nm.name);
    }
    m_monitors = std::move(mons);
    for (auto& m : m_monitors) m_workspaceMonitor[m.activeWorkspace] = m.id;
    if (!monitorById(m_focusedMonitor) && !m_monitors.empty()) m_focusedMonitor = m_monitors.front().id;
    for (auto& [id, w] : m_windows) w.monitor = monitorFor(w.workspace).id;
    for (auto& m : m_monitors) arrangeMonitor(m, false);
    for (auto& [where, what] : std::map(m_shownOn)) if (what.first && elsewhere(what.first)) arrange(what.first, false);
}

// ------------------------------------------------------------------ rules
static bool regexMatch(const std::string& pattern, const std::vector<std::string>& candidates) {
    std::string p = pattern;
    bool negate   = false;
    if (p.starts_with("negative:")) { negate = true; p = p.substr(9); }
    try {
        std::regex re(p);
        bool any = std::ranges::any_of(candidates, [&](const std::string& c) { return std::regex_match(c, re); });
        return any != negate;
    } catch (const std::regex_error&) {
        log(LogLevel::Warn, "bad rule regex: {}", pattern);
        return false;
    }
}

bool WindowManager::matchRule(const WindowRule& r, const Window& w) const {
    if (r.matches.empty()) return false;
    std::vector<std::string> classes = {w.cls, w.bundleID, w.appName};
    for (auto& a : linuxClassesFor(w.bundleID)) classes.push_back(a);
    auto truthy = [](const std::string& v) { return v == "1" || v == "true" || v == "on" || v == "yes"; };
    for (auto& [prop, val] : r.matches) {
        bool ok = false;
        if (prop == "class") ok = regexMatch(val, classes);
        else if (prop == "initial_class") ok = regexMatch(val, {w.initialClass, w.bundleID, w.appName});
        else if (prop == "title") ok = regexMatch(val, {w.title});
        else if (prop == "initial_title") ok = regexMatch(val, {w.initialTitle});
        else if (prop == "float") ok = truthy(val) == w.floating;
        else if (prop == "fullscreen") ok = truthy(val) == (w.fullscreen != 0);
        else if (prop == "pin") ok = truthy(val) == w.pinned;
        else if (prop == "xwayland") ok = !truthy(val);
        else if (prop == "workspace") ok = val == workspaceName(w.workspace);
        if (!ok) return false;
    }
    return true;
}

static double parseLen(const std::string& s, double ref) {
    if (s.ends_with("%")) return ref * std::atof(s.c_str()) / 100.0;
    return std::atof(s.c_str());
}

void WindowManager::applyRules(Window& w) {
    auto* mon = focusedMonitor();
    for (auto& r : m_cfg.windowRules()) {
        if (!matchRule(r, w)) continue;
        for (auto& [eff, val] : r.effects) {
            auto args = splitArgs(val, ' ');
            if (eff == "float") w.floating = val != "off" && val != "0" && val != "false";
            else if (eff == "tile") w.floating = false;
            else if (eff == "pseudo") w.pseudo = val != "off" && val != "0" && val != "false";
            else if (eff == "fullscreen") w.fullscreen = 2;
            else if (eff == "maximize") w.fullscreen = 1;
            else if (eff == "pin") { w.pinned = true; w.floating = true; }
            else if (eff == "no_initial_focus" || eff == "noinitialfocus") w.noInitialFocus = true;
            else if (eff == "no_anim" || eff == "noanim") w.noAnim = true;
            else if (eff == "opacity" && !args.empty()) {
                w.opacityActive   = std::atof(args[0].c_str());
                w.opacityInactive = args.size() > 1 ? std::atof(args[1].c_str()) : w.opacityActive;
            } else if (eff == "workspace" && !args.empty() && mon) {
                w.workspace = resolveWorkspace(args[0], *mon);
                if (args.size() > 1 && args[1] == "silent") w.noInitialFocus = true;
            } else if (eff == "size" && args.size() >= 2 && mon) {
                if (!w.hasFloatBox) w.floatBox = w.frame;
                w.floatBox.w = parseLen(args[0], mon->usable.w);
                w.floatBox.h = parseLen(args[1], mon->usable.h);
                w.floatBox.x = mon->usable.cx() - w.floatBox.w / 2;
                w.floatBox.y = mon->usable.cy() - w.floatBox.h / 2;
                w.hasFloatBox = true;
            } else if (eff == "move" && args.size() >= 2 && mon) {
                if (!w.hasFloatBox) w.floatBox = w.frame;
                w.floatBox.x = mon->usable.x + parseLen(args[0], mon->usable.w);
                w.floatBox.y = mon->usable.y + parseLen(args[1], mon->usable.h);
                w.hasFloatBox = true;
            } else if (eff == "center" && mon) {
                if (!w.hasFloatBox) w.floatBox = w.frame;
                w.floatBox.x = mon->usable.cx() - w.floatBox.w / 2;
                w.floatBox.y = mon->usable.cy() - w.floatBox.h / 2;
                w.hasFloatBox = true;
            }
            // Visual effects (border_color, rounding, no_blur, ...) are read and kept for later milestones.
        }
    }
}

// ------------------------------------------------------------------ arranging
void WindowManager::arrangeMonitor(Monitor& m, bool animate) {
    arrange(m.activeWorkspace, animate);
    if (m.activeSpecial) arrange(m.activeSpecial, animate);
}

// An app that refuses to be smaller than its minimum keeps it. Without SIP partly off nobody can
// force it, so when a tile is too small the window overlaps its neighbours, but it never hangs off
// the screen, and windows that would cover each other completely are cascaded to stay reachable.
void WindowManager::growToMinimum(int ws, const Monitor& m) {
    constexpr double STEP = 32; // a title bar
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
        for (int i = 0; !done && i < 200; ++i) done = place(x0 - STEP * i, y0 - STEP * i); // up and to the left, like a cascade
        for (double y = maxY; !done && y >= room.y; y -= STEP)                              // else anywhere free
            for (double x = maxX; !done && x >= room.x; x -= STEP) done = place(x, y);
        taken.push_back(t);
    }
}

void WindowManager::arrange(int ws, bool animate, const char* moveAnim) {
    Monitor& m = monitorFor(ws);
    const bool shown = ws == m.activeWorkspace || ws == m.activeSpecial;
    if (!shown && !laidOut(ws)) return;
    animate = animate && shown; // on a Desktop out of sight things just take their place
    Box area = areaFor(m);
    if (isSpecialId(ws)) {
        const double f = std::clamp(m_cfg.getFloat("dwindle:special_scale_factor"), 0.1, 1.0);
        area = Box{area.cx() - area.w * f / 2, area.cy() - area.h * f / 2, area.w * f, area.h * f};
    }
    layoutFor(ws)->arrange(*this, ws, area);

    if (layoutFor(ws) == m_dwindle.get()) // pseudotiled: its own size, centred in the tile
        for (auto& [id, w] : m_windows)
            if (w.workspace == ws && w.pseudo && !w.floating && w.openW > 0) {
                const double pw = std::min(w.openW, w.target.w), ph = std::min(w.openH, w.target.h);
                w.target = Box{w.target.cx() - pw / 2, w.target.cy() - ph / 2, pw, ph}.round();
            }
    for (auto& [id, g] : m_groups)
        if (auto* f = window(g.front); f && f->workspace == ws && !f->floating) { f->target.y += barHeight(); f->target.h = std::max(40.0, f->target.h - barHeight()); }
    growToMinimum(ws, m);
    for (auto& [id, w] : m_windows) {
        if (w.workspace != ws || !w.floating || w.behind) continue;
        if (!w.hasFloatBox) {
            Box b = w.frame.empty() ? Box{0, 0, area.w * 0.5, area.h * 0.5} : w.frame;
            b.x = area.cx() - b.w / 2; b.y = area.cy() - b.h / 2;
            w.floatBox = b.round(); w.hasFloatBox = true;
        }
        w.target = w.floatBox;
    }
    for (auto& [id, g] : m_groups)
        if (auto* f = window(g.front); f && f->workspace == ws) for (auto* o : fellows(*f)) o->target = f->target;
    std::vector<FrameChange> moves, opens;
    for (auto& [id, w] : m_windows) {
        if (w.workspace != ws) continue;
        w.monitor = m.id;
        if (w.fullscreen == 2) w.target = m.usable;
        else if (w.fullscreen == 1) w.target = applyGaps(area, area);
        if (!w.isNew && w.arriving.empty() && w.target.near(w.frame)) continue;

        FrameChange c{.id = w.id, .from = w.frame, .to = w.target};
        if (!w.arriving.empty()) { // coming in with its workspace: arriving.x/y is how far away it starts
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
            } else { // popin [N%] is Hyprland's usual windowsIn style
                double perc = st.size() > 1 ? std::atof(st[1].c_str()) / 100.0 : 0.8;
                perc = std::clamp(perc, 0.0, 1.0);
                c.from = Box{c.to.cx() - c.to.w * perc / 2, c.to.cy() - c.to.h * perc / 2, c.to.w * perc, c.to.h * perc};
            }
            (w.noAnim ? moves : opens).push_back(c);
        } else
            moves.push_back(c);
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
    run(moves, moveAnim);
    run(opens, "windowsIn");
    AnimationSpec bars = m_cfg.animation(moveAnim);
    if (!animate) bars.enabled = false;
    updateGroups(bars);
}

// ------------------------------------------------------------------ window lifecycle
WindowID WindowManager::admit(Window w, bool found) {
    if (m_windows.contains(w.id) || m_monitors.empty()) return 0;
    w.cls          = preferredClassFor(w.bundleID, w.appName);
    w.initialClass = w.cls;
    w.initialTitle = w.title;
    w.openW = w.frame.w; w.openH = w.frame.h;
    auto* mon      = focusedMonitor();
    w.workspace    = mon->activeSpecial ? mon->activeSpecial : mon->activeWorkspace;
    applyRules(w);
    // A rule can't send it to another Desktop; macOS keeps that to itself.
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
        // Share the space evenly: always split the biggest tile. Splitting the newest one would
        // wind them ever smaller into the bottom right corner.
        Window* biggest = nullptr;
        layoutFor(ref.workspace)->arrange(*this, ref.workspace, areaFor(monitorFor(ref.workspace)));
        for (auto* t : tiledOn(ref.workspace))
            if (t->id != id && (!biggest || t->target.w * t->target.h > biggest->target.w * biggest->target.h + 1)) biggest = t;
        layoutFor(ref.workspace)->add(*this, ref, biggest);
    } else if (Window* f = focused(); !ref.floating && f && f->group && !f->floating && !f->fullscreen && f->workspace == ref.workspace && m_cfg.getInt("group:auto_group")) {
        addToGroup(ref, *f); // as in Hyprland, a new window joins the focused group
    } else if (!ref.floating) {
        auto [cx, cy] = m_backend.cursorPos();
        const Layout::Cursor cursor{cx, cy};
        layoutFor(ref.workspace)->add(*this, ref, focused(), &cursor);
    }
    emit("openwindow", std::format("{},{},{},{}", hexAddr(id), workspaceName(ref.workspace), ref.cls, ref.title));
    return id;
}

void WindowManager::windowsFound(std::vector<Window> found) {
    std::set<int> touched;
    for (auto& w : found) if (const WindowID id = admit(std::move(w), true)) touched.insert(m_windows[id].workspace);
    for (int ws : touched) arrange(ws, false);
}

void WindowManager::windowOpened(Window opened) {
    const WindowID id = admit(std::move(opened), false);
    if (!id) return;
    Window& ref = m_windows[id];
    if (!visible(ref)) {
        ref.isNew = false;
        m_backend.hideWindow(id, monitorFor(ref.workspace));
        return;
    }
    arrange(ref.workspace);
    if (!ref.noInitialFocus) focus(&ref);
}

void WindowManager::windowClosed(WindowID id) {
    auto* w = window(id);
    if (!w) return;
    const int ws = w->workspace;
    if (m_drag.id == id) m_drag = {};
    if (m_hover == id) m_hover = 0;
    const auto rest = fellows(*w);
    detach(*w);
    m_windows.erase(id);
    emit("closewindow", hexAddr(id));
    if (m_focused == id) {
        m_focused = 0;
        Window* next = nullptr;
        for (auto& [i, o] : m_windows)
            if (o.workspace == ws && visible(o) && (!next || o.focusSerial > next->focusSerial)) next = &o;
        for (auto* o : rest) if (!o->behind && visible(*o)) next = o; // the tab that takes its place
        if (next) focus(next);
        else emitActive();
    }
    arrange(ws);
}

// macOS tabs are windows of their own, of which only the front one shows. The one that comes to
// the front takes over the tile, or every tab would want a tile of its own.
void WindowManager::windowReplaced(WindowID old, WindowID now, const std::string& title, const Box& frame) {
    if (!m_windows.contains(old) || m_windows.contains(now)) return;
    if (m_drag.id == old) m_drag = {};
    auto node  = m_windows.extract(old);
    node.key() = now;
    Window& w  = m_windows.insert(std::move(node)).position->second;
    w.id       = now;
    w.title    = title;
    w.frame    = frame;
    m_dwindle->rename(old, now);
    m_master->rename(old, now);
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
    if (!w || id == m_focused) return;
    if (w->behind) setFront(*w);
    // Cmd-Tab or a Dock click onto a window on a hidden workspace: go there, as AeroSpace does.
    if (elsewhere(w->workspace)) { // macOS is on its way to that Desktop; desktopChanged does the rest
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
    // macOS brings all windows of the app forward, so one that belongs behind may now cover its stack
    bool raised = false;
    for (auto& [gid, g] : m_groups) {
        const Window* f = window(g.front);
        if (!f || !visible(*f) || f->pid == w->pid) continue;
        if (std::ranges::any_of(g.members, [&](WindowID m) { auto* o = window(m); return o && o->pid == w->pid; })) { m_backend.raiseWindow(g.front); raised = true; }
    }
    if (raised) raiseFloating(*w);
    emitActive();
    updateGroups();
}

void WindowManager::windowTitleChanged(WindowID id, const std::string& t) {
    if (auto* w = window(id); w && w->title != t) {
        w->title = t;
        emit("windowtitle", hexAddr(id));
        emit("windowtitlev2", std::format("{},{}", hexAddr(id), t));
        if (id == m_focused) emitActive();
        if (w->group) updateGroups();
    }
}

void WindowManager::windowFrameChanged(WindowID id, const Box& b, bool byUser) {
    auto* w = window(id);
    if (!w) return;
    if (m_drag.id == id) return; // we are moving it
    if (w->floating) { w->frame = b; w->floatBox = b; w->hasFloatBox = true; if (w->group) arrange(w->workspace, false); return; }
    if (byUser && !b.near(w->target, 2)) {
        // Tiled windows snap back, like Hyprland. If this one can be smaller than we thought, note it.
        if (b.w < w->minW - 2) w->minW = 0;
        if (b.h < w->minH - 2) w->minH = 0;
        w->frame = b;
        arrange(w->workspace);
    }
}

void WindowManager::windowRefused(WindowID id, double minW, double minH) {
    auto* w = window(id);
    if (!w || (minW <= w->minW && minH <= w->minH)) return;
    w->minW = std::max(w->minW, minW);
    w->minH = std::max(w->minH, minH);
    log(LogLevel::Info, "{} won't go below {:.0f}x{:.0f}; making room", w->cls, w->minW, w->minH);
    if (!w->floating && laidOut(w->workspace)) arrange(w->workspace);
}

void WindowManager::windowSettled(WindowID id, const Box& got) {
    auto* w = window(id);
    if (!w || got.empty() || !(w->pinned || laidOut(w->workspace)) || m_drag.id) return; // mid-drag sizes are already out of date
    if (got.w < w->minW - 2) w->minW = 0; // so it can be smaller after all
    if (got.h < w->minH - 2) w->minH = 0;
    if (w->floating) {
        // keep what we remember equal to what is there, or a resize from the left edge would creep
        if (got.w > w->floatBox.w + 2) w->minW = w->floatBox.w = got.w;
        if (got.h > w->floatBox.h + 2) w->minH = w->floatBox.h = got.h;
        w->frame = w->target = w->floatBox;
        return;
    }
    bool learned = false;
    if (got.w > w->target.w + 2 && got.w > w->minW) { w->minW = got.w; learned = true; }
    if (got.h > w->target.h + 2 && got.h > w->minH) { w->minH = got.h; learned = true; }
    if (!learned) return;
    log(LogLevel::Info, "{} won't go below {:.0f}x{:.0f}; making room", w->cls, w->minW, w->minH);
    w->frame = got;
    arrange(w->workspace);
}

// ------------------------------------------------------------------ focus and events
void WindowManager::emitActive() {
    auto* w = focused();
    emit("activewindow", w ? std::format("{},{}", w->cls, w->title) : ",");
    emit("activewindowv2", w ? hexAddr(w->id) : "");
}

void WindowManager::focus(Window* w, bool warp) {
    if (!w) return;
    const bool turned = w->behind;
    if (turned) setFront(*w);
    m_focused      = w->id;
    w->focusSerial = ++m_focusSerial;
    if (m_focusedMonitor != w->monitor) {
        m_focusedMonitor = w->monitor;
        if (auto* m = monitorById(w->monitor)) {
            emit("focusedmon", std::format("{},{}", m->name, workspaceName(m->activeWorkspace)));
            emit("focusedmonv2", std::format("{},{}", m->name, m->activeWorkspace));
        }
    }
    m_backend.focusWindow(w->id);
    if (!w->fullscreen) raiseFloating(*w);
    if (warp && !m_cfg.getInt("cursor:no_warps")) m_backend.warpCursor(w->target.cx(), w->target.cy());
    emitActive();
    if (turned && laidOut(w->workspace)) arrange(w->workspace, false); // also shows the tabs
    else updateGroups();
}

Window* WindowManager::neighbour(const Window& from, char dir) {
    const Box& a  = from.target;
    Window*    best = nullptr;
    double     bestScore = 1e18;
    for (auto& [id, w] : m_windows) {
        if (id == from.id || !shows(w)) continue;
        const Box& b = w.target;
        double gap, overlap;
        switch (dir) {
            case 'l': gap = a.x - b.right(); overlap = std::min(a.bottom(), b.bottom()) - std::max(a.y, b.y); break;
            case 'r': gap = b.x - a.right(); overlap = std::min(a.bottom(), b.bottom()) - std::max(a.y, b.y); break;
            case 'u': gap = a.y - b.bottom(); overlap = std::min(a.right(), b.right()) - std::max(a.x, b.x); break;
            default:  gap = b.y - a.bottom(); overlap = std::min(a.right(), b.right()) - std::max(a.x, b.x); break;
        }
        if (gap < -a.w / 2 && (dir == 'l' || dir == 'r')) continue;
        if (gap < -a.h / 2 && (dir == 'u' || dir == 'd')) continue;
        // must be on the correct side by centre too
        const bool side = dir == 'l' ? b.cx() < a.cx() : dir == 'r' ? b.cx() > a.cx() : dir == 'u' ? b.cy() < a.cy() : b.cy() > a.cy();
        if (!side) continue;
        const double score = std::max(gap, 0.0) * 10 + (overlap > 0 ? -overlap : 1e6 - overlap);
        if (score < bestScore) { bestScore = score; best = &w; }
    }
    return best;
}

// ------------------------------------------------------------------ macOS Desktops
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

// Before macOS gets there, so the Desktop comes into view finished.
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

// What to show on a Desktop: what it showed last, else a workspace with windows there, else a new one.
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
    if (!m->desktop) { // the first we hear of Desktops
        m->desktop = desktop;
        for (int ws : {m->activeWorkspace, m->activeSpecial}) if (ws && !desktopOf(ws)) m_desktopOf[ws] = desktop;
        return;
    }
    if (m_drag.id) endDrag();
    const int old = m->activeWorkspace;
    m_shownOn[{monitor, m->desktop}] = {old, m->activeSpecial};
    const int ws = workspaceForDesktop(monitor, desktop);
    // macOS has already changed the picture: nothing to hide and nothing to slide in.
    m->desktop         = desktop;
    m->activeWorkspace = ws;
    auto it = m_shownOn.find({monitor, desktop});
    m->activeSpecial = it != m_shownOn.end() && desktopOf(it->second.second) == desktop ? it->second.second : 0;
    m_workspaceMonitor[ws] = monitor;
    m_desktopOf[ws]        = desktop;
    if (ws != old) {
        m_previousWorkspace = old;
        emit("workspace", workspaceName(ws));
        emit("workspacev2", std::format("{},{}", ws, workspaceName(ws)));
    }
    if (auto* f = focused(); f && !visible(*f)) { // macOS picks the next one and tells us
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
        if (m->activeSpecial != id) dispatch("togglespecialworkspace", workspaceName(id).substr(8));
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

// ------------------------------------------------------------------ workspaces
int WindowManager::specialIdFor(const std::string& name) {
    for (auto& [id, n] : m_specialNames) if (isSpecialId(id) && n == name) return id;
    int id = SPECIAL_WORKSPACE_START + 1;
    while (m_specialNames.contains(id)) ++id;
    m_specialNames[id] = name;
    return id;
}

int WindowManager::resolveWorkspace(const std::string& argIn, Monitor& m, bool* isSpecial) {
    std::string arg = trim(argIn);
    if (isSpecial) *isSpecial = false;
    if (arg.starts_with("special")) {
        if (isSpecial) *isSpecial = true;
        return specialIdFor(arg.size() > 8 ? arg.substr(8) : "special");
    }
    if (arg.starts_with("name:")) {
        std::string n = arg.substr(5);
        for (auto& [id, nm] : m_specialNames) if (id <= NAMED_WORKSPACE_START && nm == n) return id;
        int id = NAMED_WORKSPACE_START;
        while (m_specialNames.contains(id)) --id;
        m_specialNames[id] = n;
        return id;
    }
    if (arg == "previous" || arg == "previous_per_monitor") return m_previousWorkspace ? m_previousWorkspace : m.activeWorkspace;
    if (arg == "empty") {
        int id = 1;
        while (std::ranges::any_of(m_windows, [&](auto& p) { return p.second.workspace == id; })) ++id;
        return id;
    }
    const int cur = m.activeWorkspace;
    if ((arg.starts_with("e") || arg.starts_with("m")) && arg.size() > 1 && (arg[1] == '+' || arg[1] == '-')) {
        // relative among open workspaces (e) or this monitor's (m)
        std::set<int> open;
        for (auto& [id, w] : m_windows) if (w.workspace > 0 && (arg[0] == 'e' || monitorFor(w.workspace).id == m.id)) open.insert(w.workspace);
        open.insert(cur);
        std::vector<int> v(open.begin(), open.end());
        long i = std::ranges::find(v, cur) - v.begin(), n = v.size();
        long step = std::atol(arg.c_str() + 1);
        return v[((i + step) % n + n) % n];
    }
    if (arg.starts_with("r") && arg.size() > 1) arg = arg.substr(1);
    if (arg.starts_with("+") || arg.starts_with("-")) return std::max(1, cur + std::atoi(arg.c_str()));
    if (!arg.empty() && std::isdigit((unsigned char)arg[0])) return std::max(1, std::atoi(arg.c_str()));
    return cur;
}

// Where windows of an arriving workspace start (and, negated, where leaving ones end), as an
// offset. dir is 1 when going to a higher workspace. Hyprland's default is a full-width slide.
// Two things differ on macOS: a slide would show on a monitor standing next to this one, and
// windows can't fade without SIP partly off. Both become a short glide up from below.
Box WindowManager::slideOffset(const Monitor& m, const AnimationSpec& spec, int dir) const {
    auto st = splitArgs(spec.style, ' ');
    const std::string kind = st.empty() || st[0].empty() ? "slide" : st[0];
    const bool   vert = kind.ends_with("vert"), fade = kind == "fade" || kind.starts_with("slidefade");
    const double perc = st.size() > 1 && st[1].ends_with("%") ? std::clamp(std::atof(st[1].c_str()) / 100.0, 0.0, 1.0) : kind == "fade" ? 0.0 : 1.0;
    const Box glide{0, std::round(m.full.h * 0.06), 1, 1};
    if (kind == "fade" || (fade && perc < 0.02)) return glide;
    for (auto& o : m_monitors) { // is there a monitor where the windows would travel through?
        if (o.id == m.id) continue;
        const bool overlapY = o.full.y < m.full.bottom() && o.full.bottom() > m.full.y, overlapX = o.full.x < m.full.right() && o.full.right() > m.full.x;
        if (vert ? overlapX : overlapY) return glide;
    }
    return vert ? Box{0, std::round(m.full.h * perc), 1, 1} : Box{std::round(dir * m.full.w * perc), 0, 1, 1}; // macOS keeps windows below the menu bar, so vertical always uses the bottom
}

void WindowManager::switchWorkspace(Monitor& m, int id) {
    if (id == m.activeWorkspace) {
        if (!m_cfg.getInt("binds:workspace_back_and_forth") || !m_previousWorkspace) return;
        id = m_previousWorkspace;
    }
    // The workspace is showing on another monitor: just focus that monitor.
    for (auto& other : m_monitors)
        if (other.id != m.id && other.activeWorkspace == id) {
            m_focusedMonitor = other.id;
            Window* best = nullptr;
            for (auto& [i, w] : m_windows) if (w.workspace == id && (!best || w.focusSerial > best->focusSerial)) best = &w;
            if (best) focus(best, true);
            emit("focusedmon", std::format("{},{}", other.name, workspaceName(id)));
            return;
        }
    if (goToDesktopOf(id)) return;
    if (m.desktop) m_desktopOf[id] = m.desktop;
    const int old = m.activeWorkspace;
    const bool existed = std::ranges::any_of(m_windows, [&](auto& p) { return p.second.workspace == id; });
    const auto out = m_cfg.animation("workspacesOut"), in = m_cfg.animation("workspacesIn");
    const int  dir = id > old ? 1 : -1;
    const bool full = !splitArgs(out.style, ' ')[0].starts_with("fade"); // a fading workspace just goes; the new one glides in over it
    for (auto& [i, w] : m_windows)
        if (w.workspace == old && !w.pinned) {
            const Box off = slideOffset(m, out, dir);
            Box to = w.target;
            to.x -= off.x; to.y += off.y;
            if (full && out.enabled && !w.noAnim && !to.empty() && (off.x != 0 || off.y > m.full.h * 0.5)) m_backend.slideOut(w.id, m, to, out);
            else m_backend.hideWindow(w.id, m);
        }
    m_previousWorkspace = old;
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
            w.arriving = in.enabled && !w.noAnim ? slideOffset(m, in, dir) : Box{};
        }
    arrange(id, in.enabled, "workspacesIn");
    emit("workspace", workspaceName(id));
    emit("workspacev2", std::format("{},{}", id, workspaceName(id)));
    if (!std::ranges::any_of(m_windows, [&](auto& p) { return p.second.workspace == old; })) {
        emit("destroyworkspace", workspaceName(old));
        emit("destroyworkspacev2", std::format("{},{}", old, workspaceName(old)));
    }
    Window* best = nullptr;
    for (auto& [i, w] : m_windows) if (w.workspace == id && (!best || w.focusSerial > best->focusSerial)) best = &w;
    if (best) focus(best);
    else { m_focused = 0; emitActive(); }
}

void WindowManager::moveToWorkspace(Window& w, int id, bool follow) {
    if (w.workspace == id) return;
    if (elsewhere(id)) {
        m_backend.notify(std::format("Workspace {} is on another Desktop. macOS doesn't let hyprmac move windows there; drag it over in Mission Control.", workspaceName(id)), 5000);
        return;
    }
    settleOnDesktop(id);
    const int old = w.workspace;
    if (w.behind) setFront(w);
    if (!w.floating) layoutFor(old)->remove(*this, w);
    w.workspace = id;
    w.monitor   = monitorFor(id).id;
    for (auto* o : fellows(w)) { o->workspace = id; o->monitor = w.monitor; } // a group moves as one
    if (!w.floating) layoutFor(id)->add(*this, w, nullptr);
    emit("movewindow", std::format("{},{}", hexAddr(w.id), workspaceName(id)));
    emit("movewindowv2", std::format("{},{},{}", hexAddr(w.id), id, workspaceName(id)));
    arrange(old);
    if (follow && !isSpecialId(id)) { switchWorkspace(monitorFor(id), id); focus(&w); return; }
    if (visible(w)) arrange(id);
    else {
        m_backend.hideWindow(w.id, monitorFor(id));
        for (auto* o : fellows(w)) m_backend.hideWindow(o->id, monitorFor(id));
        updateGroups();
        if (m_focused == w.id) {
            Window* best = nullptr;
            for (auto& [i, o] : m_windows) if (o.workspace == old && (!best || o.focusSerial > best->focusSerial)) best = &o;
            if (best) focus(best); else { m_focused = 0; emitActive(); }
        }
    }
}

// ------------------------------------------------------------------ mouse
Monitor* WindowManager::monitorAt(double x, double y) {
    for (auto& m : m_monitors) if (x >= m.full.x && x < m.full.right() && y >= m.full.y && y < m.full.bottom()) return &m;
    return nullptr;
}

Window* WindowManager::windowUnder(double x, double y) {
    if (auto id = m_backend.windowAt(x, y)) { auto* w = window(*id); return w && visible(*w) ? w : nullptr; }
    Window* best = nullptr; // floating windows are above tiled ones, then the most recently focused
    for (auto& [id, w] : m_windows) {
        if (!shows(w) || x < w.target.x || x >= w.target.right() || y < w.target.y || y >= w.target.bottom()) continue;
        if (!best || std::pair(w.floating, w.focusSerial) > std::pair(best->floating, best->focusSerial)) best = &w;
    }
    return best;
}

bool WindowManager::bindMatches(const Bind& b, uint32_t mods, const std::string& key) const {
    return b.submap == m_submap && b.key == key && (b.ignoreMods || b.mods == (mods & ~(uint32_t)MOD_CAPS & ~(uint32_t)MOD_MOD2));
}

bool WindowManager::handleButton(uint32_t mods, int button, bool pressed, double x, double y) {
    const std::string key = std::format("mouse:{}", button);
    if (!pressed) {
        if (m_drag.id && m_drag.button == button) { handleMotion(x, y); endDrag(); }
        handleKey(mods, key, false, false); // release binds
        return m_heldButtons.erase(button) > 0;
    }
    if (m_drag.id && m_drag.button == button) endDrag(); // pressed again, so its release never reached us
    if (m_drag.id) return true; // another button while dragging
    m_press = {button, x, y};
    bool consumed = false;
    std::vector<Bind> hits;
    for (auto& b : m_cfg.binds()) if (b.mouse && bindMatches(b, mods, key)) hits.push_back(b);
    for (auto& b : hits) { consumed |= !b.nonConsuming; runBind(b); }
    consumed |= handleKey(mods, key, true, false);
    m_press = {};
    if (consumed) m_heldButtons.insert(button);
    return consumed;
}

bool WindowManager::handleScroll(uint32_t mods, bool up) {
    const std::string key = up ? "mouse_down" : "mouse_up"; // Hyprland's names: mouse_down is the wheel turned away from you
    if (!std::ranges::any_of(m_cfg.binds(), [&](const Bind& b) { return !b.mouse && bindMatches(b, mods, key); })) return false;
    const auto now = std::chrono::steady_clock::now();
    if (now - m_lastScroll < std::chrono::milliseconds(m_cfg.getInt("binds:scroll_event_delay"))) return true;
    m_lastScroll = now;
    return handleKey(mods, key, true, false);
}

// input:follow_mouse: focus goes to a window when the mouse enters it. Only entering counts, so a
// nudge of the mouse doesn't take focus back from a window you switched to with the keyboard.
void WindowManager::handleHover(double x, double y) {
    if (m_cfg.getInt("input:follow_mouse") != 1 || m_drag.id) return;
    bool any = false, other = false;
    for (auto& [id, w] : m_windows) {
        if (x < w.target.x || x >= w.target.right() || y < w.target.y || y >= w.target.bottom() || !shows(w)) continue;
        any = true;
        other |= id != m_hover;
    }
    if (!any) return; // a gap or the desktop: focus stays, as in Hyprland
    if (!other) return;
    if (m_backend.menuOpen()) return;
    Window* w = windowUnder(x, y);
    if (!w || w->id == m_hover) return;
    m_hover = w->id;
    if (w->id != m_focused) focus(w);
}

// Hyprland draws floating windows above tiled ones. macOS raises whatever gets focus, so put them back.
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
    if (!w) { // the gaps belong to the tiles beside them, as in Hyprland, or the line between two windows couldn't be grabbed
        double best = 1e9;
        for (auto& [id, o] : m_windows) {
            if (!shows(o) || o.floating) continue;
            const Box& t = o.target;
            const double dx = std::max({t.x - m_press.x, m_press.x - t.right(), 0.0}), dy = std::max({t.y - m_press.y, m_press.y - t.bottom(), 0.0});
            const double d = std::max(dx, dy);
            if (d == 0) { w = nullptr; break; } // inside a tile, but something else lies on top
            if (d < best && d <= 60) { best = d; w = &o; }
        }
    }
    if (!w || w->fullscreen) return;
    focus(w);
    const Box& t = w->target;
    m_drag = Drag{.id = w->id, .resize = resize, .button = m_press.button, .x0 = m_press.x, .y0 = m_press.y, .x = m_press.x, .y = m_press.y, .box = t};
    m_drag.left = m_press.x < t.cx(); // the corner nearest the cursor follows it
    m_drag.top  = m_press.y < t.cy();
    if (const auto c = m_cfg.getInt("general:resize_corner"); c >= 1 && c <= 4 && w->floating) { // 1..4: clockwise from top left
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
        // a click that trembles is not a drag
        if (std::hypot(x - m_drag.x0, y - m_drag.y0) < std::max<double>(3, (double)m_cfg.getInt("binds:drag_threshold"))) return;
        m_drag.started  = true;
        m_drag.wasTiled = !w->floating;
        if (m_drag.wasTiled && !m_drag.resize) {
            m_drag.oldFloatBox = w->floatBox;
            m_drag.hadFloatBox = w->hasFloatBox;
            layoutFor(w->workspace)->remove(*this, *w);
            w->floating = w->hasFloatBox = true;
            // Hyprland carries a tiled window a little smaller, centred on the cursor
            const double fw = std::max(w->target.w * 0.85, w->minW), fh = std::max(w->target.h * 0.85, w->minH);
            m_drag.box  = Box{m_drag.x0 - fw / 2, m_drag.y0 - fh / 2, fw, fh}.round();
            w->floatBox = m_drag.box;
            placeNow(*w);
            arrange(w->workspace); // the others close the gap
        }
    }
    const double dx = x - m_drag.x0, dy = y - m_drag.y0, sx = x - m_drag.x, sy = y - m_drag.y;
    if (sx == 0 && sy == 0) return;
    m_drag.x = x; m_drag.y = y;
    if (!m_drag.resize) {
        w->floatBox.x = m_drag.box.x + dx;
        w->floatBox.y = m_drag.box.y + dy;
        placeNow(*w);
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
    Window* w = window(d.id);
    if (!w || !d.started) return;
    if (d.resize) { // nothing was checked on the way; now see what the apps made of their final sizes
        std::vector<FrameChange> all;
        for (auto& [id, o] : m_windows) if (o.workspace == w->workspace && !o.target.empty()) all.push_back({.id = id, .from = o.target, .to = o.target});
        AnimationSpec now;
        now.enabled = false;
        m_backend.applyFrames(all, now);
        return;
    }
    // the workspace under the cursor gets it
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

// ------------------------------------------------------------------ binds
bool WindowManager::handleKey(uint32_t mods, const std::string& key, bool pressed, bool isRepeat) {
    bool consumed = false;
    if (!pressed) {
        std::vector<Bind> fire;
        for (auto it = m_heldReleaseBinds.begin(); it != m_heldReleaseBinds.end();) {
            if (it->key == key) { fire.push_back(*it); it = m_heldReleaseBinds.erase(it); consumed = true; }
            else ++it;
        }
        for (auto& b : fire) runBind(b);
        flushPending();
        return consumed;
    }
    std::vector<Bind> hits; // copies: a bind may reload the config, which replaces the bind list
    for (auto& b : m_cfg.binds()) {
        if (b.mouse || !bindMatches(b, mods, key)) continue;
        hits.push_back(b);
    }
    for (auto& b : hits) {
        if (!b.nonConsuming) consumed = true;
        if (isRepeat && !b.repeat) continue;
        if (b.release) { m_heldReleaseBinds.push_back(b); continue; }
        runBind(b);
    }
    flushPending();
    return consumed;
}

// ------------------------------------------------------------------ config
void WindowManager::reloadConfig() {
    m_heldReleaseBinds.clear(); // their Lua functions belong to the old config
    auto errs = m_cfg.load();
    m_backend.showErrorBar(errs);
    emit("configreloaded", "");
    for (auto& m : m_monitors) arrangeMonitor(m);
}

void WindowManager::startup() {
    for (auto& e : m_cfg.execs())
        if (e.skippedBecause.empty()) m_backend.exec(e.cmd, m_cfg.env());
    m_cfg.runStartHooks(); // hyprland.lua: hl.on("hyprland.start", ...)
    flushPending();
}

// ------------------------------------------------------------------ dispatchers
std::string WindowManager::dispatch(const std::string& nameIn, const std::string& argIn) {
    const std::string name = trim(nameIn), arg = trim(argIn);
    Monitor* mon = focusedMonitor();
    Window*  f   = focused();
    if (!mon) return "no monitors";

    auto byAddressOrFocused = [&](const std::string& a) -> Window* {
        if (a.starts_with("address:")) {
            auto s = a.substr(8);
            return window((WindowID)std::stoul(s.starts_with("0x") ? s.substr(2) : s, nullptr, 16));
        }
        return f;
    };

    if (name == "exec" || name == "execr") { m_backend.exec(arg, m_cfg.env()); return "ok"; }
    if (name == "killactive" || name == "closewindow") {
        if (auto* w = byAddressOrFocused(arg)) m_backend.closeWindow(w->id);
        return "ok";
    }
    if (name == "workspace" || name == "focusworkspaceoncurrentmonitor") {
        bool special = false;
        int id = resolveWorkspace(arg, *mon, &special);
        if (special) return dispatch("togglespecialworkspace", arg.size() > 8 ? arg.substr(8) : "");
        switchWorkspace(*mon, id);
        return "ok";
    }
    if (name == "movetoworkspace" || name == "movetoworkspacesilent") {
        auto parts = splitArgs(arg, ',');
        Window* w = parts.size() > 1 ? byAddressOrFocused(parts[1]) : f;
        if (!w) return "no window";
        int id = resolveWorkspace(parts[0], *mon);
        moveToWorkspace(*w, id, name == "movetoworkspace");
        return "ok";
    }
    if (name == "togglespecialworkspace") {
        int id = specialIdFor(arg.empty() ? "special" : arg);
        Monitor& m = *mon;
        if (goToDesktopOf(id)) return "ok";
        if (m.desktop) m_desktopOf[id] = m.desktop;
        if (m.activeSpecial == id) {
            for (auto& [i, w] : m_windows) if (w.workspace == id) m_backend.hideWindow(w.id, m);
            m.activeSpecial = 0;
            emit("activespecial", std::format(",{}", m.name));
            Window* best = nullptr;
            for (auto& [i, w] : m_windows) if (w.workspace == m.activeWorkspace && (!best || w.focusSerial > best->focusSerial)) best = &w;
            if (best) focus(best);
        } else {
            if (m.activeSpecial) for (auto& [i, w] : m_windows) if (w.workspace == m.activeSpecial) m_backend.hideWindow(w.id, m);
            m.activeSpecial = id;
            m_workspaceMonitor[id] = m.id;
            for (auto& [i, w] : m_windows) if (w.workspace == id) w.isNew = true; // slide/pop in like Hyprland's specialWorkspace
            arrange(id);
            emit("activespecial", std::format("{},{}", workspaceName(id), m.name));
            Window* best = nullptr;
            for (auto& [i, w] : m_windows) if (w.workspace == id && (!best || w.focusSerial > best->focusSerial)) best = &w;
            if (best) focus(best);
        }
        return "ok";
    }
    if (name == "togglefloating" || name == "setfloating" || name == "settiled") {
        Window* w = byAddressOrFocused(arg);
        if (!w) return "no window";
        bool want = name == "togglefloating" ? !w->floating : name == "setfloating";
        if (w->behind) setFront(*w);
        if (want == w->floating) return "ok";
        w->minW = w->minH = 0;
        if (want) {
            layoutFor(w->workspace)->remove(*this, *w);
            w->floating = true;
            if (!w->hasFloatBox) {
                Box b = w->frame;
                b.w *= 0.8; b.h *= 0.8;
                b.x = w->frame.cx() - b.w / 2; b.y = w->frame.cy() - b.h / 2;
                w->floatBox = b.round(); w->hasFloatBox = true;
            }
        } else {
            w->floating = false;
            layoutFor(w->workspace)->add(*this, *w, f);
        }
        emit("changefloatingmode", std::format("{},{}", hexAddr(w->id), w->floating ? 1 : 0));
        arrange(w->workspace);
        return "ok";
    }
    if (name == "mouse") { // from a mouse bind: hl.dsp.window.drag() / resize(), bindm = ..., movewindow / resizewindow
        beginDrag(arg == "resizewindow");
        return "ok";
    }
    if (name == "fullscreen") {
        if (!f) return "no window";
        int mode = arg.empty() ? 2 : (arg == "1" ? 1 : 2); // Hyprland: 0 fullscreen, 1 maximize
        f->fullscreen = f->fullscreen == mode ? 0 : mode;
        emit("fullscreen", f->fullscreen ? "1" : "0");
        arrange(f->workspace);
        return "ok";
    }
    if (name == "movefocus") {
        if (!f) return "no window";
        if (auto* n = neighbour(*f, arg.empty() ? 'r' : arg[0])) focus(n, true);
        return "ok";
    }
    if (name == "movewindow" || name == "swapwindow") {
        if (!f) return "no window";
        if (f->floating) {
            const double step = 50;
            char d = arg.empty() ? 'r' : arg[0];
            f->floatBox.x += d == 'l' ? -step : d == 'r' ? step : 0;
            f->floatBox.y += d == 'u' ? -step : d == 'd' ? step : 0;
            arrange(f->workspace);
            return "ok";
        }
        if (auto* n = neighbour(*f, arg.empty() ? 'r' : arg[0]); n && !n->floating) {
            layoutFor(f->workspace)->swap(*this, *f, *n);
            arrange(f->workspace);
        }
        return "ok";
    }
    if (name == "resizeactive" || name == "resizewindowpixel") {
        auto parts = splitArgs(arg, ',');
        Window* w = parts.size() > 1 ? byAddressOrFocused(parts[1]) : f;
        if (!w) return "no window";
        auto a = splitArgs(parts[0], ' ');
        if (a.size() < 2) return "resizeactive needs X Y";
        const bool exact = a[0] == "exact";
        if (exact && a.size() < 3) return "resizeactive exact needs W H";
        double x = parseLen(a[exact ? 1 : 0], w->target.w), y = parseLen(a[exact ? 2 : 1], w->target.h);
        if (w->floating) {
            if (exact) { w->floatBox.w = x; w->floatBox.h = y; }
            else { w->floatBox.w += x; w->floatBox.h += y; }
        } else layoutFor(w->workspace)->resizeActive(*this, *w, exact ? x - w->target.w : x, exact ? y - w->target.h : y);
        arrange(w->workspace);
        return "ok";
    }
    if (name == "moveactive") {
        if (!f || !f->floating) return "ok";
        auto a = splitArgs(arg, ' ');
        if (a.size() >= 2) { f->floatBox.x += std::atof(a[0].c_str()); f->floatBox.y += std::atof(a[1].c_str()); }
        arrange(f->workspace);
        return "ok";
    }
    if (name == "centerwindow") {
        if (f && f->floating) { f->floatBox.x = mon->usable.cx() - f->floatBox.w / 2; f->floatBox.y = mon->usable.cy() - f->floatBox.h / 2; arrange(f->workspace); }
        return "ok";
    }
    if (name == "pin") {
        if (f && f->floating) f->pinned = !f->pinned;
        return "ok";
    }
    if (name == "togglegroup" || name == "changegroupactive" || name == "movegroupwindow" || name == "moveintogroup" || name == "moveintoorcreategroup" || name == "moveoutofgroup")
        return groupDispatch(name, name == "togglegroup" ? "" : arg, name == "togglegroup" || name == "moveoutofgroup" ? byAddressOrFocused(arg) : f);
    if (name == "movewindoworgroup") { // into a group that way, out of its own, or just over
        Window* n = f ? neighbour(*f, arg.empty() ? 'r' : arg[0]) : nullptr;
        return dispatch(n && n->group && !n->floating ? "moveintogroup" : f && f->group ? "moveoutofgroup" : "movewindow", f && f->group && !(n && n->group) ? "" : arg);
    }
    if (name == "togglesplit") return f ? (layoutFor(f->workspace)->toggleSplit(*this, *f), arrange(f->workspace), "ok") : "no window";
    if (name == "swapsplit") return f ? (layoutFor(f->workspace)->swapSplit(*this, *f), arrange(f->workspace), "ok") : "no window";
    if (name == "layoutmsg") {
        auto r = layoutFor(f ? f->workspace : mon->activeWorkspace)->message(*this, f, arg);
        arrange(f ? f->workspace : mon->activeWorkspace);
        return r;
    }
    if (name == "pseudo") {
        Window* w = byAddressOrFocused(arg);
        if (!w) return "no window";
        w->pseudo = !w->pseudo;
        arrange(w->workspace);
        return "ok";
    }
    if (name == "submap") {
        m_submap = (arg == "reset" || arg.empty()) ? "" : arg;
        emit("submap", m_submap);
        return "ok";
    }
    if (name == "focuswindow") {
        Window* target = nullptr;
        if (arg.starts_with("address:")) target = byAddressOrFocused(arg);
        else {
            std::string re = arg, prop = "class";
            if (auto c = arg.find(':'); c != std::string::npos) { prop = arg.substr(0, c); re = arg.substr(c + 1); }
            for (auto& [i, w] : m_windows) {
                WindowRule r{.matches = {{prop, re}}};
                if (matchRule(r, w)) { target = &w; break; }
            }
        }
        if (!target) return "no such window";
        if (!visible(*target)) windowFocused(target->id);
        focus(target, true);
        return "ok";
    }
    if (name == "cyclenext") {
        std::vector<Window*> vis;
        for (auto& [i, w] : m_windows) if (shows(w) && w.monitor == mon->id) vis.push_back(&w);
        if (vis.empty()) return "ok";
        std::ranges::sort(vis, [](Window* a, Window* b) { return a->target.x != b->target.x ? a->target.x < b->target.x : a->target.y < b->target.y; });
        long i = f ? std::ranges::find(vis, f) - vis.begin() : -1, n = vis.size();
        long step = arg.find("prev") != std::string::npos ? -1 : 1;
        focus(vis[((i + step) % n + n) % n], true);
        return "ok";
    }
    if (name == "focuscurrentorlast" || name == "focusurgentorlast") {
        Window* best = nullptr;
        for (auto& [i, w] : m_windows) if (&w != f && (!best || w.focusSerial > best->focusSerial)) best = &w;
        if (best) { if (!visible(*best)) windowFocused(best->id); focus(best, true); }
        return "ok";
    }
    if (name == "focusmonitor") {
        Monitor* target = nullptr;
        if (arg == "l" || arg == "r" || arg == "u" || arg == "d") {
            double best = 1e18;
            for (auto& m : m_monitors) {
                if (m.id == mon->id) continue;
                double dx = m.full.cx() - mon->full.cx(), dy = m.full.cy() - mon->full.cy();
                bool ok = (arg == "l" && dx < 0) || (arg == "r" && dx > 0) || (arg == "u" && dy < 0) || (arg == "d" && dy > 0);
                if (ok && std::hypot(dx, dy) < best) { best = std::hypot(dx, dy); target = &m; }
            }
        } else for (auto& m : m_monitors) if (m.name == arg || std::to_string(m.id) == arg) target = &m;
        if (!target) return "no such monitor";
        m_focusedMonitor = target->id;
        Window* best = nullptr;
        for (auto& [i, w] : m_windows) if (w.workspace == target->activeWorkspace && (!best || w.focusSerial > best->focusSerial)) best = &w;
        if (best) focus(best, true);
        else m_backend.warpCursor(target->usable.cx(), target->usable.cy());
        emit("focusedmon", std::format("{},{}", target->name, workspaceName(target->activeWorkspace)));
        return "ok";
    }
    if (name == "exit") { m_backend.quit(); return "ok"; }
    if (name == "reload") { m_reloadPending = true; return "ok"; }
    if (name == "forcerendererreload" || name == "dpms" || name == "pass" || name == "sendshortcut" || name == "bringactivetotop" ||
        name == "alterzorder" || name == "lockgroups" || name == "lockactivegroup" || name == "denywindowfromgroup" || name == "global" || name == "splitratio" ||
        name == "movecurrentworkspacetomonitor" || name == "renameworkspace" || name == "setprop" || name == "toggleswallow")
        return "ok"; // accepted; arrives in later milestones
    return std::format("Invalid dispatcher {}", name);
}

} // namespace hm
