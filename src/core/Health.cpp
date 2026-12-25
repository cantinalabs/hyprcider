// finds what gets in the way and writes the diagnostics report
#include "Health.hpp"
#include "Log.hpp"
#include "Quickzsh.hpp"
#include "Settings.hpp"
#include "WindowManager.hpp"
#include <algorithm>
#include <filesystem>
#include <sstream>

namespace hm {

std::vector<Problem> problems(WindowManager& wm, const SystemFacts& f) {
    std::vector<Problem> out;
    Config& cfg = wm.config();
    for (auto& e : cfg.errors()) {
        // name the file it is in when the text says so
        std::string file = cfg.path();
        const std::string own = Settings::pathFor(cfg.path());
        if (e.find(own) != std::string::npos) file = own;
        else for (auto& s : cfg.sourcedFiles()) if (s.starts_with('/') && e.find(s) != std::string::npos) file = s;
        out.push_back({Problem::Config, e, file});
    }
    if (f.stageManager) out.push_back({Problem::StageManager, "Stage Manager is on. It moves windows too, so they keep jumping.", ""});
    if (f.edgeTiling) out.push_back({Problem::EdgeTiling, "macOS tiles windows dragged to a screen edge. That gets in the way of dragging them between tiles.", ""});
    for (auto& m : f.managers) out.push_back({Problem::OtherManager, m + " is running. Two window managers fight over the same windows, so quit one of them.", ""});
    if (const Quickzsh q(f.quickzsh, ""); !f.quickzsh.empty() && q.connected())
        if (const auto k = q.pickerHotkey())
            if (const Bind* b = clashWith(cfg, *k))
                out.push_back({Problem::Clash, std::format("quickzsh opens its theme picker with {}, but that is {} here, which does this: {}. Change hotkey in quickzsh's shell.tsx.", k->text, shortcutText(b->mods, b->key),
                                                          b->description.empty() ? describeAction(b->shownDispatcher.empty() ? b->dispatcher : b->shownDispatcher, b->shownDispatcher.empty() ? b->arg : b->shownArg) : b->description), q.shellFile()});
    for (int n : f.takenSwipes)
        if (std::ranges::any_of(cfg.gestures(), [&](auto& g) { return !g.mods && (g.fits(n, 'l', 0) || g.fits(n, 'r', 0)); }))
            out.push_back({Problem::Swipe, std::format("macOS uses the sideways swipe with {} fingers itself, so yours is off. Change \"Swipe between full-screen applications\" to free it.", n), ""});
    for (int n : f.takenVertical)
        if (std::ranges::any_of(cfg.gestures(), [&](auto& g) { return !g.mods && (g.fits(n, 'u', 0) || g.fits(n, 'd', 0)); }))
            out.push_back({Problem::Swipe, std::format("macOS uses the swipe up and down with {} fingers itself, so yours is off. Change \"Mission Control\" and \"App Exposé\" to free it.", n), ""});
    return out;
}

static std::string replaced(std::string s, const std::string& what, const std::string& with) {
    if (what.empty()) return s;
    for (size_t at = 0; (at = s.find(what, at)) != std::string::npos; at += with.size()) s.replace(at, what.size(), with);
    return s;
}

std::string diagnostics(WindowManager& wm, const SystemFacts& f, const std::string& home) {
    Config& cfg = wm.config();
    std::ostringstream o;
    o << "Hyprcider " HM_VERSION "\nmacOS " << f.system << "\n" << f.model << "\n";
    o << "\nDisplays\n";
    for (auto& m : wm.monitors())
        o << std::format("  {} {:.0f}x{:.0f} at {:.0f},{:.0f} usable {} scale {:g} {:.0f} Hz workspace {} special {}\n", m.name, m.full.w, m.full.h, m.full.x, m.full.y, m.usable.str(), m.scale, m.refreshRate, m.activeWorkspace, m.activeSpecial);
    o << "\nConfig\n  " << (cfg.isLua() ? "hyprland.lua" : "hyprland.conf") << std::format("\n  {} binds, {} window rules, {} workspace rules, {} gestures\n", cfg.binds().size(), cfg.windowRules().size(), cfg.workspaceRules().size(), cfg.gestures().size());
    for (const char* k : {"general:layout", "general:gaps_in", "general:gaps_out", "general:border_size", "input:follow_mouse", "animations:enabled", "hyprcider:animation_method", "hyprcider:super_key",
                          "hyprcider:control_shortcuts", "hyprcider:title_bar_stacking", "hyprcider:borders", "hyprcider:border_colors", "hyprcider:drop_preview", "hyprcider:remember_arrangement"})
        o << "  " << k << " = " << cfg.text(k) << "\n";
    o << "  " << cfg.setupInUse().size() << " options for the connected displays\n";
    o << "\nTiling is " << (wm.paused() ? "paused" : "on") << "\n";
    o << "\nProblems\n";
    int errors = 0;
    for (auto& p : problems(wm, f)) if (p.kind == Problem::Config) ++errors; else o << "  " << p.text << "\n";
    o << "  " << errors << " config errors\n"; // their text can quote the config
    o << "\nWorkspaces\n";
    for (auto& w : wm.workspaces()) o << std::format("  {} on monitor {} {}\n", w.id, w.monitor, wm.layoutNameOf(w.id));
    o << "\nWindows\n";
    for (auto& [id, w] : wm.windows()) {
        const auto real = wm.backend().frameNow(id);
        o << std::format("  {} {} workspace {} target {} real {} least {:.0f}x{:.0f}{}{}{}{}{}\n", id, w.bundleID.empty() ? "unknown" : w.bundleID, w.workspace, w.target.str(), real ? real->str() : "?", w.minW, w.minH,
                         w.floating ? " floating" : "", w.fullscreen ? " fullscreen" : "", w.group ? " stacked" : "", w.behind ? " behind" : "", id == (wm.focused() ? wm.focused()->id : 0) ? " focused" : "");
    }
    // the log can quote commands and lua output
    o << "\nLog\n";
    std::istringstream log(rollingLog());
    for (std::string line; std::getline(log, line);) {
        for (const char* key : {" exec: ", " exec failed: ", " bind ", " gesture ", " [lua] ", " config: ", " bad regex: ", " hl.", " options for "})
            if (const auto at = line.find(key); at != std::string::npos) { line = line.substr(0, at + std::string(key).size()) + "(removed)"; break; }
        // lines without a time belong to the text before them
        if (!line.starts_with('[')) continue;
        for (auto& [id, w] : wm.windows()) if (w.title.size() > 3 && w.title != w.cls && w.title != w.bundleID) line = replaced(line, w.title, "(title)");
        o << "  " << line << "\n";
    }
    return replaced(o.str(), home, "~");
}

} // namespace hm
