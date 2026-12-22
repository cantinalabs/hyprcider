#include "HyprCtl.hpp"
#include "Json.hpp"
#include "WindowManager.hpp"
#include <algorithm>

namespace hm {

static std::string groupList(WindowManager& wm, const Window& w, const char* quote) {
    std::string out;
    for (WindowID id : wm.groupOf(w)) out += std::format("{}{}{}{}", out.empty() ? "" : ",", quote, addressOf(id), quote);
    return out;
}

static std::string clientJson(WindowManager& wm, const Window& w) {
    return std::format(R"({{
    "address": "{}",
    "mapped": true,
    "hidden": {},
    "at": [{:.0f}, {:.0f}],
    "size": [{:.0f}, {:.0f}],
    "workspace": {{"id": {}, "name": {}}},
    "floating": {},
    "pseudo": {},
    "monitor": {},
    "class": {},
    "title": {},
    "initialClass": {},
    "initialTitle": {},
    "pid": {},
    "xwayland": false,
    "pinned": {},
    "fullscreen": {},
    "fullscreenClient": {},
    "grouped": [{}],
    "tags": [],
    "swallowing": "0x0",
    "focusHistoryID": {},
    "inhibitingIdle": false,
    "xdgTag": "",
    "xdgDescription": "",
    "bundleID": {},
    "appName": {}
}})",
                       w.address(), jbool(w.hidden), w.frame.x, w.frame.y, w.frame.w, w.frame.h, w.workspace, jstr(wm.workspaceName(w.workspace)),
                       jbool(w.floating), jbool(w.pseudo), w.monitor, jstr(w.cls), jstr(w.title), jstr(w.initialClass), jstr(w.initialTitle),
                       w.pid, jbool(w.pinned), w.fullscreen, w.fullscreen, groupList(wm, w, "\""), 0, jstr(w.bundleID), jstr(w.appName));
}

static std::string clientText(WindowManager& wm, const Window& w) {
    return std::format("Window {:x} -> {}:\n\tmapped: 1\n\thidden: {}\n\tat: {:.0f},{:.0f}\n\tsize: {:.0f},{:.0f}\n\tworkspace: {} ({})\n\tfloating: {}\n"
                       "\tpseudo: {}\n\tmonitor: {}\n\tclass: {}\n\ttitle: {}\n\tinitialClass: {}\n\tinitialTitle: {}\n\tpid: {}\n\txwayland: 0\n"
                       "\tpinned: {}\n\tfullscreen: {}\n\tfullscreenClient: {}\n\tgrouped: {}\n\ttags: \n\tswallowing: 0\n\tfocusHistoryID: 0\n\tbundleID: {}\n\n",
                       w.id, w.title, (int)w.hidden, w.frame.x, w.frame.y, w.frame.w, w.frame.h, w.workspace, wm.workspaceName(w.workspace),
                       (int)w.floating, (int)w.pseudo, w.monitor, w.cls, w.title, w.initialClass, w.initialTitle, w.pid, (int)w.pinned,
                       w.fullscreen, w.fullscreen, w.group ? groupList(wm, w, "") : "0", w.bundleID);
}

static std::string workspaceJson(WindowManager& wm, const Workspace& ws) {
    int count = 0;
    bool full = false;
    const Window* last = nullptr;
    for (auto& [id, w] : wm.windows())
        if (w.workspace == ws.id) {
            ++count;
            full |= w.fullscreen != 0;
            if (!last || w.focusSerial > last->focusSerial) last = &w;
        }
    auto* mon = wm.monitorById(ws.monitor);
    return std::format(R"({{
    "id": {},
    "name": {},
    "monitor": {},
    "monitorID": {},
    "windows": {},
    "hasfullscreen": {},
    "lastwindow": "{}",
    "lastwindowtitle": {},
    "ispersistent": false
}})",
                       ws.id, jstr(ws.name), jstr(mon ? mon->name : ""), ws.monitor, count, jbool(full), last ? last->address() : "0x0",
                       jstr(last ? last->title : ""));
}

