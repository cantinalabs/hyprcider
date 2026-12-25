#pragma once
#include "Bezier.hpp"
#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace Hyprlang { class CConfig; }
struct lua_State;

namespace hm {

class  WindowManager;
struct LuaState;

// same bits as hyprland
enum Mod : uint32_t { MOD_SHIFT = 1 << 0, MOD_CAPS = 1 << 1, MOD_CTRL = 1 << 2, MOD_ALT = 1 << 3,
                      MOD_MOD2 = 1 << 4, MOD_MOD3 = 1 << 5, MOD_SUPER = 1 << 6, MOD_MOD5 = 1 << 7 };
uint32_t    parseMods(const std::string& s);
std::string modsToString(uint32_t mods);
std::string normalizeKey(const std::string& k); // lower case xkb name
std::string keyForCode(int xkbCode);            // empty when a mac doesnt have the key
int         codeForKey(const std::string& key); // the other way or 0
std::string bindKey(const std::string& key);   // same but also takes code numbers
bool        knownDispatcher(const std::string& name);

struct Bind {
    uint32_t    mods = 0;
    std::string modsText; // as written in the config
    std::string key;      // lower case key name
    std::string dispatcher, arg, submap = "", description;
    bool        locked = false, release = false, repeat = false, mouse = false, nonConsuming = false,
         transparent = false, ignoreMods = false, longPress = false, click = false, drag = false, multiKey = false,
         submapUniversal = false, catchAll = false, autoConsuming = false, // only eats the key if it worked
         enabled = true;
    std::string physKey;     // us name of the key for code binds
    int         keycode = 0;
    std::vector<std::string> chordMods, chordKeys; // key chords
    std::string submapReset; // submap to go to after a bind
    uint64_t    serial = 0;
    std::string shownKeys, shownDispatcher, shownArg; // what the lua bind does for the settings window
    int luaRef = -1; // lua function to call
};

struct AnimationNode {
    std::string name, parent;
    bool        overridden = false;
    bool        enabled    = true;
    float       speed      = 8.f; // in tenths of a second
    std::string curve      = "default"; // bezier or spring name
    std::string style;
};

// final values after inheritance
struct AnimationSpec {
    bool                enabled = true;
    double              durationMs = 800;
    std::string         curve = "default", style;
    std::vector<double> samples; // sampled curve
    bool                interim = false; // mid drag so dont check the size yet
};

struct WindowRule {
    std::vector<std::pair<std::string, std::string>> matches; // prop to regex
    std::vector<std::pair<std::string, std::string>> effects; // effect to value
    std::string source; // original line
    std::string name;
    bool        enabled = true;
    uint64_t    serial = 0;
};

struct WorkspaceRule {
    std::string selector, monitor, onCreatedEmpty, defaultName, layout;
    std::optional<std::array<double, 4>> gapsIn, gapsOut;
    std::optional<double> borderSize;
    std::optional<bool>   border, rounding, isDefault, persistent;
    std::map<std::string, std::string> layoutOpts;
    bool        enabled = true;
    uint64_t    serial = 0;
    // false for an unknown field
    bool        set(const std::string& key, const std::string& value);
};

// a trackpad swipe or pinch
struct Gesture {
    int         fingers = 0;
    std::string direction, action, arg;
    uint32_t    mods   = 0;
    int         luaRef = -1; // lua function to call
    bool        fits(int count, char dir, uint32_t held) const;
};

struct MonitorRule {
    std::string output;
    std::array<double, 4> reserved{}; // top right bottom left
};

// a connected display
struct Display {
    std::string name, description;
    bool        builtin = false;
};

// an option that only applies with some displays
// displays is laptop external multiple or names joined with +
struct SetupOption { std::string displays, option, value; }; // empty value goes back to the usual one
enum class SetupKind { Laptop, External, Multiple, Exact };
SetupKind   setupKind(const std::string& displays);
bool        setupMatches(const std::string& displays, const std::vector<Display>& on);
std::string setupName(const std::vector<Display>& on); // names them all

struct ExecLine {
    std::string cmd;
    bool        once = false;
    std::string skippedBecause; // set when we skip it on mac
};

class Config {
  public:
    explicit Config(std::string path);
    ~Config();

