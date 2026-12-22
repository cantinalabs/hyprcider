// The live side of hyprland.lua: hl.get_*, the objects they give back, hl.on, hl.timer and
// hl.notification. An object only holds an id and looks things up when a field is read, so it
// never goes stale; once the thing is gone its fields are nil, as in Hyprland.
#include "Log.hpp"
#include "Lua.hpp"
#include "WindowManager.hpp"
#include <algorithm>
#include <cmath>
#include <set>

namespace hm {

static const char *WINDOW = "HL.Window", *WORKSPACE = "HL.Workspace", *MONITOR = "HL.Monitor", *GROUP = "HL.Group", *KEYBIND = "HL.Keybind", *TIMER = "HL.Timer",
                  *SUBSCRIPTION = "HL.EventSubscription", *NOTIFICATION = "HL.Notification", *WINDOW_RULE = "HL.WindowRule", *WORKSPACE_RULE = "HL.WorkspaceRule";

struct Obj {
    long long id = 0;
    std::shared_ptr<const Window>  window;    // events about something that went: what it was like
    std::shared_ptr<const Monitor> monitor;
    bool                           gone = false;
};

static int push(lua_State* L, const char* type, long long id, Obj extra = {}) {
    extra.id = id;
    new (lua_newuserdatauv(L, sizeof(Obj), 0)) Obj(std::move(extra));
    luaL_setmetatable(L, type);
    return 1;
}
static Obj& arg(lua_State* L, const char* type, int idx = 1) { return *(Obj*)luaL_checkudata(L, idx, type); }
static int  gc(lua_State* L) { ((Obj*)lua_touserdata(L, 1))->~Obj(); return 0; }

static int put(lua_State* L, bool v) { lua_pushboolean(L, v); return 1; }
static int put(lua_State* L, int v) { lua_pushinteger(L, v); return 1; }
static int put(lua_State* L, double v) { lua_pushnumber(L, v); return 1; }
static int put(lua_State* L, const std::string& v) { lua_pushlstring(L, v.data(), v.size()); return 1; }
static int put(lua_State* L, const char* v) { lua_pushstring(L, v); return 1; }
static int none(lua_State* L) { lua_pushnil(L); return 1; }
static int list(lua_State* L) { lua_newtable(L); return 1; }
static int pair(lua_State* L, const char* a, double x, const char* b, double y) {
    lua_newtable(L);
    lua_pushinteger(L, std::lround(x));
    lua_setfield(L, -2, a);
    lua_pushinteger(L, std::lround(y));
    lua_setfield(L, -2, b);
    return 1;
}
static void append(lua_State* L) { lua_rawseti(L, -2, (lua_Integer)lua_rawlen(L, -2) + 1); } // what is on top, to the table below it

struct LuaApi { // WindowManager's friend
    static WindowManager* wm(lua_State* L) { return self(L)->wm; }

    // ---- windows
    static int window(lua_State* L, const Window* w) { return w ? push(L, WINDOW, (long long)w->id) : none(L); }
    static int focusHistory(const WindowManager& m, const Window& w) {
        return (int)std::ranges::count_if(m.m_windows, [&](auto& o) { return o.second.focusSerial > w.focusSerial; });
    }
    static int windowIndex(lua_State* L) {
        const Obj&        o = arg(L, WINDOW);
        const std::string k = luaL_checkstring(L, 2);
        WindowManager*    m = wm(L);
        const Window*     w = m ? m->window((WindowID)o.id) : nullptr;
        const bool        mapped = w;
        if (!w) w = o.window.get();
        if (!w || !m) return none(L);
        if (k == "address") return put(L, w->address());
        if (k == "stable_id") return put(L, hexAddr(w->id));
        if (k == "mapped") return put(L, mapped);
        if (k == "hidden") return put(L, w->hidden || w->behind);
        if (k == "visible") return put(L, mapped && m->shows(*w) && !w->hidden);
        if (k == "accepts_input") return put(L, mapped && !w->behind && !w->hidden);
        const Box& at = w->floating ? w->floatBox : w->target;
        if (k == "at") return pair(L, "x", (at.empty() ? w->frame : at).x, "y", (at.empty() ? w->frame : at).y);
        if (k == "size") return pair(L, "x", (at.empty() ? w->frame : at).w, "y", (at.empty() ? w->frame : at).h);
        if (k == "workspace") return workspace(L, w->workspace);
        if (k == "monitor") return monitor(L, m->monitorById(w->monitor));
        if (k == "floating") return put(L, w->floating);
        if (k == "class") return put(L, w->cls);
        if (k == "title") return put(L, w->title);
        if (k == "initial_class") return put(L, w->initialClass);
        if (k == "initial_title") return put(L, w->initialTitle);
        if (k == "pid") return put(L, (int)w->pid);
        if (k == "pinned") return put(L, w->pinned);
        if (k == "fullscreen") return put(L, w->fullscreen);
        if (k == "fullscreen_client") return put(L, w->fullscreenClient);
        if (k == "fullscreen_handler") return put(L, "default");
        if (k == "group") return w->group && mapped ? push(L, GROUP, w->group) : none(L);
        if (k == "tags") {
            list(L);
            for (auto& t : w->tags) { put(L, t); append(L); }
            return 1;
        }
        if (k == "focus_history_id") return put(L, focusHistory(*m, *w));
        if (k == "active") return put(L, w->id == m->m_focused);
        if (k == "layout") { list(L); put(L, w->floating ? "floating" : m->layoutFor(w->workspace)->name()); lua_setfield(L, -2, "name"); return 1; }
        if (k == "content_type") return put(L, "none");
        // X11, Wayland and window swallowing don't exist on a Mac
        if (k == "xwayland" || k == "inhibiting_idle" || k == "pin_fullscreened" || k == "allowed_over_fullscreen" || k == "tearing_hint") return put(L, false);
        // ours, for configs shared between a Mac and Linux
        if (k == "bundle_id") return put(L, w->bundleID);
        if (k == "app_name") return put(L, w->appName);
        return none(L);
    }
    static Window* windowArg(lua_State* L, int idx) {
        const auto s = windowSelector(L, idx);
        return s && wm(L) ? wm(L)->selectWindow(*s) : nullptr;
    }

