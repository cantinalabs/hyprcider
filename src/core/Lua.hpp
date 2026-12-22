#pragma once
// Shared by the files behind hyprland.lua: LuaConfig.cpp (loading, options, binds, rules),
// LuaDispatch.cpp (hl.dsp) and LuaObjects.cpp (queries, objects, events, timers, notifications).
#include "Config.hpp"
#include "Window.hpp"
#include <chrono>

extern "C" {
#include "lauxlib.h"
#include "lua.h"
#include "lualib.h"
}

namespace hm {

class WindowManager;

// What lives as long as the Lua state does. Timers hold it weakly: a reload ends them.
struct LuaState {
    Config* cfg = nullptr;
    struct Sub { std::string event; int ref; };
    struct Timer { int ref = -1, ms = 0; bool repeat = false, enabled = true; uint64_t serial = 0; };
    struct Notification {
        std::string text;
        double      timeout = 0, fontSize = 13;
        uint64_t    color = 0;
        int         icon = 6;
        bool        paused = false;
        std::chrono::steady_clock::time_point created, since; // since: when the time left started to run
        double      left = 0;                                 // ms, at `since`
    };
    std::map<long long, Sub>          subs;
    std::map<long long, Timer>        timers;
    std::map<long long, Notification> notes;
    long long serial = 0;
    struct Event { std::string name; std::function<int(lua_State*)> args; };
    std::vector<Event> queue;
    bool draining = false; // asked for
};

inline Config* self(lua_State* L) { return *(Config**)lua_getextraspace(L); }

std::string                luaText(lua_State* L, int idx);
std::optional<std::string> optStr(lua_State* L, int t, const char* k);
std::optional<double>      optNum(lua_State* L, int t, const char* k);
std::optional<bool>        optBool(lua_State* L, int t, const char* k);
// Hyprland notes a mistake in a call and goes on with the next line; so nothing is thrown.
int  luaMistake(lua_State* L, const std::string& what);
// lua_pcall with a time limit. An error is popped, noted and returned.
std::optional<std::string> luaCall(lua_State* L, int args, int results, int ms, const char* what);

// A name, a number or an object as the text the dispatchers understand.
std::optional<std::string> windowSelector(lua_State* L, int idx);
std::optional<std::string> monitorSelector(lua_State* L, int idx);
std::optional<std::string> workspaceSelector(lua_State* L, int idx);
std::optional<std::string> optSelector(lua_State* L, int t, const char* k, std::optional<std::string> (*read)(lua_State*, int));

void registerDispatchers(lua_State* L);   // puts "dsp" in the table on top
void registerObjects(lua_State* L);       // hl.get_*, on, timer, notification, ... likewise
std::string execRules(lua_State* L, int idx); // "[float on; size 800 600] " from a table
bool isDispatcher(lua_State* L, int idx, std::string& name, std::string& arg); // made by hl.dsp
int  pushResult(lua_State* L, const std::string& reply);                       // { ok = ... }
void pushNamedStub(lua_State* L, const std::string& name);
void setUnknownHandler(lua_State* L, const char* prefix);
inline void setFn(lua_State* L, const char* name, lua_CFunction fn) { lua_pushcfunction(L, fn); lua_setfield(L, -2, name); }
void pushKeybind(lua_State* L, uint64_t serial);
void pushRule(lua_State* L, uint64_t serial, bool workspace);

} // namespace hm
