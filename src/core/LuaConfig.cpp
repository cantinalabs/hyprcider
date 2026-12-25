// the hl api for hyprland.lua
// things a mac cant do load with a warning
#include "Log.hpp"
#include "Lua.hpp"
#include "WindowManager.hpp"
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <hyprlang.hpp>
#include <set>

namespace hm {

std::string luaText(lua_State* L, int idx) {
    size_t n = 0;
    const char* s = luaL_tolstring(L, idx, &n);
    std::string r(s, n);
    lua_pop(L, 1);
    return r;
}
std::optional<std::string> optStr(lua_State* L, int t, const char* k) {
    lua_getfield(L, t, k);
    std::optional<std::string> r;
    if (!lua_isnil(L, -1)) r = luaText(L, -1);
    lua_pop(L, 1);
    return r;
}
std::optional<double> optNum(lua_State* L, int t, const char* k) {
    lua_getfield(L, t, k);
    std::optional<double> r;
    if (lua_isnumber(L, -1)) r = lua_tonumber(L, -1);
    lua_pop(L, 1);
    return r;
}
std::optional<bool> optBool(lua_State* L, int t, const char* k) {
    lua_getfield(L, t, k);
    std::optional<bool> r;
    if (!lua_isnil(L, -1)) r = lua_toboolean(L, -1);
    lua_pop(L, 1);
    return r;
}

int luaMistake(lua_State* L, const std::string& what) {
    luaL_where(L, 1);
    self(L)->luaError(lua_tostring(L, -1) + what);
    lua_pop(L, 1);
    return 0;
}

// an endless loop would lock up the keyboard
static std::chrono::steady_clock::time_point g_deadline = std::chrono::steady_clock::time_point::max();
static void watchdog(lua_State* L, lua_Debug*) {
    if (std::chrono::steady_clock::now() > g_deadline) luaL_error(L, "[Lua] execution timed out");
}
std::optional<std::string> luaCall(lua_State* L, int args, int results, int ms, const char* what) {
    const auto before = g_deadline;
    g_deadline = std::min(before, std::chrono::steady_clock::now() + std::chrono::milliseconds(ms));
    const int rc = lua_pcall(L, args, results, 0);
    g_deadline = before;
    if (rc == LUA_OK) return std::nullopt;
    std::string e = luaText(L, -1);
    lua_pop(L, 1);
    self(L)->luaError(std::format("{}: {}", what, e));
    return e;
}

// lua value to config text
static std::string confText(lua_State* L, int idx) {
    idx = lua_absindex(L, idx);
    switch (lua_type(L, idx)) {
        case LUA_TBOOLEAN: return lua_toboolean(L, idx) ? "true" : "false";
        case LUA_TNUMBER:
            if (lua_isinteger(L, idx)) return std::to_string(lua_tointeger(L, idx));
            return std::format("{}", lua_tonumber(L, idx));
        case LUA_TTABLE: {
            // gradient or a plain list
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
        default: return luaText(L, idx);
    }
}

static bool isLeafTable(lua_State* L, int idx) {
    lua_getfield(L, idx, "colors");
    bool grad = !lua_isnil(L, -1);
    lua_pop(L, 1);
    return grad || lua_rawlen(L, idx) > 0;
}

// nested tables to option names
static void collect(lua_State* L, int idx, const std::string& prefix, bool inCol, std::vector<std::pair<std::string, std::string>>& out) {
    idx = lua_absindex(L, idx);
    lua_pushnil(L);
    while (lua_next(L, idx)) {
        if (lua_type(L, -2) == LUA_TSTRING) {
            const std::string key = lua_tostring(L, -2), name = prefix.empty() ? key : prefix + (inCol ? "." : ":") + key;
            if (lua_istable(L, -1) && !isLeafTable(L, -1)) collect(L, -1, name, key == "col", out);
            else out.emplace_back(name, confText(L, -1));
        }
        lua_pop(L, 1);
    }
}

// top level hl functions
// more than one key means a chord
struct Keys { uint32_t mods = 0; std::string key; std::vector<std::string> chord; };
static Keys parseKeys(const std::string& s) {
    static const std::set<std::string> MODS = {"SUPER", "SHIFT", "CTRL", "CONTROL", "ALT", "CAPS", "META", "WIN", "LOGO", "MOD1", "MOD2", "MOD3", "MOD4", "MOD5"};
    auto parts = splitArgs(s, '+');
    Keys k;
    std::string mods;
    for (size_t i = 0; i < parts.size(); ++i) {
        std::string up = parts[i];
        std::ranges::transform(up, up.begin(), [](unsigned char c) { return std::toupper(c); });
        if (i + 1 < parts.size() && MODS.contains(up)) mods += parts[i] + " ";
        else if (!parts[i].empty() || i + 1 == parts.size()) k.chord.push_back(parts[i]);
    }
    k.mods = parseMods(mods);
    k.key  = bindKey(k.chord.back());
    if (k.chord.size() > 1) {
        k.key.clear();
        for (auto& c : k.chord) k.key += (k.key.empty() ? "" : "&") + normalizeKey(c);
    }
    return k;
}

static int hBind(lua_State* L) {
    Config* c = self(L);
    const std::string keys = luaL_checkstring(L, 1);
    if (!lua_isfunction(L, 2)) return luaMistake(L, std::format("hl.bind(\"{}\"): the second argument must be a dispatcher or function", keys));
    const Keys k = parseKeys(keys);
    Bind b;
    b.mods = k.mods;
    b.modsText = modsToString(k.mods);
    b.shownKeys = keys;
    b.dispatcher = "lua";
    b.shownDispatcher = "lua";
    if (isDispatcher(L, 2, b.shownDispatcher, b.shownArg) && b.shownDispatcher.empty()) b.shownDispatcher = "lua";
    if (lua_istable(L, 3)) {
        auto flag = [&](const char* name) { return optBool(L, 3, name).value_or(false); };
        b.click         = flag("click");
        b.drag          = flag("drag");
        b.release       = flag("release") || b.click || b.drag;
        b.repeat        = flag("repeating");
        b.locked        = flag("locked");
        b.nonConsuming  = flag("non_consuming");
        b.autoConsuming = flag("auto_consuming");
        b.transparent   = flag("transparent");
        b.ignoreMods    = flag("ignore_mods");
        b.longPress     = flag("long_press");
        b.mouse         = flag("mouse");
        b.submapUniversal = flag("submap_universal");
        b.description   = optStr(L, 3, "description").value_or(optStr(L, 3, "desc").value_or(""));
        const char* wrong = b.click && b.drag ? "click and drag are exclusive" : (b.longPress || b.release) && b.repeat ? "long_press / release is incompatible with repeat"
                          : b.mouse && (b.repeat || b.release || b.locked) ? "mouse is exclusive" : nullptr;
        if (wrong) return luaMistake(L, std::format("hl.bind(\"{}\"): {}", keys, wrong));
    }
    b.arg = b.description.empty() ? keys : b.description;
    b.multiKey = k.chord.size() > 1;
    lua_pushvalue(L, 2);
    b.luaRef = luaL_ref(L, LUA_REGISTRYINDEX);
    if (auto err = c->addBind(b, k.key)) return luaMistake(L, std::format("hl.bind(\"{}\"): {}", keys, *err));
    pushKeybind(L, c->lastBind());
    return 1;
}

static int hGesture(lua_State* L) {
    if (!lua_istable(L, 1)) return luaMistake(L, "hl.gesture: expected a table");
    Gesture g;
    g.fingers   = (int)optNum(L, 1, "fingers").value_or(0);
    g.direction = optStr(L, 1, "direction").value_or("");
    g.mods      = parseMods(optStr(L, 1, "mods").value_or(optStr(L, 1, "mod").value_or("")));
    lua_getfield(L, 1, "action");
    if (lua_isfunction(L, -1)) { g.action = "lua"; g.luaRef = luaL_ref(L, LUA_REGISTRYINDEX); }
    else {
        g.action = lua_isstring(L, -1) ? lua_tostring(L, -1) : "";
        lua_pop(L, 1);
        for (const char* k : {"arg", "workspace_name", "mode"}) if (auto a = optStr(L, 1, k)) g.arg = *a;
    }
    if (auto err = self(L)->addGesture(std::move(g))) return luaMistake(L, "hl.gesture: " + *err);
    return 0;
}

static int hUnbind(lua_State* L) {
    const std::string keys = luaL_checkstring(L, 1);
    if (keys == "all") { self(L)->removeAllBinds(); return 0; }
    const Keys k = parseKeys(keys);
    self(L)->removeBinds(k.mods, k.key);
    return 0;
}

static int hDefineSubmap(lua_State* L) {
    Config* c = self(L);
    std::string name = luaL_checkstring(L, 1);
    const int fn = lua_isfunction(L, 2) ? 2 : 3; // name and optional reset then the function
    luaL_checktype(L, fn, LUA_TFUNCTION);
    std::string prev = c->submapContext();
    c->setSubmapContext(name == "reset" ? "" : name, fn == 3 && lua_isstring(L, 2) ? lua_tostring(L, 2) : "");
    lua_pushvalue(L, fn);
    luaCall(L, 0, 0, 2000, std::format("hl.define_submap(\"{}\")", name).c_str());
    c->setSubmapContext(prev);
    return 0;
}

static void changed(Config* c) { if (c->wm) c->wm->configChanged(); }

static int hConfig(lua_State* L) {
    luaL_checktype(L, 1, LUA_TTABLE);
    Config* c = self(L);
    std::vector<std::pair<std::string, std::string>> options;
    collect(L, 1, "", false, options);
    for (auto& [k, v] : options) if (auto err = c->keyword(k, v)) c->error(std::format("hl.config: {}", *err));
    changed(self(L));
    return 0;
}

// ours and not in hyprland
static int hMonitorSetup(lua_State* L) {
    Config* c = self(L);
    luaL_checktype(L, 1, LUA_TTABLE);
    std::string displays;
    lua_getfield(L, 1, "displays");
    if (lua_istable(L, -1)) for (lua_Integer i = 1; i <= (lua_Integer)lua_rawlen(L, -1); ++i) {
        lua_rawgeti(L, -1, i);
        displays += (i > 1 ? " + " : "") + luaText(L, -1);
        lua_pop(L, 1);
    } else if (lua_isstring(L, -1)) displays = lua_tostring(L, -1);
    lua_pop(L, 1);
    std::vector<std::pair<std::string, std::string>> options;
    lua_getfield(L, 1, "config");
    if (lua_istable(L, -1)) collect(L, -1, "", false, options);
    lua_pop(L, 1);
    if (displays.empty() || options.empty()) c->error("hl.monitor_setup: needs displays and config");
    else for (auto& [k, v] : options) if (auto err = c->addSetup(displays, k, v)) c->error("hl.monitor_setup: " + *err);
    changed(c);
    return 0;
}

static int hGetConfig(lua_State* L) {
    Config* c = self(L);
    std::string n = luaL_checkstring(L, 1);
    auto d = c->describeOption(n, false, true);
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
    pushRule(L, c->addRule(r), false);
    changed(c);
    return 1;
}

static int hEnv(lua_State* L) { self(L)->addEnv(luaL_checkstring(L, 1), luaL_checkstring(L, 2)); return 0; }

// table rules to config text
std::string execRules(lua_State* L, int idx) {
    std::string out;
    if (!lua_istable(L, idx)) return out;
    lua_pushnil(L);
    while (lua_next(L, idx)) {
        if (lua_type(L, -2) == LUA_TSTRING) {
            const std::string k = lua_tostring(L, -2);
            if (!isRuleEffect(k)) self(L)->error(std::format("exec_cmd: unknown rule '{}'", k));
            else out += (out.empty() ? "" : "; ") + k + " " + (lua_isboolean(L, -1) ? (lua_toboolean(L, -1) ? "on" : "off") : confText(L, -1));
        }
        lua_pop(L, 1);
    }
    return out.empty() ? out : "[" + out + "] ";
}

static int hExecCmd(lua_State* L) {
    Config* c = self(L);
    const std::string cmd = execRules(L, 2) + luaL_checkstring(L, 1);
    if (c->dispatchHook) {
        if (auto why = linuxOnlyReason(cmd); c->starting && !why.empty()) c->warn(std::format("skipped exec: {} ({})", cmd, why));
        else c->dispatchHook("exec", cmd, "");
    } else c->addExec(cmd, false);
    return 0;
}

static int hDispatch(lua_State* L) {
    if (!lua_isfunction(L, 1)) return luaMistake(L, "hl.dispatch: expected a dispatcher, e.g. hl.dsp.window.close()");
    lua_settop(L, 1);
    lua_call(L, 0, 1);
    return lua_isnil(L, -1) ? pushResult(L, "ok") : 1;
}

static int hStore(lua_State* L) { // monitor and workspace rules
    Config* c = self(L);
    std::string what = lua_tostring(L, lua_upvalueindex(1));
    changed(c);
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
        pushRule(L, c->addWorkspaceRule(std::move(r)), true);
        return 1;
    }
    lua_newtable(L);
    return 1;
}

static int hLoad(lua_State* L) { // hl.load
    Config* c = self(L);
    std::filesystem::path p = luaL_checkstring(L, 1);
    if (p.string().starts_with("~/")) if (const char* h = std::getenv("HOME")) p = std::string(h) + p.string().substr(1);
    if (p.is_relative()) p = std::filesystem::path(c->path()).parent_path() / p;
    c->onSource(p.string());
    if (luaL_loadfile(L, p.c_str()) == LUA_OK) luaCall(L, 0, 0, 5000, std::format("hl.load(\"{}\")", p.string()).c_str());
    else {
        c->error(std::format("hl.load(\"{}\"): {}", p.string(), lua_tostring(L, -1)));
        lua_pop(L, 1);
    }
    return 0;
}

static int hVersion(lua_State* L) { lua_pushstring(L, "0.57.2-hyprcider+hyprmac"); return 1; } // older configs look for hyprmac
static int hPrint(lua_State* L) {
    std::string out;
    for (int i = 1; i <= lua_gettop(L); ++i) out += (i > 1 ? "\t" : "") + luaText(L, i);
    log(LogLevel::Info, "[lua] {}", out);
    return 0;
}

static int hNothing(lua_State*) { return 0; } // linux only

// stub for things we dont have
// warns once when called
static int stubIndex(lua_State* L) {
    std::string name = lua_tostring(L, lua_upvalueindex(1));
    pushNamedStub(L, name + "." + luaL_checkstring(L, 2));
    return 1;
}
static int stubCall(lua_State* L) {
    Config* c = self(L);
    std::string name = lua_tostring(L, lua_upvalueindex(1));
    static std::set<std::string> warned;
    if (warned.insert(name).second) c->warn(std::format("hl.{} is not supported on macOS and does nothing", name));
    if (name.starts_with("dsp.")) lua_pushcfunction(L, hNothing);
    else pushNamedStub(L, name + "()");
    return 1;
}
void pushNamedStub(lua_State* L, const std::string& name) {
    lua_newtable(L);
    lua_newtable(L);
    lua_pushstring(L, name.c_str());
    lua_pushcclosure(L, stubIndex, 1);
    lua_setfield(L, -2, "__index");
    lua_pushstring(L, name.c_str());
    lua_pushcclosure(L, stubCall, 1);
    lua_setfield(L, -2, "__call");
    lua_setmetatable(L, -2);
}
static int hlIndex(lua_State* L) { // index on the hl tables
    if (lua_type(L, 2) != LUA_TSTRING) return 0;
    pushNamedStub(L, std::string(lua_tostring(L, lua_upvalueindex(1))) + lua_tostring(L, 2));
    return 1;
}
void setUnknownHandler(lua_State* L, const char* prefix) {
    lua_newtable(L);
    lua_pushstring(L, prefix);
    lua_pushcclosure(L, hlIndex, 1);
    lua_setfield(L, -2, "__index");
    lua_setmetatable(L, -2);
}

void Config::closeLua() {
    m_luaLife.reset(); // stop everything before closing the state
    if (m_lua) lua_close(m_lua);
    m_lua = nullptr;
}

void Config::luaError(const std::string& e) {
    if (m_luaLoading) m_errors.push_back(e);
    else log(LogLevel::Warn, "{}", e);
}

void Config::attach(WindowManager* m) {
    wm = m;
    if (wm) for (auto& [ms, fn] : std::exchange(m_waiting, {})) wm->backend().after(ms, std::move(fn));
}

void Config::later(int ms, std::function<void()> fn) { // timers made before we are running
    if (wm) wm->backend().after(ms, std::move(fn));
    else m_waiting.emplace_back(ms, std::move(fn));
}

void Config::loadLua() {
    lua_State* L = luaL_newstate();
    m_lua = L;
    *(Config**)lua_getextraspace(L) = this;
    m_luaLife = std::make_shared<LuaState>();
    m_luaLife->cfg = this;
    lua_sethook(L, watchdog, LUA_MASKCOUNT, 10000);
    luaL_openlibs(L);
    lua_newtable(L);
    for (luaL_Reg f : std::initializer_list<luaL_Reg>{
             {"config", hConfig}, {"monitor_setup", hMonitorSetup}, {"get_config", hGetConfig}, {"bind", hBind}, {"unbind", hUnbind}, {"gesture", hGesture}, {"define_submap", hDefineSubmap}, {"curve", hCurve}, {"animation", hAnimation},
             {"window_rule", hWindowRule}, {"env", hEnv}, {"exec_cmd", hExecCmd}, {"dispatch", hDispatch}, {"load", hLoad}, {"version", hVersion},
             {"clear_crashed_lockscreen", hNothing}, {"exec_scheduled_prop_refresh_immediately", hNothing}})
        setFn(L, f.name, f.func);
    for (const char* what : {"monitor", "workspace_rule"}) {
        lua_pushstring(L, what);
        lua_pushcclosure(L, hStore, 1);
        lua_setfield(L, -2, what);
    }
    registerObjects(L);
    registerDispatchers(L);
    setUnknownHandler(L, ""); // device and so on
    lua_setglobal(L, "hl");
    lua_pushcfunction(L, hPrint);
    lua_setglobal(L, "print");

    // let require find files next to the config
    const std::string dir = std::filesystem::path(m_path).parent_path().string();
    lua_getglobal(L, "package");
    lua_getfield(L, -1, "path");
    std::string pp = std::format("{0}/?.lua;{0}/?/init.lua;{1}", dir, lua_tostring(L, -1));
    lua_pop(L, 1);
    lua_pushstring(L, pp.c_str());
    lua_setfield(L, -2, "path");
    lua_pop(L, 1);

    if (!std::filesystem::exists(m_path)) return;
    m_luaLoading = true;
    if (luaL_loadfile(L, m_path.c_str()) != LUA_OK) {
        m_errors.push_back(lua_tostring(L, -1));
        lua_pop(L, 1);
    } else {
        const size_t n = m_errors.size();
        if (auto e = luaCall(L, 0, 0, 5000, "")) { m_errors.resize(n); m_errors.push_back(*e); }
    }
    m_luaLoading = false;
}

// the bind can say the key should pass through
std::string Config::runLuaRef(int ref, bool* pass) {
    if (!m_lua || ref < 0) return "no Lua state";
    lua_rawgeti(m_lua, LUA_REGISTRYINDEX, ref);
    if (auto e = luaCall(m_lua, 0, 1, 1000, "bind")) return *e;
    std::string r = "ok";
    if (lua_istable(m_lua, -1)) {
        if (pass) *pass = optBool(m_lua, -1, "pass_event").value_or(false);
        if (!optBool(m_lua, -1, "ok").value_or(true)) r = optStr(m_lua, -1, "error").value_or("failed");
    }
    lua_pop(m_lua, 1);
    return r;
}

std::string Config::evalLua(const std::string& expr, bool show) {
    if (!m_lua) return "not a Lua config";
    if (luaL_loadstring(m_lua, ("return " + expr).c_str()) != LUA_OK) {
        lua_pop(m_lua, 1);
        if (luaL_loadstring(m_lua, expr.c_str()) != LUA_OK) { std::string e = lua_tostring(m_lua, -1); lua_pop(m_lua, 1); return e; }
    }
    if (auto e = luaCall(m_lua, 0, 1, 2000, "eval")) return *e;
    if (show && !lua_isnil(m_lua, -1)) {
        std::string said = luaL_tolstring(m_lua, -1, nullptr);
        lua_pop(m_lua, 2);
        return said;
    }
    if (lua_isfunction(m_lua, -1)) // it was a dispatcher so run it
        if (auto e = luaCall(m_lua, 0, 1, 2000, "dispatch")) return *e;
    std::string reply = "ok";
    if (lua_istable(m_lua, -1) && !optBool(m_lua, -1, "ok").value_or(true)) reply = optStr(m_lua, -1, "error").value_or("failed");
    lua_pop(m_lua, 1);
    return reply;
}

} // namespace hm