    // ---- workspaces
    static int workspace(lua_State* L, int id) { return id ? push(L, WORKSPACE, id) : none(L); }
    static std::optional<Workspace> find(lua_State* L, int id) {
        if (!wm(L)) return std::nullopt;
        for (auto& w : wm(L)->workspaces()) if (w.id == id) return w;
        return std::nullopt;
    }
    static std::string addressable(const WindowManager& m, int id) { // what a dispatcher finds it by
        return id > 0 ? std::to_string(id) : isSpecialId(id) ? m.workspaceName(id) : "name:" + m.workspaceName(id);
    }
    static int workspaceIndex(lua_State* L) {
        const Obj         o = arg(L, WORKSPACE);
        const std::string k = luaL_checkstring(L, 2);
        WindowManager*    m = wm(L);
        const int         id = (int)o.id;
        if (k == "get_windows") { lua_pushcfunction(L, [](lua_State* L) { return windowsOn(L, (int)arg(L, WORKSPACE).id); }); return 1; }
        if (k == "get_groups") { lua_pushcfunction(L, [](lua_State* L) { return groupsOn(L, (int)arg(L, WORKSPACE).id); }); return 1; }
        const auto ws = find(L, id);
        if (!m || (!ws && !o.gone)) return none(L);
        if (k == "name") return put(L, m->workspaceName(id));
        if (k == "addressable_name") return put(L, addressable(*m, id));
        if (k == "id") return id > 0 ? put(L, id) : none(L);
        if (k == "special") return put(L, isSpecialId(id));
        if (!ws) return none(L);
        Monitor* mon = m->monitorById(ws->monitor);
        const bool active = mon && (mon->activeWorkspace == id || mon->activeSpecial == id);
        if (k == "monitor") return monitor(L, mon);
        if (k == "active" || k == "visible") return put(L, active);
        if (k == "has_urgent") { const Window* u = m->window(m->m_urgent); return put(L, u && u->workspace == id); }
        if (k == "is_persistent") return put(L, m->ruleFor(id).persistent.value_or(false));
        if (k == "tiled_layout") return put(L, m->layoutFor(id)->name());
        if (k == "last_window") return window(L, m->lastFocusedOn(id));
        int n = 0;
        const Window* full = nullptr;
        std::set<int> groups;
        for (auto& [i, w] : m->m_windows) if (w.workspace == id) { ++n; if (w.fullscreen) full = &w; if (w.group) groups.insert(w.group); }
        if (k == "windows") return put(L, n);
        if (k == "is_empty") return put(L, n == 0);
        if (k == "groups") return put(L, (int)groups.size());
        if (k == "has_fullscreen") return put(L, full != nullptr);
        if (k == "fullscreen_mode") return put(L, full ? full->fullscreen : 0);
        if (k == "fullscreen_window") return window(L, full);
        return none(L);
    }
    static int windowsOn(lua_State* L, int ws) {
        list(L);
        if (wm(L)) for (auto& [id, w] : wm(L)->m_windows) if (w.workspace == ws) { window(L, &w); append(L); }
        return 1;
    }
    static int groupsOn(lua_State* L, int ws) {
        std::set<int> seen;
        list(L);
        if (wm(L)) for (auto& [id, w] : wm(L)->m_windows) if (w.workspace == ws && w.group && seen.insert(w.group).second) { push(L, GROUP, w.group); append(L); }
        return 1;
    }
    // One that exists; asking for it doesn't make it.
    static int workspaceArg(lua_State* L, int idx) {
        const auto s = workspaceSelector(L, idx);
        if (!s || !wm(L) || !wm(L)->focusedMonitor()) return 0;
        const std::string name = s->starts_with("name:") ? s->substr(5) : *s == "special" ? "special:special" : *s;
        for (auto& w : wm(L)->workspaces()) if (w.name == name || (w.id > 0 && std::to_string(w.id) == name)) return w.id;
        if (s->starts_with("name:") || s->starts_with("special") || std::ranges::all_of(name, [](unsigned char c) { return std::isdigit(c); })) return 0;
        if (std::isalpha((unsigned char)name[0]) && !name.starts_with("previous") && name.size() > 1 && !std::isdigit((unsigned char)name.back())) return 0;
        const int id = wm(L)->resolveWorkspace(*s, *wm(L)->focusedMonitor());
        return find(L, id) ? id : 0;
    }

    // ---- monitors
    static int monitor(lua_State* L, const Monitor* m) { return m ? push(L, MONITOR, m->id) : none(L); }
    static int monitorIndex(lua_State* L) {
        const Obj         o = arg(L, MONITOR);
        const std::string k = luaL_checkstring(L, 2);
        WindowManager*    m = wm(L);
        if (k == "set_workspace") { lua_pushcfunction(L, setWorkspace); return 1; }
        if (k == "set_special_workspace") { lua_pushcfunction(L, setSpecial); return 1; }
        const Monitor* x = m ? m->monitorById((int)o.id) : nullptr;
        const bool enabled = x;
        if (!x) x = o.monitor.get();
        if (!x || !m) return none(L);
        const double w = x->full.w * x->scale, h = x->full.h * x->scale;
        if (k == "id") return put(L, x->id);
        if (k == "name") return put(L, x->name);
        if (k == "description") return put(L, x->description);
        if (k == "serial") return put(L, "");
        if (k == "width") return put(L, (int)std::lround(w));
        if (k == "height") return put(L, (int)std::lround(h));
        if (k == "physical_width" || k == "physical_height" || k == "transform") return put(L, 0);
        if (k == "refresh_rate") return put(L, x->refreshRate);
        if (k == "x") return put(L, (int)std::lround(x->full.x));
        if (k == "y") return put(L, (int)std::lround(x->full.y));
        if (k == "active_workspace") return workspace(L, x->activeWorkspace);
        if (k == "active_special_workspace") return workspace(L, x->activeSpecial);
        if (k == "position") return pair(L, "x", x->full.x, "y", x->full.y);
        if (k == "size") return pair(L, "width", w, "height", h);
        if (k == "mode") { pair(L, "width", w, "height", h); put(L, x->refreshRate); lua_setfield(L, -2, "refresh_rate"); return 1; }
        if (k == "available_modes") { list(L); pair(L, "width", w, "height", h); put(L, x->refreshRate); lua_setfield(L, -2, "refresh_rate"); append(L); return 1; }
        if (k == "reserved") {
            pair(L, "top", x->usable.y - x->full.y, "bottom", x->full.bottom() - x->usable.bottom());
            put(L, (int)std::lround(x->usable.x - x->full.x)); lua_setfield(L, -2, "left");
            put(L, (int)std::lround(x->full.right() - x->usable.right())); lua_setfield(L, -2, "right");
            return 1;
        }
        if (k == "scale") return put(L, x->scale);
        if (k == "dpms_status") return put(L, m->m_displaysOn);
        if (k == "enabled") return put(L, enabled);
        if (k == "vrr_active" || k == "is_mirror") return put(L, false);
        if (k == "mirrors") return list(L);
        if (k == "focused") { const Monitor* f = m->focusedMonitor(); return put(L, enabled && f && f->id == x->id); }
        return none(L);
    }
    static Monitor* monitorArg(lua_State* L, int idx) {
        const auto s = monitorSelector(L, idx);
        return s && wm(L) ? wm(L)->selectMonitor(*s) : nullptr;
    }
    static int setWorkspace(lua_State* L) {
        WindowManager* m = wm(L);
        const auto s = workspaceSelector(L, 2);
        Monitor* mon = m ? m->monitorById((int)arg(L, MONITOR).id) : nullptr;
        if (!mon || !s) return 0;
        bool special = false;
        const int id = m->resolveWorkspace(*s, *mon, &special);
        if (!id || special) return 0;
        if (auto ws = find(L, id); ws && ws->monitor != mon->id) m->moveWorkspaceToMonitor(id, *mon);
        else if (!ws) m->m_workspaceMonitor[id] = mon->id;
        if (mon->activeWorkspace != id) m->switchWorkspace(*mon, id);
        return 0;
    }
    static int setSpecial(lua_State* L) { // nothing: closes it
        WindowManager* m = wm(L);
        Monitor* mon = m ? m->monitorById((int)arg(L, MONITOR).id) : nullptr;
        if (!mon) return 0;
        const auto s = workspaceSelector(L, 2);
        const int id = s ? m->specialIdFor(s->starts_with("special:") ? s->substr(8) : *s) : mon->activeSpecial;
        if (id && (s ? mon->activeSpecial != id : mon->activeSpecial != 0)) m->toggleSpecial(*mon, id);
        return 0;
    }

