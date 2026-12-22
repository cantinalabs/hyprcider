#pragma once
// shared by the lua files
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

// lives as long as the lua state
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
        std::chrono::steady_clock::time_point created, since; // when the countdown started
        double      left = 0;                                 // ms left at that point
    };
    std::map<long long, Sub>          subs;
    std::map<long long, Timer>        timers;
    std::map<long long, Notification> notes;
    long long serial = 0;
    struct Event { std::string name; std::function<int(lua_State*)> args; };
    std::vector<Event> queue;
    bool draining = false;
};

inline Config* self(lua_State* L) { return *(Config**)lua_getextraspace(L); }

std::string                luaText(lua_State* L, int idx);
std::optional<std::string> optStr(lua_State* L, int t, const char* k);
std::optional<double>      optNum(lua_State* L, int t, const char* k);
std::optional<bool>        optBool(lua_State* L, int t, const char* k);
// note the mistake and keep going
int  luaMistake(lua_State* L, const std::string& what);
// pcall with a time limit
std::optional<std::string> luaCall(lua_State* L, int args, int results, int ms, const char* what);

// value to dispatcher text
std::optional<std::string> windowSelector(lua_State* L, int idx);
std::optional<std::string> monitorSelector(lua_State* L, int idx);
std::optional<std::string> workspaceSelector(lua_State* L, int idx);
std::optional<std::string> optSelector(lua_State* L, int t, const char* k, std::optional<std::string> (*read)(lua_State*, int));

void registerDispatchers(lua_State* L);   // adds dsp to the table on top
void registerObjects(lua_State* L);       // same for the get functions and events
std::string execRules(lua_State* L, int idx); // rules from a table
bool isDispatcher(lua_State* L, int idx, std::string& name, std::string& arg); // made by hl.dsp
int  pushResult(lua_State* L, const std::string& reply);
void pushNamedStub(lua_State* L, const std::string& name);
void setUnknownHandler(lua_State* L, const char* prefix);
inline void setFn(lua_State* L, const char* name, lua_CFunction fn) { lua_pushcfunction(L, fn); lua_setfield(L, -2, name); }
void pushKeybind(lua_State* L, uint64_t serial);
void pushRule(lua_State* L, uint64_t serial, bool workspace);

} // namespace hm
