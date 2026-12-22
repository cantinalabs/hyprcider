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

// Same bit values as Hyprland's HL_MODIFIER_* so `hyprctl binds -j` matches.
enum Mod : uint32_t { MOD_SHIFT = 1 << 0, MOD_CAPS = 1 << 1, MOD_CTRL = 1 << 2, MOD_ALT = 1 << 3,
                      MOD_MOD2 = 1 << 4, MOD_MOD3 = 1 << 5, MOD_SUPER = 1 << 6, MOD_MOD5 = 1 << 7 };
uint32_t    parseMods(const std::string& s);
std::string modsToString(uint32_t mods);
std::string normalizeKey(const std::string& k); // xkb-style name, lower case, aliases folded
std::string keyForCode(int xkbCode);            // code:24 -> "q", "" when a Mac has no such key
int         codeForKey(const std::string& key); // the other way round, 0 when there is none
std::string bindKey(const std::string& key);   // the same, and code:N or a plain number over 9 as code:N
bool        knownDispatcher(const std::string& name);

struct Bind {
    uint32_t    mods = 0;
    std::string modsText; // as written, for hyprctl binds
    std::string key;      // lower-cased Hyprland key name: "q", "return", "1", "mouse:272", "code:24"
    std::string dispatcher, arg, submap = "", description;
    bool        locked = false, release = false, repeat = false, mouse = false, nonConsuming = false,
         transparent = false, ignoreMods = false, longPress = false, click = false, drag = false, multiKey = false,
         submapUniversal = false, catchAll = false, autoConsuming = false, // consumes the key only when what it does worked
         enabled = true;
    std::string physKey;     // code:N binds: that key's name on a US keyboard
    int         keycode = 0;
    std::vector<std::string> chordMods, chordKeys; // binds = Control_L, A&Z, ...
    std::string submapReset; // where a submap goes after any of its binds
    uint64_t    serial = 0;
    std::string shownKeys, shownDispatcher, shownArg; // hyprland.lua: what a plain hl.dsp.* bind does, for the settings window
    int luaRef = -1; // hyprland.lua: the Lua function to call (dispatcher closures are functions too)
};

struct AnimationNode {
    std::string name, parent;
    bool        overridden = false; // set by an animation= line
    bool        enabled    = true;
    float       speed      = 8.f; // deciseconds, Hyprland's unit
    std::string curve      = "default"; // a bezier or a spring name
    std::string style;
};

// The effective values for one animation name after inheritance.
struct AnimationSpec {
    bool                enabled = true;
    double              durationMs = 800;
    std::string         curve = "default", style;
    std::vector<double> samples; // the curve, sampled evenly over durationMs (see common/Curve.hpp)
    bool                interim = false; // one step of a mouse drag: the next is on its way, so don't judge what the app made of this one
};

struct WindowRule {
    std::vector<std::pair<std::string, std::string>> matches; // prop -> regex (props: class, title, initial_class, initial_title, float, ...)
    std::vector<std::pair<std::string, std::string>> effects; // effect -> value  (float -> "on", workspace -> "2 silent", size -> "800 600")
    std::string source; // original line, for hyprctl and errors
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
    // key as in hyprland.conf or hl.workspace_rule; false when there is no such field
    bool        set(const std::string& key, const std::string& value);
};

struct MonitorRule {
    std::string output;
    std::array<double, 4> reserved{}; // top, right, bottom, left
};

struct ExecLine {
    std::string cmd;
    bool        once = false;
    std::string skippedBecause; // non-empty when we refuse to run it on macOS
};

class Config {
  public:
    explicit Config(std::string path);
    ~Config();

    // (Re)parse the file. Returns the error lines (empty = clean), the same text
    // Hyprland would show in its red error bar.
    std::vector<std::string> load();
    // hyprctl keyword NAME VALUE
    std::optional<std::string> keyword(const std::string& name, const std::string& value);

