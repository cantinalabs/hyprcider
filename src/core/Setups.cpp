// what changes when displays come and go
#include "Log.hpp"
#include "WindowManager.hpp"
#include <algorithm>
#include <cctype>
#include <hyprlang.hpp>

namespace hm {

static std::string plain(std::string s) {
    std::ranges::replace(s, ',', ' '); // commas split the line
    std::ranges::transform(s, s.begin(), [](unsigned char c) { return std::tolower(c); });
    std::string out;
    for (auto& p : splitArgs(s, ' ')) if (!p.empty()) out += (out.empty() ? "" : " ") + p;
    return out;
}

static std::vector<std::string> namesIn(const std::string& s) {
    std::vector<std::string> out;
    for (size_t from = 0;;) {
        const size_t to = s.find(" + ", from);
        out.push_back(plain(s.substr(from, to == std::string::npos ? to : to - from)));
        if (to == std::string::npos) return out;
        from = to + 3;
    }
}

std::string setupName(const std::vector<Display>& on) {
    std::vector<std::string> names;
    for (auto& d : on) {
        std::string n = d.description.empty() ? d.name : d.description;
        std::ranges::replace(n, ',', ' ');
        names.push_back(n);
    }
    std::ranges::sort(names);
    std::string out;
    for (auto& n : names) out += (out.empty() ? "" : " + ") + n;
    return out;
}

SetupKind setupKind(const std::string& displays) {
    const std::string s = plain(displays);
    return s == "laptop" ? SetupKind::Laptop : s == "external" ? SetupKind::External : s == "multiple" ? SetupKind::Multiple : SetupKind::Exact;
}

bool setupMatches(const std::string& displays, const std::vector<Display>& on) {
    switch (setupKind(displays)) {
        case SetupKind::Laptop: return on.size() == 1 && on[0].builtin;
        case SetupKind::External: return on.size() == 1 && !on[0].builtin;
        case SetupKind::Multiple: return on.size() > 1;
        case SetupKind::Exact: break;
    }
    auto want = namesIn(displays);
    if (want.size() != on.size()) return false;
    for (auto& d : on) {
        auto it = std::ranges::find_if(want, [&](auto& n) { return n == plain(d.description) || n == plain(d.name); });
        if (it == want.end()) return false;
        want.erase(it);
    }
    return true;
}

// config
std::optional<std::string> Config::addSetup(const std::string& displays, const std::string& option, const std::string& value) {
    const std::string name = currentName(option);
    if (displays.empty() || option.empty()) return "monitorsetup: expected DISPLAYS, OPTION, VALUE";
    if (!m_cfg->getConfigValuePtr(name.c_str())) return std::format("monitorsetup: no option called {}", option);
    m_setups.push_back({displays, name, value});
    return std::nullopt;
}

std::optional<std::string> Config::onSetup(const std::string& v) {
    auto p = splitArgs(v, ',', 3);
    if (p.size() < 3) return "monitorsetup: expected DISPLAYS, OPTION, VALUE";
    return addSetup(p[0], p[1], p[2]);
}

std::map<std::string, std::string> Config::setupFor(const std::vector<Display>& on) const {
    std::map<std::string, std::string> out;
    for (const bool exact : {false, true}) // named displays win
        for (auto& s : m_setups)
            if ((setupKind(s.displays) == SetupKind::Exact) == exact && setupMatches(s.displays, on)) {
                if (s.value.empty()) out.erase(s.option);
                else out[s.option] = s.value;
            }
    return out;
}

void Config::setDisplays(const std::vector<Display>& on) {
    m_displays = on;
    for (auto& [option, value] : m_usual) keyword(option, value);
    m_usual.clear();
    m_inUse = setupFor(on);
    for (auto& [option, value] : m_inUse) {
        const std::string was = text(option);
        if (auto err = keyword(option, value)) m_errors.push_back("monitorsetup: " + *err);
        else m_usual[option] = was;
    }
    if (!m_inUse.empty()) log(LogLevel::Info, "{} options for {}", m_inUse.size(), setupName(on));
}

// displays
static std::vector<Display> displaysOf(const std::vector<Monitor>& mons) {
    std::vector<Display> out;
    for (auto& m : mons) out.push_back({m.name, m.description, m.builtin});
    return out;
}

// the same display can come back under another number
static std::string homeOf(const Monitor& m, const std::vector<Monitor>& all) {
    if (m.description.empty()) return m.name;
    return std::ranges::count(all, m.description, &Monitor::description) > 1 ? m.description + " " + m.name : m.description;
}

void WindowManager::carryOver(std::vector<Monitor>& mons) {
    std::map<int, int> to; // old number to new
    std::set<int>      found;
    auto pair = [&](auto same) {
        for (auto& nm : mons)
            for (auto& old : m_monitors)
                if (!found.contains(nm.id) && !to.contains(old.id) && same(nm, old)) { to[old.id] = nm.id; found.insert(nm.id); }
    };
    pair([](auto& a, auto& b) { return a.name == b.name && a.description == b.description; });
    pair([](auto& a, auto& b) { return !a.description.empty() && a.description == b.description && a.builtin == b.builtin; });
    for (auto& nm : mons) {
        nm.activeWorkspace = 0;
        for (auto& old : m_monitors)
            if (auto it = to.find(old.id); it != to.end() && it->second == nm.id) { nm.activeWorkspace = old.activeWorkspace; nm.activeSpecial = old.activeSpecial; nm.desktop = old.desktop; }
    }
    for (auto& old : m_monitors) {
        if (to.contains(old.id)) continue;
        const std::string home = homeOf(old, m_monitors);
        m_lastShown[home] = old.activeWorkspace;
        for (auto& [ws, on] : m_workspaceMonitor) if (on == old.id) m_homes[ws] = home;
        emit("monitorremoved", old.name);
        emit("monitorremovedv2", std::format("{},{},{}", old.id, old.name, old.description));
    }
    auto renumber = [&](auto& map) {
        std::remove_reference_t<decltype(map)> out;
        for (auto& [id, v] : map) if (auto it = to.find(id); it != to.end()) out.emplace(it->second, v);
        map = std::move(out);
    };
    renumber(m_previousOn);
    renumber(m_wallpaper);
    std::erase_if(m_workspaceMonitor, [&](auto& p) { return !to.contains(p.second); });
    for (auto& [ws, on] : m_workspaceMonitor) on = to[on];
    decltype(m_shownOn) shown;
    for (auto& [where, what] : m_shownOn) shown[{to.contains(where.first) ? to[where.first] : mons.front().id, where.second}] = what;
    m_shownOn = std::move(shown);
    m_focusedMonitor = to.contains(m_focusedMonitor) ? to[m_focusedMonitor] : mons.front().id;
}

// workspaces return to a display that comes back
int WindowManager::welcomeBack(const Monitor& m, const std::set<int>& used) {
    const std::string home = homeOf(m, m_monitors);
    auto free = [&](int ws) {
        const uint64_t d = desktopOf(ws);
        return !used.contains(ws) && !isForeign(ws, m) && (!d || std::ranges::none_of(m_monitors, [&](auto& o) { return o.id != m.id && o.desktop == d; }));
    };
    for (auto it = m_homes.begin(); it != m_homes.end();) {
        if (it->second != home) { ++it; continue; }
        if (free(it->first)) m_workspaceMonitor[it->first] = m.id;
        it = m_homes.erase(it);
    }
    const auto last = m_lastShown.find(home);
    return last != m_lastShown.end() && last->second && free(last->second) ? last->second : 0;
}

void WindowManager::displaysChanged(bool first) {
    const auto     on     = displaysOf(m_monitors);
    const uint64_t serial = ++m_switchSerial;
    m_switching = !first && m_cfg.setupFor(on) != m_cfg.setupInUse();
    if (!m_switching) { m_cfg.setDisplays(on); return; }
    // macos moves windows around for a moment so wait and then move them once
    m_backend.after(300, [this, serial] { if (serial == m_switchSerial) switchSetup(); });
}

void WindowManager::switchSetup() {
    m_switching = false;
    if (m_drag.id) endDrag();
    std::map<int, std::pair<Layout*, std::any>> before;
    for (auto& [ws, l] : m_layoutOf) if (l) before[ws] = {l, l->keep(ws)};
    m_cfg.setDisplays(displaysOf(m_monitors));
    for (auto& [ws, was] : before) {
        Layout* now = layoutFor(ws);
        if (now == was.first) continue;
        m_kept[{ws, was.first}] = {was.second, {}};
        if (auto it = m_kept.find({ws, now}); it != m_kept.end()) { putBack(ws, *now, it->second); m_kept.erase(it); }
        if (Window* w = lastFocusedOn(ws); w && !w->floating) now->focused(*this, *w, Layout::Focus::Hard);
    }
    // start from where macos left them
    for (auto& [id, w] : m_windows) if (visible(w)) if (auto f = m_backend.frameNow(id)) w.frame = *f;
    applyConfig();
    for (auto& [where, what] : std::map(m_shownOn)) if (what.first && elsewhere(what.first)) arrange(what.first, false);
}

// the arrangement a layout had here before with todays windows
void WindowManager::putBack(int ws, Layout& l, const Kept& kept) {
    const auto live = l.order(ws);
    std::set<WindowID> seen;
    WindowID gone = ~(WindowID)0;
    l.putBack(ws, kept.state, [&](WindowID id) {
        if (auto it = kept.now.find(id); it != kept.now.end()) id = it->second;
        return std::ranges::find(live, id) != live.end() && seen.insert(id).second ? id : gone--;
    });
    for (WindowID id : l.order(ws)) if (!seen.contains(id)) { Window w; w.id = id; w.workspace = ws; l.remove(*this, w); }
    Window* last = nullptr;
    m_gapsFor = ws;
    for (WindowID id : live) {
        Window* w = window(id);
        if (!seen.contains(id)) { l.arrange(*this, ws, layoutArea(ws)); l.add(*this, *w, last); }
        last = w;
    }
}

void WindowManager::renamed(WindowID from, WindowID to) {
    for (auto* l : allLayouts()) l->rename(from, to);
    for (auto& [where, k] : m_kept) {
        auto it = std::ranges::find_if(k.now, [&](auto& p) { return p.second == from; });
        if (it != k.now.end()) it->second = to;
        else k.now[from] = to;
    }
}

} // namespace hm
