// hyprland.lua support: the part of Hyprland 0.57's `hl` Lua API that a tiling
// setup uses. Options go into the same hyprlang store as hyprland.conf, so the
// rest of hyprmac doesn't care which file it came from. Binds keep a reference to
// their Lua function; hl.dsp.* returns closures that call back into the window
// manager through Config::dispatchHook. Anything else under hl.* is accepted and
// does nothing yet, with a warning, so a full config still loads.
#include "Config.hpp"
#include "Log.hpp"
#include <cmath>
#include <filesystem>
#include <hyprlang.hpp>
#include <set>

extern "C" {
#include "lauxlib.h"
#include "lua.h"
#include "lualib.h"
}

namespace hm {

static Config* self(lua_State* L) { return (Config*)lua_touserdata(L, lua_upvalueindex(1)); }

static std::string toStr(lua_State* L, int idx) {
    size_t n = 0;
    const char* s = luaL_tolstring(L, idx, &n);
    std::string r(s, n);
    lua_pop(L, 1);
    return r;
}

static std::optional<std::string> optStr(lua_State* L, int t, const char* k) {
    lua_getfield(L, t, k);
    std::optional<std::string> r;
    if (!lua_isnil(L, -1)) r = toStr(L, -1);
    lua_pop(L, 1);
    return r;
}
static std::optional<double> optNum(lua_State* L, int t, const char* k) {
    lua_getfield(L, t, k);
    std::optional<double> r;
    if (lua_isnumber(L, -1)) r = lua_tonumber(L, -1);
    lua_pop(L, 1);
    return r;
}
static std::optional<bool> optBool(lua_State* L, int t, const char* k) {
    lua_getfield(L, t, k);
    std::optional<bool> r;
    if (!lua_isnil(L, -1)) r = lua_toboolean(L, -1);
    lua_pop(L, 1);
    return r;
}

// A Lua value as the text hyprlang would read in hyprland.conf.
static std::string confText(lua_State* L, int idx) {
    idx = lua_absindex(L, idx);
    switch (lua_type(L, idx)) {
        case LUA_TBOOLEAN: return lua_toboolean(L, idx) ? "true" : "false";
        case LUA_TNUMBER:
            if (lua_isinteger(L, idx)) return std::to_string(lua_tointeger(L, idx));
            return std::format("{}", lua_tonumber(L, idx));
        case LUA_TTABLE: {
            // gradient { colors = {...}, angle = 45 }, or a list such as gaps { 5, 10, 5, 10 } / vec2 { 1, 2 }
            std::string out;
            lua_getfield(L, idx, "colors");
            if (lua_istable(L, -1)) {
                for (lua_Integer i = 1; i <= (lua_Integer)lua_rawlen(L, -1); ++i) {
                    lua_rawgeti(L, -1, i);
                    out += (out.empty() ? "" : " ") + confText(L, -1);
                    lua_pop(L, 1);
                }
                lua_pop(L, 1);
                if (auto a = optNum(L, idx, "angle")) out += std::format(" {}deg", *a);
                return out;
            }
            lua_pop(L, 1);
            for (lua_Integer i = 1; i <= (lua_Integer)lua_rawlen(L, idx); ++i) {
                lua_rawgeti(L, idx, i);
                out += (out.empty() ? "" : " ") + confText(L, -1);
                lua_pop(L, 1);
            }
            return out;
        }
        default: return toStr(L, idx);
    }
}

static bool isLeafTable(lua_State* L, int idx) {
    lua_getfield(L, idx, "colors");
    bool grad = !lua_isnil(L, -1);
    lua_pop(L, 1);
    return grad || lua_rawlen(L, idx) > 0;
}

// hl.config({ general = { gaps_in = 5, col = { active_border = ... } } }) -> general:gaps_in, general:col.active_border
static void flatten(lua_State* L, Config* c, int idx, const std::string& prefix, bool inCol) {
    idx = lua_absindex(L, idx);
    lua_pushnil(L);
    while (lua_next(L, idx)) {
        if (lua_type(L, -2) == LUA_TSTRING) {
            std::string key  = lua_tostring(L, -2);
            std::string name = prefix.empty() ? key : prefix + (inCol ? "." : ":") + key;
            if (lua_istable(L, -1) && !isLeafTable(L, -1)) flatten(L, c, -1, name, key == "col");
            else if (auto err = c->keyword(name, confText(L, -1))) c->error(std::format("hl.config: {}", *err));
        }
        lua_pop(L, 1);
    }
}

// ------------------------------------------------------------------ dispatchers
static int dspCall(lua_State* L) {
    Config* c = self(L);
    std::string name = lua_tostring(L, lua_upvalueindex(2)), arg = lua_tostring(L, lua_upvalueindex(3));
    std::string reply = c->dispatchHook ? c->dispatchHook(name, arg, "") : "no window manager";
    lua_pushboolean(L, reply == "ok");
    return 1;
}
static void pushDsp(lua_State* L, Config* c, const std::string& name, const std::string& arg) {
    lua_pushlightuserdata(L, c);
    lua_pushstring(L, name.c_str());
    lua_pushstring(L, arg.c_str());
    lua_pushcclosure(L, dspCall, 3);
}
static std::string dirLetter(const std::string& d) {
    if (d.empty()) return "r";
    return std::string(1, d[0] == 'l' || d[0] == 'r' || d[0] == 'u' || d[0] == 'd' ? d[0] : (d == "top" ? 'u' : d == "bottom" ? 'd' : 'r'));
}
static std::string wsText(lua_State* L, int t) {
    lua_getfield(L, t, "workspace");
    std::string s = lua_isnil(L, -1) ? "" : confText(L, -1);
    lua_pop(L, 1);
    return s;
}

#define DSP(fn) static int fn(lua_State* L)
DSP(dExec) { pushDsp(L, self(L), "exec", luaL_checkstring(L, 1)); return 1; }
DSP(dExit) { pushDsp(L, self(L), "exit", ""); return 1; }
DSP(dReload) { pushDsp(L, self(L), "reload", ""); return 1; }
DSP(dSubmap) { pushDsp(L, self(L), "submap", luaL_checkstring(L, 1)); return 1; }
DSP(dLayout) { pushDsp(L, self(L), "layoutmsg", luaL_checkstring(L, 1)); return 1; }
DSP(dClose) { pushDsp(L, self(L), "killactive", ""); return 1; }
DSP(dPseudo) { pushDsp(L, self(L), "pseudo", ""); return 1; }
DSP(dCenter) { pushDsp(L, self(L), "centerwindow", ""); return 1; }
DSP(dPin) { pushDsp(L, self(L), "pin", ""); return 1; }
DSP(dDrag) { pushDsp(L, self(L), "mouse", "movewindow"); return 1; }
DSP(dNoop) { pushDsp(L, self(L), "pass", ""); return 1; }
DSP(dToggleSpecial) { pushDsp(L, self(L), "togglespecialworkspace", lua_isstring(L, 1) ? lua_tostring(L, 1) : ""); return 1; }
DSP(dFloat) {
    std::string action = lua_istable(L, 1) ? optStr(L, 1, "action").value_or("toggle") : "toggle";
    const char* d = (action == "enable" || action == "on" || action == "set") ? "setfloating" : (action == "disable" || action == "off" || action == "unset") ? "settiled" : "togglefloating";
    pushDsp(L, self(L), d, "");
    return 1;
}
DSP(dFullscreen) {
    std::string mode = lua_istable(L, 1) ? optStr(L, 1, "mode").value_or("fullscreen") : "fullscreen";
    pushDsp(L, self(L), "fullscreen", mode == "maximized" || mode == "1" ? "1" : "0");
    return 1;
}
DSP(dFocus) {
    if (!lua_istable(L, 1)) return luaL_error(L, "hl.dsp.focus: expected a table");
    Config* c = self(L);
    if (auto d = optStr(L, 1, "direction")) pushDsp(L, c, "movefocus", dirLetter(*d));
    else if (auto w = wsText(L, 1); !w.empty()) pushDsp(L, c, "workspace", w);
    else if (auto win = optStr(L, 1, "window")) pushDsp(L, c, "focuswindow", *win);
    else if (auto m = optStr(L, 1, "monitor")) pushDsp(L, c, "focusmonitor", *m);
    else if (optBool(L, 1, "last").value_or(false) || optBool(L, 1, "urgent_or_last").value_or(false)) pushDsp(L, c, "focuscurrentorlast", "");
    else return luaL_error(L, "hl.dsp.focus: needs direction, workspace, window or monitor");
    return 1;
}
DSP(dMove) {
    if (!lua_istable(L, 1)) return luaL_error(L, "hl.dsp.window.move: expected a table");
    Config* c = self(L);
    if (auto w = wsText(L, 1); !w.empty()) pushDsp(L, c, optBool(L, 1, "follow").value_or(true) ? "movetoworkspace" : "movetoworkspacesilent", w);
    else if (auto d = optStr(L, 1, "direction")) pushDsp(L, c, optBool(L, 1, "group_aware").value_or(false) ? "movewindoworgroup" : "movewindow", dirLetter(*d));
    else if (auto x = optNum(L, 1, "x"); x) pushDsp(L, c, "moveactive", std::format("{} {}", *x, optNum(L, 1, "y").value_or(0)));
    else if (auto g = optStr(L, 1, "into_group")) pushDsp(L, c, "moveintogroup", dirLetter(*g));
    else if (auto n = optStr(L, 1, "into_or_create_group")) pushDsp(L, c, "moveintoorcreategroup", dirLetter(*n));
    else if (optStr(L, 1, "out_of_group") || optBool(L, 1, "out_of_group").value_or(false)) pushDsp(L, c, "moveoutofgroup", "");
    else pushDsp(L, c, "pass", ""); // moves to a monitor arrive later
    return 1;
}
DSP(dGroupToggle) { pushDsp(L, self(L), "togglegroup", ""); return 1; }
DSP(dGroupNext) { pushDsp(L, self(L), "changegroupactive", "f"); return 1; }
DSP(dGroupPrev) { pushDsp(L, self(L), "changegroupactive", "b"); return 1; }
DSP(dGroupActive) {
    if (!lua_istable(L, 1)) return luaL_error(L, "hl.dsp.group.active: expected a table { index }");
    pushDsp(L, self(L), "changegroupactive", std::format("{}", (int)optNum(L, 1, "index").value_or(1)));
    return 1;
}
DSP(dGroupMove) { pushDsp(L, self(L), "movegroupwindow", lua_istable(L, 1) && !optBool(L, 1, "forward").value_or(true) ? "b" : "f"); return 1; }
DSP(dSwap) {
    if (!lua_istable(L, 1)) return luaL_error(L, "hl.dsp.window.swap: expected a table");
    if (auto d = optStr(L, 1, "direction")) pushDsp(L, self(L), "swapwindow", dirLetter(*d));
    else pushDsp(L, self(L), "layoutmsg", optBool(L, 1, "prev").value_or(false) ? "swapprev" : "swapnext");
    return 1;
}
DSP(dResize) {
    if (!lua_istable(L, 1)) { pushDsp(L, self(L), "mouse", "resizewindow"); return 1; } // hl.bind(..., { mouse = true })
    auto x = optNum(L, 1, "x"), y = optNum(L, 1, "y");
    bool rel = optBool(L, 1, "relative").value_or(false);
    pushDsp(L, self(L), "resizeactive", std::format("{}{} {}", rel ? "" : "exact ", x.value_or(0), y.value_or(0)));
    return 1;
}
DSP(dCycle) {
    bool prev = lua_istable(L, 1) && optBool(L, 1, "next") == std::optional<bool>(false);
    pushDsp(L, self(L), "cyclenext", prev ? "prev" : "");
    return 1;
}


// ------------------------------------------------------------------ top-level hl.*
static std::pair<uint32_t, std::string> parseKeys(const std::string& s) {
    auto parts = splitArgs(s, '+');
    std::string key = parts.back(), mods;
    for (size_t i = 0; i + 1 < parts.size(); ++i) mods += parts[i] + " ";
    return {parseMods(mods), bindKey(key)};
}

static int hBind(lua_State* L) {
    Config* c = self(L);
    const std::string keys = luaL_checkstring(L, 1);
    if (!lua_isfunction(L, 2)) return luaL_error(L, "hl.bind(\"%s\"): the second argument must be a dispatcher or function", keys.c_str());
    auto [mods, key] = parseKeys(keys);
    Bind b;
    b.mods = mods;
    b.modsText = modsToString(mods);
    b.key = key;
    b.dispatcher = "lua";
    b.shownDispatcher = "lua";
    if (lua_tocfunction(L, 2) == dspCall) { // hl.dsp.*: its upvalues say what it does
        if (lua_getupvalue(L, 2, 2)) { b.shownDispatcher = lua_tostring(L, -1); lua_pop(L, 1); }
        if (lua_getupvalue(L, 2, 3)) { b.shownArg = lua_tostring(L, -1); lua_pop(L, 1); }
    }
    lua_pushvalue(L, 2);
    b.luaRef = luaL_ref(L, LUA_REGISTRYINDEX);
    if (lua_istable(L, 3)) {
        b.repeat       = optBool(L, 3, "repeating").value_or(false);
        b.locked       = optBool(L, 3, "locked").value_or(false);
        b.release      = optBool(L, 3, "release").value_or(false) || optBool(L, 3, "click").value_or(false);
        b.nonConsuming = optBool(L, 3, "non_consuming").value_or(false);
        b.transparent  = optBool(L, 3, "transparent").value_or(false);
        b.ignoreMods   = optBool(L, 3, "ignore_mods").value_or(false);
        b.longPress    = optBool(L, 3, "long_press").value_or(false);
        b.mouse        = optBool(L, 3, "mouse").value_or(false);
        b.description  = optStr(L, 3, "description").value_or(optStr(L, 3, "desc").value_or(""));
    }
    b.arg = b.description.empty() ? keys : b.description;
    if (auto err = c->addBind(b, key)) return luaL_error(L, "hl.bind(\"%s\"): %s", keys.c_str(), err->c_str());
    lua_newtable(L); // a keybind object; its methods are not supported yet
    return 1;
}

static int hUnbind(lua_State* L) {
    auto [mods, key] = parseKeys(luaL_checkstring(L, 1));
    self(L)->removeBinds(mods, key);
    return 0;
}

static int hDefineSubmap(lua_State* L) {
    Config* c = self(L);
    std::string name = luaL_checkstring(L, 1);
    int fn = lua_isfunction(L, 2) ? 2 : 3;
    luaL_checktype(L, fn, LUA_TFUNCTION);
    std::string prev = c->submapContext();
    c->setSubmapContext(name == "reset" ? "" : name);
    lua_pushvalue(L, fn);
    if (lua_pcall(L, 0, 0, 0) != LUA_OK) {
        c->error(std::format("hl.define_submap(\"{}\"): {}", name, lua_tostring(L, -1)));
        lua_pop(L, 1);
    }
    c->setSubmapContext(prev);
    return 0;
}

static int hConfig(lua_State* L) {
    luaL_checktype(L, 1, LUA_TTABLE);
    flatten(L, self(L), 1, "", false);
    return 0;
}

static int hGetConfig(lua_State* L) {
    Config* c = self(L);
    std::string n = luaL_checkstring(L, 1);
    auto d = c->describeOption(n, false);
    if (!d) { lua_pushnil(L); return 1; }
    auto colon = d->find(": "), nl = d->find('\n');
    std::string kind = d->substr(0, colon), val = d->substr(colon + 2, nl - colon - 2);
    if (kind == "int") lua_pushinteger(L, std::stoll(val));
    else if (kind == "float") lua_pushnumber(L, std::stod(val));
    else lua_pushstring(L, val.c_str());
    return 1;
}

static int hCurve(lua_State* L) {
    Config* c = self(L);
    std::string name = luaL_checkstring(L, 1);
    luaL_checktype(L, 2, LUA_TTABLE);
    std::string type = optStr(L, 2, "type").value_or("bezier");
    if (type == "spring") {
        Spring s;
        s.mass      = optNum(L, 2, "mass").value_or(1);
        s.stiffness = optNum(L, 2, "stiffness").value_or(100);
        s.damping   = optNum(L, 2, "damping").value_or(optNum(L, 2, "dampening").value_or(10));
        c->curves().setSpring(name, s);
        return 0;
    }
    double p[4] = {0, 0, 1, 1};
    lua_getfield(L, 2, "points");
    if (lua_istable(L, -1)) {
        for (int pt = 0; pt < 2; ++pt) {
            lua_rawgeti(L, -1, pt + 1);
            if (lua_istable(L, -1)) {
                for (int k = 0; k < 2; ++k) { lua_rawgeti(L, -1, k + 1); p[pt * 2 + k] = lua_tonumber(L, -1); lua_pop(L, 1); }
            }
            lua_pop(L, 1);
        }
    }
    lua_pop(L, 1);
    c->curves().set(name, Bezier{p[0], p[1], p[2], p[3]});
    return 0;
}

static int hAnimation(lua_State* L) {
    Config* c = self(L);
    luaL_checktype(L, 1, LUA_TTABLE);
    std::string leaf = optStr(L, 1, "leaf").value_or("");
    std::string curve = optStr(L, 1, "spring").value_or(optStr(L, 1, "bezier").value_or("default"));
    if (auto err = c->setAnimation(leaf, optBool(L, 1, "enabled").value_or(true), optNum(L, 1, "speed").value_or(0), curve, optStr(L, 1, "style").value_or("")))
        c->error("hl.animation: " + *err);
    return 0;
}

static int hWindowRule(lua_State* L) {
    Config* c = self(L);
    luaL_checktype(L, 1, LUA_TTABLE);
    WindowRule r;
    r.name    = optStr(L, 1, "name").value_or("");
    r.source  = "hl.window_rule " + r.name;
    r.enabled = optBool(L, 1, "enabled").value_or(true);
    lua_pushnil(L);
    while (lua_next(L, 1)) {
        if (lua_type(L, -2) == LUA_TSTRING) {
            std::string k = lua_tostring(L, -2);
            if (k == "match" && lua_istable(L, -1)) {
                lua_pushnil(L);
                while (lua_next(L, -2)) {
                    if (lua_type(L, -2) == LUA_TSTRING) {
                        std::string v = lua_isboolean(L, -1) ? (lua_toboolean(L, -1) ? "true" : "false") : confText(L, -1);
                        if (!isRuleProp(lua_tostring(L, -2))) c->error(std::format("hl.window_rule: unknown match field '{}'", lua_tostring(L, -2)));
                        r.matches.emplace_back(lua_tostring(L, -2), v);
                    }
                    lua_pop(L, 1);
                }
            } else if (k != "name" && k != "enabled") {
                std::string v = lua_isboolean(L, -1) ? (lua_toboolean(L, -1) ? "on" : "off") : confText(L, -1);
                if (!isRuleEffect(k)) c->error(std::format("hl.window_rule: unknown field '{}'", k));
                r.effects.emplace_back(k, v);
            }
        }
        lua_pop(L, 1);
    }
    c->addRule(r);
    lua_newtable(L);
    return 1;
}

static int hEnv(lua_State* L) { self(L)->addEnv(luaL_checkstring(L, 1), luaL_checkstring(L, 2)); return 0; }

static int hExecCmd(lua_State* L) {
    Config* c = self(L);
    std::string cmd = luaL_checkstring(L, 1);
    if (c->dispatchHook) {
        if (auto why = linuxOnlyReason(cmd); !why.empty()) c->warn(std::format("skipped exec: {} ({})", cmd, why));
        else c->dispatchHook("exec", cmd, "");
    } else c->addExec(cmd, false);
    return 0;
}

static int hOn(lua_State* L) {
    Config* c = self(L);
    std::string ev = luaL_checkstring(L, 1);
    luaL_checktype(L, 2, LUA_TFUNCTION);
    if (ev == "hyprland.start") {
        lua_pushvalue(L, 2);
        c->addStartHook(luaL_ref(L, LUA_REGISTRYINDEX));
    } else c->warn(std::format("hl.on(\"{}\") is not supported on macOS yet", ev));
    lua_newtable(L);
    return 1;
}

static int hDispatch(lua_State* L) {
    luaL_checktype(L, 1, LUA_TFUNCTION);
    lua_pushvalue(L, 1);
    lua_call(L, 0, 1);
    return 1;
}

static int hStore(lua_State* L) { // hl.monitor / hl.workspace_rule
    Config* c = self(L);
    std::string what = lua_tostring(L, lua_upvalueindex(2));
    if (lua_istable(L, 1) && what == "monitor") {
        for (const char* k : {"reserved", "reserved_area"}) {
            lua_getfield(L, 1, k);
            if (!lua_isnil(L, -1)) {
                MonitorRule r{optStr(L, 1, "output").value_or(""), {}};
                const int t = lua_gettop(L);
                if (lua_istable(L, t) && lua_rawlen(L, t) == 0) {
                    const char* side[] = {"top", "right", "bottom", "left"};
                    for (size_t i = 0; i < 4; ++i) r.reserved[i] = optNum(L, t, side[i]).value_or(0);
                } else r.reserved = parseGaps(confText(L, t));
                c->addMonitorRule(r);
            }
            lua_pop(L, 1);
        }
    } else if (lua_istable(L, 1)) {
        WorkspaceRule r;
        r.selector = optStr(L, 1, "workspace").value_or("");
        r.enabled  = optBool(L, 1, "enabled").value_or(true);
        lua_pushnil(L);
        while (lua_next(L, 1)) {
            if (lua_type(L, -2) == LUA_TSTRING) {
                const std::string k = lua_tostring(L, -2);
                if (k == "layout_opts" && lua_istable(L, -1)) {
                    lua_pushnil(L);
                    while (lua_next(L, -2)) {
                        if (lua_type(L, -2) == LUA_TSTRING) r.layoutOpts[lua_tostring(L, -2)] = confText(L, -1);
                        lua_pop(L, 1);
                    }
                } else if (k != "workspace" && k != "enabled" && k != "name" && !r.set(k, confText(L, -1)))
                    c->error(std::format("hl.workspace_rule: unknown field '{}'", k));
            }
            lua_pop(L, 1);
        }
        c->addWorkspaceRule(std::move(r));
    }
    lua_newtable(L);
    return 1;
}

static int hLoad(lua_State* L) { // hl.load("other.lua"): Hyprland's way of splitting a config
    Config* c = self(L);
    std::filesystem::path p = luaL_checkstring(L, 1);
    if (p.string().starts_with("~/")) if (const char* h = std::getenv("HOME")) p = std::string(h) + p.string().substr(1);
    if (p.is_relative()) p = std::filesystem::path(c->path()).parent_path() / p;
    c->onSource(p.string());
    if (luaL_dofile(L, p.c_str()) != LUA_OK) {
        c->error(std::format("hl.load(\"{}\"): {}", p.string(), lua_tostring(L, -1)));
        lua_pop(L, 1);
    }
    return 0;
}

static int hVersion(lua_State* L) { lua_pushstring(L, "0.57.2-hyprmac"); return 1; }
static int hPrint(lua_State* L) {
    std::string out;
    for (int i = 1; i <= lua_gettop(L); ++i) out += (i > 1 ? "\t" : "") + toStr(L, i);
    log(LogLevel::Info, "[lua] {}", out);
    return 0;
}

// Anything under hl.* we don't implement yet (hl.device, hl.gesture, hl.notification.create,
// hl.dsp.group.lock, ...): a named stub that can be indexed and called. Called, it warns once;
// under hl.dsp it gives back a dispatcher that does nothing, elsewhere another stub.
static void pushNamedStub(lua_State* L, Config* c, const std::string& name);
static int stubIndex(lua_State* L) {
    std::string name = lua_tostring(L, lua_upvalueindex(2));
    pushNamedStub(L, self(L), name + "." + luaL_checkstring(L, 2));
    return 1;
}
static int stubCall(lua_State* L) {
    Config* c = self(L);
    std::string name = lua_tostring(L, lua_upvalueindex(2));
    static std::set<std::string> warned;
    if (warned.insert(name).second) c->warn(std::format("hl.{} is not supported on macOS yet and does nothing", name));
    if (name.starts_with("dsp.")) pushDsp(L, c, "pass", "");
    else pushNamedStub(L, c, name + "()");
    return 1;
}
static void pushNamedStub(lua_State* L, Config* c, const std::string& name) {
    lua_newtable(L);
    lua_newtable(L);
    lua_pushlightuserdata(L, c);
    lua_pushstring(L, name.c_str());
    lua_pushcclosure(L, stubIndex, 2);
    lua_setfield(L, -2, "__index");
    lua_pushlightuserdata(L, c);
    lua_pushstring(L, name.c_str());
    lua_pushcclosure(L, stubCall, 2);
    lua_setfield(L, -2, "__call");
    lua_setmetatable(L, -2);
}
static int hlIndex(lua_State* L) { // __index on the hl, hl.dsp, hl.dsp.window... tables
    std::string prefix = lua_tostring(L, lua_upvalueindex(2));
    pushNamedStub(L, self(L), prefix + luaL_checkstring(L, 2));
    return 1;
}

static void setFn(lua_State* L, Config* c, const char* name, lua_CFunction fn) {
    lua_pushlightuserdata(L, c);
    lua_pushcclosure(L, fn, 1);
    lua_setfield(L, -2, name);
}
static void setFn2(lua_State* L, Config* c, const char* name, lua_CFunction fn, const char* tag) {
    lua_pushlightuserdata(L, c);
    lua_pushstring(L, tag);
    lua_pushcclosure(L, fn, 2);
    lua_setfield(L, -2, name);
}
static void setUnknownHandler(lua_State* L, Config* c, const char* prefix) {
    lua_newtable(L);
    lua_pushlightuserdata(L, c);
    lua_pushstring(L, prefix);
    lua_pushcclosure(L, hlIndex, 2);
    lua_setfield(L, -2, "__index");
    lua_setmetatable(L, -2);
}

void Config::closeLua() {
    if (m_lua) lua_close(m_lua);
    m_lua = nullptr;
}

void Config::loadLua() {
    lua_State* L = luaL_newstate();
    m_lua = L;
    luaL_openlibs(L);
    lua_newtable(L); // hl
    setFn(L, this, "config", hConfig);
    setFn(L, this, "get_config", hGetConfig);
    setFn(L, this, "bind", hBind);
    setFn(L, this, "unbind", hUnbind);
    setFn(L, this, "define_submap", hDefineSubmap);
    setFn(L, this, "curve", hCurve);
    setFn(L, this, "animation", hAnimation);
    setFn(L, this, "window_rule", hWindowRule);
    setFn(L, this, "env", hEnv);
    setFn(L, this, "exec_cmd", hExecCmd);
    setFn(L, this, "on", hOn);
    setFn(L, this, "dispatch", hDispatch);
    setFn(L, this, "load", hLoad);
    setFn(L, this, "version", hVersion);
    setFn2(L, this, "monitor", hStore, "monitor");
    setFn2(L, this, "workspace_rule", hStore, "workspace");
    setUnknownHandler(L, this, ""); // device, gesture, permission, layer_rule, timer, notification, get_* ...

    lua_newtable(L); // hl.dsp
    setFn(L, this, "exec_cmd", dExec);
    setFn(L, this, "exec_raw", dExec);
    setFn(L, this, "exit", dExit);
    setFn(L, this, "reload_config", dReload);
    setFn(L, this, "submap", dSubmap);
    setFn(L, this, "layout", dLayout);
    setFn(L, this, "focus", dFocus);
    setFn(L, this, "no_op", dNoop);
    lua_newtable(L); // hl.dsp.window
    setFn(L, this, "close", dClose);
    setFn(L, this, "kill", dClose);
    setFn(L, this, "float", dFloat);
    setFn(L, this, "fullscreen", dFullscreen);
    setFn(L, this, "pseudo", dPseudo);
    setFn(L, this, "move", dMove);
    setFn(L, this, "swap", dSwap);
    setFn(L, this, "center", dCenter);
    setFn(L, this, "pin", dPin);
    setFn(L, this, "cycle_next", dCycle);
    setFn(L, this, "resize", dResize);
    setFn(L, this, "drag", dDrag);
    setUnknownHandler(L, this, "dsp.window.");
    lua_setfield(L, -2, "window");
    lua_newtable(L); // hl.dsp.workspace
    setFn(L, this, "toggle_special", dToggleSpecial);
    setUnknownHandler(L, this, "dsp.workspace.");
    lua_setfield(L, -2, "workspace");
    lua_newtable(L); // hl.dsp.group
    setFn(L, this, "toggle", dGroupToggle);
    setFn(L, this, "next", dGroupNext);
    setFn(L, this, "prev", dGroupPrev);
    setFn(L, this, "active", dGroupActive);
    setFn(L, this, "move_window", dGroupMove);
    setUnknownHandler(L, this, "dsp.group.");
    lua_setfield(L, -2, "group");
    setUnknownHandler(L, this, "dsp.");
    lua_setfield(L, -2, "dsp");
    lua_setglobal(L, "hl");
    lua_pushcfunction(L, hPrint);
    lua_setglobal(L, "print");

    // let `require` find modules next to hyprland.lua, like Hyprland
    const std::string dir = std::filesystem::path(m_path).parent_path().string();
    lua_getglobal(L, "package");
    lua_getfield(L, -1, "path");
    std::string pp = std::format("{0}/?.lua;{0}/?/init.lua;{1}", dir, lua_tostring(L, -1));
    lua_pop(L, 1);
    lua_pushstring(L, pp.c_str());
    lua_setfield(L, -2, "path");
    lua_pop(L, 1);

    if (!std::filesystem::exists(m_path)) return;
    if (luaL_loadfile(L, m_path.c_str()) != LUA_OK || lua_pcall(L, 0, 0, 0) != LUA_OK) {
        m_errors.push_back(lua_tostring(L, -1));
        lua_pop(L, 1);
    }
}

std::string Config::runLuaRef(int ref) {
    if (!m_lua || ref < 0) return "no Lua state";
    lua_rawgeti(m_lua, LUA_REGISTRYINDEX, ref);
    if (lua_pcall(m_lua, 0, 0, 0) != LUA_OK) {
        std::string e = lua_tostring(m_lua, -1);
        lua_pop(m_lua, 1);
        log(LogLevel::Warn, "bind: {}", e);
        return e;
    }
    return "ok";
}

std::string Config::evalLua(const std::string& expr) {
    if (!m_lua) return "not a Lua config";
    std::string code = "return " + expr;
    if (luaL_loadstring(m_lua, code.c_str()) != LUA_OK) {
        lua_pop(m_lua, 1);
        if (luaL_loadstring(m_lua, expr.c_str()) != LUA_OK) { std::string e = lua_tostring(m_lua, -1); lua_pop(m_lua, 1); return e; }
    }
    if (lua_pcall(m_lua, 0, 1, 0) != LUA_OK) { std::string e = lua_tostring(m_lua, -1); lua_pop(m_lua, 1); return e; }
    std::string reply = "ok";
    if (lua_isfunction(m_lua, -1)) { // a dispatcher, as in hyprctl dispatch 'hl.dsp.exit()'
        if (lua_pcall(m_lua, 0, 1, 0) != LUA_OK) reply = lua_tostring(m_lua, -1);
        else if (lua_isboolean(m_lua, -1) && !lua_toboolean(m_lua, -1)) reply = "dispatcher failed";
    }
    lua_pop(m_lua, 1);
    return reply;
}

void Config::runStartHooks() {
    for (int ref : m_startHooks) runLuaRef(ref);
}

} // namespace hm