    // returns the errors
    std::vector<std::string> load();
    // hyprctl keyword
    std::optional<std::string> keyword(const std::string& name, const std::string& value);
    static std::string         currentName(const std::string& option); // hyprmac: is now hyprcider:

    // display setups
    std::optional<std::string> addSetup(const std::string& displays, const std::string& option, const std::string& value);
    void                       setDisplays(const std::vector<Display>& on); // puts their options on top
    const std::vector<Display>& displays() const { return m_displays; }
    const std::vector<SetupOption>& setups() const { return m_setups; }
    std::map<std::string, std::string> setupFor(const std::vector<Display>& on) const;
    const std::map<std::string, std::string>& setupInUse() const { return m_inUse; }
    std::string                text(const std::string& option) const;  // as written in a config
    std::string                usual(const std::string& option) const { auto it = m_usual.find(option); return it == m_usual.end() ? text(option) : it->second; } // without the setup

    // hyprland.lua
    bool        isLua() const { return m_path.ends_with(".lua"); }
    // how binds reach the dispatchers
    std::function<std::string(const std::string&, const std::string&, const std::string&)> dispatchHook;
    bool starting = false; // true while hyprland.start runs
    std::string runLuaRef(int ref, bool* pass = nullptr); // pass means the app gets the key too
    std::string evalLua(const std::string& expr, bool show = false);
    WindowManager* wm = nullptr;
    void        attach(WindowManager* m);
    void        later(int ms, std::function<void()> fn);
    lua_State*  luaState() const { return m_lua; }
    const std::shared_ptr<LuaState>& lua() const { return m_luaLife; }
    bool        luaListens(const std::string& event) const; // hl.on
    void        luaEvent(const std::string& name, std::function<int(lua_State*)> args);
    void        luaEventNow(const std::string& name);
    void        luaError(const std::string& e);           // goes to the error bar while loading and the log later
    // filled in by lua
    std::optional<std::string> addBind(Bind b, const std::string& key); // reads the key into b
    void        removeBinds(uint32_t mods, const std::string& key);
    void        removeAllBinds() { m_binds.clear(); }
    void        removeBind(uint64_t serial) { std::erase_if(m_binds, [&](const Bind& b) { return b.serial == serial; }); }
    Bind*       bindWith(uint64_t serial) { for (auto& b : m_binds) if (b.serial == serial) return &b; return nullptr; }
    uint64_t    lastBind() const { return m_bindSerial; }
    void        setSubmapContext(const std::string& s, const std::string& reset = "") { m_currentSubmap = s; m_submapReset = reset; }
    const std::string& submapContext() const { return m_currentSubmap; }
    uint64_t    addRule(WindowRule r); // returns its serial
    WindowRule* ruleNamed(const std::string& name);
    uint64_t    addWorkspaceRule(WorkspaceRule r) { r.serial = ++m_ruleSerial; m_workspaceRules.push_back(std::move(r)); return m_ruleSerial; }
    std::vector<WorkspaceRule>& mutableWorkspaceRules() { return m_workspaceRules; }
    std::vector<WindowRule>&    mutableRules() { return m_rules; }
    void        addMonitorRule(MonitorRule r) { m_monitorRules.push_back(std::move(r)); }
    void        addExec(const std::string& cmd, bool once);
    void        addEnv(const std::string& k, const std::string& v) { m_env.emplace_back(k, v); }
    void        error(std::string e) { m_errors.push_back(std::move(e)); }
    BezierTable& curves() { return m_beziers; }
    std::optional<std::string> setAnimation(const std::string& leaf, bool enabled, double speed, const std::string& curve, const std::string& style);

    int64_t                       getInt(const char* name) const;
    double                        getFloat(const char* name) const;
    std::string                   getStr(const char* name) const;
    std::pair<double, double>     getVec2(const char* name) const;
    // css style gaps
    std::array<double, 4>         getGaps(const char* name) const;
    // text for hyprctl getoption
    std::optional<std::string>    describeOption(const std::string& name, bool json, bool raw = false) const; // raw keeps gaps and colors as written
    std::string                   descriptions() const;

