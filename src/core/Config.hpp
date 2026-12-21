#pragma once
#include "Bezier.hpp"
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace Hyprlang { class CConfig; }

namespace hm {

// Same bit values as Hyprland's HL_MODIFIER_* so `hyprctl binds -j` matches.
enum Mod : uint32_t { MOD_SHIFT = 1 << 0, MOD_CAPS = 1 << 1, MOD_CTRL = 1 << 2, MOD_ALT = 1 << 3,
                      MOD_MOD2 = 1 << 4, MOD_MOD3 = 1 << 5, MOD_SUPER = 1 << 6, MOD_MOD5 = 1 << 7 };
uint32_t    parseMods(const std::string& s);
std::string modsToString(uint32_t mods);
std::string normalizeKey(const std::string& k); // xkb-style name, lower case, aliases folded

struct Bind {
    uint32_t    mods = 0;
    std::string modsText; // as written, for hyprctl binds
    std::string key;      // lower-cased Hyprland key name: "q", "return", "1", "mouse:272", "code:24"
    std::string dispatcher, arg, submap = "", description;
    bool        locked = false, release = false, repeat = false, mouse = false, nonConsuming = false,
         transparent = false, ignoreMods = false, longPress = false;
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
};

struct WindowRule {
    std::vector<std::pair<std::string, std::string>> matches; // prop -> regex (props: class, title, initial_class, initial_title, float, ...)
    std::vector<std::pair<std::string, std::string>> effects; // effect -> value  (float -> "on", workspace -> "2 silent", size -> "800 600")
    std::string source; // original line, for hyprctl and errors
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

    int64_t                       getInt(const char* name) const;
    double                        getFloat(const char* name) const;
    std::string                   getStr(const char* name) const;
    std::pair<double, double>     getVec2(const char* name) const;
    // Hyprland's css-style gaps "5" or "5 10 5 10" (top right bottom left).
    std::array<double, 4>         getGaps(const char* name) const;
    // getoption-style text for hyprctl (int/float/str/custom/set).
    std::optional<std::string>    describeOption(const std::string& name, bool json) const;

    AnimationSpec                 animation(const std::string& name) const;
    const auto&                   animationNodes() const { return m_anims; }
    const BezierTable&            beziers() const { return m_beziers; }
    const std::vector<Bind>&      binds() const { return m_binds; }
    const std::vector<WindowRule>& windowRules() const { return m_rules; }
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
    void                       onMonitor(const std::string& v) { m_monitors.push_back(v); }
    void                       onWorkspace(const std::string& v) { m_workspaces.push_back(v); }
    void                       onSource(const std::string& v) { m_sourced.push_back(v); }
    void                       warn(std::string w) { m_warnings.push_back(std::move(w)); }

  private:
    void createParser();
    void resetCollected();
    void collectRuleBlocks();

    std::string                       m_path;
    std::unique_ptr<Hyprlang::CConfig> m_cfg;
    std::vector<Bind>                 m_binds;
    std::string                       m_currentSubmap;
    std::map<std::string, AnimationNode> m_anims;
    BezierTable                       m_beziers;
    std::vector<WindowRule>           m_rules;
    std::vector<ExecLine>             m_execs;
    std::vector<std::pair<std::string, std::string>> m_env;
    std::vector<std::string>          m_monitors, m_workspaces, m_warnings, m_errors, m_sourced;
};

std::string trim(std::string s);
std::vector<std::string> splitArgs(const std::string& s, char sep = ',', size_t maxParts = 0);

} // namespace hm
