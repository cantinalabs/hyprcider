#include "Quickzsh.hpp"
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <regex>
#include <sstream>
#include <stdexcept>

namespace fs = std::filesystem;

namespace hm {

static const char* LIB = "hyprcider";
static const char* THEME = "imposter"; // uses the first one
static const char* FOLDERS[] = {THEME, LIB}; // replaced on every update
static const char* RING = "getWindowManager(\"ring\")";
static const char* OURS = "getWindowManager(\"hyprcider\")";

static std::string slurp(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    std::ostringstream o;
    o << f.rdbuf();
    return o.str();
}
static void spit(const fs::path& p, const std::string& text) {
    // quickzsh watches the folder so never show it half a file
    const fs::path part = p.parent_path() / ("." + p.filename().string() + ".part");
    {
        std::ofstream f(part, std::ios::binary | std::ios::trunc);
        f << text;
        f.close();
        if (!f) throw std::runtime_error("can't write to " + p.string());
    }
    fs::rename(part, p);
}
static std::vector<std::string> filesIn(const fs::path& dir) {
    std::vector<std::string> out;
    std::error_code ec;
    for (auto& e : fs::directory_iterator(dir, ec)) if (e.is_regular_file() && !e.path().filename().string().starts_with(".")) out.push_back(e.path().filename().string());
    std::ranges::sort(out);
    return out;
}

std::string Quickzsh::configDir() {
    if (const char* c = std::getenv("QUICKZSH_CONFIG"); c && *c) return fs::is_directory(c) ? std::string(c) : fs::path(c).parent_path().string();
    const char* home = std::getenv("HOME");
    return std::string(home ? home : "") + "/.config/quickzsh";
}

bool Quickzsh::setUp() const { return fs::exists(shellFile()); }
bool Quickzsh::available() const { return !m_ours.empty() && fs::exists(m_ours + "/" + LIB + "/index.ts"); }
bool Quickzsh::connected() const { return fs::exists(m_config + "/" + LIB + "/index.ts") && fs::exists(m_config + "/widgets/hyprcider.ts"); }
bool Quickzsh::outdated() const {
    if (!available() || !connected()) return false;
    return std::ranges::any_of(FOLDERS, [&](const char* name) {
        const fs::path from = m_ours + "/" + name, to = m_config + "/" + name;
        return filesIn(from) != filesIn(to) || std::ranges::any_of(filesIn(from), [&](auto& f) { return slurp(from / f) != slurp(to / f); });
    });
}

static bool taken(const fs::path& dir) {
    return fs::exists(dir) && !fs::exists(dir / "index.ts") && !fs::exists(dir / "index.tsx") && !fs::is_empty(dir);
}
static void copyFolder(const fs::path& from, const fs::path& to) {
    fs::create_directories(to);
    const auto want = filesIn(from);
    for (auto& f : want) if (slurp(from / f) != slurp(to / f)) spit(to / f, slurp(from / f));
    for (auto& f : filesIn(to)) if (std::ranges::find(want, f) == want.end()) fs::remove(to / f);
}

// the workspace dock is only listed for one window manager
static void retarget(const fs::path& theme, const std::string& from, const std::string& to) {
    std::string text = slurp(theme);
    const auto at = text.find(from);
    if (at == std::string::npos) return;
    text.replace(at, from.size(), to);
    spit(theme, text);
}

std::string Quickzsh::connect() {
    if (!available()) return "The quickzsh files are missing from this copy of Hyprcider.";
    if (!setUp()) return "quickzsh has no config yet. Install it and open it once, then try again.";
    const fs::path widget = m_config + "/widgets/hyprcider.ts";
    if (fs::exists(widget) && slurp(widget) != slurp(m_ours + "/widgets/hyprcider.ts")) return "There is another " + widget.string() + ". Rename or remove it first.";
    for (const char* name : FOLDERS)
        if (const fs::path dir = m_config + "/" + name; taken(dir)) return "There is another folder at " + dir.string() + ". Rename or remove it first.";
    try {
        for (const char* name : {LIB, THEME}) copyFolder(m_ours + "/" + name, m_config + "/" + name);
        for (const char* dir : {"widgets", "themes"}) {
            const fs::path to = m_config + "/" + dir;
            fs::create_directories(to);
            for (auto& f : filesIn(m_ours + "/" + dir)) {
                if (fs::exists(to / f)) continue; // may have been changed
                if (fs::exists(to / ("_" + f))) fs::rename(to / ("_" + f), to / f); // put away when disconnected
                else spit(to / f, slurp(m_ours + "/" + dir + "/" + f));
            }
        }
        retarget(m_config + "/themes/workspace-dock.tsx", RING, OURS);
    } catch (const std::exception& e) { return std::string("It couldn't be connected: ") + e.what(); }
    return "";
}

std::string Quickzsh::disconnect() {
    try {
        // the widget first since it needs the rest
        for (const char* dir : {"widgets", "themes"})
            for (auto& f : filesIn(m_ours + "/" + dir)) {
                const fs::path at = m_config + "/" + dir + "/" + f;
                if (!fs::exists(at)) continue;
                if (slurp(at) == slurp(m_ours + "/" + dir + "/" + f)) fs::remove(at);
                else fs::rename(at, at.parent_path() / ("_" + f)); // keep changes but quickzsh skips it
            }
        for (const char* name : FOLDERS) {
            const fs::path dir = m_config + "/" + name;
            if (!fs::exists(dir) || taken(dir)) continue;
            for (auto& f : filesIn(m_ours + "/" + name)) fs::remove(dir / f);
            std::error_code ec;
            fs::remove(dir, ec); // stays when something else is in there
        }
        retarget(m_config + "/themes/workspace-dock.tsx", OURS, RING);
    } catch (const std::exception& e) { return std::string("It couldn't be disconnected: ") + e.what(); }
    return "";
}

std::string Quickzsh::update() {
    if (!outdated()) return "";
    if (const fs::path dir = m_config + "/" + THEME; taken(dir)) return "There is another folder at " + dir.string() + ". Rename or remove it first.";
    try { for (const char* name : {LIB, THEME}) copyFolder(m_ours + "/" + name, m_config + "/" + name); } catch (const std::exception& e) { return e.what(); }
    return "";
}

std::optional<Quickzsh::Hotkey> Quickzsh::pickerHotkey() const {
    static const std::regex HOTKEY(R"re(<Themes[^>]*\bhotkey\s*=\s*\{?\s*["'`]([^"'`]+)["'`])re");
    std::smatch m;
    const std::string text = slurp(shellFile());
    if (!std::regex_search(text, m, HOTKEY)) return std::nullopt;
    Hotkey k{.text = m[1]};
    std::string all = k.text;
    std::ranges::transform(all, all.begin(), [](unsigned char c) { return std::tolower(c); });
    for (auto& p : splitArgs(all, '+')) {
        if (p == "cmd") k.cmd = true;
        else if (p == "alt") k.alt = true;
        else if (p == "ctrl") k.ctrl = true;
        else if (p == "shift") k.shift = true;
        else k.key = p;
    }
    return k;
}

const Bind* clashWith(const Config& cfg, const Quickzsh::Hotkey& k) {
    // the same swap the event tap does
    const std::string super = cfg.getStr("hyprcider:super_key");
    uint32_t mods = k.shift ? MOD_SHIFT : 0;
    if (k.cmd) mods |= super == "option" ? MOD_ALT : super == "ctrl" ? MOD_CTRL : MOD_SUPER;
    if (k.alt) mods |= super == "option" ? MOD_SUPER : MOD_ALT;
    if (k.ctrl) mods |= super == "ctrl" ? MOD_SUPER : MOD_CTRL;
    for (auto& b : cfg.binds()) if (b.enabled && b.submap.empty() && b.mods == mods && b.key == k.key) return &b;
    return nullptr;
}

} // namespace hm