    // ---- groups
    static int groupIndex(lua_State* L) {
        const int         id = (int)arg(L, GROUP).id;
        const std::string k  = luaL_checkstring(L, 2);
        WindowManager*    m  = wm(L);
        if (k == "add") { lua_pushcfunction(L, groupAdd); return 1; }
        if (k == "remove") { lua_pushcfunction(L, groupRemove); return 1; }
        if (!m || !m->m_groups.contains(id)) return none(L);
        const auto& g = m->m_groups.at(id);
        if (k == "locked") return put(L, g.locked);
        if (k == "denied") return put(L, g.denied);
        if (k == "size") return put(L, (int)g.members.size());
        if (k == "current_index") return put(L, (int)(std::ranges::find(g.members, g.front) - g.members.begin()) + 1);
        if (k == "current") return window(L, m->window(g.front));
        if (k == "members") {
            list(L);
            for (WindowID w : g.members) { window(L, m->window(w)); append(L); }
            return 1;
        }
        return none(L);
    }
    static int groupAdd(lua_State* L) {
        WindowManager* m  = wm(L);
        const int      id = (int)arg(L, GROUP).id;
        Window*        w  = windowArg(L, 2);
        if (!m || !w || !m->m_groups.contains(id) || w->group == id) return put(L, false);
        const int was = w->workspace;
        Window*   on  = m->window(m->m_groups.at(id).front);
        if (!on) return put(L, false);
        m->addToGroup(*w, *on);
        if (was != on->workspace) m->arrange(was);
        m->arrange(on->workspace);
        return put(L, true);
    }
    static int groupRemove(lua_State* L) {
        WindowManager* m = wm(L);
        Window*        w = windowArg(L, 2);
        if (!m || !w || w->group != (int)arg(L, GROUP).id) return put(L, false);
        const WindowID had = m->m_focused;
        const bool     ok  = m->groupDispatch("moveoutofgroup", "", w) == "ok";
        if (Window* f = m->window(had); f && had != m->m_focused) m->focus(f); // the dispatcher goes along with it
        return put(L, ok);
    }

