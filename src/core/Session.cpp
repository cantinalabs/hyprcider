// writes down where every window is and finds it again after a restart
#include "Log.hpp"
#include "WindowManager.hpp"
#include <algorithm>
#include <sstream>

namespace hm {

struct WindowManager::Session {
    struct Win { WindowID id = 0; pid_t pid = 0; int workspace = 0; std::string flags; int fullscreen = 0; Box box; uint64_t title = 0, serial = 0; std::string bundle; bool used = false; };
    struct Place { int id = 0; bool shown = false; std::string name, home, layout, state; };
    struct Stack { WindowID front = 0; std::string flags; std::vector<WindowID> members; };
    std::vector<Win>             windows;
    std::vector<Place>           places;
    std::vector<Stack>           stacks;
    std::map<WindowID, WindowID> now; // old id to todays
    bool                         sameLogin = false;
    std::chrono::steady_clock::time_point until;
};

// titles can be private so only a hash is written
static uint64_t hashOf(const std::string& s) {
    uint64_t h = 1469598103934665603ull;
    for (unsigned char c : s) { h ^= c; h *= 1099511628211ull; }
    return h;
}
static std::string oneLine(std::string s) { for (char& c : s) if ((unsigned char)c < 0x20) c = ' '; return s; }

static std::string homeOf(const Monitor& m) { return oneLine(m.description.empty() ? m.name : m.description + " " + m.name); }

std::string WindowManager::session() {
    std::string out = "hyprcider-session 1\n";
    std::set<int> used;
    for (auto& [id, w] : m_windows) {
        used.insert(w.workspace);
        const Box b = w.hasFloatBox ? w.floatBox : Box{};
        out += std::format("window {} {} {} {}{}{} {} {:.0f} {:.0f} {:.0f} {:.0f} {} {}\t{}\n", id, w.pid, w.workspace, (int)w.floating, (int)w.pseudo, (int)w.pinned, w.fullscreen,
                           b.x, b.y, b.w, b.h, hashOf(w.title), w.focusSerial, oneLine(w.bundleID));
    }
    auto shown = [&](int ws) {
        return std::ranges::any_of(m_monitors, [&](auto& m) { return m.activeWorkspace == ws; }) || (laidOut(ws) && !isSpecialId(ws));
    };
    for (auto& m : m_monitors) used.insert(m.activeWorkspace);
    for (int ws : used) {
        Layout* l = layoutFor(ws);
        out += std::format("workspace {} {}\t{}\t{}\t{}\t{}\n", ws, (int)shown(ws), oneLine(workspaceName(ws)), homeOf(monitorFor(ws)), l->name(), l->write(l->keep(ws)));
    }
    for (auto& [id, g] : m_groups) {
        out += std::format("stack {} {}{}{}", g.front, (int)g.keep, (int)g.locked, (int)g.denied);
        for (WindowID m : g.members) out += std::format(" {}", m);
        out += "\n";
    }
    return out;
}

void WindowManager::remember(const std::string& text, bool sameLogin) {
    std::istringstream in(text);
    std::string line;
    if (!std::getline(in, line) || line != "hyprcider-session 1") return;
    auto s = std::make_shared<Session>();
    while (std::getline(in, line)) {
        const auto parts = [&] { // tabs only since names can have spaces
            std::vector<std::string> p{""};
            for (char c : line) { if (c == '\t') p.push_back(""); else p.back() += c; }
            return p;
        }();
        std::istringstream f(parts[0]);
        std::string kind;
        f >> kind;
        if (kind == "window" && parts.size() == 2) {
            Session::Win w;
            if (f >> w.id >> w.pid >> w.workspace >> w.flags >> w.fullscreen >> w.box.x >> w.box.y >> w.box.w >> w.box.h >> w.title >> w.serial && w.id && w.workspace && w.flags.size() == 3) {
                w.bundle = parts[1];
                s->windows.push_back(std::move(w));
            }
        } else if (kind == "workspace" && parts.size() == 5) {
            Session::Place p;
            if (f >> p.id >> p.shown && p.id) { p.name = parts[1]; p.home = parts[2]; p.layout = parts[3]; p.state = parts[4]; s->places.push_back(std::move(p)); }
        } else if (kind == "stack") {
            Session::Stack g;
            f >> g.front >> g.flags;
            for (WindowID id; f >> id;) g.members.push_back(id);
            if (g.flags.size() == 3 && !g.members.empty()) s->stacks.push_back(std::move(g));
        }
    }
    if (s->windows.empty()) return;
    s->sameLogin   = sameLogin;
    s->until       = std::chrono::steady_clock::now() + std::chrono::seconds(sameLogin ? 10 : 180); // apps open slowly after a login
    m_session      = std::move(s);
    m_sessionBegun = false;
}

bool WindowManager::stillReturning() {
    if (m_session && std::chrono::steady_clock::now() > m_session->until) m_session.reset();
    return m_session && !m_session->sameLogin && std::ranges::any_of(m_session->windows, [](auto& w) { return !w.used; });
}

// which of the old windows it is
std::optional<size_t> WindowManager::returning(const Window& w) {
    if (!m_session) return std::nullopt;
    if (std::chrono::steady_clock::now() > m_session->until) { m_session.reset(); return std::nullopt; }
    auto& all = m_session->windows;
    auto find = [&](auto same) -> std::optional<size_t> {
        for (size_t i = 0; i < all.size(); ++i) if (!all[i].used && all[i].bundle == w.bundleID && same(all[i])) { all[i].used = true; m_session->now[all[i].id] = w.id; return i; }
        return std::nullopt;
    };
    if (m_session->sameLogin) return find([&](auto& o) { return o.id == w.id && o.pid == w.pid; });
    if (w.bundleID.empty()) return std::nullopt;
    if (auto i = find([&](auto& o) { return o.title == hashOf(w.title); })) return i;
    return find([](auto&) { return true; });
}

// puts them back where they were
void WindowManager::takeBack(const std::vector<size_t>& which, bool start) {
    const auto s = m_session;
    std::map<int, int> today; // named ones get new numbers
    for (auto& p : s->places) {
        int id = p.id;
        if (isSpecialId(id)) id = specialIdFor(p.name.starts_with("special:") ? p.name.substr(8) : "special");
        else if (id < 0) id = namedWorkspace(p.name);
        else if (p.name != std::to_string(id)) m_names.try_emplace(id, p.name);
        today[p.id] = id;
        if (start)
            for (auto& m : m_monitors) if (homeOf(m) == p.home && !isForeign(id, m)) m_workspaceMonitor[id] = m.id;
    }
    auto showing = [&](uint64_t d) { return !d || std::ranges::any_of(m_monitors, [&](auto& m) { return m.desktop == d; }); };

    // take them out first so the numbers are free
    struct Coming { Window* w; const Session::Win* old; int was; uint64_t desktop; };
    std::vector<Coming> coming;
    for (size_t i : which) {
        Window* w = window(s->now.at(s->windows[i].id));
        if (!w) continue;
        coming.push_back({w, &s->windows[i], w->workspace, desktopOf(w->workspace)});
        detach(*w);
    }
    for (auto& c : coming) c.w->workspace = 0;
    auto empty = [&](int ws) { return std::ranges::none_of(m_windows, [&](auto& p) { return p.second.workspace == ws; }); };
    std::set<int> touched;
    for (auto& [w, old, was, desktop] : coming) {
        auto it = today.find(old->workspace);
        int  ws = it == today.end() ? old->workspace : it->second;
        // windows cant leave their desktop
        const uint64_t there = empty(ws) ? 0 : desktopOf(ws);
        if (there && there != desktop && !(showing(there) && showing(desktop))) ws = empty(was) || desktopOf(was) == desktop ? was : workspaceForDesktop(w->monitor, desktop);
        if (!showing(desktop)) { m_desktopOf[ws] = desktop; m_workspaceMonitor[ws] = w->monitor; }
        else if (const auto d = monitorFor(ws).desktop) m_desktopOf[ws] = d;
        w->workspace  = ws;
        w->monitor    = monitorFor(ws).id;
        w->floating   = old->flags[0] == '1';
        w->pseudo     = old->flags[1] == '1';
        w->pinned     = old->flags[2] == '1' && w->floating;
        w->fullscreen = w->fullscreenClient = std::clamp(old->fullscreen, 0, 2);
        if (!old->box.empty()) { w->floatBox = old->box; w->hasFloatBox = true; }
        w->focusSerial = old->serial;
        m_focusSerial  = std::max(m_focusSerial, old->serial);
        touched.insert(ws);
    }

    // show what was showing
    if (start) {
        for (auto& p : s->places) {
            const int ws = today[p.id];
            if (!p.shown || isSpecialId(ws)) continue;
            const uint64_t d = empty(ws) ? 0 : desktopOf(ws);
            Monitor& m = monitorFor(ws);
            if (d && !showing(d)) { m_shownOn[{m.id, d}].first = ws; continue; }
            if (homeOf(m) != p.home || (d && d != m.desktop) || m.activeWorkspace == ws) continue;
            if (std::ranges::any_of(m_monitors, [&](auto& o) { return o.id != m.id && o.activeWorkspace == ws; })) continue;
            // windows opened in the meantime stay in view
            const int old = m.activeWorkspace;
            for (auto& [id, w] : m_windows) {
                if (w.workspace != old || std::ranges::any_of(coming, [&](auto& c) { return c.w == &w; })) continue;
                detach(w);
                w.workspace = ws;
                if (!w.floating) layoutFor(ws)->add(*this, w, nullptr);
            }
            m.activeWorkspace = ws;
            if (m.desktop) m_desktopOf[ws] = m.desktop;
            touched.insert(ws);
        }
        for (auto& [where, what] : m_shownOn) { // no desktop may show an empty one
            if (showing(where.second) || !empty(what.first)) continue;
            for (auto& [id, w] : m_windows) if (desktopOf(w.workspace) == where.second && !isSpecialId(w.workspace)) { what.first = w.workspace; break; }
        }
    }

    // stacks
    for (auto& g : s->stacks) {
        std::vector<Window*> in;
        for (WindowID m : g.members) if (auto it = s->now.find(m); it != s->now.end()) if (Window* w = window(it->second)) in.push_back(w);
        if (in.empty() || (in.size() == 1 && g.flags[0] != '1') || std::ranges::none_of(in, [&](Window* w) { return touched.contains(w->workspace); })) continue;
        if (std::ranges::any_of(in, [&](Window* w) { return w->workspace != in[0]->workspace; })) continue;
        const auto it    = s->now.find(g.front);
        Window*    front = it == s->now.end() ? nullptr : window(it->second);
        if (!front) front = in[0];
        for (auto* w : in) detach(*w);
        const int id = ++m_groupSerial;
        Group&    n  = m_groups[id] = {.members = {}, .front = front->id, .keep = g.flags[0] == '1', .locked = g.flags[1] == '1', .denied = g.flags[2] == '1'};
        for (auto* w : in) { n.members.push_back(w->id); w->group = id; w->behind = w != front; w->floating = front->floating; }
    }

    // then the splits
    for (int ws : touched) {
        Layout* l = layoutFor(ws);
        m_gapsFor = ws;
        const auto order = l->order(ws);
        Window*    last  = nullptr;
        for (auto* w : tiledOn(ws)) {
            if (std::ranges::find(order, w->id) == order.end()) { l->arrange(*this, ws, layoutArea(ws)); l->add(*this, *w, last); }
            last = w;
        }
        const auto p = std::ranges::find_if(s->places, [&](auto& x) { return today[x.id] == ws; });
        if (p == s->places.end() || p->layout != l->name()) continue;
        const std::any state = l->read(p->state);
        if (!state.has_value()) { log(LogLevel::Warn, "cant read how workspace {} was arranged", ws); continue; }
        Kept kept{state, {}};
        for (auto& w : s->windows) kept.now[w.id] = 0; // an old number can belong to another window now
        for (auto& [old, id] : s->now) kept.now[old] = id;
        for (auto& g : s->stacks) { // another tab may be in front today
            const Window* one = nullptr;
            for (WindowID m : g.members) if (auto it = s->now.find(m); it != s->now.end() && !one) one = window(it->second);
            if (one && one->group) kept.now[g.front] = m_groups[one->group].front;
        }
        putBack(ws, *l, kept);
    }
    for (auto& c : coming) if (c.was != c.w->workspace && laidOut(c.was)) arrange(c.was, false);
    if (!coming.empty()) log(LogLevel::Info, "{} windows are back where they were", coming.size());
}

} // namespace hm