static std::string monitorJson(WindowManager& wm, const Monitor& m) {
    auto* f = wm.focusedMonitor();
    return std::format(R"({{
    "id": {},
    "name": {},
    "description": {},
    "make": "Apple",
    "model": {},
    "serial": "",
    "width": {:.0f},
    "height": {:.0f},
    "physicalWidth": 0,
    "physicalHeight": 0,
    "refreshRate": {:.5f},
    "x": {:.0f},
    "y": {:.0f},
    "activeWorkspace": {{"id": {}, "name": {}}},
    "specialWorkspace": {{"id": {}, "name": {}}},
    "reserved": [{:.0f}, {:.0f}, {:.0f}, {:.0f}],
    "scale": {:.2f},
    "transform": 0,
    "focused": {},
    "dpmsStatus": true,
    "vrr": false,
    "solitary": "0",
    "activelyTearing": false,
    "directScanoutTo": "0",
    "disabled": false,
    "currentFormat": "XRGB8888",
    "mirrorOf": "none",
    "availableModes": []
}})",
                       m.id, jstr(m.name), jstr(m.description), jstr(m.description), m.full.w * m.scale, m.full.h * m.scale, m.refreshRate, m.full.x,
                       m.full.y, m.activeWorkspace, jstr(wm.workspaceName(m.activeWorkspace)), m.activeSpecial,
                       jstr(m.activeSpecial ? wm.workspaceName(m.activeSpecial) : ""), m.usable.x - m.full.x, m.usable.y - m.full.y,
                       m.full.right() - m.usable.right(), m.full.bottom() - m.usable.bottom(), m.scale, jbool(f && f->id == m.id));
}