    // ---- hl.get_*
    static int getWindows(lua_State* L) {
        if (!lua_isnoneornil(L, 1) && !lua_istable(L, 1)) return luaMistake(L, "hl.get_windows: expected no args or a table of filters");
        std::optional<std::string> cls, title, tag;
        std::optional<bool> floating, mapped;
        std::optional<int>  mon, ws;
        if (lua_istable(L, 1)) {
            cls = optStr(L, 1, "class"); title = optStr(L, 1, "title"); tag = optStr(L, 1, "tag");
            floating = optBool(L, 1, "floating"); mapped = optBool(L, 1, "mapped");
            lua_getfield(L, 1, "monitor");
            if (!lua_isnil(L, -1)) { const Monitor* m = monitorArg(L, -1); mon = m ? m->id : -1; }
            lua_getfield(L, 1, "workspace");
            if (!lua_isnil(L, -1)) ws = workspaceArg(L, -1);
            lua_pop(L, 2);
        }
        list(L);
        if (!wm(L) || !mapped.value_or(true)) return 1;
        for (auto& [id, w] : wm(L)->m_windows) {
            if ((mon && w.monitor != *mon) || (ws && w.workspace != *ws) || (floating && w.floating != *floating)) continue;
            if ((cls && w.cls != *cls && w.bundleID != *cls) || (title && w.title != *title) || (tag && !WindowManager::hasTag(w, *tag))) continue;
            window(L, &w);
            append(L);
        }
        return 1;
    }
    static int getWindow(lua_State* L) { return window(L, windowArg(L, 1)); }
    static int getActiveWindow(lua_State* L) { return window(L, wm(L) ? wm(L)->focused() : nullptr); }
    static int getUrgentWindow(lua_State* L) { return window(L, wm(L) ? wm(L)->window(wm(L)->m_urgent) : nullptr); }
    static int getLastWindow(lua_State* L) {
        const Window* best = nullptr;
        if (wm(L)) for (auto& [id, w] : wm(L)->m_windows) if (id != wm(L)->m_focused && w.focusSerial && (!best || w.focusSerial > best->focusSerial)) best = &w;
        return window(L, best);
    }
    static int getWorkspaces(lua_State* L) {
        list(L);
        if (wm(L)) for (auto& w : wm(L)->workspaces()) { workspace(L, w.id); append(L); }
        return 1;
    }
    static int getWorkspace(lua_State* L) { return workspace(L, workspaceArg(L, 1)); }
    static int getWorkspaceWindows(lua_State* L) { return windowsOn(L, workspaceArg(L, 1)); }
    static const Monitor* orFocused(lua_State* L) { return !lua_isnoneornil(L, 1) ? monitorArg(L, 1) : wm(L) ? wm(L)->focusedMonitor() : nullptr; }
    static int getActiveWorkspace(lua_State* L) { const Monitor* m = orFocused(L); return workspace(L, m ? m->activeWorkspace : 0); }
    static int getActiveSpecial(lua_State* L) { const Monitor* m = orFocused(L); return workspace(L, m ? m->activeSpecial : 0); }
    static int getLastWorkspace(lua_State* L) {
        WindowManager* m = wm(L);
        if (!m) return none(L);
        int id = m->m_previousWorkspace;
        if (!lua_isnoneornil(L, 1)) { const Monitor* x = monitorArg(L, 1); id = x && m->m_previousOn.contains(x->id) ? m->m_previousOn.at(x->id) : 0; }
        return find(L, id) ? workspace(L, id) : none(L);
    }
    static int getMonitors(lua_State* L) {
        list(L);
        if (wm(L)) for (auto& m : wm(L)->m_monitors) { monitor(L, &m); append(L); }
        return 1;
    }
    static int getMonitor(lua_State* L) { return monitor(L, monitorArg(L, 1)); }
    static int getActiveMonitor(lua_State* L) { return monitor(L, wm(L) ? wm(L)->focusedMonitor() : nullptr); }
    static int getMonitorAt(lua_State* L) {
        std::optional<double> x, y;
        if (lua_istable(L, 1)) { x = optNum(L, 1, "x"); y = optNum(L, 1, "y"); }
        else if (lua_isnumber(L, 1) && lua_isnumber(L, 2)) { x = lua_tonumber(L, 1); y = lua_tonumber(L, 2); }
        if (!x || !y) return luaMistake(L, "hl.get_monitor_at: expected x, y or a table { x, y }");
        return monitor(L, wm(L) ? wm(L)->monitorAt(*x, *y) : nullptr);
    }
    static int getMonitorAtCursor(lua_State* L) {
        if (!wm(L)) return none(L);
        const auto [x, y] = wm(L)->m_backend.cursorPos();
        return monitor(L, wm(L)->monitorAt(x, y));
    }
    static int getCursorPos(lua_State* L) {
        if (!wm(L)) return none(L);
        const auto [x, y] = wm(L)->m_backend.cursorPos();
        lua_newtable(L);
        put(L, x); lua_setfield(L, -2, "x");
        put(L, y); lua_setfield(L, -2, "y");
        return 1;
    }
    static int getSubmap(lua_State* L) { return put(L, wm(L) ? wm(L)->m_submap : std::string()); }
    static int getDevices(lua_State* L) { // macOS shows us one of each, whatever is plugged in
        list(L);
        for (const char* type : {"pointer", "keyboard"}) {
            lua_newtable(L);
            put(L, std::format("macos-{}", type)); lua_setfield(L, -2, "name");
            put(L, type); lua_setfield(L, -2, "type");
            append(L);
        }
        return 1;
    }
    static int isKeyDown(lua_State* L) {
        std::string k;
        if (lua_isinteger(L, 1)) k = keyForCode((int)lua_tointeger(L, 1));
        else k = normalizeKey(luaL_checkstring(L, 1));
        if (k.empty()) return luaMistake(L, "hl.is_key_down: no such key");
        return put(L, wm(L) && (wm(L)->m_downKeys.contains(k) || wm(L)->m_downMods.contains(k)));
    }

    // ---- keybinds and rules
    static int keybindIndex(lua_State* L) {
        const std::string k = luaL_checkstring(L, 2);
        const auto serial   = (uint64_t)arg(L, KEYBIND).id;
        if (k == "set_enabled") { lua_pushcfunction(L, [](lua_State* L) { if (Bind* b = self(L)->bindWith((uint64_t)arg(L, KEYBIND).id)) b->enabled = lua_toboolean(L, 2); return 0; }); return 1; }
        if (k == "is_enabled") { lua_pushcfunction(L, [](lua_State* L) { const Bind* b = self(L)->bindWith((uint64_t)arg(L, KEYBIND).id); return b ? put(L, b->enabled) : none(L); }); return 1; }
        if (k == "remove" || k == "unbind") { lua_pushcfunction(L, [](lua_State* L) { self(L)->removeBind((uint64_t)arg(L, KEYBIND).id); return 0; }); return 1; }
        const Bind* b = self(L)->bindWith(serial);
        if (!b) return none(L);
        const bool named = !b->description.empty();
        if (k == "enabled") return put(L, b->enabled);
        if (k == "has_description") return put(L, named);
        if (k == "description") return named ? put(L, b->description) : none(L);
        if (k == "display_key") return put(L, b->shownKeys);
        if (k == "submap") return put(L, b->submap);
        if (k == "handler") return put(L, b->shownDispatcher.empty() ? b->dispatcher : b->shownDispatcher);
        if (k == "arg") return put(L, b->shownArg);
        if (k == "modmask") return put(L, (int)b->mods);
        if (k == "key") return put(L, b->keycode ? std::string() : b->key);
        if (k == "keycode") return put(L, b->keycode);
        if (k == "catchall") return put(L, b->catchAll);
        if (k == "repeating") return put(L, b->repeat);
        if (k == "locked") return put(L, b->locked);
        if (k == "release") return put(L, b->release);
        if (k == "non_consuming") return put(L, b->nonConsuming);
        if (k == "auto_consuming") return put(L, b->autoConsuming);
        if (k == "transparent") return put(L, b->transparent);
        if (k == "ignore_mods") return put(L, b->ignoreMods);
        if (k == "long_press") return put(L, b->longPress);
        if (k == "click") return put(L, b->click);
        if (k == "drag") return put(L, b->drag);
        if (k == "submap_universal") return put(L, b->submapUniversal);
        if (k == "mouse") return put(L, b->mouse);
        if (k == "dont_inhibit" || k == "device_inclusive" || k == "allow_input_capture") return put(L, false);
        if (k == "devices") return list(L);
        return none(L);
    }
    static bool* ruleSwitch(lua_State* L) {
        if (auto* o = (Obj*)luaL_testudata(L, 1, WINDOW_RULE)) {
            for (auto& r : self(L)->mutableRules()) if ((long long)r.serial == o->id) return &r.enabled;
        } else for (auto& r : self(L)->mutableWorkspaceRules()) if ((long long)r.serial == arg(L, WORKSPACE_RULE).id) return &r.enabled;
        return nullptr;
    }
    static int ruleIndex(lua_State* L) {
        const std::string k = luaL_checkstring(L, 2);
        if (k == "is_enabled") { lua_pushcfunction(L, [](lua_State* L) { const bool* on = ruleSwitch(L); return on ? put(L, *on) : none(L); }); return 1; }
        if (k == "set_enabled") {
            lua_pushcfunction(L, [](lua_State* L) {
                bool* on = ruleSwitch(L);
                if (!on || *on == (bool)lua_toboolean(L, 2)) return 0;
                *on = lua_toboolean(L, 2);
                if (WindowManager* m = wm(L)) { for (auto& [id, w] : m->m_windows) m->applyDynamicRules(w); m->retileAll(); }
                return 0;
            });
            return 1;
        }
        return none(L);
    }

