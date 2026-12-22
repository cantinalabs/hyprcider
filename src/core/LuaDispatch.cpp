// hl.dsp.*: each call gives back a function that does the thing when a bind or hl.dispatch runs it.
// It keeps the dispatcher's name, its argument and the window as text, and hyprland.conf's dispatchers do the work.
#include "Lua.hpp"

namespace hm {

static int dspCall(lua_State* L) {
    Config* c = self(L);
    const std::string name = lua_tostring(L, lua_upvalueindex(1)), arg = lua_tostring(L, lua_upvalueindex(2)), window = lua_tostring(L, lua_upvalueindex(3));
    return pushResult(L, name.empty() ? "ok" : c->dispatchHook ? c->dispatchHook(name, arg, window) : "Hyprland has not started yet");
}

int pushResult(lua_State* L, const std::string& reply) {
    lua_newtable(L);
    lua_pushboolean(L, reply == "ok");
    lua_setfield(L, -2, "ok");
    if (reply == "ok") { lua_pushboolean(L, false); lua_setfield(L, -2, "pass_event"); return 1; }
    lua_pushstring(L, reply.c_str());
    lua_setfield(L, -2, "error");
    lua_pushstring(L, "warning");
    lua_setfield(L, -2, "level");
    lua_pushstring(L, "unknown");
    lua_setfield(L, -2, "code");
    return 1;
}

bool isDispatcher(lua_State* L, int idx, std::string& name, std::string& arg) {
    if (lua_tocfunction(L, idx) != dspCall) return false;
    if (lua_getupvalue(L, idx, 1)) { name = lua_tostring(L, -1); lua_pop(L, 1); }
    if (lua_getupvalue(L, idx, 2)) { arg = lua_tostring(L, -1); lua_pop(L, 1); }
    return true;
}

static int make(lua_State* L, const std::string& name, const std::string& arg = "", const std::string& window = "") {
    lua_pushstring(L, name.c_str());
    lua_pushstring(L, arg.c_str());
    lua_pushstring(L, window.c_str());
    lua_pushcclosure(L, dspCall, 3);
    return 1;
}

// `window = ...` in the table it was called with
static std::string onWindow(lua_State* L) { return lua_istable(L, 1) ? optSelector(L, 1, "window", windowSelector).value_or("") : ""; }

static char direction(const std::string& s) {
    if (s == "left" || s == "l") return 'l';
    if (s == "right" || s == "r") return 'r';
    if (s == "up" || s == "u" || s == "t") return 'u';
    if (s == "down" || s == "d" || s == "b") return 'd';
    return 0;
}
static const char* action(lua_State* L) {
    const std::string a = lua_istable(L, 1) ? optStr(L, 1, "action").value_or("") : "";
    return a == "enable" || a == "on" ? "on" : a == "disable" || a == "off" ? "off" : "toggle";
}
static std::string number(double v) { return v == (long long)v ? std::to_string((long long)v) : std::format("{}", v); }

#define DSP(fn) static int fn(lua_State* L)
#define NEED_TABLE(what) if (!lua_istable(L, 1)) return luaMistake(L, what ": expected a table")

// ------------------------------------------------------------------ hl.dsp
DSP(dExec) { return make(L, "exec", execRules(L, 2) + luaL_checkstring(L, 1)); }
DSP(dExecRaw) { return make(L, "execr", luaL_checkstring(L, 1)); }
DSP(dExit) { return make(L, "exit"); }
DSP(dReload) { return make(L, "reload"); }
DSP(dSubmap) { return make(L, "submap", luaL_checkstring(L, 1)); }
DSP(dLayout) { return make(L, "layoutmsg", luaL_checkstring(L, 1)); }
DSP(dNoop) { return make(L, ""); }
DSP(dEvent) { return make(L, "event", luaL_checkstring(L, 1)); }
DSP(dGlobal) { return make(L, "global", luaL_checkstring(L, 1)); }
DSP(dDpms) { return make(L, "dpms", action(L)); }
DSP(dPass) {
    const std::string w = onWindow(L);
    return w.empty() ? luaMistake(L, "hl.dsp.pass: 'window' is required") : make(L, "pass", w);
}
DSP(dSendShortcut) {
    NEED_TABLE("hl.dsp.send_shortcut");
    const auto key = optStr(L, 1, "key");
    if (!key) return luaMistake(L, "hl.dsp.send_shortcut: 'key' is required");
    return make(L, "sendshortcut", std::format("{},{},{}", optStr(L, 1, "mods").value_or(""), *key, onWindow(L)));
}
DSP(dSendKeyState) {
    NEED_TABLE("hl.dsp.send_key_state");
    const auto key = optStr(L, 1, "key"), state = optStr(L, 1, "state");
    if (!key || !state) return luaMistake(L, "hl.dsp.send_key_state: 'key' and 'state' are required");
    if (*state != "down" && *state != "up" && *state != "repeat") return luaMistake(L, "hl.dsp.send_key_state: 'state' must be down, up or repeat");
    return make(L, "sendkeystate", std::format("{},{},{},{}", optStr(L, 1, "mods").value_or(""), *key, *state, onWindow(L)));
}
DSP(dFocus) {
    NEED_TABLE("hl.dsp.focus");
    if (auto d = optStr(L, 1, "direction")) {
        const char way = direction(*d);
        return way ? make(L, "movefocus", std::string(1, way)) : luaMistake(L, std::format("hl.dsp.focus: invalid direction \"{}\" (expected left/right/up/down)", *d));
    }
    if (auto m = optSelector(L, 1, "monitor", monitorSelector)) return make(L, "focusmonitor", *m);
    if (auto w = optSelector(L, 1, "workspace", workspaceSelector)) return make(L, optBool(L, 1, "on_current_monitor").value_or(false) ? "focusworkspaceoncurrentmonitor" : "workspace", *w);
    if (auto w = optSelector(L, 1, "window", windowSelector)) return make(L, "focuswindow", *w);
    if (optBool(L, 1, "urgent_or_last").value_or(false)) return make(L, "focusurgentorlast");
    if (optBool(L, 1, "last").value_or(false)) return make(L, "focuscurrentorlast");
    return luaMistake(L, "hl.dsp.focus: unrecognized arguments. Expected one of: direction, monitor, workspace, window, urgent_or_last, last");
}

// ------------------------------------------------------------------ hl.dsp.window
DSP(wClose) { return make(L, "killactive", "", onWindow(L)); }
DSP(wKill) { return make(L, "forcekillactive", "", onWindow(L)); }
DSP(wSignal) {
    NEED_TABLE("hl.dsp.window.signal");
    const auto n = optNum(L, 1, "signal");
    return n ? make(L, "signal", number(*n), onWindow(L)) : luaMistake(L, "hl.dsp.window.signal: 'signal' is required");
}
DSP(wFloat) {
    const std::string a = action(L);
    return make(L, a == "on" ? "setfloating" : a == "off" ? "settiled" : "togglefloating", "", onWindow(L));
}
DSP(wFullscreen) {
    const std::string mode = lua_istable(L, 1) ? optStr(L, 1, "mode").value_or("fullscreen") : "fullscreen", how = lua_istable(L, 1) ? optStr(L, 1, "action").value_or("toggle") : "toggle";
    const bool max = mode == "maximized" || mode == "1";
    if (!max && mode != "fullscreen" && mode != "0") return luaMistake(L, std::format("hl.dsp.window.fullscreen: invalid mode \"{}\" (expected fullscreen/maximized)", mode));
    if (how != "toggle" && how != "set" && how != "unset") return luaMistake(L, std::format("hl.dsp.window.fullscreen: invalid action \"{}\" (expected toggle/set/unset)", how));
    return make(L, "fullscreen", std::string(max ? "1" : "0") + (how == "toggle" ? "" : " " + how), onWindow(L));
}
DSP(wFullscreenState) {
    NEED_TABLE("hl.dsp.window.fullscreen_state");
    const auto in = optNum(L, 1, "internal"), cl = optNum(L, 1, "client");
    const std::string how = optStr(L, 1, "action").value_or("set");
    if (!in || !cl) return luaMistake(L, "hl.dsp.window.fullscreen_state: 'internal' and 'client' are required");
    if (how != "toggle" && how != "set" && how != "unset") return luaMistake(L, std::format("hl.dsp.window.fullscreen_state: invalid action \"{}\" (expected toggle/set/unset)", how));
    return make(L, "fullscreenstate", std::format("{} {} {}", (int)*in, (int)*cl, how), onWindow(L));
}
DSP(wPseudo) { return make(L, "pseudo", action(L), onWindow(L)); }
DSP(wPin) { return make(L, "pin", action(L), onWindow(L)); }
DSP(wCenter) { return make(L, "centerwindow", "", onWindow(L)); }
DSP(wDrag) { return make(L, "mouse", "movewindow"); }
DSP(wToggleSwallow) { return make(L, "toggleswallow"); }
DSP(wBringToTop) { return make(L, "bringactivetotop"); }
DSP(wDeny) { return make(L, "denywindowfromgroup", action(L)); }
DSP(wClearTags) { return make(L, "cleartags", "", onWindow(L)); }
DSP(wTag) {
    NEED_TABLE("hl.dsp.window.tag");
    const auto t = optStr(L, 1, "tag");
    return t ? make(L, "tagwindow", *t, onWindow(L)) : luaMistake(L, "hl.dsp.window.tag: 'tag' is required");
}
DSP(wZOrder) {
    NEED_TABLE("hl.dsp.window.alter_zorder");
    const auto m = optStr(L, 1, "mode");
    return m ? make(L, "alterzorder", *m, onWindow(L)) : luaMistake(L, "hl.dsp.window.alter_zorder: 'mode' is required");
}
DSP(wSetProp) {
    NEED_TABLE("hl.dsp.window.set_prop");
    const auto p = optStr(L, 1, "prop"), v = optStr(L, 1, "value");
    return p && v ? make(L, "setprop", std::format("activewindow {} {}", *p, *v), onWindow(L)) : luaMistake(L, "hl.dsp.window.set_prop: 'prop' and 'value' are required");
}
DSP(wMove) {
    NEED_TABLE("hl.dsp.window.move");
    const std::string on = onWindow(L);
    auto towards = [&](const char* key, const char* dispatcher) -> std::optional<int> {
        auto d = optStr(L, 1, key);
        if (!d) return std::nullopt;
        const char way = direction(*d);
        return way ? make(L, dispatcher, std::string(1, way), on) : luaMistake(L, std::format("hl.dsp.window.move: invalid {} \"{}\" (expected left/right/up/down)", key, *d));
    };
    if (auto r = towards("direction", optBool(L, 1, "group_aware").value_or(false) ? "movewindoworgroup" : "movewindow")) return *r;
    const auto x = optNum(L, 1, "x"), y = optNum(L, 1, "y");
    if (x && y) return make(L, "moveactive", std::format("{}{} {}", optBool(L, 1, "relative").value_or(false) ? "" : "exact ", number(*x), number(*y)), on);
    const bool follow = optBool(L, 1, "follow").value_or(true);
    if (auto w = optSelector(L, 1, "workspace", workspaceSelector)) return make(L, follow ? "movetoworkspace" : "movetoworkspacesilent", *w, on);
    if (auto m = optSelector(L, 1, "monitor", monitorSelector)) return make(L, "movewindow", "mon:" + *m + (follow ? "" : " silent"), on);
    if (auto r = towards("into_group", "moveintogroup")) return *r;
    if (auto r = towards("into_or_create_group", "moveintoorcreategroup")) return *r;
    lua_getfield(L, 1, "out_of_group");
    const char way = lua_isstring(L, -1) ? direction(lua_tostring(L, -1)) : 0;
    const bool out = lua_toboolean(L, -1);
    lua_pop(L, 1);
    if (out) return make(L, "moveoutofgroup", way ? std::string(1, way) : "", on);
    return luaMistake(L, "hl.dsp.window.move: unrecognized arguments. Expected one of: direction, x+y(+relative), workspace, monitor, into_group, into_or_create_group, out_of_group");
}
DSP(wSwap) {
    NEED_TABLE("hl.dsp.window.swap");
    const std::string on = onWindow(L);
    if (auto d = optStr(L, 1, "direction")) {
        const char way = direction(*d);
        return way ? make(L, "swapwindow", std::string(1, way), on) : luaMistake(L, std::format("hl.dsp.window.swap: invalid direction \"{}\" (expected left/right/up/down)", *d));
    }
    for (const char* k : {"target", "with", "other"})
        if (auto w = optSelector(L, 1, k, windowSelector)) return make(L, "swapwindow", "window:" + *w, on);
    if (optBool(L, 1, "next").value_or(false)) return make(L, "swapnext", "", on);
    if (optBool(L, 1, "prev").value_or(false)) return make(L, "swapnext", "prev", on);
    return luaMistake(L, "hl.dsp.window.swap: unrecognized arguments. Expected one of: direction, target/with/other, next, prev");
}
DSP(wCycle) {
    std::string a;
    if (lua_istable(L, 1)) {
        if (!optBool(L, 1, "next").value_or(true)) a = "prev";
        if (optBool(L, 1, "tiled").value_or(false)) a += " tiled";
        else if (optBool(L, 1, "floating").value_or(false)) a += " floating";
    }
    return make(L, "cyclenext", a, onWindow(L));
}
DSP(wResize) { // without a size: for a mouse bind
    if (lua_isnoneornil(L, 1)) return make(L, "mouse", "resizewindow");
    NEED_TABLE("hl.dsp.window.resize");
    const auto x = optNum(L, 1, "x"), y = optNum(L, 1, "y");
    if (x && y) return make(L, "resizeactive", std::format("{}{} {}", optBool(L, 1, "relative").value_or(false) ? "" : "exact ", number(*x), number(*y)), onWindow(L));
    if (auto k = optBool(L, 1, "keep_aspect_ratio")) return make(L, "mouse", *k ? "resizewindow 1" : "resizewindow 2");
    return luaMistake(L, "hl.dsp.window.resize: unrecognized arguments. Expected x and y, or keep_aspect_ratio");
}

// ------------------------------------------------------------------ hl.dsp.group, workspace, cursor
DSP(gToggle) { return make(L, "togglegroup", "", onWindow(L)); }
DSP(gNext) { return make(L, "changegroupactive", "f", onWindow(L)); }
DSP(gPrev) { return make(L, "changegroupactive", "b", onWindow(L)); }
DSP(gActive) {
    NEED_TABLE("hl.dsp.group.active");
    const auto i = optNum(L, 1, "index");
    return i ? make(L, "changegroupactive", number(*i), onWindow(L)) : luaMistake(L, "hl.dsp.group.active: 'index' is required");
}
DSP(gMoveWindow) { return make(L, "movegroupwindow", lua_istable(L, 1) && !optBool(L, 1, "forward").value_or(true) ? "b" : "f", onWindow(L)); }
DSP(gLock) {
    const std::string a = action(L);
    return lua_istable(L, 1) && optBool(L, 1, "all").value_or(false) ? make(L, "lockgroups", a) : make(L, "lockactivegroup", a, onWindow(L));
}
DSP(gLockActive) { return make(L, "lockactivegroup", action(L)); }

DSP(sToggleSpecial) { return make(L, "togglespecialworkspace", lua_isnoneornil(L, 1) ? "" : luaText(L, 1)); }
DSP(sRename) {
    NEED_TABLE("hl.dsp.workspace.rename");
    const auto w = optSelector(L, 1, "workspace", workspaceSelector);
    return w ? make(L, "renameworkspace", *w + " " + optStr(L, 1, "name").value_or("")) : luaMistake(L, "hl.dsp.workspace.rename: 'workspace' is required");
}
DSP(sChangeId) {
    NEED_TABLE("hl.dsp.workspace.change_id");
    const auto w = optSelector(L, 1, "workspace", workspaceSelector);
    const auto id = optNum(L, 1, "id");
    return w && id ? make(L, "changeworkspaceid", number(*id) + " " + *w) : luaMistake(L, "hl.dsp.workspace.change_id: 'workspace' and 'id' are required");
}
DSP(sMove) {
    NEED_TABLE("hl.dsp.workspace.move");
    const auto m = optSelector(L, 1, "monitor", monitorSelector), w = optSelector(L, 1, "workspace", workspaceSelector);
    if (!m) return luaMistake(L, "hl.dsp.workspace.move: 'monitor' is required");
    return w ? make(L, "moveworkspacetomonitor", *w + " " + *m) : make(L, "movecurrentworkspacetomonitor", *m);
}
DSP(sSwapMonitors) {
    NEED_TABLE("hl.dsp.workspace.swap_monitors");
    const auto a = optSelector(L, 1, "monitor1", monitorSelector), b = optSelector(L, 1, "monitor2", monitorSelector);
    return a && b ? make(L, "swapactiveworkspaces", *a + " " + *b) : luaMistake(L, "hl.dsp.workspace.swap_monitors: 'monitor1' and 'monitor2' are required");
}
DSP(cToCorner) {
    NEED_TABLE("hl.dsp.cursor.move_to_corner");
    const auto c = optNum(L, 1, "corner");
    return c ? make(L, "movecursortocorner", number(*c), onWindow(L)) : luaMistake(L, "hl.dsp.cursor.move_to_corner: 'corner' is required");
}
DSP(cMove) {
    NEED_TABLE("hl.dsp.cursor.move");
    const auto x = optNum(L, 1, "x"), y = optNum(L, 1, "y");
    return x && y ? make(L, "movecursor", std::format("{} {}", (int)*x, (int)*y)) : luaMistake(L, "hl.dsp.cursor.move: 'x' and 'y' are required");
}

static void sub(lua_State* L, const char* name, std::initializer_list<luaL_Reg> fns) {
    lua_newtable(L);
    for (auto& f : fns) setFn(L, f.name, f.func);
    setUnknownHandler(L, std::format("dsp.{}.", name).c_str());
    lua_setfield(L, -2, name);
}

void registerDispatchers(lua_State* L) {
    lua_newtable(L);
    for (luaL_Reg f : std::initializer_list<luaL_Reg>{
             {"exec_cmd", dExec}, {"exec_raw", dExecRaw}, {"exit", dExit}, {"reload_config", dReload}, {"submap", dSubmap}, {"layout", dLayout}, {"focus", dFocus},
             {"no_op", dNoop}, {"force_renderer_reload", dNoop}, {"force_idle", dNoop}, {"release_input_capture", dNoop}, {"event", dEvent}, {"global", dGlobal},
             {"dpms", dDpms}, {"pass", dPass}, {"send_shortcut", dSendShortcut}, {"send_key_state", dSendKeyState}})
        setFn(L, f.name, f.func);
    sub(L, "window", {{"close", wClose}, {"kill", wKill}, {"signal", wSignal}, {"float", wFloat}, {"fullscreen", wFullscreen}, {"fullscreen_state", wFullscreenState},
                      {"pseudo", wPseudo}, {"move", wMove}, {"swap", wSwap}, {"center", wCenter}, {"cycle_next", wCycle}, {"tag", wTag}, {"clear_tags", wClearTags},
                      {"toggle_swallow", wToggleSwallow}, {"pin", wPin}, {"bring_to_top", wBringToTop}, {"alter_zorder", wZOrder}, {"set_prop", wSetProp},
                      {"deny_from_group", wDeny}, {"drag", wDrag}, {"resize", wResize}});
    sub(L, "group", {{"toggle", gToggle}, {"next", gNext}, {"prev", gPrev}, {"active", gActive}, {"move_window", gMoveWindow}, {"lock", gLock}, {"lock_active", gLockActive}});
    sub(L, "workspace", {{"toggle_special", sToggleSpecial}, {"rename", sRename}, {"change_id", sChangeId}, {"move", sMove}, {"swap_monitors", sSwapMonitors}});
    sub(L, "cursor", {{"move_to_corner", cToCorner}, {"move", cMove}});
    setUnknownHandler(L, "dsp.");
    lua_setfield(L, -2, "dsp");
}

} // namespace hm
