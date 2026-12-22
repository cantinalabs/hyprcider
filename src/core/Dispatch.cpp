// Hyprland's dispatchers: what binds and `hyprctl dispatch` can ask for.
#include "Log.hpp"
#include "WindowManager.hpp"
#include <algorithm>
#include <cmath>
#include <csignal>

namespace hm {

static bool isInt(const std::string& s) {
    size_t i = s.starts_with("-") || s.starts_with("+") ? 1 : 0;
    return i < s.size() && std::ranges::all_of(s.begin() + (long)i, s.end(), [](unsigned char c) { return std::isdigit(c); });
}

// on|off|toggle, lock|unlock|toggle, set|unset|toggle
static bool toggled(const std::string& how, bool now) {
    if (how == "on" || how == "lock" || how == "set" || how == "true" || how == "enable") return true;
    if (how == "off" || how == "unlock" || how == "unset" || how == "false" || how == "disable") return false;
    return !now;
}

static bool isAction(const std::string& a) { return a == "on" || a == "off" || a == "toggle"; } // from hyprland.lua

std::string WindowManager::dispatchOn(const std::string& sel, const std::string& name, const std::string& arg) {
    if (sel.empty()) return dispatch(name, arg);
    Window* w = selectWindow(sel);
    if (!w) return "Window not found";
    const WindowID before = m_actOn;
    m_actOn = w->id;
    auto r  = dispatch(name, arg);
    m_actOn = before;
    return r;
}

Window* WindowManager::lastFocusedOn(int ws) {
    Window* best = nullptr;
    for (auto& [i, w] : m_windows) if (w.workspace == ws && !w.behind && (!best || w.focusSerial > best->focusSerial)) best = &w;
    return best;
}

void WindowManager::focusMonitor(Monitor& m) {
    const bool other = m_focusedMonitor != m.id;
    if (Window* w = lastFocusedOn(m.activeSpecial ? m.activeSpecial : m.activeWorkspace)) { focus(w, true); return; }
    m_focusedMonitor = m.id;
    m_focused = 0;
    if (!m_cfg.getInt("cursor:no_warps")) m_backend.warpCursor(m.usable.cx(), m.usable.cy());
    if (other) {
        emit("focusedmon", std::format("{},{}", m.name, workspaceName(m.activeWorkspace)));
        emit("focusedmonv2", std::format("{},{}", m.name, m.activeWorkspace));
    }
    emitActive();
}

void WindowManager::setFloating(Window& w, bool want) {
    if (w.behind) setFront(w);
    if (want == w.floating) return;
    w.minW = w.minH = 0;
    if (want) {
        layoutFor(w.workspace)->remove(*this, w);
        w.floating = true;
        if (!w.hasFloatBox) {
            Box b = w.frame;
            b.w *= 0.8; b.h *= 0.8;
            b.x = w.frame.cx() - b.w / 2; b.y = w.frame.cy() - b.h / 2;
            w.floatBox = b.round(); w.hasFloatBox = true;
        }
    } else {
        w.floating = w.pinned = false;
        layoutFor(w.workspace)->add(*this, w, focused());
    }
    emit("changefloatingmode", std::format("{},{}", hexAddr(w.id), w.floating ? 1 : 0));
    arrange(w.workspace);
}

void WindowManager::setFullscreen(Window& w, int mode, int client) {
    w.fullscreenClient = client;
    if (w.fullscreen == mode) return;
    if (mode) for (auto& [id, o] : m_windows) if (id != w.id && o.workspace == w.workspace) o.fullscreen = 0; // one per workspace
    w.fullscreen = mode;
    emit("fullscreen", mode ? "1" : "0");
    windowEvent("window.fullscreen", w);
    arrange(w.workspace);
    if (mode) m_backend.raiseWindow(w.id);
}

void WindowManager::showWorkspaceOf(const Window& w) {
    if (!visible(w) || w.behind) windowFocused(w.id);
}

// The order Hyprland goes through windows in: the one they were opened in, or by when they had the focus.
Window* WindowManager::cycle(Window& from, bool prev, std::optional<bool> floating, bool anyVisible, bool byHistory) {
    std::vector<Window*> v;
    for (auto& [id, w] : m_windows) {
        if (w.behind || (&w != &from && ((floating && w.floating != *floating) || w.noFocus))) continue;
        if (anyVisible ? shows(w) : w.workspace == from.workspace) v.push_back(&w);
    }
    if (byHistory) std::ranges::sort(v, {}, &Window::focusSerial);
    if (v.empty()) return nullptr;
    const long n = (long)v.size(), at = std::ranges::find(v, &from) - v.begin();
    return v[(size_t)((at + (prev ? n - 1 : 1)) % n)];
}

void WindowManager::applyTag(Window& w, const std::string& in) {
    std::string tag = trim(in);
    if (tag.empty()) return;
    const char how = tag[0] == '+' || tag[0] == '-' ? tag[0] : 0;
    if (how) tag.erase(0, 1);
    const bool has = w.tags.contains(tag);
    if (how == '-' || (!how && has)) w.tags.erase(tag);
    else w.tags.insert(tag);
}

void WindowManager::moveInDirection(Window& w, char dir, bool silent) {
    Monitor& m = monitorFor(w.workspace);
    if (w.floating) { // to the edge of the screen
        const double b = (double)m_cfg.getInt("general:border_size"), top = w.group ? barHeight() : 0;
        if (dir == 'l') w.floatBox.x = m.usable.x + b;
        if (dir == 'r') w.floatBox.x = m.usable.right() - w.floatBox.w - b;
        if (dir == 'u') w.floatBox.y = m.usable.y + b + top;
        if (dir == 'd') w.floatBox.y = m.usable.bottom() - w.floatBox.h - b;
        arrange(w.workspace);
        return;
    }
    const Box  tile = tileOf(w), &area = m.usable;
    const auto own  = layoutFor(w.workspace)->moveOwnWay(*this, w, dir);
    if (own == Layout::Move::Done) {
        arrange(w.workspace);
        if (!silent) focus(&w, true);
        return;
    }
    const bool edge = own == Layout::Move::Leave || (dir == 'l' ? tile.x <= area.x + 2 : dir == 'r' ? tile.right() >= area.right() - 2 : dir == 'u' ? tile.y <= area.y + 2 : tile.bottom() >= area.bottom() - 2);
    if (edge) {
        if (Monitor* to = monitorInDirection(m, dir)) moveToWorkspace(w, to->activeSpecial ? to->activeSpecial : to->activeWorkspace, !silent);
        else if (own != Layout::Move::Leave && layoutFor(w.workspace)->movesAtEdge()) goto within;
        return;
    }
within:
    const int  ws      = w.workspace;
    const WindowID id  = w.id;
    Window*    beside  = neighbour(w, dir);
    layoutFor(ws)->moveInDirection(*this, w, beside && beside->workspace == ws ? beside : nullptr, dir, areaFor(m));
    arrange(ws);
    if (silent && m_focused == id) { // whoever takes the old place gets the focus
        Window* there = nullptr;
        for (auto* t : tiledOn(ws)) if (t->id != id && t->target.x <= tile.cx() && t->target.right() >= tile.cx() && t->target.y <= tile.cy() && t->target.bottom() >= tile.cy()) there = t;
        if (there) focus(there);
    } else if (!silent) focus(&w, true);
}

void WindowManager::moveWorkspaceToMonitor(int ws, Monitor& to) {
    Monitor& from = monitorFor(ws);
    if (from.id == to.id) return;
    if (elsewhere(ws)) {
        m_backend.notify(std::format("Workspace {} is on another Desktop. macOS doesn't let hyprmac move windows from there.", workspaceName(ws)), 5000);
        return;
    }
    const bool special = isSpecialId(ws), active = from.activeWorkspace == ws, mine = m_focusedMonitor == from.id;
    if (special && from.activeSpecial == ws) from.activeSpecial = 0;
    if (active) { // something else has to show there now
        int next = 0;
        for (auto& o : workspaces()) if (!o.special() && o.monitor == from.id && o.id != ws && !elsewhere(o.id)) { next = o.id; break; }
        const auto known = workspaces();
        for (int id = 1; !next; ++id)
            if (std::ranges::none_of(known, [&](auto& o) { return o.id == id; }) && !isForeign(id, from)) next = id;
        from.activeWorkspace = next;
        m_workspaceMonitor[next] = from.id;
        if (from.desktop) m_desktopOf[next] = from.desktop;
        for (auto& [i, w] : m_windows) if (w.workspace == next) w.frame = Box{};
    }
    m_workspaceMonitor[ws] = to.id;
    if (to.desktop) m_desktopOf[ws] = to.desktop;
    for (auto& [i, w] : m_windows) {
        if (w.workspace != ws) continue;
        if (w.pinned && active) { w.workspace = from.activeWorkspace; continue; }
        w.monitor = to.id;
        if (w.hasFloatBox) { w.floatBox.x += to.full.x - from.full.x; w.floatBox.y += to.full.y - from.full.y; }
        w.frame = Box{};
    }
    emit("moveworkspace", std::format("{},{}", workspaceName(ws), to.name));
    emit("moveworkspacev2", std::format("{},{},{}", ws, workspaceName(ws), to.name));
    if (active) {
        const int old = to.activeWorkspace;
        for (auto& [i, w] : m_windows) if (w.workspace == old && !w.pinned) m_backend.hideWindow(i, to);
        to.activeWorkspace = ws;
        m_previousOn[to.id] = old;
        arrange(from.activeWorkspace);
        arrange(ws);
        emit("workspace", workspaceName(ws));
        emit("workspacev2", std::format("{},{}", ws, workspaceName(ws)));
        if (mine) focusMonitor(to);
    } else for (auto& [i, w] : m_windows) if (w.workspace == ws) m_backend.hideWindow(i, to);
}

void WindowManager::swapActiveWorkspaces(Monitor& a, Monitor& b) {
    const int wa = a.activeWorkspace, wb = b.activeWorkspace;
    auto give = [&](int ws, Monitor& from, Monitor& to) {
        to.activeWorkspace = ws;
        m_workspaceMonitor[ws] = to.id;
        if (to.desktop) m_desktopOf[ws] = to.desktop;
        for (auto& [i, w] : m_windows) {
            if (w.workspace != ws || w.pinned) continue;
            w.monitor = to.id;
            if (w.hasFloatBox) { w.floatBox.x += to.full.x - from.full.x; w.floatBox.y += to.full.y - from.full.y; }
        }
        emit("moveworkspace", std::format("{},{}", workspaceName(ws), to.name));
        emit("moveworkspacev2", std::format("{},{},{}", ws, workspaceName(ws), to.name));
    };
    give(wa, a, b);
    give(wb, b, a);
    arrange(wa);
    arrange(wb);
    if (auto* m = focusedMonitor()) focusMonitor(*m);
}

void WindowManager::toggleSpecial(Monitor& m, int id) {
    if (goToDesktopOf(id)) return;
    if (m.desktop) m_desktopOf[id] = m.desktop;
    if (m.activeSpecial == id) {
        for (auto& [i, w] : m_windows) if (w.workspace == id && !w.pinned) m_backend.hideWindow(w.id, m);
        m.activeSpecial = 0;
        emit("activespecial", std::format(",{}", m.name));
        emit("activespecialv2", std::format(",,{}", m.name));
        updateGroups();
        if (Window* w = lastFocusedOn(m.activeWorkspace)) focus(w);
        else { m_focused = 0; emitActive(); }
        return;
    }
    for (auto& o : m_monitors) // it can only be open once
        if (o.id != m.id && o.activeSpecial == id) { o.activeSpecial = 0; emit("activespecial", std::format(",{}", o.name)); }
    if (m.activeSpecial) for (auto& [i, w] : m_windows) if (w.workspace == m.activeSpecial) m_backend.hideWindow(w.id, m);
    m.activeSpecial = id;
    m_workspaceMonitor[id] = m.id;
    m_focusedMonitor = m.id;
    for (auto& [i, w] : m_windows) if (w.workspace == id) w.isNew = true; // slide/pop in like Hyprland's specialWorkspace
    arrange(id);
    emit("activespecial", std::format("{},{}", workspaceName(id), m.name));
    emit("activespecialv2", std::format("{},{},{}", id, workspaceName(id), m.name));
    if (Window* w = lastFocusedOn(id)) focus(w);
}

std::string WindowManager::dispatch(const std::string& nameIn, const std::string& argIn) {
    const std::string name = trim(nameIn), arg = trim(argIn);
    Monitor* mon = focusedMonitor();
    Window*  f   = m_actOn ? window(m_actOn) : focused();
    if (!mon) return "no monitors";
    auto pick = [&](const std::string& sel) { return sel.empty() ? f : selectWindow(sel); };
    // "... , WINDOW": the part before the comma, and the window
    auto withWindow = [&](const std::string& a) -> std::pair<std::string, Window*> {
        const auto c = a.find(',');
        return c == std::string::npos ? std::pair{a, f} : std::pair{trim(a.substr(0, c)), selectWindow(a.substr(c + 1))};
    };
    const std::string noWindow = "Window not found";
    const auto words = splitArgs(arg, ' ');

    if (name == "exec") return execute(arg);
    if (name == "execr") { m_backend.exec(arg, m_cfg.env()); return "ok"; }
    if (name == "exit") { m_backend.quit(); return "ok"; }
    if (name == "reload") { m_reloadPending = true; return "ok"; }
    if (name == "submap") return setSubmap(arg);
    if (name == "event") { emit("custom", arg); return "ok"; }
    if (name == "dpms") { // on|off|toggle [monitor]; macOS only knows all displays at once
        m_displaysOn = toggled(words[0], m_displaysOn);
        m_backend.setDisplays(m_displaysOn);
        return "ok";
    }
    if (name == "forcerendererreload" || name == "global" || name == "toggleswallow" || name == "forceidle") return "ok"; // Wayland matters without a counterpart on a Mac
    if (name == "workspaceopt") return "workspaceopt is deprecated";

    // ---- closing
    if (name == "killactive" || name == "closewindow") {
        Window* w = pick(arg);
        if (!w) return noWindow;
        m_backend.closeWindow(w->id);
        return "ok";
    }
    if (name == "forcekillactive" || name == "killwindow") {
        Window* w = pick(arg);
        if (!w) return noWindow;
        m_backend.signalProcess(w->pid, SIGKILL);
        return "ok";
    }
    if (name == "signal" || name == "signalwindow") { // signal N | signalwindow WINDOW,N
        const auto c = arg.rfind(',');
        Window* w = name == "signal" ? f : c == std::string::npos ? nullptr : selectWindow(arg.substr(0, c));
        const std::string n = name == "signal" ? arg : c == std::string::npos ? "" : trim(arg.substr(c + 1));
        if (!w) return noWindow;
        if (!isInt(n) || std::atoi(n.c_str()) < 1 || std::atoi(n.c_str()) > 31) return "signal has to be a number from 1 to 31";
        m_backend.signalProcess(w->pid, std::atoi(n.c_str()));
        return "ok";
    }

    // ---- workspaces
    if (name == "workspace") {
        bool special = false;
        const int id = resolveWorkspace(arg, *mon, &special);
        if (!id) return "Error in changeworkspace, invalid value";
        if (special) { if (mon->activeSpecial != id) toggleSpecial(*mon, id); }
        else switchWorkspace(*mon, id);
        return "ok";
    }
    if (name == "focusworkspaceoncurrentmonitor") {
        bool special = false;
        const int id = resolveWorkspace(arg, *mon, &special);
        if (!id) return "focusWorkspaceOnCurrentMonitor invalid workspace!";
        if (special) { if (mon->activeSpecial != id) toggleSpecial(*mon, id); return "ok"; }
        const auto open = workspaces();
        auto it = std::ranges::find(open, id, &Workspace::id);
        if (it != open.end() && it->monitor != mon->id) {
            Monitor* other = monitorById(it->monitor);
            if (other && other->activeWorkspace == id) { swapActiveWorkspaces(*other, *mon); return "ok"; }
            moveWorkspaceToMonitor(id, *mon);
        } else if (it == open.end()) m_workspaceMonitor[id] = mon->id;
        switchWorkspace(*mon, id);
        return "ok";
    }
    if (name == "movetoworkspace" || name == "movetoworkspacesilent") {
        const auto c = arg.rfind(',');
        Window* w = c == std::string::npos ? f : selectWindow(arg.substr(c + 1));
        if (!w) return noWindow;
        const int id = resolveWorkspace(arg.substr(0, c), *mon);
        if (!id) return "Invalid workspace in moveActiveToWorkspace";
        moveToWorkspace(*w, id, name == "movetoworkspace");
        return "ok";
    }
    if (name == "togglespecialworkspace") { toggleSpecial(*mon, specialIdFor(arg.empty() ? "special" : arg)); return "ok"; }
    if (name == "renameworkspace") {
        const auto a  = splitArgs(arg, ' ', 2);
        const auto known = workspaces();
        int id = isInt(a[0]) ? std::atoi(a[0].c_str()) : 0;
        if (!id) for (auto& w : known) if (w.name == (a[0].starts_with("name:") ? a[0].substr(5) : a[0])) id = w.id;
        if (std::ranges::none_of(known, [&](auto& w) { return w.id == id; })) return "No such workspace";
        if (id < 0) m_specialNames[id] = a.size() > 1 ? a[1] : "";
        else if (a.size() > 1 && !a[1].empty()) m_names[id] = a[1];
        else m_names.erase(id);
        emit("renameworkspace", std::format("{},{}", id, a.size() > 1 ? a[1] : ""));
        return "ok";
    }
    if (name == "changeworkspaceid") { // ID WORKSPACE, from hyprland.lua
        const auto a  = splitArgs(arg, ' ', 2);
        const int  to = std::atoi(a[0].c_str()), from = a.size() > 1 ? resolveWorkspace(a[1], *mon) : 0;
        const auto known = workspaces();
        auto has = [&](int id) { return std::ranges::any_of(known, [&](auto& w) { return w.id == id; }); };
        if (to < 1 || !from || isSpecialId(from) || !has(from)) return "Workspace not found";
        if (to == from) return "ok";
        if (has(to)) return "There already is a workspace with that id";
        Monitor&  m      = monitorFor(from);
        const bool shown = m.activeWorkspace == from;
        m_workspaceMonitor[to] = m.id;
        if (auto it = m_names.find(from); it != m_names.end()) { m_names[to] = it->second; m_names.erase(from); }
        std::vector<WindowID> moving;
        for (WindowID id : layoutFor(from)->order(from)) moving.push_back(id);
        for (auto& [id, w] : m_windows) if (w.workspace == from && std::ranges::find(moving, id) == moving.end()) moving.push_back(id);
        for (WindowID id : moving) if (Window* w = window(id); w && w->workspace == from && !w->behind) moveToWorkspace(*w, to, false);
        if (shown) switchWorkspace(m, to);
        return "ok";
    }
    if (name == "movecurrentworkspacetomonitor" || name == "moveworkspacetomonitor") {
        const auto a = splitArgs(arg, ' ', 2);
        const bool current = name == "movecurrentworkspacetomonitor";
        if (!current && a.size() < 2) return "moveworkspacetomonitor needs WORKSPACE MONITOR";
        Monitor* to = selectMonitor(current ? arg : a[1]);
        if (!to) return "Monitor not found";
        const int id = current ? mon->activeWorkspace : resolveWorkspace(a[0], *mon);
        const auto known = workspaces();
        if (!id || std::ranges::none_of(known, [&](auto& w) { return w.id == id; })) return "Workspace not found";
        moveWorkspaceToMonitor(id, *to);
        return "ok";
    }
    if (name == "swapactiveworkspaces") {
        Monitor *a = selectMonitor(words[0]), *b = words.size() > 1 ? selectMonitor(words[1]) : nullptr;
        if (!a || !b) return "No such monitor found";
        if (a != b) swapActiveWorkspaces(*a, *b);
        return "ok";
    }

    // ---- floating, fullscreen, pinned
    if (name == "togglefloating" || name == "setfloating" || name == "settiled") {
        Window* w = pick(arg);
        if (!w) return noWindow;
        setFloating(*w, name == "togglefloating" ? !w->floating : name == "setfloating");
        return "ok";
    }
    if (name == "mouse") { // from a mouse bind: hl.dsp.window.drag() / resize(), bindm = ..., movewindow / resizewindow
        beginDrag(arg.starts_with("resizewindow"));
        return "ok";
    }
    if (name == "fullscreen") { // 0 fullscreen, 1 maximized [toggle|set|unset]
        if (!f) return noWindow;
        const int  mode = words[0] == "1" ? 1 : 2;
        const bool want = toggled(words.size() > 1 ? words[1] : "toggle", f->fullscreen == mode);
        setFullscreen(*f, want ? mode : 0, want ? mode : 0);
        return "ok";
    }
    if (name == "fullscreenstate") { // INTERNAL CLIENT [toggle|set]; -1 leaves that one alone
        if (!f) return noWindow;
        const int in = isInt(words[0]) ? std::clamp(std::atoi(words[0].c_str()), -1, 3) : -1, cl = words.size() > 1 && isInt(words[1]) ? std::clamp(std::atoi(words[1].c_str()), -1, 3) : -1;
        int wantIn = in < 0 ? f->fullscreen : in == 3 ? 2 : in, wantCl = cl < 0 ? f->fullscreenClient : cl;
        if ((words.size() < 3 || words[2] == "toggle") && (in >= 0 || cl >= 0) && wantIn == f->fullscreen && wantCl == f->fullscreenClient) {
            if (in >= 0) wantIn = 0;
            if (cl >= 0) wantCl = 0;
        }
        if (words.size() > 2 && words[2] == "unset") {
            if (wantIn != f->fullscreen || wantCl != f->fullscreenClient) return "ok"; // it isn't like that
            wantIn = wantCl = 0;
        }
        setFullscreen(*f, wantIn, wantCl);
        return "ok";
    }
    if (name == "pin") {
        Window* w = pick(arg == "active" || isAction(arg) ? "" : arg);
        if (!w) return noWindow;
        if (!w->floating || w->fullscreen) return "Window does not qualify to be pinned";
        if (isAction(arg) && toggled(arg, w->pinned) == w->pinned) return "ok";
        w->pinned    = !w->pinned;
        w->workspace = monitorFor(w->workspace).activeWorkspace;
        emit("pin", std::format("{},{}", hexAddr(w->id), w->pinned ? 1 : 0));
        return "ok";
    }
    if (name == "pseudo") {
        Window* w = pick(isAction(arg) ? "" : arg);
        if (!w) return noWindow;
        w->pseudo = toggled(isAction(arg) ? arg : "toggle", w->pseudo);
        arrange(w->workspace);
        return "ok";
    }
    if (name == "cleartags") {
        if (!f) return noWindow;
        f->tags.clear();
        applyDynamicRules(*f);
        arrange(f->workspace);
        return "ok";
    }
    if (name == "tagwindow") { // [+|-]TAG [WINDOW]
        Window* w = words.size() > 1 ? selectWindow(words[1]) : f;
        if (!w) return noWindow;
        applyTag(*w, words[0]);
        return "ok";
    }

    // ---- focus
    if (name == "movefocus") {
        const char d = dirOf(arg);
        if (!d) return std::format("Cannot move focus in direction {}, unsupported direction. Supported: l,r,u/t,d/b", arg);
        Window* from = f && shows(*f) ? f : nullptr;
        if (!from) {
            if (Monitor* m = monitorInDirection(*mon, d)) focusMonitor(*m);
            else if (Window* w = lastFocusedOn(mon->activeSpecial ? mon->activeSpecial : mon->activeWorkspace)) focus(w, true);
            return "ok";
        }
        Window* to = from->fullscreen && m_cfg.getInt("binds:movefocus_cycles_fullscreen") ? cycle(*from, d == 'l' || d == 'u', std::nullopt, false, false) : neighbour(*from, d);
        if (from->group && (d == 'l' || d == 'r') && m_cfg.getInt("binds:movefocus_cycles_groupfirst")) {
            const auto tabs = groupOf(*from);
            if (from->id != (d == 'l' ? tabs.front() : tabs.back()) || (!to && m_monitors.size() == 1)) return groupDispatch("changegroupactive", d == 'l' ? "b" : "f", from);
        }
        if (to == from) to = nullptr;
        if (to) {
            const int mode = from->fullscreen && to->workspace == from->workspace && !to->floating && m_cfg.getInt("binds:movefocus_cycles_fullscreen") ? from->fullscreen : 0;
            if (mode) { from->fullscreen = 0; to->fullscreen = mode; arrange(to->workspace); }
            focus(to, true);
            return "ok";
        }
        Monitor& m = monitorFor(from->workspace);
        if (Monitor* next = monitorInDirection(m, d)) { focusMonitor(*next); return "ok"; }
        if (m_cfg.getInt("general:no_focus_fallback")) return std::format("Nothing to focus to in direction {}", d);
        // nothing that way: come back in from the other side
        Box a = m.usable;
        const Box t = tileOf(*from);
        if (!from->floating) // the scrolling layout reaches past the screen
            for (auto* o : tiledOn(from->workspace)) {
                const Box b = tileOf(*o);
                const double r = std::max(a.right(), b.right()), d2 = std::max(a.bottom(), b.bottom());
                a.x = std::min(a.x, b.x); a.y = std::min(a.y, b.y); a.w = r - a.x; a.h = d2 - a.y;
            }
        const bool side = d == 'l' || d == 'r';
        if (side ? t.x <= a.x + 2 && t.right() >= a.right() - 2 : t.y <= a.y + 2 && t.bottom() >= a.bottom() - 2) return "move does not make sense, would return back";
        const Box edge = d == 'l' ? Box{a.right(), t.y, 1, t.h} : d == 'r' ? Box{a.x - 1, t.y, 1, t.h} : d == 'u' ? Box{t.x, a.bottom(), t.w, 1} : Box{t.x, a.y - 1, t.w, 1};
        if (Window* w = inDirection(edge, from->workspace, m.id, d, from->id, from->floating)) focus(w, true);
        return "ok";
    }
    if (name == "focuswindow" || name == "focuswindowbyclass") {
        Window* w = selectWindow(arg);
        if (!w) return "No such window found";
        showWorkspaceOf(*w);
        focus(w, true);
        return "ok";
    }
    if (name == "cyclenext") { // any of: prev next tiled floating visible hist
        if (!f) { if (Window* w = lastFocusedOn(mon->activeWorkspace)) focus(w, true); return "ok"; }
        std::string flat = arg;
        std::ranges::replace(flat, ',', ' ');
        bool prev = false, next = false, vis = false, hist = false;
        std::optional<bool> fl;
        for (auto& a : splitArgs(flat, ' ')) {
            prev |= a == "prev" || a == "p" || a == "last" || a == "l";
            next |= a == "next" || a == "n";
            vis  |= a == "visible" || a == "v";
            hist |= a == "hist" || a == "h";
            if (a == "tiled" || a == "tile") fl = false;
            if (a == "floating" || a == "float") fl = true;
        }
        if (fl == std::optional<bool>(false) && !f->floating && layoutFor(f->workspace)->cycles()) return dispatch("layoutmsg", prev ? "cycleprev" : "cyclenext");
        Window* w = cycle(*f, hist ? !next : prev, fl, vis, hist);
        if (w && w != f) focus(w, true, hist);
        return "ok";
    }
    if (name == "focuscurrentorlast" || name == "focusurgentorlast") {
        Window* best = name == "focusurgentorlast" ? window(m_urgent) : nullptr;
        if (!best) for (auto& [i, w] : m_windows) if (&w != f && w.focusSerial && (!best || w.focusSerial > best->focusSerial)) best = &w;
        if (!best) return "Window not found";
        m_urgent = 0;
        showWorkspaceOf(*best);
        focus(best, true);
        return "ok";
    }
    if (name == "focusmonitor") {
        Monitor* m = selectMonitor(arg);
        if (!m) return "Monitor not found";
        focusMonitor(*m);
        return "ok";
    }

    // ---- moving
    if (name == "movewindow") {
        std::string a = arg;
        const bool silent = a.ends_with(" silent");
        if (silent) a = trim(a.substr(0, a.size() - 7));
        if (!f) return "Window to move not found";
        if (a.starts_with("mon:")) {
            Monitor* m = selectMonitor(a.substr(4));
            if (!m) return std::format("Monitor {} not found", a.substr(4));
            moveToWorkspace(*f, m->activeWorkspace, !silent);
            return "ok";
        }
        const char d = dirOf(a);
        if (!d) return std::format("Cannot move window in direction {}, unsupported direction. Supported: l,r,u/t,d/b", a);
        if (f->fullscreen) return "Can't move fullscreen window";
        moveInDirection(*f, d, silent);
        return "ok";
    }
    if (name == "swapwindow") { // a direction or a window
        if (!f) return noWindow;
        const char d = arg.find(':') == std::string::npos && arg.size() <= 5 ? dirOf(arg) : 0;
        Window* o = d ? neighbour(*f, d) : selectWindow(arg.starts_with("window:") ? arg.substr(7) : arg);
        if (!o || o == f || o->floating || f->floating) return d ? "ok" : "Window not found";
        swapWindows(*f, *o);
        focus(f, true);
        return "ok";
    }
    if (name == "swapnext") {
        if (!f || f->floating) return "ok";
        const bool prev = arg == "last" || arg == "l" || arg == "prev" || arg == "p";
        Window* last = window(m_lastSwapped);
        Window* to   = cycle(last && last->workspace == f->workspace && !last->floating ? *last : *f, prev, false, false, false);
        if (to == f) to = cycle(*f, prev, false, false, false);
        if (!to || to == f) return "ok";
        m_lastSwapped = to->id;
        swapWindows(*f, *to);
        focus(f);
        return "ok";
    }
    if (name == "resizeactive" || name == "resizewindowpixel" || name == "moveactive" || name == "movewindowpixel") {
        const auto [how, w] = name.ends_with("pixel") ? withWindow(arg) : std::pair{arg, f};
        if (!w) return noWindow;
        if (w->fullscreen) return "Window is fullscreen";
        const auto a = splitArgs(how, ' ');
        const bool exact = a[0] == "exact", move = name.starts_with("move");
        if (a.size() < (exact ? 3u : 2u)) return std::format("{} needs X Y", name);
        const Box& cur = w->floating ? w->floatBox : w->target;
        const std::string &x = a[exact ? 1 : 0], &y = a[exact ? 2 : 1];
        const double refW = exact ? mon->full.w : cur.w, refH = exact ? mon->full.h : cur.h;
        if (move) {
            if (!w->floating) return "ok";
            // "exact" positions count from the corner of the monitor the way configs mean them
            w->floatBox.x = exact ? (x.ends_with("%") ? mon->full.x : 0) + parseLen(x, refW) : cur.x + parseLen(x, mon->full.w);
            w->floatBox.y = exact ? (y.ends_with("%") ? mon->full.y : 0) + parseLen(y, refH) : cur.y + parseLen(y, mon->full.h);
        } else {
            const double dx = parseLen(x, refW) - (exact ? cur.w : 0), dy = parseLen(y, refH) - (exact ? cur.h : 0);
            if (cur.w + dx < 1 || cur.h + dy < 1) return "Invalid size provided";
            if (w->floating) { w->floatBox.w += dx; w->floatBox.h += dy; }
            else layoutFor(w->workspace)->resizeActive(*this, *w, dx, dy);
        }
        arrange(w->workspace);
        return "ok";
    }
    if (name == "centerwindow") { // 1: within the space bar and Dock leave
        if (!f || !f->floating || f->fullscreen) return "No floating window found";
        const Monitor& m = monitorFor(f->workspace);
        const Box& a = arg == "1" ? m.usable : m.full;
        f->floatBox.x = std::round(a.cx() - f->floatBox.w / 2);
        f->floatBox.y = std::max(m.usable.y, std::round(a.cy() - f->floatBox.h / 2));
        arrange(f->workspace);
        return "ok";
    }
    if (name == "bringactivetotop" || name == "alterzorder") {
        const auto [how, w] = name == "alterzorder" ? withWindow(arg) : std::pair{std::string("top"), f};
        if (!w) return noWindow;
        if (how == "top") { w->zSerial = ++m_focusSerial; m_backend.raiseWindow(w->id); return "ok"; }
        if (how != "bottom") return "alterzorder: bad position";
        w->zSerial = 0; // macOS can only raise, so everything else goes up
        std::vector<Window*> rest;
        for (auto& [id, o] : m_windows) if (&o != w && shows(o) && o.monitor == w->monitor && o.floating >= w->floating) rest.push_back(&o);
        std::ranges::sort(rest, {}, [](Window* o) { return std::pair(o->floating, o->focusSerial); });
        for (auto* o : rest) m_backend.raiseWindow(o->id);
        return "ok";
    }

    // ---- groups
    if (name == "lockgroups") { m_groupsLocked = toggled(arg, m_groupsLocked); emit("lockgroups", m_groupsLocked ? "1" : "0"); return "ok"; }
    if (name == "setignoregrouplock") { m_cfg.keyword("binds:ignore_group_lock", toggled(arg, m_cfg.getInt("binds:ignore_group_lock")) ? "1" : "0"); return "ok"; }
    if (name == "lockactivegroup" || name == "denywindowfromgroup") {
        auto it = f ? m_groups.find(f->group) : m_groups.end();
        if (it == m_groups.end()) return "No group";
        bool& flag = name == "lockactivegroup" ? it->second.locked : it->second.denied;
        flag = toggled(arg, flag);
        return "ok";
    }
    if (name == "togglegroup" || name == "changegroupactive" || name == "movegroupwindow" || name == "moveintogroup" || name == "moveintoorcreategroup" || name == "moveoutofgroup")
        return groupDispatch(name, name == "togglegroup" ? "" : arg, name == "togglegroup" || (name == "moveoutofgroup" && arg.size() > 1 && arg != "active") ? pick(arg) : f);
    if (name == "movewindoworgroup") { // into a group that way, out of its own, or just over
        const char d = dirOf(arg);
        if (!d) return "movewindoworgroup needs a direction";
        if (!f) return noWindow;
        if (f->fullscreen) return "ok";
        const bool ignore = m_cfg.getInt("binds:ignore_group_lock");
        Window*    n      = neighbour(*f, d);
        auto       lockedIn = [&](const Window& w) { return w.group && (m_groups[w.group].locked || m_groups[w.group].denied); };
        if (!ignore && m_groupsLocked) return dispatch("movewindow", arg);
        if (n && n->group && !n->floating && !f->floating) return !ignore && (m_groups[n->group].locked || lockedIn(*f)) ? dispatch("movewindow", arg) : dispatch("moveintogroup", arg);
        if (f->group && (ignore || !m_groups[f->group].locked) && m_groups[f->group].members.size() > 1) return groupDispatch("moveoutofgroup", arg.substr(0, 1), f);
        return dispatch("movewindow", arg);
    }

    // ---- the layout's own
    if (name == "togglesplit") return f ? (layoutFor(f->workspace)->toggleSplit(*this, *f), arrange(f->workspace), "ok") : noWindow;
    if (name == "swapsplit") return f ? (layoutFor(f->workspace)->swapSplit(*this, *f), arrange(f->workspace), "ok") : noWindow;
    if (name == "layoutmsg" || name == "splitratio") {
        const int ws = f && !f->floating ? f->workspace : mon->activeSpecial ? mon->activeSpecial : mon->activeWorkspace;
        auto r = layoutFor(ws)->message(*this, f, name == "splitratio" ? "splitratio " + arg : arg);
        arrange(ws);
        return r;
    }

    // ---- the cursor
    if (name == "movecursor") {
        if (words.size() < 2 || !isInt(words[0]) || !isInt(words[1])) return "movecursor needs X Y";
        m_backend.warpCursor(std::atoi(words[0].c_str()), std::atoi(words[1].c_str()));
        return "ok";
    }
    if (name == "movecursortocorner") { // 0 bottom left, then counterclockwise
        if (!f) return noWindow;
        if (!isInt(arg) || std::atoi(arg.c_str()) < 0 || std::atoi(arg.c_str()) > 3) return "moveCursorToCorner, corner not 0 - 3.";
        const int  c = std::atoi(arg.c_str());
        const Box& t = f->target;
        m_backend.warpCursor(c == 1 || c == 2 ? t.right() - 1 : t.x, c <= 1 ? t.bottom() - 1 : t.y);
        return "ok";
    }

    // ---- keys for other apps
    if (name == "pass") {
        if (arg.empty()) return "ok"; // hl.dsp.no_op()
        Window* w = selectWindow(arg);
        if (!w) return "pass: window not found";
        if (m_event.key.empty()) return "pass only works from a bind";
        m_backend.sendKey(m_event.mods, m_event.key, w->id, m_event.state);
        return "ok";
    }
    if (name == "sendshortcut" || name == "sendkeystate") { // MODS, KEY[, STATE][, WINDOW]
        const bool withState = name == "sendkeystate";
        const auto a = splitArgs(arg, ',', withState ? 4 : 3);
        if (a.size() < (withState ? 3u : 2u) || a[1].empty()) return name + ": invalid args";
        const std::string sel = a.size() > (withState ? 3u : 2u) ? a.back() : "";
        Window* w = sel.empty() ? nullptr : selectWindow(sel);
        if (!sel.empty() && !w) return name + ": window not found";
        const int state = withState ? (a[2] == "up" ? 0 : 1) : m_event.key.empty() ? 2 : m_event.state; // from a bind it is held as long as the bind's key
        m_backend.sendKey(parseMods(a[0]), normalizeKey(a[1]), w ? w->id : 0, state);
        return "ok";
    }
    if (name == "setprop") { // WINDOW PROP VALUE [lock]
        const auto a = splitArgs(arg, ' ', 3);
        Window* w = a.size() < 3 ? nullptr : m_actOn ? f : selectWindow(a[0]);
        if (!w) return a.size() < 3 ? "setprop needs WINDOW PROP VALUE" : noWindow;
        return setProp(*w, a[1], a[2].ends_with(" lock") ? trim(a[2].substr(0, a[2].size() - 5)) : a[2]);
    }
    return std::format("Invalid dispatcher {}", name);
}

// Same workspace or not, group or not: they trade places.
void WindowManager::swapWindows(Window& a, Window& b) {
    if (a.workspace == b.workspace) { layoutFor(a.workspace)->swap(*this, a, b); arrange(a.workspace); return; }
    const int wa = a.workspace, wb = b.workspace;
    const WindowID ia = a.id, ib = b.id, tmp = ~(WindowID)0;
    for (auto [from, to] : {std::pair{ia, tmp}, {ib, ia}, {tmp, ib}}) for (auto* l : allLayouts()) l->rename(from, to);
    auto put = [&](Window& w, int ws) {
        w.workspace = ws; w.monitor = monitorFor(ws).id;
        for (auto* o : fellows(w)) { o->workspace = ws; o->monitor = w.monitor; }
        emit("movewindow", std::format("{},{}", hexAddr(w.id), workspaceName(ws)));
        emit("movewindowv2", std::format("{},{},{}", hexAddr(w.id), ws, workspaceName(ws)));
        if (!visible(w)) m_backend.hideWindow(w.id, monitorFor(ws));
    };
    put(a, wb);
    put(b, wa);
    arrange(wa);
    arrange(wb);
}

} // namespace hm