    // ---- timers
    static void arm(Config* cfg, long long id) {
        auto& t = cfg->lua()->timers.at(id);
        cfg->later(t.ms, [weak = std::weak_ptr(cfg->lua()), id, serial = ++t.serial] {
            const auto st = weak.lock();
            const auto it = st ? st->timers.find(id) : std::map<long long, LuaState::Timer>::iterator();
            if (!st || it == st->timers.end() || !it->second.enabled || it->second.serial != serial) return;
            const int  ref  = it->second.ref;
            const bool once = !it->second.repeat;
            Config*    cfg  = st->cfg;
            if (!once) arm(cfg, id); // first, so that set_timeout from inside it holds
            lua_State* L = cfg->luaState();
            lua_rawgeti(L, LUA_REGISTRYINDEX, ref);
            luaCall(L, 0, 0, 1000, "hl.timer callback");
            // it may have been set going again from inside
            if (auto now = st->timers.find(id); once && now != st->timers.end() && now->second.serial == serial) { luaL_unref(L, LUA_REGISTRYINDEX, ref); st->timers.erase(now); }
            if (cfg->wm) cfg->wm->flushPending();
        });
    }
    static int timer(lua_State* L) {
        luaL_checktype(L, 1, LUA_TFUNCTION);
        luaL_checktype(L, 2, LUA_TTABLE);
        const auto ms   = optNum(L, 2, "timeout");
        const auto type = optStr(L, 2, "type").value_or("");
        if (!ms || *ms < 1) return luaMistake(L, "hl.timer: opts.timeout must be a number of milliseconds over 0");
        if (type != "repeat" && type != "oneshot") return luaMistake(L, "hl.timer: opts.type must be \"repeat\" or \"oneshot\"");
        auto& st = *self(L)->lua();
        const long long id = ++st.serial;
        lua_pushvalue(L, 1);
        st.timers[id] = {.ref = luaL_ref(L, LUA_REGISTRYINDEX), .ms = (int)std::min(*ms, 1e9), .repeat = type == "repeat"};
        arm(self(L), id);
        return push(L, TIMER, id);
    }
    static LuaState::Timer* timerArg(lua_State* L) {
        auto& t = self(L)->lua()->timers;
        auto it = t.find(arg(L, TIMER).id);
        return it == t.end() ? nullptr : &it->second;
    }
    static int timerIndex(lua_State* L) {
        const std::string k = luaL_checkstring(L, 2);
        if (k == "is_enabled") { lua_pushcfunction(L, [](lua_State* L) { const auto* t = timerArg(L); return put(L, t && t->enabled); }); return 1; }
        if (k == "set_enabled") {
            lua_pushcfunction(L, [](lua_State* L) {
                auto* t = timerArg(L);
                const bool on = lua_toboolean(L, 2);
                if (!t || t->enabled == on) return 0;
                t->enabled = on;
                if (on) arm(self(L), arg(L, TIMER).id);
                return 0;
            });
            return 1;
        }
        if (k == "set_timeout") {
            lua_pushcfunction(L, [](lua_State* L) {
                auto* t = timerArg(L);
                const double ms = luaL_checknumber(L, 2);
                if (ms < 1) return luaMistake(L, "HL.Timer:set_timeout: the timeout must be over 0");
                if (!t) return 0;
                t->ms = (int)std::min(ms, 1e9);
                if (t->enabled) arm(self(L), arg(L, TIMER).id);
                return 0;
            });
            return 1;
        }
        return none(L);
    }

    // ---- events
    static int on(lua_State* L) {
        static const std::set<std::string> KNOWN = {
            "window.open", "window.open_early", "window.close", "window.destroy", "window.kill", "window.active", "window.urgent", "window.title", "window.class", "window.pin",
            "window.fullscreen", "window.update_state", "window.update_rules", "window.move_to_workspace", "window.bell", "window.minimize", "layer.opened", "layer.closed",
            "monitor.added", "monitor.removed", "monitor.focused", "monitor.layout_changed", "workspace.active", "workspace.special_active", "workspace.created",
            "workspace.created_early", "workspace.removed", "workspace.move_to_monitor", "config.reloaded", "config.props_refreshed", "config.unload", "keybinds.submap",
            "screenshare.state", "hyprland.start", "hyprland.shutdown", "input.keyboard.key"};
        const std::string name = luaL_checkstring(L, 1);
        luaL_checktype(L, 2, LUA_TFUNCTION);
        if (!KNOWN.contains(name)) return luaMistake(L, std::format("hl.on: unknown event \"{}\"", name));
        auto& st = *self(L)->lua();
        lua_pushvalue(L, 2);
        st.subs[++st.serial] = {name, luaL_ref(L, LUA_REGISTRYINDEX)};
        return push(L, SUBSCRIPTION, st.serial);
    }
    static int subscriptionIndex(lua_State* L) {
        const std::string k = luaL_checkstring(L, 2);
        if (k == "is_active") { lua_pushcfunction(L, [](lua_State* L) { return put(L, self(L)->lua()->subs.contains(arg(L, SUBSCRIPTION).id)); }); return 1; }
        if (k == "remove") {
            lua_pushcfunction(L, [](lua_State* L) {
                auto& subs = self(L)->lua()->subs;
                if (auto it = subs.find(arg(L, SUBSCRIPTION).id); it != subs.end()) { luaL_unref(L, LUA_REGISTRYINDEX, it->second.ref); subs.erase(it); }
                return 0;
            });
            return 1;
        }
        return none(L);
    }

