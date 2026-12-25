#include "Settings.hpp"
#include "WindowManager.hpp"
#include <algorithm>
#include <filesystem>
#include <format>
#include <fstream>
#include <map>

namespace hm {

std::string Settings::pathFor(const std::string& configPath) {
    return (std::filesystem::path(configPath).parent_path() / "hyprcider-settings.conf").string();
}

bool Settings::carryOver(const std::string& configPath) {
    namespace fs = std::filesystem;
    std::error_code ec;
    const fs::path  dir = fs::path(configPath).parent_path(), old = dir / "hyprmac-settings.conf";
    if (fs::exists(dir / ".hyprmac-welcome-done", ec) && !fs::exists(dir / ".hyprcider-welcome-done", ec)) fs::rename(dir / ".hyprmac-welcome-done", dir / ".hyprcider-welcome-done", ec);
    if (!fs::exists(old, ec) || fs::exists(pathFor(configPath), ec)) return false;
    Settings now(pathFor(configPath));
    now.m_lines = parse(old.string());
    for (auto& [k, v] : now.m_lines) k = Config::currentName(k);
    if (!now.save()) return false; // the old file stays
    fs::remove(old, ec);
    return true;
}

std::vector<std::pair<std::string, std::string>> Settings::parse(const std::string& path) {
    std::vector<std::pair<std::string, std::string>> out;
    std::ifstream f(path);
    for (std::string line; std::getline(f, line);) {
        line = trim(line);
        const auto eq = line.find('=');
        if (line.empty() || line[0] == '#' || eq == std::string::npos) continue;
        out.emplace_back(trim(line.substr(0, eq)), trim(line.substr(eq + 1)));
    }
    return out;
}

void Settings::load() { m_lines = parse(m_path); }

bool Settings::save() const {
    std::error_code ec;
    if (m_lines.empty()) { std::filesystem::remove(m_path, ec); return !ec; }
    std::filesystem::create_directories(std::filesystem::path(m_path).parent_path(), ec);
    const std::string tmp = m_path + ".new"; // write to a temp file first
    {
        std::ofstream f(tmp);
        f << "# written by the hyprcider settings window and applied on top of your config\n"
             "# delete this file to go back to just your config\n";
        for (auto& [k, v] : m_lines) f << k << " = " << v << "\n";
        if (!f.flush()) return false;
    }
    std::filesystem::rename(tmp, m_path, ec);
    return !ec;
}

void Settings::set(const std::string& option, const std::string& value) {
    for (auto& [k, v] : m_lines) if (k == option) { v = value; return; }
    m_lines.emplace_back(option, value);
}

void Settings::unset(const std::string& option) { std::erase_if(m_lines, [&](auto& l) { return l.first == option; }); }

void Settings::setAnimation(const std::string& leaf, bool on, double speed, const std::string& curve, const std::string& style) {
    const std::string v = on ? std::format("{}, 1, {:.2f}, {}{}", leaf, speed, curve, style.empty() ? "" : ", " + style) : leaf + ", 0";
    for (auto& [k, old] : m_lines) if (k == "animation" && splitArgs(old, ',')[0] == leaf) { old = v; return; }
    m_lines.emplace_back("animation", v);
}

static bool sameSetup(const std::string& v, const std::string& displays, const std::string& option) {
    auto p = splitArgs(v, ',', 3);
    return p.size() == 3 && p[0] == displays && (option.empty() || p[1] == option);
}
void Settings::setSetup(const std::string& displays, const std::string& option, const std::string& value) {
    const std::string v = std::format("{}, {}, {}", displays, option, value);
    for (auto& [k, old] : m_lines) if (k == "monitorsetup" && sameSetup(old, displays, option)) { old = v; return; }
    m_lines.emplace_back("monitorsetup", v);
}
void Settings::unsetSetup(const std::string& displays, const std::string& option) {
    std::erase_if(m_lines, [&](auto& l) { return l.first == "monitorsetup" && sameSetup(l.second, displays, option); });
}

static bool sameBind(const std::string& v, uint32_t mods, const std::string& key) {
    auto p = splitArgs(v, ',');
    return p.size() >= 2 && parseMods(p[0]) == mods && normalizeKey(p[1]) == key;
}
void Settings::addBind(uint32_t mods, const std::string& key, const std::string& dispatcher, const std::string& arg) {
    m_lines.emplace_back("bind", std::format("{}, {}, {}, {}", modsToString(mods), key, dispatcher, arg));
}
void Settings::removeBind(uint32_t mods, const std::string& key) {
    // unbind it if it came from the config
    std::erase_if(m_lines, [&](auto& l) { return l.first == "bind" && sameBind(l.second, mods, key); });
    m_lines.emplace_back("unbind", std::format("{}, {}", modsToString(mods), key));
}
void Settings::moveBind(uint32_t mods, const std::string& key, uint32_t newMods, const std::string& newKey) {
    m_lines.emplace_back("movebind", std::format("{}, {}, {}, {}", modsToString(mods), key, modsToString(newMods), newKey));
}

// commas split the line so they become any character
static std::string escaped(const std::string& text) {
    std::string re;
    for (char c : text) {
        if (c == ',') { re += '.'; continue; }
        if ((unsigned char)c < 0x80 && !std::isalnum((unsigned char)c) && c != '-' && c != '_' && c != ' ') re += '\\';
        re += c;
    }
    return re;
}
static std::string unescaped(const std::string& re) {
    std::string out;
    for (size_t i = 0; i < re.size(); ++i) out += re[i] == '\\' && i + 1 < re.size() ? re[++i] : re[i] == '.' ? ',' : re[i];
    return out;
}
static std::string ruleLine(const AppRule& r) {
    std::string v = r.effects;
    if (!r.app.empty()) v += std::format(", match:class ^({})$", escaped(r.app));
    if (!r.title.empty()) v += std::format(", match:title (?i).*({}).*", escaped(r.title));
    return v;
}
void Settings::addAppRule(const AppRule& r) { if (!r.app.empty() || !r.title.empty()) m_lines.emplace_back("windowrule", ruleLine(r)); }

std::vector<AppRule> Settings::appRules() const {
    std::vector<AppRule> out;
    for (auto& [k, v] : m_lines) {
        if (k != "windowrule") continue;
        AppRule r{.app = "", .title = "", .effects = v.substr(0, v.find(", match:"))};
        auto between = [&](const std::string& from, const std::string& to) {
            const auto a = v.find(from);
            const auto b = a == std::string::npos ? a : v.find(to, a + from.size());
            return b == std::string::npos ? "" : unescaped(v.substr(a + from.size(), b - a - from.size()));
        };
        r.app   = between(", match:class ^(", ")$");
        r.title = between(", match:title (?i).*(", ").*");
        out.push_back(std::move(r));
    }
    return out;
}
void Settings::removeAppRule(size_t index) {
    for (size_t i = 0, n = 0; i < m_lines.size(); ++i)
        if (m_lines[i].first == "windowrule" && n++ == index) { m_lines.erase(m_lines.begin() + (long)i); return; }
}
void Settings::removeAppRule(const AppRule& r) { std::erase(m_lines, std::pair<std::string, std::string>("windowrule", ruleLine(r))); }

static bool layoutLine(const std::pair<std::string, std::string>& l, int ws) {
    const auto p = splitArgs(l.second, ',');
    return l.first == "workspace" && p.size() == 2 && p[0] == std::to_string(ws) && p[1].starts_with("layout:");
}
void Settings::setWorkspaceLayout(int ws, const std::string& layout) {
    std::erase_if(m_lines, [&](auto& l) { return layoutLine(l, ws); });
    if (!layout.empty()) m_lines.emplace_back("workspace", std::format("{}, layout:{}", ws, layout));
}
std::string Settings::workspaceLayout(int ws) const {
    for (auto& l : m_lines) if (layoutLine(l, ws)) return trim(l.second.substr(l.second.find("layout:") + 7));
    return "";
}

void Settings::setSwipe(int fingers, const std::string& value) {
    const std::string head = std::format("{}, horizontal, ", fingers);
    std::erase_if(m_lines, [&](auto& l) { return l.first == "gesture" && l.second.starts_with(head); });
    if (!value.empty()) m_lines.emplace_back("gesture", head + value);
}

// only what the settings window can write
// anything else could run programs as soon as its loaded
Import Settings::read(const std::string& path) {
    static const char* KINDS[] = {"bind", "unbind", "movebind", "windowrule", "animation", "monitorsetup", "workspace", "gesture"};
    Import in;
    for (auto& [k, v] : parse(path)) {
        const bool option = k.find(':') != std::string::npos && std::ranges::all_of(k, [](unsigned char c) { return std::isalnum(c) || c == ':' || c == '_' || c == '.' || c == '-'; });
        const bool known  = std::ranges::find(KINDS, k) != std::end(KINDS) || option;
        const auto parts = splitArgs(v, ',');
        const bool setup = k != "monitorsetup" || (parts.size() >= 3 && parts[1].find(':') != std::string::npos); // only options
        if (!known || !setup || (k == "workspace" && v.find("on-created-empty") != std::string::npos)) { in.skipped.push_back(k + " = " + v); continue; }
        const auto p = splitArgs(v, ',', k == "bind" ? 4 : 0);
        if (k == "bind" && p.size() == 4 && p[2].starts_with("exec")) in.commands.push_back(p[3]);
        if (k == "gesture" && v.find("exec") != std::string::npos) in.commands.push_back(v);
        in.lines.emplace_back(k, v);
    }
    return in;
}

const std::vector<Settings::Preset>& Settings::presets() {
    static const std::vector<Preset> ALL = {
        {"Compact", {{"general:gaps_in", "2"}, {"general:gaps_out", "4"}, {"general:border_size", "1"}}},
        {"Roomy", {{"general:gaps_in", "10"}, {"general:gaps_out", "30"}, {"general:border_size", "2"}}},
        {"No Gaps", {{"general:gaps_in", "0"}, {"general:gaps_out", "0"}, {"general:border_size", "1"}}},
        {"Quick Animations", {{"animations:enabled", "1"}, {"animation", "windowsMove, 1, 1.80, default"}, {"animation", "windowsIn, 1, 1.50, default, popin 87%"}, {"animation", "workspaces, 1, 1.80, default, slide"}, {"animation", "workspacesIn, 1, 1.80, default, slide"}, {"animation", "workspacesOut, 1, 1.80, default, slide"}}},
        {"No Animations", {{"animations:enabled", "0"}}},
    };
    return ALL;
}
void Settings::apply(const Preset& p) {
    for (auto& [k, v] : p.lines) {
        if (k != "animation") { set(k, v); continue; }
        const std::string leaf = splitArgs(v, ',')[0];
        std::erase_if(m_lines, [&](auto& l) { return l.first == k && splitArgs(l.second, ',')[0] == leaf; });
        m_lines.emplace_back(k, v);
    }
}

// descriptions
static std::string workspaceWords(const std::string& a) {
    if (a.starts_with("special")) return a.size() > 8 ? std::format("the scratchpad \"{}\"", a.substr(8)) : "the scratchpad";
    if (a == "e+1" || a == "+1" || a == "r+1" || a == "m+1") return "the next workspace";
    if (a == "e-1" || a == "-1" || a == "r-1" || a == "m-1") return "the previous workspace";
    if (a == "previous") return "the last workspace";
    if (a == "empty") return "an empty workspace";
    return "workspace " + (a.starts_with("name:") ? a.substr(5) : a);
}
std::string describeAction(const std::string& d, const std::string& arg) {
    static const std::map<std::string, std::string> SIDE = {{"l", "left"}, {"r", "right"}, {"u", "up"}, {"d", "down"}};
    static const std::map<std::string, std::string> PLAIN = {
        {"killactive", "Close window"}, {"closewindow", "Close window"}, {"togglefloating", "Float or tile window"}, {"setfloating", "Float window"},
        {"settiled", "Tile window"}, {"pseudo", "Keep window's own size in its tile"}, {"centerwindow", "Centre floating window"}, {"pin", "Pin floating window to every workspace"},
        {"togglesplit", "Turn split"}, {"togglegroup", "Stack or unstack windows"}, {"moveoutofgroup", "Take window out of the stack"}, {"swapsplit", "Swap the halves of the split"}, {"cyclenext", arg.starts_with("prev") ? "Focus previous window" : "Focus next window"},
        {"focuscurrentorlast", "Focus last window"}, {"exit", "Quit Hyprcider"}, {"reload", "Reload config"}, {"lua", "Custom Lua function"}, {"pass", "Nothing (not available on the Mac)"},
        {"pausetiling", arg == "on" ? "Pause tiling" : arg == "off" ? "Resume tiling" : "Pause or resume tiling"}, {"overview", "Show all workspaces"}, {"windowsearch", "Search windows"}, {"cheatsheet", "Show all shortcuts"}};
    auto side = [&] { auto i = SIDE.find(arg.substr(0, 1)); return i == SIDE.end() ? arg : i->second; };
    if (d == "exec" || d == "execr") return arg.find("hl.dsp.exit") != std::string::npos ? "Quit Hyprcider" : "Run: " + arg;
    if (d == "workspace") return "Go to " + workspaceWords(arg);
    if (d == "movetoworkspace") return "Move window to " + workspaceWords(arg);
    if (d == "movetoworkspacesilent") return "Send window to " + workspaceWords(arg);
    if (d == "togglespecialworkspace") return arg.empty() ? "Show or hide the scratchpad" : std::format("Show or hide the scratchpad \"{}\"", arg);
    if (d == "movefocus") return "Focus window " + side();
    if (d == "movewindow" && !arg.empty()) return "Move window " + side();
    if (d == "changegroupactive") return arg.starts_with("b") ? "Previous tab in the stack" : !arg.empty() && std::isdigit((unsigned char)arg[0]) ? "Tab " + arg + " of the stack" : "Next tab in the stack";
    if (d == "movegroupwindow") return arg.starts_with("b") ? "Move tab back" : "Move tab forward";
    if (d == "moveintogroup" || d == "moveintoorcreategroup") return "Stack with window " + side();
    if (d == "movewindoworgroup") return "Move window " + side() + ", in or out of a stack";
    if (d == "swapwindow") return "Swap with window " + side();
    if (d == "mouse") return arg == "resizewindow" ? "Drag to resize window" : "Drag to move window";
    if (d == "movewindow") return "Drag to move window";
    if (d == "resizewindow") return "Drag to resize window";
    if (d == "resizeactive") return "Resize window by " + arg;
    if (d == "fullscreen") return arg == "1" ? "Maximize window" : "Fullscreen window";
    if (d == "layoutmsg") return arg == "togglesplit" ? "Turn split" : arg == "swapwithmaster" ? "Swap with the master window" : "Layout: " + arg;
    if (d == "submap") return arg == "reset" ? "Leave key mode" : "Enter key mode: " + arg;
    if (auto i = PLAIN.find(d); i != PLAIN.end()) return i->second;
    return arg.empty() ? d : d + " " + arg;
}
std::string describeRule(const std::string& effects) {
    std::string out;
    for (auto& e : splitArgs(effects, ',')) {
        const auto        sp   = e.find(' ');
        const std::string name = plainName(e.substr(0, sp)), v = sp == std::string::npos ? "" : trim(e.substr(sp + 1));
        std::string say = e;
        if (name == "float") say = "Float it";
        else if (name == "tile") say = "Tile it";
        else if (name == "unmanaged") say = "Leave it alone";
        else if (name == "center") say = "in the centre";
        else if (name == "workspace") say = "Put it on " + workspaceWords(v);
        else if (name == "group") say = v == "deny" ? "Never stack it" : "Open it as a stack";
        else if (name == "size") { const auto p = splitArgs(v, ' '); say = p.size() == 2 ? std::format("{} × {}", p[0], p[1]) : v; }
        else if (name == "move") { const auto p = splitArgs(v, ' '); say = p.size() == 2 ? std::format("at {}, {}", p[0], p[1]) : v; }
        if (!out.empty()) out += ", ";
        out += say;
    }
    return out;
}
std::string shortcutText(uint32_t mods, const std::string& key) {
    static const std::map<std::string, std::string> NAMES = {
        {"mouse:272", "Left click"}, {"mouse:273", "Right click"}, {"mouse:274", "Middle click"}, {"mouse_down", "Scroll up"}, {"mouse_up", "Scroll down"},
        {"return", "Return"}, {"space", "Space"}, {"backspace", "Delete"}, {"delete", "Forward Delete"}, {"grave", "`"}, {"minus", "-"}, {"equal", "="}, {"comma", ","}, {"period", "."},
        {"slash", "/"}, {"backslash", "\\"}, {"semicolon", ";"}, {"apostrophe", "'"}, {"bracketleft", "["}, {"bracketright", "]"}, {"prior", "Page Up"}, {"next", "Page Down"}};
    std::string out;
    if (mods & MOD_SUPER) out += "Super + ";
    if (mods & MOD_CTRL) out += "Ctrl + ";
    if (mods & MOD_ALT) out += "Alt + ";
    if (mods & MOD_SHIFT) out += "Shift + ";
    if (auto i = NAMES.find(key); i != NAMES.end()) return out + i->second;
    std::string k = key;
    static const std::map<std::string, std::string> MEDIA = {{"audioraisevolume", "Volume Up"}, {"audiolowervolume", "Volume Down"}, {"audiomute", "Mute"}, {"audiomicmute", "Mute Microphone"}, {"monbrightnessup", "Brightness Up"},
        {"monbrightnessdown", "Brightness Down"}, {"audionext", "Next Track"}, {"audioprev", "Previous Track"}, {"audioplay", "Play"}, {"audiopause", "Pause"}, {"audiostop", "Stop"}};
    std::string low = k;
    std::ranges::transform(low, low.begin(), [](unsigned char c) { return std::tolower(c); });
    if (low.starts_with("xf86")) if (auto i = MEDIA.find(low.substr(4)); i != MEDIA.end()) return out + i->second;
    if (!k.empty()) k[0] = (char)std::toupper((unsigned char)k[0]);
    return out + k;
}

std::string macShortcut(const Config& cfg, uint32_t mods, const std::string& key) {
    const std::string super = cfg.getStr("hyprcider:super_key");
    const bool opt = super == "option", ctl = super == "ctrl";
    std::string out;
    if (mods & (ctl ? MOD_SUPER : MOD_CTRL)) out += "⌃ ";
    if (mods & (opt ? MOD_SUPER : MOD_ALT)) out += "⌥ ";
    if (mods & MOD_SHIFT) out += "⇧ ";
    if (mods & (opt ? MOD_ALT : ctl ? MOD_CTRL : MOD_SUPER)) out += "⌘ ";
    static const std::map<std::string, std::string> SIGNS = {{"return", "↩"}, {"left", "←"}, {"right", "→"}, {"up", "↑"}, {"down", "↓"}, {"tab", "⇥"}, {"escape", "⎋"}, {"backspace", "⌫"}, {"delete", "⌦"}, {"space", "Space"}};
    const auto i = SIGNS.find(key);
    return out + (i != SIGNS.end() ? i->second : shortcutText(0, key));
}

} // namespace hm
