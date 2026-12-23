#include "Settings.hpp"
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

void Settings::addAppRule(const std::string& bundleID, const std::string& effect) {
    std::string re;
    for (char c : bundleID) { if (!std::isalnum((unsigned char)c) && c != '-' && c != '_' && c != ' ') re += '\\'; re += c; }
    m_lines.emplace_back("windowrule", std::format("{}, match:class ^({})$", effect, re));
}
std::vector<std::pair<std::string, std::string>> Settings::appRules() const {
    std::vector<std::pair<std::string, std::string>> out;
    for (auto& [k, v] : m_lines) {
        if (k != "windowrule") continue;
        const auto a = v.find(", match:class ^("), b = v.rfind(")$");
        if (a == std::string::npos || b == std::string::npos) { out.emplace_back(v, ""); continue; }
        std::string id = v.substr(a + 16, b - a - 16);
        std::erase(id, '\\');
        out.emplace_back(id, v.substr(0, a));
    }
    return out;
}
void Settings::removeAppRule(size_t index) {
    for (size_t i = 0, n = 0; i < m_lines.size(); ++i)
        if (m_lines[i].first == "windowrule" && n++ == index) { m_lines.erase(m_lines.begin() + (long)i); return; }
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
        {"focuscurrentorlast", "Focus last window"}, {"exit", "Quit Hyprcider"}, {"reload", "Reload config"}, {"lua", "Custom Lua function"}, {"pass", "Nothing (not available on the Mac)"}};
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
    if (!k.empty()) k[0] = (char)std::toupper((unsigned char)k[0]);
    return out + k;
}

} // namespace hm