    // ---- notifications
    static double leftOf(const LuaState::Notification& n) {
        return n.paused ? n.left : n.left - std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - n.since).count();
    }
    static LuaState::Notification* noteArg(lua_State* L) {
        auto& notes = self(L)->lua()->notes;
        auto it = notes.find(arg(L, NOTIFICATION).id);
        if (it == notes.end()) return nullptr;
        if (leftOf(it->second) <= 0) { notes.erase(it); return nullptr; }
        return &it->second;
    }
    static void show(lua_State* L, const LuaState::Notification& n) {
        static const char* ICONS[] = {"⚠️ ", "ℹ️ ", "💡 ", "⛔️ ", "❓ ", "✅ ", ""};
        if (WindowManager* m = wm(L)) m->m_backend.notify(ICONS[std::clamp(n.icon, 0, 6)] + n.text, n.paused ? 24 * 3600 * 1000 : (int)std::clamp(leftOf(n), 1.0, 86400e3));
    }
    static std::optional<int> iconAt(lua_State* L, int idx) {
        if (lua_isinteger(L, idx)) { const auto i = lua_tointeger(L, idx); return i >= 0 && i <= 6 ? std::optional((int)i) : std::nullopt; }
        static const std::map<std::string, int> NAMES = {{"warning", 0}, {"warn", 0}, {"info", 1}, {"hint", 2}, {"error", 3}, {"err", 3}, {"confused", 4}, {"question", 4}, {"ok", 5}, {"none", 6}};
        std::string s = luaText(L, idx);
        std::ranges::transform(s, s.begin(), [](unsigned char c) { return std::tolower(c); });
        auto it = NAMES.find(s);
        return it == NAMES.end() ? std::nullopt : std::optional(it->second);
    }
    static int noteCreate(lua_State* L) {
        if (!lua_istable(L, 1)) return luaMistake(L, "hl.notification.create: expected a table { text, duration, icon?, color?, font_size? }");
        const auto text = optStr(L, 1, "text");
        auto ms = optNum(L, 1, "duration");
        if (!ms) ms = optNum(L, 1, "timeout");
        if (!ms) ms = optNum(L, 1, "time");
        if (!text) return luaMistake(L, "hl.notification.create: 'text' is required");
        if (!ms || *ms < 0) return luaMistake(L, "hl.notification.create: 'duration' (or 'timeout' / 'time') is required, and can't be below 0");
        LuaState::Notification n{.text = *text, .timeout = *ms, .fontSize = optNum(L, 1, "font_size").value_or(13), .left = *ms};
        n.created = n.since = std::chrono::steady_clock::now();
        lua_getfield(L, 1, "icon");
        if (!lua_isnil(L, -1)) {
            const auto i = iconAt(L, -1);
            if (!i) return luaMistake(L, "hl.notification.create: invalid 'icon' (expected icon name or number)");
            n.icon = *i;
        }
        lua_getfield(L, 1, "color");
        if (lua_isinteger(L, -1)) n.color = (uint64_t)lua_tointeger(L, -1);
        lua_pop(L, 2);
        auto& st = *self(L)->lua();
        std::erase_if(st.notes, [](auto& x) { return leftOf(x.second) <= 0; });
        const long long id = ++st.serial;
        st.notes[id] = n;
        show(L, n);
        return push(L, NOTIFICATION, id);
    }
    static int noteList(lua_State* L) {
        list(L);
        for (auto& [id, n] : self(L)->lua()->notes) if (leftOf(n) > 0) { push(L, NOTIFICATION, id); append(L); }
        return 1;
    }
    static void pause(lua_State* L, bool on) {
        auto* n = noteArg(L);
        if (!n || n->paused == on) return;
        if (on) n->left = leftOf(*n);
        n->paused = on;
        n->since  = std::chrono::steady_clock::now();
        show(L, *n);
    }
    static int noteIndex(lua_State* L) {
        static const luaL_Reg METHODS[] = {
            {"pause", [](lua_State* L) { pause(L, true); return 0; }},
            {"resume", [](lua_State* L) { pause(L, false); return 0; }},
            {"set_paused", [](lua_State* L) { luaL_checktype(L, 2, LUA_TBOOLEAN); pause(L, lua_toboolean(L, 2)); return 0; }},
            {"is_paused", [](lua_State* L) { const auto* n = noteArg(L); return n ? put(L, n->paused) : none(L); }},
            {"is_alive", [](lua_State* L) { return put(L, noteArg(L) != nullptr); }},
            {"set_text", [](lua_State* L) { auto* n = noteArg(L); const char* t = luaL_checkstring(L, 2); if (n) { n->text = t; show(L, *n); } return 0; }},
            {"set_timeout", [](lua_State* L) {
                 auto* n = noteArg(L);
                 const double ms = luaL_checknumber(L, 2);
                 if (ms < 0) return luaMistake(L, "HL.Notification:set_timeout: timeout must be >= 0");
                 if (n) { n->timeout = n->left = ms; n->since = std::chrono::steady_clock::now(); show(L, *n); }
                 return 0;
             }},
            {"set_icon", [](lua_State* L) {
                 auto* n = noteArg(L);
                 const auto i = iconAt(L, 2);
                 if (!i) return luaMistake(L, "HL.Notification:set_icon: expected an icon name or number");
                 if (n) { n->icon = *i; show(L, *n); }
                 return 0;
             }},
            {"set_color", [](lua_State* L) { auto* n = noteArg(L); if (n && lua_isinteger(L, 2)) n->color = (uint64_t)lua_tointeger(L, 2); return 0; }},
            {"set_font_size", [](lua_State* L) { auto* n = noteArg(L); const double s = luaL_checknumber(L, 2); if (n && s > 0) n->fontSize = s; return 0; }},
            {"dismiss", [](lua_State* L) {
                 if (noteArg(L)) { self(L)->lua()->notes.erase(arg(L, NOTIFICATION).id); if (wm(L)) wm(L)->m_backend.notify("", 0); }
                 return 0;
             }},
            {"get_text", [](lua_State* L) { const auto* n = noteArg(L); return n ? put(L, n->text) : none(L); }},
            {"get_timeout", [](lua_State* L) { const auto* n = noteArg(L); return n ? put(L, n->timeout) : none(L); }},
            {"get_color", [](lua_State* L) { const auto* n = noteArg(L); return n ? (lua_pushinteger(L, (lua_Integer)n->color), 1) : none(L); }},
            {"get_icon", [](lua_State* L) { const auto* n = noteArg(L); return n ? put(L, n->icon) : none(L); }},
            {"get_font_size", [](lua_State* L) { const auto* n = noteArg(L); return n ? put(L, n->fontSize) : none(L); }},
            {"get_elapsed", [](lua_State* L) { const auto* n = noteArg(L); return n ? put(L, n->timeout - leftOf(*n)) : none(L); }},
            {"get_elapsed_since_creation", [](lua_State* L) {
                 const auto* n = noteArg(L);
                 return n ? put(L, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - n->created).count()) : none(L);
             }}};
        const std::string k = luaL_checkstring(L, 2);
        for (auto& m : METHODS) if (k == m.name) { lua_pushcfunction(L, m.func); return 1; }
        return none(L);
    }

    // ---- == and tostring
    template <const char** TYPE> static int equal(lua_State* L) {
        const auto *a = (Obj*)luaL_testudata(L, 1, *TYPE), *b = (Obj*)luaL_testudata(L, 2, *TYPE);
        return put(L, a && b && a->id == b->id);
    }
    template <const char** TYPE> static int text(lua_State* L) {
        const Obj& o = arg(L, *TYPE);
        std::string in = std::to_string(o.id);
        WindowManager* m = wm(L);
        if (*TYPE == WINDOW) { const Window* w = m ? m->window((WindowID)o.id) : nullptr; if (!w) w = o.window.get(); in = w ? w->address() + ":" + w->cls : "expired"; }
        if (*TYPE == WORKSPACE) in = m && (o.gone || find(L, (int)o.id)) ? addressable(*m, (int)o.id) + ":" + m->workspaceName((int)o.id) : "expired";
        if (*TYPE == MONITOR) { const Monitor* x = m ? m->monitorById((int)o.id) : nullptr; if (!x) x = o.monitor.get(); in = x ? std::format("{}:{}", x->id, x->name) : "expired"; }
        return put(L, std::format("{}({})", *TYPE, in));
    }
    template <const char** TYPE> static void type(lua_State* L, lua_CFunction index) {
        luaL_newmetatable(L, *TYPE);
        setFn(L, "__index", index);
        setFn(L, "__gc", gc);
        setFn(L, "__eq", equal<TYPE>);
        setFn(L, "__tostring", text<TYPE>);
        put(L, false);
        lua_setfield(L, -2, "__metatable"); // not for configs to change
        lua_pop(L, 1);
    }
    static void registerTypes(lua_State* L) {
        type<&WINDOW>(L, windowIndex);
        type<&WORKSPACE>(L, workspaceIndex);
        type<&MONITOR>(L, monitorIndex);
        type<&GROUP>(L, groupIndex);
        type<&KEYBIND>(L, keybindIndex);
        type<&TIMER>(L, timerIndex);
        type<&SUBSCRIPTION>(L, subscriptionIndex);
        type<&NOTIFICATION>(L, noteIndex);
        type<&WINDOW_RULE>(L, ruleIndex);
        type<&WORKSPACE_RULE>(L, ruleIndex);
    }
    static Obj goneWindow(const Window& w) { return {.window = std::make_shared<const Window>(w)}; }
};

