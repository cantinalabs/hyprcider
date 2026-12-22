// Hyprland's window groups: several windows share one tile and are switched like tabs. The layout only
// knows the window in front; the others lie behind it in exactly the same place, so switching is
// nothing more than raising one. The tab bar takes a strip off the top of the tile.
#include "WindowManager.hpp"
#include <algorithm>
#include <cmath>
#include <format>
#include <ranges>

namespace hm {

double WindowManager::barHeight() const {
    // Hyprland's default of 14 has no room for a Mac's text and icons
    return m_cfg.getInt("group:groupbar:enabled") ? std::max<double>(26, (double)m_cfg.getInt("group:groupbar:height")) : 0;
}

std::vector<WindowID> WindowManager::groupOf(const Window& w) const {
    auto it = m_groups.find(w.group);
    return w.group && it != m_groups.end() ? it->second.members : std::vector<WindowID>{};
}

std::vector<Window*> WindowManager::fellows(const Window& w) {
    std::vector<Window*> out;
    for (WindowID id : groupOf(w)) if (id != w.id) if (auto* o = window(id)) out.push_back(o);
    return out;
}

std::pair<double, double> WindowManager::leastSize(const Window& w) { // the tile has to suit every window in it
    double mw = w.minW, mh = w.minH;
    for (auto* o : fellows(w)) { mw = std::max(mw, o->minW); mh = std::max(mh, o->minH); }
    return {mw, mh};
}

void WindowManager::setFront(Window& w) {
    auto it = m_groups.find(w.group);
    if (!w.group || it == m_groups.end() || it->second.front == w.id) return;
    if (Window* old = window(it->second.front)) {
        for (auto* l : allLayouts()) l->rename(old->id, w.id);
        w.target = old->target; w.floating = old->floating; w.floatBox = old->floatBox; w.hasFloatBox = old->hasFloatBox;
        w.pseudo = old->pseudo; w.pinned = old->pinned; w.workspace = old->workspace; w.monitor = old->monitor;
        w.fullscreen = old->fullscreen;
        old->fullscreen = 0;
        old->behind = true;
        if (m_drag.id == old->id) m_drag.id = w.id;
    }
    w.behind = false;
    it->second.front = w.id;
}

// Out of its group and out of the layout.
void WindowManager::detach(Window& w) {
    if (!w.group) {
        if (!w.floating) layoutFor(w.workspace)->remove(*this, w);
        return;
    }
    const int id = w.group;
    auto& g = m_groups[id];
    if (g.front == w.id) {
        const size_t i = std::ranges::find(g.members, w.id) - g.members.begin();
        if (Window* next = g.members.size() > 1 ? window(g.members[i + 1 < g.members.size() ? i + 1 : i - 1]) : nullptr) setFront(*next);
        else if (!w.floating) layoutFor(w.workspace)->remove(*this, w);
    }
    std::erase(g.members, w.id);
    w.group  = 0;
    w.behind = false;
    if (g.members.empty()) m_groups.erase(id);
    else if (g.members.size() == 1 && !g.keep) { // one tab is no stack
        if (auto* last = window(g.members[0])) { last->group = 0; last->behind = false; }
        m_groups.erase(id);
    }
}

void WindowManager::makeGroup(Window& w, bool keep) {
    if (w.group) return;
    const int id = ++m_groupSerial;
    m_groups[id] = {.members = {w.id}, .front = w.id, .keep = keep};
    w.group = id;
}

// w isn't in any layout or group yet
void WindowManager::addToGroup(Window& w, Window& onto) {
    makeGroup(onto, false);
    auto& g = m_groups[onto.group];
    w.workspace = onto.workspace;
    w.monitor   = onto.monitor;
    w.group     = onto.group;
    w.behind    = true;
    const auto at = std::ranges::find(g.members, g.front);
    g.members.insert(at == g.members.end() ? at : at + 1, w.id);
    setFront(w);
}

bool WindowManager::takesNew(const Window& front, const Window& w) const {
    if (w.groupRule & (Window::GROUP_BARRED | Window::GROUP_DENY)) return false;
    if (w.groupRule & Window::GROUP_INVADE) return true;
    auto it = m_groups.find(front.group);
    return !m_groupsLocked && it != m_groups.end() && !it->second.locked;
}

void WindowManager::toggleGroup(Window& w) {
    if (!w.group) { makeGroup(w, true); emit("togglegroup", "1," + hexAddr(w.id)); return; }
    const int id = w.group;
    const Group g = m_groups[id];
    m_groups.erase(id);
    Window* front = window(g.front);
    double offset = 0;
    for (WindowID m : g.members) if (auto* o = window(m)) { o->group = 0; o->behind = false; }
    for (WindowID m : g.members) {
        Window* o = window(m);
        if (!o || o == front || !front) continue;
        o->floating = front->floating;
        if (o->floating) { offset += 30; o->floatBox = front->floatBox; o->floatBox.x += offset; o->floatBox.y += offset; o->hasFloatBox = true; }
        else layoutFor(o->workspace)->add(*this, *o, front);
    }
    std::string all;
    for (WindowID m : g.members) all += "," + hexAddr(m);
    emit("togglegroup", "0" + all);
}

std::string WindowManager::groupDispatch(const std::string& name, const std::string& arg, Window* w) {
    if (!w) return "no window";
    if (name == "togglegroup") toggleGroup(*w);
    else if (name == "changegroupactive" || name == "movegroupwindow") {
        if (!w->group) return "ok";
        auto& m = m_groups[w->group].members;
        const long n = (long)m.size(), i = std::ranges::find(m, w->id) - m.begin();
        long to = (i + (arg.starts_with("b") || arg.starts_with("prev") ? n - 1 : 1)) % n;
        if (name == "movegroupwindow") std::swap(m[(size_t)i], m[(size_t)to]);
        else {
            if (!arg.empty() && std::isdigit((unsigned char)arg[0])) to = arg == "0" ? n - 1 : std::clamp(std::atol(arg.c_str()), 1L, n) - 1; // counts from 1; 0 is the last
            if (auto* next = window(m[(size_t)to])) { focus(next); return "ok"; }
        }
    } else if (name == "moveintogroup" || name == "moveintoorcreategroup") {
        Window* n = neighbour(*w, arg.empty() ? 'r' : arg[0]);
        if (!n || n->floating || (name == "moveintogroup" && !n->group)) return "ok";
        auto shut = [&](const Window& o) { return o.group && m_groups[o.group].locked; };
        if (!m_cfg.getInt("binds:ignore_group_lock") && (m_groupsLocked || shut(*n) || shut(*w))) return "Groups locked";
        const int old = w->workspace;
        detach(*w);
        w->floating = false;
        joinGroup(*w, *n);
        if (old != w->workspace) arrange(old);
    } else if (name == "moveoutofgroup") {
        if (!w->group) return "Window not in a group";
        if (m_groupsLocked && !m_cfg.getInt("binds:ignore_group_lock")) return "Groups locked";
        const auto rest = fellows(*w);
        const bool floating = w->floating;
        const char dir = arg.size() == 1 ? dirOf(arg) : 0;
        const Box  tile = tileOf(*w);
        detach(*w);
        emit("moveoutofgroup", hexAddr(w->id));
        if (rest.empty() || floating) { if (floating) { w->floatBox.x += 30; w->floatBox.y += 30; } else layoutFor(w->workspace)->add(*this, *w, nullptr); }
        else if (dir) { // to that side of the others
            const Layout::Cursor c{dir == 'l' ? tile.x + 1 : dir == 'r' ? tile.right() - 1 : tile.cx(), dir == 'u' ? tile.y + 1 : dir == 'd' ? tile.bottom() - 1 : tile.cy(), true};
            layoutFor(w->workspace)->add(*this, *w, nullptr, &c);
        } else layoutFor(w->workspace)->add(*this, *w, rest.front()->behind ? window(m_groups[rest.front()->group].front) : rest.front());
    }
    arrange(w->workspace);
    if (name == "moveoutofgroup" && !m_cfg.getInt("group:focus_removed_window"))
        for (auto* o : m_windows | std::views::values | std::views::transform([](Window& x) { return &x; }))
            if (o->group && !o->behind && o->workspace == w->workspace && o != w) { focus(o); return "ok"; }
    focus(w);
    return "ok";
}

// ------------------------------------------------------------------ the bars
Box WindowManager::barBox(const Window& front) const { return {front.target.x, front.target.y - barHeight(), front.target.w, barHeight() - 4}; }

void WindowManager::updateGroups(const AnimationSpec& spec) {
    std::vector<GroupBar> bars;
    if (barHeight() > 0)
        for (auto& [id, g] : m_groups) {
            const Window* f = window(g.front);
            if (!f || f->fullscreen || !laidOut(f->workspace) || f->target.empty()) continue;
            GroupBar b{.group = id, .box = barBox(*f), .front = g.front, .focused = m_focused == g.front, .outOfSight = !visible(*f)};
            for (WindowID m : g.members) if (auto* w = window(m)) b.tabs.push_back({m, w->pid, w->title.empty() ? w->appName : w->title});
            bars.push_back(std::move(b));
        }
    if (bars.empty() && !m_hadBars) return;
    m_hadBars = !bars.empty();
    m_backend.showGroups(bars, spec);
}

void WindowManager::showTab(WindowID id) { if (auto* w = window(id)) focus(w); }

// ------------------------------------------------------------------ dragging by the title bar
// Dropped on a tile: in the middle it joins it as a tab, near the sides it goes beside it.
WindowManager::Drop WindowManager::dropAt(WindowID id, double x, double y) {
    Window* w = window(id);
    if (!w || !m_cfg.getInt("hyprmac:title_bar_stacking")) return {};
    if (m_groupsLocked && !m_cfg.getInt("binds:ignore_group_lock")) return {};
    for (auto& [i, t] : m_windows) {
        if (t.floating || t.fullscreen || t.behind || !visible(t) || (i == id && !w->group)) continue;
        const double bar  = t.group ? barHeight() : 0;
        const Box    tile = {t.target.x, t.target.y - bar, t.target.w, t.target.h + bar};
        if (x < tile.x || x >= tile.right() || y < tile.y || y >= tile.bottom()) continue;
        const bool own  = i == id || (w->group && t.group == w->group);
        const bool head = y < t.target.y + 36; // its tabs or title bar
        // floating windows pass over others all the time; for them only the title bar counts
        if (w->floating) return head && !own ? Drop{Drop::Stack, i, tile} : Drop{};
        const bool   wide = tile.w >= tile.h;
        const double at   = wide ? (x - tile.x) / tile.w : (y - tile.y) / tile.h;
        if (!head && (at < 0.22 || at > 0.78)) {
            Box half = tile;
            (wide ? half.w : half.h) /= 2;
            if (at > 0.5) (wide ? half.x : half.y) += wide ? half.w : half.h;
            return {Drop::Beside, i, half};
        }
        return own ? Drop{} : Drop{Drop::Stack, i, tile};
    }
    return {};
}

void WindowManager::titleDrop(WindowID id, const Box& now, double x, double y) {
    Window* w = window(id);
    if (!w) return;
    const Drop d   = dropAt(id, x, y);
    const int  old = w->workspace;
    w->frame = now;
    if (d.kind == Drop::Stack) {
        detach(*w);
        w->floating = false;
        joinGroup(*w, *window(d.target));
    } else if (d.kind == Drop::Beside) {
        Window* t = window(d.target);
        const int ws = t->workspace;
        detach(*w);
        w->workspace = ws;
        w->monitor   = monitorFor(ws).id;
        // its place in the layout may just have gone: what is under the cursor counts from the new one
        layoutFor(ws)->arrange(*this, ws, areaFor(monitorFor(ws)));
        const Layout::Cursor c{x, y, true};
        layoutFor(ws)->add(*this, *w, nullptr, &c);
    } else if (w->floating) {
        if (Monitor* m = monitorAt(now.cx(), now.cy()); m && m->id != w->monitor && !w->group) { w->monitor = m->id; w->workspace = m->activeWorkspace; }
        w->floatBox = now; w->hasFloatBox = true;
    } else if (Monitor* m = monitorAt(x, y); m && m->id != w->monitor && tiledOn(m->activeWorkspace).empty()) { // onto an empty screen
        detach(*w);
        w->workspace = m->activeWorkspace;
        w->monitor   = m->id;
        layoutFor(w->workspace)->add(*this, *w, nullptr);
    }
    if (old != w->workspace) {
        settleOnDesktop(w->workspace);
        emit("movewindow", std::format("{},{}", hexAddr(id), workspaceName(w->workspace)));
        emit("movewindowv2", std::format("{},{},{}", hexAddr(id), w->workspace, workspaceName(w->workspace)));
        arrange(old);
    }
    arrange(w->workspace);
    focus(w);
}

// A tab pulled out of its bar.
void WindowManager::tabDrop(WindowID id, double x, double y) {
    Window* w = window(id);
    if (!w || !w->group) return;
    Drop d;
    for (auto& [i, t] : m_windows) {
        const double bar = t.group ? barHeight() : 0;
        if (!t.floating && !t.behind && visible(t) && x >= t.target.x && x < t.target.right() && y >= t.target.y - bar && y < t.target.bottom()) d = {Drop::Stack, i, {}};
    }
    const bool same = d.target && window(d.target)->group == w->group;
    if (same && y < window(d.target)->target.y) return; // let go on the bar again
    if (d.target && !same && y < window(d.target)->target.y + 36) { // onto another stack or title bar
        detach(*w);
        w->floating = false;
        joinGroup(*w, *window(d.target));
        arrange(w->workspace);
        focus(w);
        return;
    }
    groupDispatch("moveoutofgroup", "", w);
}

} // namespace hm
