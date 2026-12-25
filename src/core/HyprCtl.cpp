#include "HyprCtl.hpp"
#include "Json.hpp"
#include "Log.hpp"
#include "Quickzsh.hpp"
#include "Settings.hpp"
#include "WindowManager.hpp"
#include <algorithm>
#include <cerrno>
#include <charconv>
#include <cmath>
#include <csignal>
#include <sys/utsname.h>

namespace hm {

static std::string groupList(WindowManager& wm, const Window& w, const char* quote) {
    std::string out;
    for (WindowID id : wm.groupOf(w)) out += std::format("{}{}{}{}", out.empty() ? "" : ",", quote, addressOf(id), quote);
    return out;
}

// name value list as json or text
struct Fields {
    struct Field { std::string name, json, text; };
    std::vector<Field> all;
    void add(const std::string& n, const std::string& j, const std::string& t) { all.push_back({n, j, t}); }
    void text(const std::string& n, const std::string& v) { add(n, jstr(v), v); }
    void flag(const std::string& n, bool v) { add(n, jbool(v), v ? "1" : "0"); }
    void num(const std::string& n, long long v) { add(n, std::to_string(v), std::to_string(v)); }
    std::string json() const {
        std::string o = "{\n";
        for (auto& f : all) o += std::format("{}    \"{}\": {}", &f == all.data() ? "" : ",\n", f.name, f.json);
        return o + "\n}";
    }
    std::string plain(const std::string& head) const {
        std::string o = head + ":\n";
        for (auto& f : all) o += "\t" + f.name + ": " + f.text + "\n";
        return o + "\n";
    }
};

static std::string client(WindowManager& wm, const Window& w, bool json) {
    Fields f;
    auto pair = [](double a, double b) { return std::format("{:.0f},{:.0f}", a, b); };
    if (json) f.text("address", w.address());
    f.flag("mapped", true);
    f.flag("hidden", w.hidden);
    f.add("at", std::format("[{:.0f}, {:.0f}]", w.frame.x, w.frame.y), pair(w.frame.x, w.frame.y));
    f.add("size", std::format("[{:.0f}, {:.0f}]", w.frame.w, w.frame.h), pair(w.frame.w, w.frame.h));
    const std::string ws = wm.workspaceName(w.workspace);
    f.add("workspace", std::format("{{\n        \"id\": {},\n        \"name\": {}\n    }}", w.workspace, jstr(ws)), std::format("{} ({})", w.workspace, ws));
    f.flag("floating", w.floating);
    f.flag("pseudo", w.pseudo);
    f.num("monitor", w.monitor);
    f.text("class", w.cls);
    f.text("title", w.title);
    f.text("initialClass", w.initialClass);
    f.text("initialTitle", w.initialTitle);
    f.num("pid", w.pid);
    f.flag("xwayland", false);
    f.flag("pinned", w.pinned);
    f.num("fullscreen", w.fullscreen);
    f.num("fullscreenClient", w.fullscreenClient);
    f.flag("overFullscreen", false);
    f.add("grouped", "[" + groupList(wm, w, "\"") + "]", w.group ? groupList(wm, w, "") : "0");
    std::string tags, plainTags;
    for (auto& t : w.tags) { tags += (tags.empty() ? "" : ", ") + jstr(t); plainTags += (plainTags.empty() ? "" : ", ") + t; }
    f.add("tags", "[" + tags + "]", plainTags);
    f.add("swallowing", "\"0x0\"", "0");
    f.num("focusHistoryID", wm.focusHistory(w));
    f.flag("inhibitingIdle", false);
    f.text("xdgTag", "");
    f.text("xdgDescription", "");
    f.text("contentType", "none");
    f.text(json ? "stableId" : "stableID", std::format("{:x}", w.id));
    f.flag("visible", wm.visible(w) && !w.behind);
    f.flag("urgent", w.urgent); // only we have these
    f.text("bundleID", w.bundleID);
    f.text("appName", w.appName);
    return json ? f.json() : f.plain(std::format("Window {:x} -> {}", w.id, w.title));
}

static std::string workspace(WindowManager& wm, const Workspace& ws, bool json) {
    int count = 0;
    bool full = false, urgent = false;
    const Window* last = nullptr;
    for (auto& [id, w] : wm.windows())
        if (w.workspace == ws.id) {
            ++count;
            full |= w.fullscreen != 0;
            urgent |= w.urgent;
            if (!last || w.focusSerial > last->focusSerial) last = &w;
        }
    auto* mon = wm.monitorById(ws.monitor);
    Fields f;
    if (json) { f.num("id", ws.id); f.text("name", ws.name); f.text("monitor", mon ? mon->name : "?"); }
    f.num("monitorID", ws.monitor);
    f.num("windows", count);
    f.flag("hasfullscreen", full);
    f.text("lastwindow", last ? last->address() : "0x0");
    f.text("lastwindowtitle", last ? last->title : "");
    f.flag("ispersistent", wm.persistent(ws.id));
    f.text("tiledLayout", wm.layoutNameOf(ws.id));
    if (json) f.flag("urgent", urgent); // only we have this
    return json ? f.json() : f.plain(std::format("workspace ID {} ({}) on monitor {}", ws.id, ws.name, mon ? mon->name : "?"));
}

static std::string workspaceRule(const WorkspaceRule& r, bool json) {
    Fields f;
    auto gaps = [](const std::array<double, 4>& g) { return std::format("{:.0f}{{0}}{:.0f}{{0}}{:.0f}{{0}}{:.0f}", g[0], g[1], g[2], g[3]); };
    auto put  = [&](const char* n, const std::array<double, 4>& g) {
        std::string j = gaps(g), t = j;
        auto with = [](std::string s, const std::string& sep) { for (size_t p; (p = s.find("{0}")) != std::string::npos;) s.replace(p, 3, sep); return s; };
        f.add(n, "[" + with(j, ", ") + "]", with(t, " "));
    };
    auto flag = [&](const char* n, std::optional<bool> v) { if (v) f.add(n, jbool(*v), jbool(*v)); else if (!json) f.add(n, "", "<unset>"); };
    if (json) f.text("workspaceString", r.selector);
    if (!r.monitor.empty() || !json) f.text("monitor", r.monitor.empty() ? "<unset>" : r.monitor);
    flag("default", r.isDefault);
    flag("persistent", r.persistent);
    if (r.gapsIn) put("gapsIn", *r.gapsIn);
    if (r.gapsOut) put("gapsOut", *r.gapsOut);
    if (r.borderSize) f.num("borderSize", (long long)*r.borderSize);
    flag("border", r.border);
    flag("rounding", r.rounding);
    if (!r.defaultName.empty()) f.text("defaultName", r.defaultName);
    if (!r.onCreatedEmpty.empty()) f.text("onCreatedEmpty", r.onCreatedEmpty);
    if (!r.layout.empty()) f.text("layout", r.layout);
    return json ? f.json() : f.plain("Workspace rule " + r.selector);
}

static std::string bind(const Config& cfg, const Bind& b, bool json) {
    const std::string key = b.keycode ? "" : b.key, dispatcher = b.luaRef >= 0 ? "__lua" : b.dispatcher, arg = b.luaRef >= 0 ? std::to_string(b.luaRef) : b.arg;
    Fields f;
    if (json) {
        f.flag("locked", b.locked); f.flag("mouse", b.mouse); f.flag("release", b.release); f.flag("repeat", b.repeat); f.flag("longPress", b.longPress);
        f.flag("non_consuming", b.nonConsuming); f.flag("auto_consuming", b.autoConsuming); f.flag("has_description", !b.description.empty());
    }
    f.num("modmask", b.mods);
    f.text("submap", b.submap);
    if (json) f.text("submap_universal", jbool(b.submapUniversal));
    f.text("key", key);
    f.num("keycode", b.keycode);
    f.add(json ? "catch_all" : "catchall", jbool(b.catchAll), jbool(b.catchAll));
    f.text("description", b.description);
    f.text("dispatcher", dispatcher);
    f.text("arg", arg);
    if (b.luaRef >= 0 && !b.shownDispatcher.empty() && b.shownDispatcher != "lua") f.text("shown", trim(b.shownDispatcher + " " + b.shownArg)); // what a lua bind does only we have this
    if (json) f.text("macKeys", macShortcut(cfg, b.mods, b.keycode ? b.physKey : b.key));
    std::string head = "bind";
    for (auto& [on, c] : std::initializer_list<std::pair<bool, char>>{{b.locked, 'l'}, {b.mouse, 'm'}, {b.release, 'r'}, {b.repeat, 'e'}, {b.nonConsuming, 'n'}, {!b.description.empty(), 'd'}}) if (on) head += c;
    if (json) return f.json();
    std::string o = f.plain(head);
    o.erase(head.size(), 1); // hyprland has no colon there
    return o;
}

static std::string monitor(WindowManager& wm, const Monitor& m, bool json) {
    auto* focused = wm.focusedMonitor();
    const std::string special = m.activeSpecial ? wm.workspaceName(m.activeSpecial) : "", active = wm.workspaceName(m.activeWorkspace);
    const int w = (int)std::lround(m.full.w * m.scale), h = (int)std::lround(m.full.h * m.scale);
    const double r[] = {m.usable.x - m.full.x, m.usable.y - m.full.y, m.full.right() - m.usable.right(), m.full.bottom() - m.usable.bottom()};
    std::string modes, plainModes;
    for (auto& s : m.modes) { modes += (modes.empty() ? "" : ",") + jstr(s); plainModes += s + " "; }
    auto place = [](int id, const std::string& n) { return std::format("{{\n        \"id\": {},\n        \"name\": {}\n    }}", id, jstr(n)); };
    Fields f;
    if (json) { f.num("id", m.id); f.text("name", m.name); }
    f.text("description", m.description);
    f.text("make", m.make);
    f.text("model", m.description);
    if (!json) f.add("physical size (mm)", "", std::format("{}x{}", m.mmW, m.mmH));
    f.text("serial", m.serial);
    if (json) {
        f.num("width", w); f.num("height", h); f.num("physicalWidth", m.mmW); f.num("physicalHeight", m.mmH);
        f.add("refreshRate", std::format("{:.5f}", m.refreshRate), ""); f.num("x", (int)m.full.x); f.num("y", (int)m.full.y);
    }
    f.add(json ? "activeWorkspace" : "active workspace", place(m.activeWorkspace, active), std::format("{} ({})", m.activeWorkspace, active));
    f.add(json ? "specialWorkspace" : "special workspace", place(m.activeSpecial, special), std::format("{} ({})", m.activeSpecial, special));
    if (json) f.add("workArea", std::format("[{:.0f}, {:.0f}, {:.0f}, {:.0f}]", m.work.x, m.work.y, m.work.w, m.work.h), ""); // where bars can go only we have this
    f.add("reserved", std::format("[{:.0f}, {:.0f}, {:.0f}, {:.0f}]", r[0], r[1], r[2], r[3]), std::format("{:.0f} {:.0f} {:.0f} {:.0f}", r[0], r[1], r[2], r[3]));
    f.add("scale", std::format("{:.2f}", m.scale), std::format("{:.2f}", m.scale));
    f.num("transform", 0);
    f.add("focused", jbool(focused && focused->id == m.id), focused && focused->id == m.id ? "yes" : "no");
    f.flag("dpmsStatus", wm.displaysOn());
    f.add("vrr", "false", "false");
    f.add("solitary", "\"0\"", "0");
    f.add("solitaryBlockedBy", "null", "");
    f.add("activelyTearing", "false", "false");
    f.add("tearingBlockedBy", "null", "");
    f.add("directScanoutTo", "\"0\"", "0");
    f.add("directScanoutBlockedBy", "null", "");
    f.add("disabled", "false", "false");
    f.text("currentFormat", "XRGB8888");
    f.text("mirrorOf", "none");
    f.add("availableModes", "[" + modes + "]", plainModes);
    if (json) return f.json();
    std::string o = f.plain(std::format("Monitor {} (ID {})", m.name, m.id));
    return o.insert(o.find('\n') + 1, std::format("\t{}x{}@{:.5f} at {:.0f}x{:.0f}\n", w, h, m.refreshRate, m.full.x, m.full.y));
}

static std::string one(WindowManager& wm, const std::string& reqIn, const HyprCtlExtras& ex) {
    std::string flags, req = reqIn;
    auto slash = req.find('/');
    auto space = req.find(' ');
    if (slash != std::string::npos && (space == std::string::npos || slash < space)) { flags = req.substr(0, slash); req = req.substr(slash + 1); }
    const bool json = flags.find('j') != std::string::npos;
    auto parts = splitArgs(req, ' ', 2);
    const std::string cmd = parts[0], rest = parts.size() > 1 ? parts[1] : "";
    Config& cfg = wm.config();
    auto list = [&](const auto& all, auto one) {
        std::string o;
        for (auto& x : all) o += (json && !o.empty() ? "," : "") + one(x);
        return json ? "[" + o + "]" : o;
    };

    // scripts check this to pick their syntax
    const char* version = cfg.isLua() ? "0.57.2" : "0.54.0";
    const std::string about = std::format("Hyprland {0} built from branch hyprcider at commit hyprcider  (Hyprcider " HM_VERSION " for macOS).\nDate: \nTag: v{0}, commits: 0\n\nno flags were set\n", version);

    if (cmd == "version") {
        if (json)
            return std::format(R"({{"branch": "hyprcider", "commit": "hyprcider", "version": "{0}", "dirty": false, "commit_message": "Hyprcider )" HM_VERSION R"( for macOS", "commit_date": "", "tag": "v{0}", "commits": "0", "buildAquamarine": "", "buildHyprlang": "0.6.8", "buildHyprutils": "0.14.5", "buildHyprcursor": "", "buildHyprgraphics": "", "systemAquamarine": "", "systemHyprlang": "0.6.8", "systemHyprutils": "0.14.5", "systemHyprcursor": "", "systemHyprgraphics": "", "abiHash": "", "flags": [], "hyprcider": "0.1.0"}})", version);
        return about;
    }
    if (cmd == "clients") return list(wm.windows(), [&](auto& x) { return client(wm, x.second, json); });
    if (cmd == "activewindow") {
        auto* w = wm.focused();
        if (!w) return json ? "{}" : "Invalid";
        return client(wm, *w, json);
    }
    if (cmd == "workspaces") return list(wm.workspaces(), [&](auto& w) { return workspace(wm, w, json); });
    if (cmd == "activeworkspace") {
        auto* m = wm.focusedMonitor();
        if (!m) return "unsafe state";
        return workspace(wm, {.id = m->activeWorkspace, .name = wm.workspaceName(m->activeWorkspace), .monitor = m->id}, json);
    }
    if (cmd == "monitors") return list(wm.monitors(), [&](auto& m) { return monitor(wm, m, json); });
    if (cmd == "binds") return list(cfg.binds(), [&](auto& b) { return bind(cfg, b, json); });
    if (cmd == "workspacerules") return list(cfg.workspaceRules(), [&](auto& r) { return workspaceRule(r, json); });
    if (cmd == "dispatch") {
        std::string r;
        // lua dispatch from 0.57
        if (cfg.isLua() && rest.find("hl.") != std::string::npos) r = cfg.evalLua(rest);
        else {
            auto p = splitArgs(rest, ' ', 2);
            r = wm.dispatch(p[0], p.size() > 1 ? p[1] : "");
        }
        wm.flushPending();
        return r;
    }
    if (cmd == "keyword") {
        auto p = splitArgs(rest, ' ', 2);
        if (p.size() < 2) return "keyword needs NAME VALUE";
        if (auto err = cfg.keyword(p[0], p[1])) return *err;
        wm.applyConfig();
        return "ok";
    }
    if (cmd == "reserve") { // only we have this
        const auto p = splitArgs(rest, ' ', 6); // the name can have spaces
        std::array<double, 4> space{};
        int pid = 0;
        auto read = [](const std::string& s, auto& v) { const auto [end, bad] = std::from_chars(s.data(), s.data() + s.size(), v); return bad == std::errc{} && end == s.data() + s.size(); };
        bool ok = p.size() >= 4;
        for (size_t i = 0; ok && i < 4; ++i) ok = read(p[i], space[i]);
        if (!ok || (p.size() > 4 && !read(p[4], pid))) return "reserve needs TOP BOTTOM LEFT RIGHT [PID [MONITOR]]";
        for (double v : space) if (!(v >= 0 && v <= 1000)) return "reserve takes 0 to 1000 points";
        if (pid < 0 || (pid && kill(pid, 0) != 0 && errno == ESRCH)) return "no such process";
        wm.reserve(pid, p.size() > 5 ? p[5] : "", space);
        return "ok";
    }
    if (cmd == "colors") { // only we have this too
        const auto [active, inactive] = wm.colors();
        auto text = [&](const Gradient& g) {
            std::string all;
            for (uint32_t c : g.colors) all += std::format("{}\"#{:06x}{:02x}\"", all.empty() ? "" : ", ", c & 0xffffff, c >> 24);
            return std::format("{{\"colors\": [{}], \"angle\": {:.0f}}}", all, g.angle);
        };
        return json ? std::format("{{\n    \"active\": {},\n    \"inactive\": {}\n}}", text(active), text(inactive)) : "active: " + to_string(active) + "\ninactive: " + to_string(inactive) + "\n";
    }
    if (cmd == "quickzsh") {
        Quickzsh q(ex.quickzshDir, ex.integrations.empty() ? "" : ex.integrations + "/quickzsh");
        if (rest == "connect" || rest == "disconnect") {
            const std::string wrong = rest == "connect" ? q.connect() : q.disconnect();
            return wrong.empty() ? "ok" : wrong;
        }
        if (!rest.empty() && rest != "status") return "quickzsh takes status, connect or disconnect";
        return !q.setUp() ? "not set up" : !q.connected() ? "not connected" : q.outdated() ? "connected, outdated" : "connected";
    }
    if (cmd == "reload") { wm.reloadConfig(); return "ok"; }
    if (cmd == "getoption") {
        auto r = cfg.describeOption(rest, json);
        return r ? *r : "no such option";
    }
    if (cmd == "submap") {
        const std::string name = wm.submap().empty() ? "default" : wm.submap();
        return json ? "{" + jstr(name) + "}\n" : name + "\n";
    }
    if (cmd == "eval" || cmd == "repl") {
        if (!cfg.isLua()) return "eval is only supported with the lua config manager";
        std::string r = cfg.evalLua(rest, cmd == "repl");
        wm.flushPending();
        return r;
    }
    if (cmd == "status") {
        const char* kind = cfg.isLua() ? "lua" : "hyprlang";
        return json ? std::format("{{\n    \"configProvider\": \"{}\",\n    \"backend\": \"macos\"\n}}\n", kind) : std::format("configProvider: {}\nbackend: macos\n", kind);
    }
    if (cmd == "descriptions") return cfg.descriptions();
    if (cmd == "rollinglog") return json ? "[\n\"log\":" + jstr(rollingLog()) + "]" : rollingLog();
    if (cmd == "locked") return json ? std::format("{{\n    \"locked\": {}\n}}\n", jbool(wm.backend().locked())) : jbool(wm.backend().locked());
    if (cmd == "kill") { wm.killMode = true; return "ok"; }
    if (cmd == "getprop") {
        auto p = splitArgs(rest, ' ');
        if (p.size() < 2) return "not enough args";
        auto* w = wm.selectWindow(p[0]);
        return w ? wm.getProp(*w, p[1], json) : "window not found";
    }
    if (cmd == "setprop") { std::string r = wm.dispatch("setprop", rest); wm.flushPending(); return r; } // before 0.53
    if (cmd == "decorations") {
        auto* w = wm.selectWindow(rest);
        return w ? wm.decorations(*w, json) : "none";
    }
    if (cmd == "configerrors") {
        auto& e = cfg.errors();
        return list(e, [&](const std::string& s) { return json ? jstr(s) : s + "\n"; });
    }
    if (cmd == "layouts") return json ? R"(["dwindle","master","scrolling","monocle"])" : "dwindle\nmaster\nscrolling\nmonocle\n";
    if (cmd == "animations") {
        std::string o = json ? "[[" : "animations:\n";
        bool first = true;
        for (auto& [name, n] : cfg.animationNodes()) {
            auto s = cfg.animation(name);
            if (json) { o += std::format("{}{{\"name\": {}, \"overridden\": {}, \"bezier\": {}, \"enabled\": {}, \"speed\": {:.2f}, \"style\": {}}}", first ? "" : ",", jstr(name), jbool(n.overridden), jstr(s.curve), jbool(s.enabled), s.durationMs / 100.0, jstr(s.style)); first = false; }
            else o += std::format("\n\tname: {}\n\t\toverriden: {}\n\t\tbezier: {}\n\t\tenabled: {}\n\t\tspeed: {:.2f}\n\t\tstyle: {}\n", name, (int)n.overridden, s.curve, (int)s.enabled, s.durationMs / 100.0, s.style);
        }
        o += json ? "],[" : "\n\nbeziers:\n";
        first = true;
        for (auto& [name, b] : cfg.beziers().all()) {
            if (json) { o += std::format("{}{{\"name\": {}, \"X0\": {:.2f}, \"Y0\": {:.2f}, \"X1\": {:.2f}, \"Y1\": {:.2f}}}", first ? "" : ",", jstr(name), b.x0(), b.y0(), b.x1(), b.y1()); first = false; }
            else o += std::format("\n\tname: {}\n\t\tX0: {:.2f}\n\t\tY0: {:.2f}\n\t\tX1: {:.2f}\n\t\tY1: {:.2f}", name, b.x0(), b.y0(), b.x1(), b.y1());
        }
        return o + (json ? "]]" : "\n");
    }
    if (cmd == "cursorpos") {
        auto [x, y] = wm.backend().cursorPos();
        return json ? std::format("{{\"x\": {:.0f}, \"y\": {:.0f}}}", x, y) : std::format("{:.0f}, {:.0f}", x, y);
    }
    if (cmd == "splash") return "Hyprcider: your hyprland.conf, on a Mac";
    if (cmd == "devices") {
        // macos has one pointer and one keyboard
        const auto k = wm.backend().keyboardLayouts();
        const std::string keymap = k.active >= 0 && k.active < (int)k.names.size() ? k.names[(size_t)k.active] : "";
        if (json)
            return std::format(R"({{
"mice": [{{"address": "0x1", "name": "macos-pointer", "defaultSpeed": 0.00000, "scrollFactor": -1.00}}],
"keyboards": [{{"address": "0x2", "name": "macos-keyboard", "rules": "", "model": "", "layout": {}, "variant": {}, "options": {}, "active_layout_index": {}, "active_keymap": {}, "capsLock": {}, "numLock": false, "main": true}}],
"tablets": [],
"touch": [],
"switches": []
}})", jstr(cfg.getStr("input:kb_layout")), jstr(cfg.getStr("input:kb_variant")), jstr(cfg.getStr("input:kb_options")), k.active, jstr(keymap), jbool(k.capsLock));
        return std::format("mice:\n\tMouse at 1:\n\t\tmacos-pointer\n\t\t\tdefault speed: 0.00000\n\t\t\tscroll factor: -1.00\n\n\nKeyboards:\n\tKeyboard at 2:\n\t\tmacos-keyboard\n\t\t\tactive layout index: {}\n\t\t\tactive keymap: {}\n\t\t\tcapsLock: {}\n\t\t\tnumLock: no\n\t\t\tmain: yes\n\n\nTablets:\n\n\nTouch:\n\n\nSwitches:\n",
                           k.active, keymap, k.capsLock ? "yes" : "no");
    }
    if (cmd == "switchxkblayout") { // we ignore the device name
        auto p = splitArgs(rest, ' ');
        const auto k = wm.backend().keyboardLayouts();
        const int n = (int)k.names.size();
        if (p.size() < 2) return "not enough args";
        if (!n) return "no device";
        int to = p[1] == "next" ? (k.active + 1) % n : p[1] == "prev" ? (k.active + n - 1) % n : -1;
        if (to < 0) {
            if (p[1].empty() || !std::ranges::all_of(p[1], [](unsigned char c) { return std::isdigit(c); })) return "invalid arg 2";
            to = std::atoi(p[1].c_str());
            if (to >= n) return "layout idx out of range of " + std::to_string(n);
        }
        wm.backend().useLayout(to);
        return "ok";
    }
    if (cmd == "layers") { // cant list the menu bar and dock
        std::string o = list(wm.monitors(), [&](auto& m) { return json ? jstr(m.name) + ": {\"levels\": {\"0\": [], \"1\": [], \"2\": [], \"3\": []}}" : "Monitor " + m.name + ":\n\n"; });
        if (json) { o.front() = '{'; o.back() = '}'; }
        return o;
    }
    if (cmd == "globalshortcuts") return json ? "[]" : "";
    if (cmd == "plugin") return "no plugins loaded";
    if (cmd == "notify") {
        auto p = splitArgs(rest, ' ', 4);
        wm.backend().notify(p.size() > 3 ? p[3] : rest, p.size() > 1 ? std::atoi(p[1].c_str()) : 5000);
        return "ok";
    }
    if (cmd == "seterror") {
        auto p = splitArgs(rest, ' ', 2);
        wm.backend().showErrorBar(p.size() > 1 && p[0] != "disable" ? std::vector<std::string>{p[1]} : std::vector<std::string>{});
        return "ok";
    }
    if (cmd == "dismissnotify" || cmd == "setcursor" || cmd == "reloadshaders" || cmd == "output") return "ok";
    if (cmd == "systeminfo") {
        struct utsname u{};
        uname(&u);
        std::string o = about + std::format("\n\nSystem Information:\nSystem name: {}\nRelease: {}\nVersion: {}\n\nMonitor info:", u.sysname, u.release, u.version); // no host name since people paste this in issues
        for (auto& m : wm.monitors()) o += std::format("\n\tPanel {}: {:.0f}x{:.0f}, {}", m.name, m.full.w * m.scale, m.full.h * m.scale, m.description);
        return o + "\n";
    }
    if ((cmd == "animtest" || cmd == "animstats" || cmd == "settings" || cmd == "mac") && ex.platformCommand) return ex.platformCommand(req);
    return "unknown request";
}

std::string handleHyprCtl(WindowManager& wm, const std::string& request, const HyprCtlExtras& ex) {
    if (request.starts_with("[[BATCH]]")) {
        std::string out;
        for (auto& r : splitArgs(request.substr(9), ';')) {
            if (r.empty()) continue;
            out += one(wm, r, ex) + "\n\n";
        }
        return out;
    }
    return one(wm, request, ex);
}

} // namespace hm