    AnimationSpec                 animation(const std::string& name) const;
    const auto&                   animationNodes() const { return m_anims; }
    const BezierTable&            beziers() const { return m_beziers; }
    const std::vector<Bind>&      binds() const { return m_binds; }
    const std::vector<WindowRule>& windowRules() const { return m_rules; }
    const std::vector<WorkspaceRule>& workspaceRules() const { return m_workspaceRules; }
    const std::vector<MonitorRule>&   monitorRules() const { return m_monitorRules; }
    const std::vector<std::string>&   shutdownExecs() const { return m_shutdown; }
    const std::vector<ExecLine>&  execs() const { return m_execs; }
    const auto&                   env() const { return m_env; }
    const std::vector<std::string>& monitorLines() const { return m_monitors; }
    const std::vector<std::string>& workspaceLines() const { return m_workspaces; }
    const std::vector<std::string>& warnings() const { return m_warnings; }
    const std::vector<std::string>& errors() const { return m_errors; }
    const std::string&            path() const { return m_path; }
    std::vector<std::string>      sourcedFiles() const { return m_sourced; }

    // called from hyprlang
    std::optional<std::string> onBind(const std::string& cmd, const std::string& v);
    std::optional<std::string> onUnbind(const std::string& v);
    std::optional<std::string> onAnimation(const std::string& v);
    std::optional<std::string> onBezier(const std::string& v);
    std::optional<std::string> onWindowRule(const std::string& v, bool v2);
    std::optional<std::string> onExec(const std::string& v, bool once);
    std::optional<std::string> onSubmap(const std::string& v);
    std::optional<std::string> onEnv(const std::string& v);
    std::optional<std::string> onMonitor(const std::string& v);
    std::optional<std::string> onWorkspace(const std::string& v);
    std::optional<std::string> onSetup(const std::string& v);
    std::optional<std::string> onGesture(const std::string& v);
    std::optional<std::string> addGesture(Gesture g);
    const std::vector<Gesture>& gestures() const { return m_gestures; }
    void                       onShutdown(const std::string& v) { m_shutdown.push_back(v); }
    void                       onSource(const std::string& v) { m_sourced.push_back(v); }
    void                       warn(std::string w) { m_warnings.push_back(std::move(w)); }

  private:
    void createParser();
    void applySettings();
    void loadLua();
    void closeLua();
    void resetCollected();
    void collectRuleBlocks();
    void collectMonitorBlocks();

    std::string                       m_path;
    std::unique_ptr<Hyprlang::CConfig> m_cfg;
    std::vector<Bind>                 m_binds;
    std::string                       m_currentSubmap, m_submapReset;
    uint64_t                          m_bindSerial = 0, m_ruleSerial = 0;
    std::map<std::string, AnimationNode> m_anims;
    BezierTable                       m_beziers;
    std::vector<WindowRule>           m_rules;
    std::vector<WorkspaceRule>        m_workspaceRules;
    std::vector<Gesture>              m_gestures;
    std::vector<MonitorRule>          m_monitorRules;
    std::vector<SetupOption>          m_setups;
    std::vector<Display>              m_displays;
    std::map<std::string, std::string> m_inUse, m_usual; // what the setup set and what it was before
    std::vector<std::string>          m_shutdown;
    std::vector<ExecLine>             m_execs;
    std::vector<std::pair<std::string, std::string>> m_env;
    std::vector<std::string>          m_monitors, m_workspaces, m_warnings, m_errors, m_sourced;
    lua_State*                        m_lua = nullptr;
    std::shared_ptr<LuaState>         m_luaLife;
    bool                              m_luaLoading = false;
    std::vector<std::pair<int, std::function<void()>>> m_waiting;
};

// why we skip an exec line or empty
std::string linuxOnlyReason(const std::string& cmd);

// the example config with a mac note on top
std::string defaultConfigText();
// never overwrites a config
bool        writeDefaultConfig(const std::string& path);

bool isRuleEffect(const std::string& name);
struct ExecRequest { std::string cmd; std::vector<std::pair<std::string, std::string>> rules; };
ExecRequest parseExec(const std::string& line);           // splits off the leading rules
std::string withoutLauncher(const std::string& cmd);      // strips launch wrappers like uwsm
bool        isMediaTool(const std::string& cmd);          // volume brightness or media command
bool isRuleProp(const std::string& name);
std::array<double, 4> parseGaps(const std::string& s); // top right bottom left
std::string trim(std::string s);
std::vector<std::string> splitArgs(const std::string& s, char sep = ',', size_t maxParts = 0);

} // namespace hm
