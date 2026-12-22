#include "Config.hpp"
#include "Settings.hpp"
#include "Log.hpp"
#include <hyprlang.hpp>
#include <algorithm>
#include <array>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <glob.h>
#include <map>
#include <set>

namespace hm {

using namespace Hyprlang;

static Config* g_parsing = nullptr; // hyprlang handlers are plain C function pointers

std::string trim(std::string s) {
    auto ws = [](unsigned char c) { return std::isspace(c); };
    s.erase(s.begin(), std::find_if_not(s.begin(), s.end(), ws));
    s.erase(std::find_if_not(s.rbegin(), s.rend(), ws).base(), s.end());
    return s;
}

std::vector<std::string> splitArgs(const std::string& s, char sep, size_t maxParts) {
    std::vector<std::string> out;
    size_t start = 0;
    while (true) {
        if (maxParts && out.size() + 1 == maxParts) { out.push_back(trim(s.substr(start))); break; }
        size_t p = s.find(sep, start);
        if (p == std::string::npos) { out.push_back(trim(s.substr(start))); break; }
        out.push_back(trim(s.substr(start, p - start)));
        start = p + 1;
    }
    return out;
}

static std::string lower(std::string s) {
    std::ranges::transform(s, s.begin(), [](unsigned char c) { return std::tolower(c); });
    return s;
}

std::string normalizeKey(const std::string& k) {
    static const std::pair<const char*, const char*> ALIASES[] = {
        {"page_up", "prior"}, {"pageup", "prior"}, {"page_down", "next"}, {"pagedown", "next"}, {"enter", "return"},
        {"esc", "escape"}, {"del", "delete"}, {"bksp", "backspace"}, {"spacebar", "space"}, {"kp_enter", "kp_enter"}};
    std::string l = lower(trim(k));
    for (auto [a, b] : ALIASES) if (l == a) return b;
    return l;
}

uint32_t parseMods(const std::string& in) {
    std::string s = in;
    std::ranges::transform(s, s.begin(), [](unsigned char c) { return std::toupper(c); });
    uint32_t m = 0;
    auto has = [&](const char* k) { return s.find(k) != std::string::npos; };
    if (has("SHIFT")) m |= MOD_SHIFT;
    if (has("CAPS")) m |= MOD_CAPS;
    if (has("CTRL") || has("CONTROL")) m |= MOD_CTRL;
    if (has("ALT") || has("MOD1")) m |= MOD_ALT;
    if (has("MOD2")) m |= MOD_MOD2;
    if (has("MOD3")) m |= MOD_MOD3;
    if (has("SUPER") || has("WIN") || has("LOGO") || has("MOD4") || has("META")) m |= MOD_SUPER;
    if (has("MOD5")) m |= MOD_MOD5;
    return m;
}

std::string modsToString(uint32_t m) {
    std::string s;
    if (m & MOD_SUPER) s += "SUPER ";
    if (m & MOD_CTRL) s += "CTRL ";
    if (m & MOD_ALT) s += "ALT ";
    if (m & MOD_SHIFT) s += "SHIFT ";
    if (!s.empty()) s.pop_back();
    return s;
}

// ------------------------------------------------------------------ handlers
static CParseResult wrap(std::optional<std::string> err) {
    CParseResult r;
    if (err) r.setError(err->c_str());
    return r;
}
static CParseResult hBind(const char* c, const char* v) { return wrap(g_parsing->onBind(c, v)); }
static CParseResult hUnbind(const char*, const char* v) { return wrap(g_parsing->onUnbind(v)); }
static CParseResult hAnimation(const char*, const char* v) { return wrap(g_parsing->onAnimation(v)); }
static CParseResult hBezier(const char*, const char* v) { return wrap(g_parsing->onBezier(v)); }
static CParseResult hWindowRule(const char*, const char* v) { return wrap(g_parsing->onWindowRule(v, false)); }
static CParseResult hWindowRuleV2(const char*, const char* v) { return wrap(g_parsing->onWindowRule(v, true)); }
static CParseResult hExec(const char*, const char* v) { return wrap(g_parsing->onExec(v, false)); }
static CParseResult hExecOnce(const char*, const char* v) { return wrap(g_parsing->onExec(v, true)); }
static CParseResult hSubmap(const char*, const char* v) { return wrap(g_parsing->onSubmap(v)); }
static CParseResult hEnv(const char*, const char* v) { return wrap(g_parsing->onEnv(v)); }
static CParseResult hMonitor(const char*, const char* v) { g_parsing->onMonitor(v); return {}; }
static CParseResult hWorkspace(const char*, const char* v) { g_parsing->onWorkspace(v); return {}; }
static CParseResult hIgnored(const char* c, const char*) {
    g_parsing->warn(std::format("{} lines are read but not supported on macOS yet", c));
    return {};
}
static CParseResult hSource(const char*, const char* v) {
    std::string pat = trim(v);
    if (pat.starts_with("~/")) if (const char* home = std::getenv("HOME")) pat = std::string(home) + pat.substr(1);
    if (!pat.starts_with("/")) pat = (std::filesystem::path(g_parsing->path()).parent_path() / pat).string();
    glob_t g{};
    std::string err;
    if (glob(pat.c_str(), GLOB_NOCHECK, nullptr, &g) == 0) {
        for (size_t i = 0; i < g.gl_pathc; ++i) {
            std::string file = g.gl_pathv[i];
            if (!std::filesystem::exists(file)) { err += std::format("source= file {} does not exist\n", file); continue; }
            g_parsing->onSource(file);
            extern CParseResult hmParseFile(const std::string&);
            auto r = hmParseFile(file);
            if (r.error) err += r.getError() + std::string("\n");
        }
    }
    globfree(&g);
    if (!err.empty()) err.pop_back();
    return wrap(err.empty() ? std::nullopt : std::optional{err});
}

static CConfig* g_parser = nullptr;
CParseResult    hmParseFile(const std::string& f) { return g_parser->parseFile(f.c_str()); }

// Options removed from Hyprland before 0.56 that older configs still carry.
// Accepted so a config that worked on an older Hyprland loads; flagged as ignored.
static const char* LEGACY_OPTIONS[] = {
    "dwindle:pseudotile", "dwindle:no_gaps_when_only", "master:new_is_master", "master:no_gaps_when_only",
    "decoration:drop_shadow", "decoration:shadow_range", "decoration:shadow_render_power", "decoration:col.shadow",
    "decoration:col.shadow_inactive", "decoration:shadow_offset", "decoration:shadow_ignore_window",
    "general:cursor_inactive_timeout", "general:no_cursor_warps", "gestures:workspace_swipe",
    "gestures:workspace_swipe_fingers", "gestures:workspace_swipe_distance", "misc:no_direct_scanout",
};

static const char* RULE_PROPS[] = {"class", "title", "initial_class", "initial_title", "float", "tag", "xwayland",
                                    "fullscreen", "pin", "focus", "group", "workspace", "content", "modal"};
static const char* RULE_EFFECTS[] = {
    "float", "tile", "fullscreen", "maximize", "workspace", "monitor", "size", "move", "center", "opacity", "pin",
    "no_initial_focus", "animation", "border_size", "border_color", "rounding", "no_blur", "no_shadow", "no_dim",
    "dim_around", "opaque", "stay_focused", "suppress_event", "pseudo", "keep_aspect_ratio", "min_size", "max_size",
    "idle_inhibit", "tag", "group", "persistent_size", "no_anim", "no_focus", "decorate", "fullscreen_state"};

// ------------------------------------------------------------------ Config
Config::Config(std::string path) : m_path(std::move(path)) {}
Config::~Config() { closeLua(); }

void Config::resetCollected() {
    m_binds.clear();
    m_currentSubmap.clear();
    m_submapReset.clear();
    m_rules.clear();
    m_execs.clear();
    m_env.clear();
    m_monitors.clear();
    m_workspaces.clear();
    m_warnings.clear();
    m_errors.clear();
    m_sourced.clear();
    m_startHooks.clear();
    m_beziers.reset();
    m_anims.clear();
    static const std::pair<const char*, const char*> TREE[] = {
        {"global", ""}, {"windows", "global"}, {"layers", "global"}, {"fade", "global"}, {"border", "global"},
        {"borderangle", "global"}, {"shadowangle", "global"}, {"glowangle", "global"}, {"workspaces", "global"},
        {"zoomFactor", "global"}, {"monitorAdded", "global"}, {"layersIn", "layers"}, {"layersOut", "layers"},
        {"windowsIn", "windows"}, {"windowsOut", "windows"}, {"windowsMove", "windows"}, {"fadeIn", "fade"},
        {"fadeOut", "fade"}, {"fadeSwitch", "fade"}, {"fadeShadow", "fade"}, {"fadeGlow", "fade"}, {"fadeDim", "fade"},
        {"fadeLayers", "fade"}, {"fadeLayersIn", "fadeLayers"}, {"fadeLayersOut", "fadeLayers"}, {"fadePopups", "fade"},
        {"fadePopupsIn", "fadePopups"}, {"fadePopupsOut", "fadePopups"}, {"fadeDpms", "fade"},
        {"workspacesIn", "workspaces"}, {"workspacesOut", "workspaces"}, {"specialWorkspace", "workspaces"},
        {"specialWorkspaceIn", "specialWorkspace"}, {"specialWorkspaceOut", "specialWorkspace"}};
    for (auto [n, p] : TREE) m_anims[n] = AnimationNode{.name = n, .parent = p};
    m_anims["global"].overridden = true; // root: enabled, 8 ds, default curve
}

void Config::createParser() {
    // hyprland.lua: hyprlang still stores and types every option; Lua sets them with parseDynamic.
    if (isLua()) m_cfg = std::make_unique<CConfig>("", SConfigOptions{.throwAllErrors = true, .allowMissingConfig = true, .pathIsStream = true});
    else m_cfg = std::make_unique<CConfig>(m_path.c_str(), SConfigOptions{.throwAllErrors = true, .allowMissingConfig = true});
    g_parser = m_cfg.get();
#define HM_VALUE(kind, name, ...) m_cfg->addConfigValue(name, kind##_V(__VA_ARGS__));
#define INT_V(d) CConfigValue{(INT)(d)}
#define FLOAT_V(d) CConfigValue{(FLOAT)(d)}
#define STR_V(d) CConfigValue{(STRING)(d)}
#define VEC2_V(...) CConfigValue{SVector2D __VA_ARGS__}
#include "config_values.inc"
#undef HM_VALUE
    for (auto* o : LEGACY_OPTIONS) m_cfg->addConfigValue(o, CConfigValue{(STRING) ""});
    m_cfg->addConfigValue("autogenerated", CConfigValue{(INT)0});
    // hyprmac's own options, under a category Hyprland never uses
    m_cfg->addConfigValue("hyprmac:animation_method", CConfigValue{(STRING) "live"}); // live | snapshot (both need the Dock payload, else ax) | ax | none
    m_cfg->addConfigValue("hyprmac:super_key", CConfigValue{(STRING) "cmd"});         // cmd | option | ctrl
    m_cfg->addConfigValue("hyprmac:title_bar_stacking", CConfigValue{(INT)0});        // drop a window on another by its title bar to stack them
    m_cfg->addConfigValue("hyprmac:frame_log", CConfigValue{(INT)1});

    m_cfg->addSpecialCategory("device", {.key = "name", .ignoreMissing = true});
    for (auto* v : {"sensitivity", "accel_profile", "kb_layout", "kb_variant", "kb_options", "natural_scroll", "enabled",
                    "repeat_rate", "repeat_delay", "tap-to-click", "left_handed", "scroll_factor", "middle_button_emulation"})
        m_cfg->addSpecialConfigValue("device", v, CConfigValue{(STRING) ""});
    m_cfg->addSpecialCategory("monitorv2", {.key = "output", .ignoreMissing = true});
    for (auto* v : {"disabled", "mode", "position", "scale", "transform", "vrr", "bitdepth", "cm", "mirror", "addreserved"})
        m_cfg->addSpecialConfigValue("monitorv2", v, CConfigValue{(STRING) ""});
    m_cfg->addSpecialCategory("windowrule", {.key = "name", .ignoreMissing = true});
    m_cfg->addSpecialConfigValue("windowrule", "enable", CConfigValue{(INT)1});
    for (auto* p : RULE_PROPS) m_cfg->addSpecialConfigValue("windowrule", std::format("match:{}", p).c_str(), CConfigValue{(STRING) ""});
    for (auto* e : RULE_EFFECTS) m_cfg->addSpecialConfigValue("windowrule", e, CConfigValue{(STRING) ""});
    m_cfg->addSpecialCategory("plugin", {.key = nullptr, .ignoreMissing = true, .anonymousKeyBased = true});

    m_cfg->registerHandler(&hBind, "bind", {.allowFlags = true});
    m_cfg->registerHandler(&hUnbind, "unbind", {});
    m_cfg->registerHandler(&hAnimation, "animation", {});
    m_cfg->registerHandler(&hBezier, "bezier", {});
    m_cfg->registerHandler(&hWindowRule, "windowrule", {});
    m_cfg->registerHandler(&hWindowRuleV2, "windowrulev2", {});
    m_cfg->registerHandler(&hExec, "exec", {});
    m_cfg->registerHandler(&hExecOnce, "exec-once", {});
    m_cfg->registerHandler(&hExec, "execr", {});
    m_cfg->registerHandler(&hExecOnce, "execr-once", {});
    m_cfg->registerHandler(&hSubmap, "submap", {});
    m_cfg->registerHandler(&hEnv, "env", {.allowFlags = true});
    m_cfg->registerHandler(&hMonitor, "monitor", {});
    m_cfg->registerHandler(&hWorkspace, "workspace", {});
    m_cfg->registerHandler(&hSource, "source", {});
    for (auto* n : {"exec-shutdown", "layerrule", "layerrulev2", "plugin", "permission"}) m_cfg->registerHandler(&hIgnored, n, {});
    m_cfg->registerHandler(&hIgnored, "gesture", {.allowFlags = true});
    m_cfg->commence();
}

std::vector<std::string> Config::load() {
    resetCollected();
    closeLua();
    g_parsing = this;
    createParser();
    auto res = m_cfg->parse();
    g_parsing = nullptr;
    if (isLua()) loadLua();
    if (res.error) {
        for (auto& l : splitArgs(res.getError(), '\n'))
            if (!l.empty()) m_errors.push_back(l);
    }
    for (auto* o : LEGACY_OPTIONS)
        if (auto* v = m_cfg->getConfigValuePtr(o); v && v->m_bSetByUser)
            m_warnings.push_back(std::format("{} was removed from Hyprland; accepted and ignored", o));
    collectRuleBlocks();
    applySettings();
    log(LogLevel::Info, "config {}: {} binds, {} rules, {} errors, {} warnings", m_path, m_binds.size(), m_rules.size(), m_errors.size(), m_warnings.size());
    return m_errors;
}

void Config::applySettings() {
    const std::string path = Settings::pathFor(m_path);
    setSubmapContext(""); // whatever the config ended in
    auto lines = Settings::parse(path);
    for (auto& [k, v] : lines) {
        std::optional<std::string> err;
        auto p = splitArgs(v, ',');
        if (k == "bind") err = onBind(k, v);
        else if (k == "unbind" && p.size() >= 2) std::erase_if(m_binds, [&](const Bind& b) { return b.submap.empty() && b.mods == parseMods(p[0]) && b.key == bindKey(p[1]); });
        else if (k == "movebind" && p.size() >= 4) {
            for (auto& b : m_binds)
                if (b.submap.empty() && b.mods == parseMods(p[0]) && b.key == bindKey(p[1])) { b.mods = parseMods(p[2]); b.modsText = modsToString(b.mods); b.key = bindKey(p[3]); b.keycode = 0; b.physKey.clear(); }
        } else if (k == "windowrule") err = onWindowRule(v, false);
        else if (k == "animation") err = onAnimation(v);
        else err = keyword(k, v);
        if (err) m_errors.push_back(std::format("{}: {}", path, *err));
    }
    if (!lines.empty()) log(LogLevel::Info, "applied {} changes from {}", lines.size(), path);
}

std::optional<std::string> Config::keyword(const std::string& name, const std::string& value) {
    g_parsing = this;
    auto r = m_cfg->parseDynamic(name.c_str(), value.c_str());
    g_parsing = nullptr;
    if (r.error) return r.getError();
    return std::nullopt;
}

void Config::collectRuleBlocks() {
    for (auto& key : m_cfg->listKeysForSpecialCategory("windowrule")) {
        WindowRule r;
        r.source = "windowrule { name = " + key + " }";
        if (auto* en = m_cfg->getSpecialConfigValuePtr("windowrule", "enable", key.c_str()); en && std::any_cast<INT>(en->getValue()) == 0) continue;
        auto get = [&](const std::string& n) -> std::string {
            auto* v = m_cfg->getSpecialConfigValuePtr("windowrule", n.c_str(), key.c_str());
            return (v && v->m_bSetByUser) ? std::string(std::any_cast<const char*>(v->getValue())) : "";
        };
        for (auto* p : RULE_PROPS) if (auto s = get(std::format("match:{}", p)); !s.empty()) r.matches.emplace_back(p, s);
        for (auto* e : RULE_EFFECTS) if (auto s = get(e); !s.empty()) r.effects.emplace_back(e, s);
        if (!r.effects.empty()) m_rules.push_back(std::move(r));
    }
}

static const void* valuePtr(Hyprlang::CConfig* c, const char* n) { return c ? c->getConfigValuePtr(n) : nullptr; }

int64_t Config::getInt(const char* name) const {
    auto* v = (CConfigValue*)valuePtr(m_cfg.get(), name);
    if (!v) return 0;
    try { return std::any_cast<INT>(v->getValue()); } catch (...) { return 0; }
}
double Config::getFloat(const char* name) const {
    auto* v = (CConfigValue*)valuePtr(m_cfg.get(), name);
    if (!v) return 0;
    try { return std::any_cast<FLOAT>(v->getValue()); } catch (...) {}
    try { return (double)std::any_cast<INT>(v->getValue()); } catch (...) { return 0; }
}
std::string Config::getStr(const char* name) const {
    auto* v = (CConfigValue*)valuePtr(m_cfg.get(), name);
    if (!v) return "";
    try { return std::any_cast<const char*>(v->getValue()); } catch (...) { return ""; }
}
std::pair<double, double> Config::getVec2(const char* name) const {
    auto* v = (CConfigValue*)valuePtr(m_cfg.get(), name);
    if (!v) return {0, 0};
    try { auto x = std::any_cast<SVector2D>(v->getValue()); return {x.x, x.y}; } catch (...) { return {0, 0}; }
}
std::array<double, 4> Config::getGaps(const char* name) const {
    auto parts = splitArgs(trim(getStr(name)), ' ');
    std::vector<double> n;
    for (auto& p : parts) if (!p.empty()) n.push_back(std::atof(p.c_str()));
    if (n.empty()) return {0, 0, 0, 0};
    if (n.size() == 1) return {n[0], n[0], n[0], n[0]};
    if (n.size() == 2) return {n[0], n[1], n[0], n[1]};
    if (n.size() == 3) return {n[0], n[1], n[2], n[1]};
    return {n[0], n[1], n[2], n[3]};
}

std::optional<std::string> Config::describeOption(const std::string& name, bool json) const {
    auto* v = m_cfg ? m_cfg->getConfigValuePtr(name.c_str()) : nullptr;
    if (!v) return std::nullopt;
    auto a = v->getValue();
    std::string kind, val;
    if (a.type() == typeid(INT)) { kind = "int"; val = std::to_string(std::any_cast<INT>(a)); }
    else if (a.type() == typeid(FLOAT)) { kind = "float"; val = std::format("{:.6f}", std::any_cast<FLOAT>(a)); }
    else if (a.type() == typeid(SVector2D)) { auto x = std::any_cast<SVector2D>(a); kind = "vec2"; val = json ? std::format("[{}, {}]", x.x, x.y) : std::format("{} {}", x.x, x.y); }
    else { kind = "str"; val = std::any_cast<const char*>(a); if (json) val = "\"" + val + "\""; }
    if (json) return std::format("{{\"option\": \"{}\", \"{}\": {}, \"set\": {}}}", name, kind, val, v->m_bSetByUser ? "true" : "false");
    return std::format("{}: {}\nset: {}", kind, val, v->m_bSetByUser ? "true" : "false");
}

// ------------------------------------------------------------------ keyword handlers
std::string keyForCode(int c) {
    static const std::map<int, const char*> NAMES = {
        {9, "escape"}, {10, "1"}, {11, "2"}, {12, "3"}, {13, "4"}, {14, "5"}, {15, "6"}, {16, "7"}, {17, "8"}, {18, "9"}, {19, "0"},
        {20, "minus"}, {21, "equal"}, {22, "backspace"}, {23, "tab"}, {24, "q"}, {25, "w"}, {26, "e"}, {27, "r"}, {28, "t"}, {29, "y"},
        {30, "u"}, {31, "i"}, {32, "o"}, {33, "p"}, {34, "bracketleft"}, {35, "bracketright"}, {36, "return"}, {37, "control_l"},
        {38, "a"}, {39, "s"}, {40, "d"}, {41, "f"}, {42, "g"}, {43, "h"}, {44, "j"}, {45, "k"}, {46, "l"}, {47, "semicolon"},
        {48, "apostrophe"}, {49, "grave"}, {50, "shift_l"}, {51, "backslash"}, {52, "z"}, {53, "x"}, {54, "c"}, {55, "v"}, {56, "b"},
        {57, "n"}, {58, "m"}, {59, "comma"}, {60, "period"}, {61, "slash"}, {62, "shift_r"}, {63, "kp_multiply"}, {64, "alt_l"},
        {65, "space"}, {66, "caps_lock"}, {67, "f1"}, {68, "f2"}, {69, "f3"}, {70, "f4"}, {71, "f5"}, {72, "f6"}, {73, "f7"}, {74, "f8"},
        {75, "f9"}, {76, "f10"}, {79, "kp_7"}, {80, "kp_8"}, {81, "kp_9"}, {82, "kp_subtract"}, {83, "kp_4"}, {84, "kp_5"}, {85, "kp_6"},
        {86, "kp_add"}, {87, "kp_1"}, {88, "kp_2"}, {89, "kp_3"}, {90, "kp_0"}, {91, "kp_decimal"}, {94, "less"}, {95, "f11"}, {96, "f12"},
        {104, "kp_enter"}, {105, "control_r"}, {106, "kp_divide"}, {107, "print"}, {108, "alt_r"}, {110, "home"}, {111, "up"}, {112, "prior"},
        {113, "left"}, {114, "right"}, {115, "end"}, {116, "down"}, {117, "next"}, {118, "insert"}, {119, "delete"}, {121, "xf86audiomute"},
        {122, "xf86audiolowervolume"}, {123, "xf86audioraisevolume"}, {133, "super_l"}, {134, "super_r"}, {171, "xf86audionext"},
        {172, "xf86audioplay"}, {173, "xf86audioprev"}, {232, "xf86monbrightnessdown"}, {233, "xf86monbrightnessup"}};
    auto it = NAMES.find(c);
    return it == NAMES.end() ? "" : it->second;
}

bool knownDispatcher(const std::string& name) {
    static const std::set<std::string> ALL = {
        "exec", "execr", "killactive", "forcekillactive", "closewindow", "killwindow", "signal", "signalwindow", "togglefloating", "setfloating",
        "settiled", "workspace", "renameworkspace", "fullscreen", "fullscreenstate", "movetoworkspace", "movetoworkspacesilent", "pseudo",
        "movefocus", "movewindow", "swapwindow", "centerwindow", "togglegroup", "changegroupactive", "movegroupwindow", "togglesplit",
        "swapsplit", "splitratio", "focusmonitor", "movecursortocorner", "movecursor", "workspaceopt", "exit", "movecurrentworkspacetomonitor",
        "focusworkspaceoncurrentmonitor", "moveworkspacetomonitor", "togglespecialworkspace", "forcerendererreload", "resizeactive",
        "moveactive", "cyclenext", "focuswindowbyclass", "focuswindow", "tagwindow", "toggleswallow", "submap", "pass", "sendshortcut",
        "sendkeystate", "layoutmsg", "dpms", "movewindowpixel", "resizewindowpixel", "swapnext", "swapactiveworkspaces", "pin", "mouse",
        "bringactivetotop", "alterzorder", "focusurgentorlast", "focuscurrentorlast", "lockgroups", "lockactivegroup", "moveintogroup",
        "moveintoorcreategroup", "moveoutofgroup", "movewindoworgroup", "setignoregrouplock", "denywindowfromgroup", "event", "global",
        "setprop", "forceidle", "reload"};
    return ALL.contains(name);
}

static int keycodeIn(const std::string& key) { // "code:24", and plain numbers over 9 as Hyprland reads them
    const std::string n = key.starts_with("code:") ? key.substr(5) : key;
    if (n.empty() || n.size() > 4 || !std::ranges::all_of(n, [](unsigned char c) { return std::isdigit(c); })) return 0;
    const int c = std::atoi(n.c_str());
    return key.starts_with("code:") || c > 9 ? c : 0;
}
std::string bindKey(const std::string& key) {
    const std::string k = normalizeKey(key);
    const int c = keycodeIn(k);
    return c ? std::format("code:{}", c) : k;
}

std::optional<std::string> Config::addBind(Bind b, const std::string& key) {
    b.key         = bindKey(key);
    b.keycode     = keycodeIn(b.key);
    b.physKey     = b.keycode ? keyForCode(b.keycode) : "";
    b.submap      = m_currentSubmap;
    b.submapReset = m_submapReset;
    b.serial      = ++m_bindSerial;
    if (b.key == "catchall") {
        if (m_currentSubmap.empty()) return "Invalid catchall, catchall keybinds are only allowed in submaps.";
        b.catchAll = true;
    }
    if (b.multiKey) for (auto& k : splitArgs(b.key, '&')) if (!k.empty()) b.chordKeys.push_back(normalizeKey(k));
    if (b.key.starts_with("switch:")) { warn(std::format("bind on {} is ignored: macOS handles the lid itself", b.key)); return std::nullopt; }
    if (b.keycode && b.physKey.empty()) { warn(std::format("bind on {} is ignored: a Mac keyboard has no such key", b.key)); return std::nullopt; }
    m_binds.push_back(std::move(b));
    return std::nullopt;
}

std::optional<std::string> Config::onBind(const std::string& cmd, const std::string& v) {
    Bind b;
    const std::string flags = cmd.size() > 4 ? cmd.substr(4) : "";
    for (char f : flags) {
        switch (f) {
            case 'l': b.locked = true; break;
            case 'r': b.release = true; break;
            case 'e': b.repeat = true; break;
            case 'm': b.mouse = true; break;
            case 'n': b.nonConsuming = true; break;
            case 't': b.transparent = true; break;
            case 'i': b.ignoreMods = true; break;
            case 'o': b.longPress = true; break;
            case 's': b.multiKey = true; break;
            case 'c': b.click = b.release = true; break;
            case 'g': b.drag = b.release = true; break;
            case 'u': b.submapUniversal = true; break;
            case 'd': case 'p': break; // p: past apps that grab the keyboard, which none can here
            default: return std::format("bind: invalid flag {}", f);
        }
    }
    if ((b.longPress || b.release) && b.repeat) return "flags e is mutually exclusive with r and o";
    if (b.mouse && (b.repeat || b.release || b.locked)) return "flag m is exclusive";
    if (b.click && b.drag) return "flags c and g are mutually exclusive";
    const bool hasDesc = flags.find('d') != std::string::npos;
    auto parts = splitArgs(v, ',', hasDesc ? 5 : 4);
    if (parts.size() < 3) return std::format("bind: too few args in '{}'", v);
    b.modsText = parts[0];
    b.mods     = parseMods(parts[0]);
    size_t i   = 2;
    if (hasDesc) b.description = parts.size() > i ? parts[i++] : "";
    b.dispatcher = parts.size() > i ? lower(parts[i++]) : "";
    b.arg        = parts.size() > i ? parts[i] : "";
    if (!b.mouse && !knownDispatcher(b.dispatcher)) {
        if (b.dispatcher.find(':') != std::string::npos || b.dispatcher.starts_with("split-")) { // a plugin's
            warn(std::format("the bind on {} {} is ignored: {} comes from a Hyprland plugin", parts[0], parts[1], b.dispatcher));
            return std::nullopt;
        }
        return std::format("Invalid dispatcher, requested \"{}\" does not exist", b.dispatcher);
    }
    if (!b.mods && !parts[0].empty()) return std::format("Invalid mod, requested mod \"{}\" is not a valid mod.", parts[0]);
    if (b.multiKey) for (auto& m : splitArgs(parts[0], '&')) if (!m.empty()) b.chordMods.push_back(normalizeKey(m));
    if (parts[1].empty()) return std::nullopt; // Hyprland takes and forgets these
    return addBind(std::move(b), parts[1]);
}

std::optional<std::string> Config::onUnbind(const std::string& v) {
    auto parts = splitArgs(v, ',');
    if (parts.size() == 1 && parts[0] == "all") { m_binds.clear(); return std::nullopt; }
    if (parts.size() < 2) return "unbind: needs MODS, key";
    removeBinds(parseMods(parts[0]), bindKey(parts[1]));
    return std::nullopt;
}

std::optional<std::string> Config::onBezier(const std::string& v) {
    auto p = splitArgs(v, ',');
    if (p.size() != 5) return std::format("bezier: expected NAME, X0, Y0, X1, Y1 in '{}'", v);
    m_beziers.set(p[0], Bezier{std::atof(p[1].c_str()), std::atof(p[2].c_str()), std::atof(p[3].c_str()), std::atof(p[4].c_str())});
    return std::nullopt;
}

std::optional<std::string> Config::setAnimation(const std::string& leaf, bool enabled, double speed, const std::string& curve, const std::string& style) {
    auto it = m_anims.find(leaf);
    if (it == m_anims.end()) return std::format("no such animation {}", leaf);
    auto& n      = it->second;
    n.overridden = true;
    n.enabled    = enabled;
    if (!enabled) return std::nullopt;
    if (speed <= 0 && !m_beziers.isSpring(curve)) return std::format("animation {}: invalid speed", leaf);
    if (!m_beziers.has(curve)) return std::format("no such curve {}", curve);
    n.speed = speed > 0 ? speed : n.speed;
    n.curve = curve;
    n.style = style;
    return std::nullopt;
}

std::optional<std::string> Config::onAnimation(const std::string& v) {
    auto p = splitArgs(v, ',');
    if (p.size() < 2) return std::format("animation: too few args in '{}'", v);
    auto it = m_anims.find(p[0]);
    if (it == m_anims.end()) return std::format("no such animation {}", p[0]);
    auto& n      = it->second;
    n.overridden = true;
    n.enabled    = p[1] != "0" && p[1] != "false";
    if (!n.enabled) return std::nullopt;
    if (p.size() < 4) return std::format("animation: expected NAME, ONOFF, SPEED, CURVE[, STYLE] in '{}'", v);
    n.speed = std::atof(p[2].c_str());
    if (n.speed <= 0) return std::format("animation: invalid speed in '{}'", v);
    if (!m_beziers.has(p[3])) return std::format("no such bezier {}", p[3]);
    n.curve = p[3];
    n.style = p.size() > 4 ? p[4] : "";
    return std::nullopt;
}

AnimationSpec Config::animation(const std::string& name) const {
    auto it = m_anims.find(name);
    while (it != m_anims.end() && !it->second.overridden) it = m_anims.find(it->second.parent);
    AnimationSpec s;
    if (it == m_anims.end()) return s;
    s.enabled    = it->second.enabled && getInt("animations:enabled");
    s.durationMs = it->second.speed * 100.0;
    s.curve      = it->second.curve;
    // Hyprland keeps a style set on the named node even when it inherits timing.
    auto own     = m_anims.find(name);
    s.style      = (own != m_anims.end() && own->second.overridden) ? own->second.style : it->second.style;
    constexpr size_t N = 121;
    if (auto* sp = m_beziers.spring(s.curve)) {
        s.durationMs = sp->settleMs(); // springs run on real time; Hyprland ignores speed for them
        s.samples    = sp->samples(N);
    } else {
        const auto& b = m_beziers.get(s.curve);
        s.samples.resize(N);
        for (size_t i = 0; i < N; ++i) s.samples[i] = b.value((double)i / (N - 1));
    }
    return s;
}

std::optional<std::string> Config::onWindowRule(const std::string& v, bool v2) {
    WindowRule r;
    r.source = (v2 ? "windowrulev2 = " : "windowrule = ") + v;
    auto parts = splitArgs(v, ',');
    const bool modern = !v2 && std::ranges::any_of(parts, [](auto& s) { return s.starts_with("match:"); });
    if (modern) {
        // Hyprland 0.53+: windowrule = match:class ^(kitty)$, float on, workspace 2
        for (auto& el : parts) {
            auto sp = el.find(' ');
            if (sp == std::string::npos) return std::format("invalid field {}: missing a value", el);
            if (el.starts_with("match:")) r.matches.emplace_back(el.substr(6, sp - 6), trim(el.substr(sp + 1)));
            else r.effects.emplace_back(el.substr(0, sp), trim(el.substr(sp + 1)));
        }
    } else {
        // windowrulev2 = float, class:^(kitty)$, title:...   |   old windowrule = float, ^(kitty)$
        if (parts.size() < 2) return std::format("windowrule: too few args in '{}'", v);
        auto sp = parts[0].find(' ');
        r.effects.emplace_back(parts[0].substr(0, sp), sp == std::string::npos ? "on" : trim(parts[0].substr(sp + 1)));
        for (size_t i = 1; i < parts.size(); ++i) {
            auto c = parts[i].find(':');
            if (v2 && c != std::string::npos) {
                std::string prop = parts[i].substr(0, c);
                if (prop == "initialClass") prop = "initial_class";
                if (prop == "initialTitle") prop = "initial_title";
                if (prop == "floating") prop = "float";
                r.matches.emplace_back(prop, trim(parts[i].substr(c + 1)));
            } else if (!v2) {
                if (parts[i].starts_with("title:")) r.matches.emplace_back("title", parts[i].substr(6));
                else r.matches.emplace_back("class", parts[i]);
            }
        }
        if (v2) warn(std::format("windowrulev2 is deprecated in Hyprland 0.53+, hyprmac still reads it: {}", v));
    }
    m_rules.push_back(std::move(r));
    return std::nullopt;
}

// Linux programs that have no meaning on macOS. Their exec lines are skipped
// with a warning; the macOS menu bar, Dock, Spotlight and Notification Center
// stand in for them.
static const char* LINUX_ONLY[] = {
    "waybar", "rofi", "wofi", "fuzzel", "tofi", "quickshell", "qs", "eww", "ags", "hyprpanel", "swaync", "mako", "dunst",
    "hypridle", "hyprlock", "hyprpaper", "swaybg", "swww", "swww-daemon", "mpvpaper", "nm-applet", "blueman-applet",
    "dbus-update-activation-environment", "systemctl", "cliphist", "wl-clip-persist", "fcitx5", "hyprsunset", "wlsunset",
    "gammastep", "kanshi", "udiskie", "pipewire", "wireplumber", "gnome-keyring-daemon", "kdeconnect-indicator",
    "hyprpolkitagent", "lxpolkit", "xdg-desktop-portal-hyprland", "hyprpm", "nwg-dock-hyprland", "walker", "anyrun"};

std::string linuxOnlyReason(const std::string& cmdIn) {
    std::string cmd = trim(cmdIn), reason;
    // look at the first real program, past env assignments and launch wrappers
    auto words = splitArgs(cmd, ' ');
    for (auto& w : words) {
        if (w.empty() || w.find('=') != std::string::npos || w == "uwsm" || w == "app" || w == "--" || w == "uwsm-app" ||
            w == "app2unit" || w == "sleep" || std::isdigit((unsigned char)w[0]) || w == "&&" || w == ";")
            continue;
        std::string prog = std::filesystem::path(w).filename().string();
        if (w.find("/usr/lib/") != std::string::npos || w.find("/usr/libexec/") != std::string::npos ||
            std::ranges::find_if(LINUX_ONLY, [&](const char* l) { return prog == l; }) != std::end(LINUX_ONLY) ||
            prog.find("polkit") != std::string::npos)
            reason = std::format("{} is a Linux program; on macOS the menu bar, Dock and Spotlight stand in", prog);
        break;
    }
    return reason;
}

void Config::addExec(const std::string& cmd, bool once) { onExec(cmd, once); }

void Config::removeBinds(uint32_t mods, const std::string& key) {
    std::erase_if(m_binds, [&](const Bind& b) { return b.mods == mods && b.key == key; });
}

std::optional<std::string> Config::onExec(const std::string& v, bool once) {
    ExecLine e{.cmd = trim(v), .once = once};
    e.skippedBecause = linuxOnlyReason(e.cmd);
    if (!e.skippedBecause.empty()) warn(std::format("skipped exec{}: {} ({})", once ? "-once" : "", e.cmd, e.skippedBecause));
    m_execs.push_back(std::move(e));
    return std::nullopt;
}

std::optional<std::string> Config::onSubmap(const std::string& v) {
    auto p = splitArgs(v, ','); // NAME[, where it goes after any bind]
    setSubmapContext(p[0] == "reset" ? "" : p[0], p.size() > 1 ? p[1] : "");
    return std::nullopt;
}

std::optional<std::string> Config::onEnv(const std::string& v) {
    auto p = splitArgs(v, ',', 2);
    if (p.size() < 2) return "env: expected NAME,VALUE";
    m_env.emplace_back(p[0], p[1]);
    return std::nullopt;
}

std::string defaultConfigText() {
    std::string stock =
#include "DefaultConfig.inc"
        ;
    // drop the two lines saying where our copy came from
    for (int i = 0; i < 2 && stock.starts_with("-- "); ++i) stock.erase(0, stock.find('\n') + 1);
    return R"(-- Hyprland's example config (BSD-3-Clause), written by hyprmac because there was none here.
-- Change it, or replace it with your own: hyprmac reloads it when you save.
--
-- SUPER is the Cmd key, so while hyprmac runs these binds win over the Mac shortcuts of the same name:
--   Cmd+C closes the window, Cmd+V floats it, Cmd+Q opens a terminal, Cmd+M quits hyprmac.
-- To keep the Mac shortcuts and use Option as SUPER instead, change "cmd" to "option":
if tostring(hl.version()):find("hyprmac") then
    hl.config({ hyprmac = { super_key = "cmd" } })
end

)" + stock;
}

bool writeDefaultConfig(const std::string& path) {
    std::error_code ec;
    if (std::filesystem::exists(std::filesystem::symlink_status(path, ec))) return false;
    std::filesystem::create_directories(std::filesystem::path(path).parent_path(), ec);
    std::ofstream f(path);
    f << defaultConfigText();
    return (bool)f.flush();
}

} // namespace hm