    // ---- hyprland.lua (Hyprland 0.57+)
    bool        isLua() const { return m_path.ends_with(".lua"); }
    // Binds and hl.dsp.* closures act through this: (dispatcher, argument, window or "") -> reply.
    std::function<std::string(const std::string&, const std::string&, const std::string&)> dispatchHook;
    bool starting = false; // while hyprland.start runs: what it launches is what exec-once would
    std::string runLuaRef(int ref, bool* pass = nullptr); // a bind's function; pass: the app should get the key too
    std::string evalLua(const std::string& expr, bool show = false);         // hyprctl dispatch 'hl.dsp.exit()'
    WindowManager* wm = nullptr;                          // for hl.get_* and the objects they give
    void        attach(WindowManager* m);
    void        later(int ms, std::function<void()> fn);
    lua_State*  luaState() const { return m_lua; }
    const std::shared_ptr<LuaState>& lua() const { return m_luaLife; }
    bool        luaListens(const std::string& event) const; // hl.on(event, ...)
    void        luaEvent(const std::string& name, std::function<int(lua_State*)> args); // args pushes them and says how many
    void        luaEventNow(const std::string& name);
    void        luaError(const std::string& e);           // while loading for the error bar, later for the log
    // Lua-side state the bindings fill in
    std::optional<std::string> addBind(Bind b, const std::string& key); // reads key into b
    void        removeBinds(uint32_t mods, const std::string& key);
    void        removeAllBinds() { m_binds.clear(); }
    void        removeBind(uint64_t serial) { std::erase_if(m_binds, [&](const Bind& b) { return b.serial == serial; }); }
    Bind*       bindWith(uint64_t serial) { for (auto& b : m_binds) if (b.serial == serial) return &b; return nullptr; }
    uint64_t    lastBind() const { return m_bindSerial; }
    void        setSubmapContext(const std::string& s, const std::string& reset = "") { m_currentSubmap = s; m_submapReset = reset; }
    const std::string& submapContext() const { return m_currentSubmap; }
    uint64_t    addRule(WindowRule r); // gives back its serial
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
    // Hyprland's css-style gaps "5" or "5 10 5 10" (top right bottom left).
    std::array<double, 4>         getGaps(const char* name) const;
    // getoption-style text for hyprctl (int/float/str/custom/set).
    std::optional<std::string>    describeOption(const std::string& name, bool json, bool raw = false) const; // raw: gaps and colours as written
    std::string                   descriptions() const; // hyprctl descriptions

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

    // handler entry points (called through hyprlang's C callbacks)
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
    void                       onShutdown(const std::string& v) { m_shutdown.push_back(v); }
    void                       onSource(const std::string& v) { m_sourced.push_back(v); }
    void                       warn(std::string w) { m_warnings.push_back(std::move(w)); }

  private:
    void createParser();
    void applySettings(); // hyprmac-settings.conf, see Settings.hpp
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
    std::vector<MonitorRule>          m_monitorRules;
    std::vector<std::string>          m_shutdown;
    std::vector<ExecLine>             m_execs;
    std::vector<std::pair<std::string, std::string>> m_env;
    std::vector<std::string>          m_monitors, m_workspaces, m_warnings, m_errors, m_sourced;
    lua_State*                        m_lua = nullptr;
    std::shared_ptr<LuaState>         m_luaLife;
    bool                              m_luaLoading = false;
    std::vector<std::pair<int, std::function<void()>>> m_waiting; // see later()
};

// Why an exec line is skipped on macOS ("" when it runs): waybar, rofi, hyprpaper...
std::string linuxOnlyReason(const std::string& cmd);

// Hyprland's own example hyprland.lua, with a note for the Mac on top.
std::string defaultConfigText();
// First start: write it to `path` unless anything is there. False when it couldn't be written.
bool        writeDefaultConfig(const std::string& path);

bool isRuleEffect(const std::string& name);
struct ExecRequest { std::string cmd; std::vector<std::pair<std::string, std::string>> rules; };
ExecRequest parseExec(const std::string& line);           // splits off a leading [rule; rule]
std::string withoutLauncher(const std::string& cmd);      // uwsm app -- X  ->  X
bool        isMediaTool(const std::string& cmd);          // sets the volume or brightness, or plays and pauses
bool isRuleProp(const std::string& name);
std::array<double, 4> parseGaps(const std::string& s); // css-style: top right bottom left
std::string trim(std::string s);
std::vector<std::string> splitArgs(const std::string& s, char sep = ',', size_t maxParts = 0);

} // namespace hm