template <class T, class F> static std::string jsonArray(const std::vector<T>& v, F f) {
    std::string o = "[";
    for (size_t i = 0; i < v.size(); ++i) o += (i ? "," : "") + f(v[i]);
    return o + "]";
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

    if (cmd == "version") {
        if (json)
            return R"({"branch": "hyprmac", "commit": "hyprmac", "version": "0.56.0", "dirty": false, "commit_message": "hyprmac 0.1.0 prototype", "commit_date": "", "tag": "v0.56.0-hyprmac", "commits": "0", "buildAquamarine": "", "buildHyprlang": "0.6.8", "buildHyprutils": "0.14.5", "buildHyprcursor": "", "buildHyprgraphics": "", "flags": [], "hyprmac": "0.1.0"})";
        return "hyprmac 0.1.0 (Hyprland 0.56 compatible config and IPC) built with hyprlang 0.6.8\n";
    }
    if (cmd == "clients") {
        std::vector<const Window*> ws;
        for (auto& [id, w] : wm.windows()) ws.push_back(&w);
        if (json) return jsonArray(ws, [&](const Window* w) { return clientJson(wm, *w); });
        std::string o;
        for (auto* w : ws) o += clientText(wm, *w);
        return o;
    }
    if (cmd == "activewindow") {
        auto* w = wm.focused();
        if (!w) return json ? "{}" : "Invalid";
        return json ? clientJson(wm, *w) : clientText(wm, *w);
    }
    if (cmd == "workspaces") {
        auto ws = wm.workspaces();
        if (json) return jsonArray(ws, [&](const Workspace& w) { return workspaceJson(wm, w); });
        std::string o;
        for (auto& w : ws) o += std::format("workspace ID {} ({}) on monitor {}:\n\twindows: {}\n\n", w.id, w.name, w.monitor, 0);
        return o;
    }
    if (cmd == "activeworkspace") {
        auto* m = wm.focusedMonitor();
        if (!m) return "Invalid";
        Workspace w{.id = m->activeWorkspace, .name = wm.workspaceName(m->activeWorkspace), .monitor = m->id};
        return json ? workspaceJson(wm, w) : std::format("workspace ID {} ({}) on monitor {}\n", w.id, w.name, m->name);
    }
    if (cmd == "monitors") {
        if (json) return jsonArray(wm.monitors(), [&](const Monitor& m) { return monitorJson(wm, m); });
        std::string o;
        for (auto& m : wm.monitors())
            o += std::format("Monitor {} (ID {}):\n\t{:.0f}x{:.0f}@{:.3f} at {:.0f}x{:.0f}\n\tdescription: {}\n\tactive workspace: {} ({})\n\tscale: {:.2f}\n\n",
                             m.name, m.id, m.full.w * m.scale, m.full.h * m.scale, m.refreshRate, m.full.x, m.full.y, m.description, m.activeWorkspace,
                             wm.workspaceName(m.activeWorkspace), m.scale);
        return o;
    }
    if (cmd == "binds") {
        auto& b = cfg.binds();
        if (json)
            return jsonArray(b, [](const Bind& x) {
                return std::format(R"({{"locked": {}, "mouse": {}, "release": {}, "repeat": {}, "longPress": {}, "non_consuming": {}, "has_description": {}, "modmask": {}, "submap": {}, "key": {}, "keycode": 0, "catch_all": false, "description": {}, "dispatcher": {}, "arg": {}}})",
                                   jbool(x.locked), jbool(x.mouse), jbool(x.release), jbool(x.repeat), jbool(x.longPress), jbool(x.nonConsuming),
                                   jbool(!x.description.empty()), x.mods, jstr(x.submap), jstr(x.key), jstr(x.description), jstr(x.dispatcher), jstr(x.arg));
            });
        std::string o;
        for (auto& x : b) o += std::format("bind\n\tmodmask: {}\n\tsubmap: {}\n\tkey: {}\n\tdispatcher: {}\n\targ: {}\n\n", x.mods, x.submap, x.key, x.dispatcher, x.arg);
        return o;
    }
    if (cmd == "dispatch") {
        std::string r;
        // Hyprland 0.57: hyprctl dispatch 'hl.dsp.focus({ workspace = 2 })'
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
        wm.retileAll();
        return "ok";
    }
    if (cmd == "reload") { wm.reloadConfig(); return "ok"; }
    if (cmd == "getoption") {
        auto r = cfg.describeOption(rest, json);
        return r ? *r : "no such option";
    }
    if (cmd == "submap") return wm.submap().empty() ? "default\n" : wm.submap() + "\n";
    if (cmd == "configerrors") {
        auto& e = cfg.errors();
        if (json) return jsonArray(e, [](const std::string& s) { return jstr(s); });
        std::string o;
        for (auto& s : e) o += s + "\n";
        return o;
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
    if (cmd == "splash") return "hyprmac: your hyprland.conf, on a Mac";
    if (cmd == "devices") return json ? R"({"mice": [], "keyboards": [], "tablets": [], "touch": [], "switches": []})" : "";
    if (cmd == "layers") return json ? "{}" : "";
    if (cmd == "globalshortcuts" || cmd == "workspacerules") return json ? "[]" : "";
    if (cmd == "plugin") return "no plugins loaded";
    if (cmd == "notify") {
        // notify ICON TIME_MS COLOR MESSAGE
        auto p = splitArgs(rest, ' ', 4);
        wm.backend().notify(p.size() > 3 ? p[3] : rest, p.size() > 1 ? std::atoi(p[1].c_str()) : 5000);
        return "ok";
    }
    if (cmd == "seterror") {
        auto p = splitArgs(rest, ' ', 2);
        wm.backend().showErrorBar(p.size() > 1 && p[0] != "disable" ? std::vector<std::string>{p[1]} : std::vector<std::string>{});
        return "ok";
    }
    if (cmd == "dismissnotify" || cmd == "setcursor" || cmd == "switchxkblayout" || cmd == "output") return "ok";
    if (cmd == "systeminfo") return "hyprmac 0.1.0 on macOS\n";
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