void pushKeybind(lua_State* L, uint64_t serial) { push(L, KEYBIND, (long long)serial); }
void pushRule(lua_State* L, uint64_t serial, bool workspace) { push(L, workspace ? WORKSPACE_RULE : WINDOW_RULE, (long long)serial); }

// ------------------------------------------------------------------ selectors
std::optional<std::string> windowSelector(lua_State* L, int idx) {
    if (auto* o = (Obj*)luaL_testudata(L, idx, WINDOW)) return "address:" + addressOf((WindowID)o->id);
    if (lua_isstring(L, idx)) return luaText(L, idx);
    return std::nullopt;
}
std::optional<std::string> monitorSelector(lua_State* L, int idx) {
    if (auto* o = (Obj*)luaL_testudata(L, idx, MONITOR)) return std::to_string(o->id);
    if (lua_isstring(L, idx)) return luaText(L, idx);
    return std::nullopt;
}
std::optional<std::string> workspaceSelector(lua_State* L, int idx) {
    if (auto* o = (Obj*)luaL_testudata(L, idx, WORKSPACE)) return self(L)->wm ? std::optional(LuaApi::addressable(*self(L)->wm, (int)o->id)) : std::nullopt;
    if (lua_isinteger(L, idx)) return std::to_string(lua_tointeger(L, idx));
    if (lua_type(L, idx) == LUA_TNUMBER) return std::to_string((long long)lua_tonumber(L, idx));
    if (lua_isstring(L, idx)) return luaText(L, idx);
    return std::nullopt;
}
std::optional<std::string> optSelector(lua_State* L, int t, const char* k, std::optional<std::string> (*read)(lua_State*, int)) {
    lua_getfield(L, t, k);
    auto r = read(L, -1);
    if (!r && !lua_isnil(L, -1)) luaMistake(L, std::format("'{}' must be a selector or an object", k));
    lua_pop(L, 1);
    return r;
}

void registerObjects(lua_State* L) {
    LuaApi::registerTypes(L);
    for (luaL_Reg f : std::initializer_list<luaL_Reg>{
             {"get_windows", LuaApi::getWindows}, {"get_window", LuaApi::getWindow}, {"get_active_window", LuaApi::getActiveWindow}, {"get_urgent_window", LuaApi::getUrgentWindow},
             {"get_last_window", LuaApi::getLastWindow}, {"get_workspaces", LuaApi::getWorkspaces}, {"get_workspace", LuaApi::getWorkspace},
             {"get_workspace_windows", LuaApi::getWorkspaceWindows}, {"get_active_workspace", LuaApi::getActiveWorkspace}, {"get_active_special_workspace", LuaApi::getActiveSpecial},
             {"get_last_workspace", LuaApi::getLastWorkspace}, {"get_monitors", LuaApi::getMonitors}, {"get_monitor", LuaApi::getMonitor}, {"get_active_monitor", LuaApi::getActiveMonitor},
             {"get_monitor_at", LuaApi::getMonitorAt}, {"get_monitor_at_cursor", LuaApi::getMonitorAtCursor}, {"get_cursor_pos", LuaApi::getCursorPos},
             {"get_current_submap", LuaApi::getSubmap}, {"get_devices", LuaApi::getDevices}, {"get_layers", list}, {"get_loaded_plugins", list},
             {"is_key_down", LuaApi::isKeyDown}, {"timer", LuaApi::timer}, {"on", LuaApi::on}})
        setFn(L, f.name, f.func);
    lua_newtable(L);
    setFn(L, "create", LuaApi::noteCreate);
    setFn(L, "get", LuaApi::noteList);
    lua_setfield(L, -2, "notification");
}

// ------------------------------------------------------------------ handing out events
static void deliver(Config& cfg, const LuaState::Event& e) {
    const auto st = cfg.lua();
    std::vector<long long> to;
    for (auto& [id, s] : st->subs) if (s.event == e.name) to.push_back(id);
    lua_State* L = cfg.luaState();
    for (long long id : to) {
        auto it = st->subs.find(id); // an earlier one may have removed it
        if (it == st->subs.end()) continue;
        lua_rawgeti(L, LUA_REGISTRYINDEX, it->second.ref);
        const int n = e.args ? e.args(L) : 0;
        luaCall(L, n, 0, 1000, e.name.c_str());
    }
}

bool Config::luaListens(const std::string& event) const {
    return m_luaLife && std::ranges::any_of(m_luaLife->subs, [&](auto& s) { return s.second.event == event; });
}

void Config::luaEventNow(const std::string& name) { if (luaListens(name)) deliver(*this, {name, nullptr}); }

// Handlers run a moment later: what tells of the event is often halfway through moving windows about.
void Config::luaEvent(const std::string& name, std::function<int(lua_State*)> args) {
    if (!luaListens(name)) return;
    m_luaLife->queue.push_back({name, std::move(args)});
    if (std::exchange(m_luaLife->draining, true)) return;
    later(0, [weak = std::weak_ptr(m_luaLife)] {
        const auto st = weak.lock();
        if (!st) return;
        st->draining = false;
        for (auto& e : std::exchange(st->queue, {})) deliver(*st->cfg, e);
        if (st->cfg->wm) st->cfg->wm->flushPending();
    });
}

void WindowManager::windowEvent(const char* name, const Window& w) {
    if (m_cfg.luaListens(name)) m_cfg.luaEvent(name, [o = LuaApi::goneWindow(w)](lua_State* L) { return push(L, WINDOW, (long long)o.window->id, o); });
}

void WindowManager::emit(const std::string& n, const std::string& d) {
    if (onEvent) onEvent(n, d);
    if (!m_cfg.lua() || m_cfg.lua()->subs.empty()) return;
    auto send = [&](const char* name, std::function<int(lua_State*)> args) { m_cfg.luaEvent(name, std::move(args)); };
    const auto a  = splitArgs(d, ',', 3);
    auto       id = [&](size_t i) { return i < a.size() ? std::atoi(a[i].c_str()) : 0; };
    // a copy goes along, for windows that are gone by the time it is read
    auto aboutWindow = [&]() -> std::function<int(lua_State*)> {
        const WindowID w = (WindowID)std::strtoul(a[0].c_str(), nullptr, 16);
        const Window*  now = window(w) ? window(w) : m_gone.id == w ? &m_gone : nullptr;
        if (!now) return none;
        return [w, o = LuaApi::goneWindow(*now)](lua_State* L) { return push(L, WINDOW, (long long)w, o); };
    };
    auto aboutMonitor = [&](const std::string& name) -> std::function<int(lua_State*)> {
        for (auto& m : m_monitors) if (m.name == name) return [o = Obj{.monitor = std::make_shared<const Monitor>(m)}](lua_State* L) { return push(L, MONITOR, o.monitor->id, o); };
        return none;
    };
    auto aboutWorkspace = [](int ws) -> std::function<int(lua_State*)> { return [ws](lua_State* L) { return ws ? push(L, WORKSPACE, ws, {.gone = true}) : none(L); }; };
    auto both = [](auto x, auto y) { return [x, y](lua_State* L) { return x(L) + y(L); }; };

    if (n == "openwindow") { send("window.open_early", aboutWindow()); send("window.open", aboutWindow()); }
    else if (n == "closewindow") { send("window.close", aboutWindow()); send("window.destroy", aboutWindow()); }
    else if (n == "activewindowv2") send("window.active", both(aboutWindow(), [](lua_State* L) { return put(L, 0); }));
    else if (n == "windowtitle") send("window.title", aboutWindow());
    else if (n == "urgent") send("window.urgent", aboutWindow());
    else if (n == "changefloatingmode" || n == "pin") {
        const char* what = n == "pin" ? "pin" : "float";
        if (n == "pin") send("window.pin", aboutWindow());
        send("window.update_state", both(aboutWindow(), [what, on = id(1) != 0](lua_State* L) { lua_newtable(L); put(L, on); lua_setfield(L, -2, what); return 1; }));
    }
    else if (n == "movewindowv2") send("window.move_to_workspace", both(aboutWindow(), aboutWorkspace(id(1))));
    else if (n == "monitoradded") send("monitor.added", aboutMonitor(d));
    else if (n == "monitorremoved") send("monitor.removed", aboutMonitor(d));
    else if (n == "focusedmon") send("monitor.focused", aboutMonitor(a[0]));
    else if (n == "workspacev2") send("workspace.active", aboutWorkspace(id(0)));
    else if (n == "activespecialv2") send("workspace.special_active", both(aboutWorkspace(id(0)), aboutMonitor(a.size() > 2 ? a[2] : "")));
    else if (n == "createworkspacev2") { send("workspace.created_early", aboutWorkspace(id(0))); send("workspace.created", aboutWorkspace(id(0))); }
    else if (n == "destroyworkspacev2") send("workspace.removed", aboutWorkspace(id(0)));
    else if (n == "moveworkspacev2") send("workspace.move_to_monitor", both(aboutWorkspace(id(0)), aboutMonitor(a.size() > 2 ? a[2] : "")));
    else if (n == "configreloaded") send("config.reloaded", nullptr);
    else if (n == "submap") send("keybinds.submap", [d](lua_State* L) { return put(L, d); });
}

} // namespace hm
