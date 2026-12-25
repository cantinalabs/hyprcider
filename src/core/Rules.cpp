// window rules workspace rules and monitors
#include "Json.hpp"
#include "Log.hpp"
#include "WindowManager.hpp"
#include <algorithm>
#include <cmath>

namespace hm {

std::string plainName(std::string s) { // all spellings of the same rule
    std::erase(s, '_');
    std::ranges::transform(s, s.begin(), [](unsigned char c) { return std::tolower(c); });
    return s;
}

static bool on(const std::string& v) { return v.empty() || !(v == "0" || v == "false" || v == "off" || v == "no" || v == "unset"); }

// sizes and positions
struct Expr {
    const std::string&                   s;
    double                               full; // what 100 percent is
    const std::map<std::string, double>& vars;
    size_t                               i  = 0;
    bool                                 ok = true;
    void   skip() { while (i < s.size() && std::isspace((unsigned char)s[i])) ++i; }
    double sum() {
        double v = product();
        for (skip(); i < s.size() && (s[i] == '+' || s[i] == '-'); skip()) { const char op = s[i++]; const double r = product(); v += op == '+' ? r : -r; }
        return v;
    }
    double product() {
        double v = atom();
        for (skip(); i < s.size() && (s[i] == '*' || s[i] == '/'); skip()) { const char op = s[i++]; const double r = atom(); v = op == '*' ? v * r : r != 0 ? v / r : 0; }
        return v;
    }
    double atom() {
        skip();
        if (i >= s.size()) { ok = false; return 0; }
        if (s[i] == '-') { ++i; return -atom(); }
        if (s[i] == '+') { ++i; return atom(); }
        if (s[i] == '(') { ++i; const double v = sum(); skip(); if (i < s.size() && s[i] == ')') ++i; else ok = false; return v; }
        if (std::isdigit((unsigned char)s[i]) || s[i] == '.') {
            char* end;
            double v = std::strtod(s.c_str() + i, &end);
            i = (size_t)(end - s.c_str());
            if (i < s.size() && s[i] == '%') { ++i; v = v / 100 * full; }
            else if (s.compare(i, 2, "px") == 0) i += 2;
            return v;
        }
        size_t j = i;
        while (j < s.size() && (std::isalnum((unsigned char)s[j]) || s[j] == '_')) ++j;
        auto it = vars.find(s.substr(i, j - i));
        if (j == i || it == vars.end()) { ok = false; return 0; }
        i = j;
        return it->second;
    }
};

std::optional<double> evaluate(const std::string& text, double full, const std::map<std::string, double>& vars) {
    Expr e{text, full, vars};
    const double v = e.sum();
    e.skip();
    if (!e.ok || e.i != text.size()) return std::nullopt;
    return v;
}

static std::vector<std::string> spaced(const std::string& s) { // split on spaces outside brackets
    std::vector<std::string> out{""};
    int depth = 0;
    for (char c : s) {
        depth += c == '(' ? 1 : c == ')' ? -1 : 0;
        if (std::isspace((unsigned char)c) && depth == 0) { if (!out.back().empty()) out.push_back(""); }
        else out.back() += c;
    }
    if (out.back().empty()) out.pop_back();
    return out;
}

void WindowManager::placeFloating(Window& w, const std::string& size, const std::string& move, bool center) {
    const Monitor& m = monitorFor(w.workspace);
    const Box&     a = m.usable;
    if (!w.hasFloatBox) {
        w.floatBox = w.frame.empty() ? Box{0, 0, a.w / 2, a.h / 2} : w.frame;
        w.hasFloatBox = true;
        center |= move.empty();
    }
    Box& b = w.floatBox;
    const auto [cx, cy] = m_backend.cursorPos();
    auto vars = [&] {
        return std::map<std::string, double>{{"monitor_w", a.w}, {"monitor_h", a.h}, {"window_w", b.w}, {"window_h", b.h}, {"window_x", b.x - a.x}, {"window_y", b.y - a.y},
                                             {"cursor_x", cx - a.x}, {"cursor_y", cy - a.y}};
    };
    if (auto p = spaced(size); p.size() >= 2) {
        auto one = [&](std::string s, double now, double full, const char* self) {
            const char lim = s[0] == '<' || s[0] == '>' ? s[0] : 0; // old at most and at least
            if (lim) s.erase(0, 1);
            auto v = vars();
            v[self] = now;
            const double x = evaluate(s, full, v).value_or(now);
            return lim == '<' ? std::min(now, x) : lim == '>' ? std::max(now, x) : x;
        };
        const Box before = b;
        const double nw = one(p[0], b.w, a.w, "w"), nh = one(p[1], b.h, a.h, "h");
        b.w = std::max(1.0, nw); b.h = std::max(1.0, nh);
        b.x = before.cx() - b.w / 2; b.y = before.cy() - b.h / 2;
    }
    if (w.maxSize.first > 0) { b.w = std::min(b.w, w.maxSize.first); b.h = std::min(b.h, w.maxSize.second); }
    if (w.minSize.first > 0) { b.w = std::max(b.w, w.minSize.first); b.h = std::max(b.h, w.minSize.second); }
    if (auto p = spaced(move); !p.empty()) {
        bool onscreen = false, cursor = false;
        while (p.size() > 2) { onscreen |= p[0] == "onscreen"; cursor |= p[0] == "cursor"; p.erase(p.begin()); }
        if (p.size() == 2) {
            auto v = vars();
            v["w"] = b.w; v["h"] = b.h;
            if (cursor) { b.x = cx + evaluate(p[0], b.w, v).value_or(0); b.y = cy + evaluate(p[1], b.h, v).value_or(0); }
            else { b.x = a.x + evaluate(p[0], a.w, v).value_or(b.x - a.x); b.y = a.y + evaluate(p[1], a.h, v).value_or(b.y - a.y); }
            if (onscreen) { b.x = std::clamp(b.x, a.x, std::max(a.x, a.right() - b.w)); b.y = std::clamp(b.y, a.y, std::max(a.y, a.bottom() - b.h)); }
        }
    } else if (center) { b.x = a.cx() - b.w / 2; b.y = a.cy() - b.h / 2; }
    b = b.round();
}

// window rules
bool WindowManager::matchRule(const WindowRule& r, const Window& w) const {
    return r.enabled && !r.matches.empty() && std::ranges::all_of(r.matches, [&](auto& m) { return matchProp(m.first, m.second, w); });
}

// checked again when the title or tags change
void WindowManager::applyDynamicRules(Window& w) {
    std::erase_if(w.tags, [](const std::string& t) { return t.ends_with("*"); });
    for (auto& r : m_cfg.windowRules()) // tags first since other rules use them
        for (auto& [eff, val] : r.effects)
            if (plainName(eff) == "tag" && matchRule(r, w)) {
                std::string t = trim(val);
                const char how = t[0] == '+' || t[0] == '-' ? t[0] : '+';
                if (t[0] == '+' || t[0] == '-') t.erase(0, 1);
                if (how == '-') { w.tags.erase(t); w.tags.erase(t + "*"); } else w.tags.insert(t + "*");
            }
    w.noAnim = w.noFocus = w.stayFocused = w.keepRatio = w.persistentSize = w.noFollowMouse = false;
    w.minSize = w.maxSize = {0, 0};
    w.borderSize = -1;
    w.rounding = -1;
    w.borderColor.clear();
    const Box a = m_monitors.empty() ? Box{} : m_monitors.front().usable;
    auto pair = [&](const std::string& v) -> std::pair<double, double> {
        auto p = spaced(v);
        if (p.size() < 2) return {0, 0};
        const std::map<std::string, double> vars{{"monitor_w", a.w}, {"monitor_h", a.h}, {"window_w", w.frame.w}, {"window_h", w.frame.h}};
        return {evaluate(p[0], a.w, vars).value_or(0), evaluate(p[1], a.h, vars).value_or(0)};
    };
    auto apply = [&](const std::string& eff, const std::string& val) {
        const std::string e = plainName(eff);
        if (e == "noanim") w.noAnim = on(val);
        else if (e == "nofocus") w.noFocus = on(val);
        else if (e == "nofollowmouse") w.noFollowMouse = on(val);
        else if (e == "stayfocused") w.stayFocused = on(val);
        else if (e == "keepaspectratio") w.keepRatio = on(val);
        else if (e == "persistentsize") w.persistentSize = on(val);
        else if (e == "minsize") w.minSize = pair(val);
        else if (e == "maxsize") w.maxSize = pair(val);
        else if (e == "bordersize") w.borderSize = std::atoi(val.c_str());
        else if (e == "rounding") w.rounding = std::atoi(val.c_str());
        else if (e == "norounding") w.rounding = on(val) ? 0 : -1;
        else if (e == "noborder") w.borderSize = on(val) ? 0 : -1;
        else if (e == "decorate") { if (!on(val)) w.borderSize = 0; }
        else if (e == "bordercolor") w.borderColor = val;
    };
    for (auto& r : m_cfg.windowRules()) if (matchRule(r, w)) for (auto& [eff, val] : r.effects) apply(eff, val);
    for (auto& [k, v] : w.props) apply(k, v); // setprop beats rules
}

std::string WindowManager::setProp(Window& w, const std::string& prop, const std::string& value) {
    const std::string p = plainName(prop);
    if (value == "unset" || value == "-1") std::erase_if(w.props, [&](auto& x) { return x.first == p; });
    else {
        std::erase_if(w.props, [&](auto& x) { return x.first == p; });
        w.props.emplace_back(p == "activebordercolor" ? "bordercolor" : p, value);
    }
    applyDynamicRules(w);
    if (laidOut(w.workspace)) arrange(w.workspace);
    return "ok";
}

int WindowManager::focusHistory(const Window& w) const {
    return (int)std::ranges::count_if(m_windows, [&](auto& o) { return o.second.focusSerial > w.focusSerial; });
}

std::string WindowManager::getProp(const Window& w, const std::string& prop, bool json) const {
    const std::string p = plainName(prop);
    std::optional<std::string> set; // the last one wins
    for (auto& r : m_cfg.windowRules()) if (matchRule(r, w)) for (auto& [eff, val] : r.effects) if (plainName(eff) == p) set = val;
    for (auto& [k, v] : w.props) if (k == p) set = v;
    auto say = [&](const std::string& v, bool text = false) { return json ? std::format("{{\"{}\": {}}}", prop, text ? jstr(v) : v) : v; };
    auto size = [&](std::pair<double, double> s, const char* none) {
        auto one = [&](double v) { return v > 0 ? std::format("{:g}", v) : std::string(none); };
        return json ? std::format("{{\"{}\": [{},{}]}}", prop, one(s.first), one(s.second)) : one(s.first) + " " + one(s.second);
    };
    if (p == "maxsize") return size(w.maxSize, json ? "null" : "inf");
    if (p == "minsize") return size(w.minSize, "20");
    if (p == "opacity") return say(std::format("{:g}", w.opacityActive));
    if (p == "opacityinactive") return say(std::format("{:g}", w.opacityInactive));
    if (p == "opacityfullscreen") return say("1");
    if (p == "activebordercolor" || p == "inactivebordercolor") return say(to_string(borderColorOf(w, p[0] == 'a')), true);
    if (p == "bordersize") return say(std::format("{:g}", borderSizeOf(w)));
    if (p == "rounding") return say(std::to_string(w.rounding >= 0 ? w.rounding : m_cfg.getInt("decoration:rounding")));
    if (p == "roundingpower") return say(set.value_or(std::format("{:g}", m_cfg.getFloat("decoration:rounding_power"))));
    if (p == "animation") return say(set.value_or(json ? "" : "(unset)"), true);
    if (p == "idleinhibit") return say(set.value_or("none"), true);
    if (p == "scrollmouse" || p == "scrolltouchpad") return say(set.value_or("1"));
    static const char* FLAGS[] = {"opacityoverride", "opacityinactiveoverride", "opacityfullscreenoverride", "allowsinput", "decorate", "focusonactivate", "keepaspectratio",
                                  "nearestneighbor", "noanim", "noblur", "nodim", "nofocus", "nomaxsize", "noshadow", "noshortcutsinhibit", "opaque", "dimaround", "forcergbx",
                                  "syncfullscreen", "immediate", "xray", "renderunfocused", "nofollowmouse", "noscreenshare", "novrr", "persistentsize", "stayfocused"};
    if (std::ranges::any_of(FLAGS, [&](const char* f) { return p == f; })) return say(jbool(set ? on(*set) : p == "decorate"));
    return "prop not found";
}

std::string WindowManager::decorations(const Window& w, bool json) const {
    std::vector<std::pair<const char*, int>> all;
    if (borderSizeOf(w) > 0) all.push_back({"Border", 10000});
    if (w.group) all.push_back({"GroupBar", 1});
    std::string out = json ? "[" : "Decoration\tPriority\n";
    for (auto& [name, prio] : all) out += json ? std::format("{}{{\n\"decorationName\": \"{}\",\n\"priority\": {}\n}}", out.size() > 1 ? "," : "", name, prio) : std::format("{}\t{}\n", name, prio);
    return json ? out + "]" : out;
}

// only once on open
void WindowManager::applyRules(Window& w) {
    Monitor* mon = focusedMonitor();
    if (!mon) return;
    applyDynamicRules(w);
    std::string size, move, group;
    bool center = false;
    std::vector<const std::vector<std::pair<std::string, std::string>>*> all;
    for (auto& r : m_cfg.windowRules()) if (matchRule(r, w)) all.push_back(&r.effects);
    all.push_back(&w.props); // from the exec rules
    for (auto* effects : all) {
        for (auto& [name, val] : *effects) {
            const std::string eff = plainName(name);
            const auto args = splitArgs(val, ' ');
            if (eff == "unmanaged") w.unmanaged = on(val);
            else if (eff == "float") w.floating = on(val);
            else if (eff == "tile") w.floating = !on(val);
            else if (eff == "pseudo") w.pseudo = on(val);
            else if (eff == "scrollingwidth") w.scrollWidth = std::atof(val.c_str());
            else if (eff == "fullscreen") w.fullscreen = w.fullscreenClient = on(val) ? 2 : 0;
            else if (eff == "maximize") w.fullscreen = w.fullscreenClient = on(val) ? 1 : 0;
            else if (eff == "fullscreenstate") { w.fullscreen = std::clamp(std::atoi(args[0].c_str()), 0, 2); w.fullscreenClient = args.size() > 1 ? std::atoi(args[1].c_str()) : w.fullscreen; }
            else if (eff == "pin") { if (on(val)) w.pinned = w.floating = true; }
            else if (eff == "noinitialfocus") w.noInitialFocus = on(val);
            else if (eff == "monitor") { if (Monitor* m = selectMonitor(val)) { w.workspace = m->activeWorkspace; w.goThere = true; } }
            else if (eff == "workspace") {
                if (val.starts_with("unset") || val.empty()) continue;
                const bool silent = val.ends_with(" silent");
                if (const int id = resolveWorkspace(silent ? val.substr(0, val.size() - 7) : val, *mon)) w.workspace = id;
                w.goThere = !silent;
                if (silent) w.noInitialFocus = true;
            }
            else if (eff == "size") size = val;
            else if (eff == "move") { move = val; center = false; }
            else if (eff == "center") { center = on(val); if (center) move.clear(); }
            else if (eff == "group") group += (group.empty() ? "" : " ") + (val == "on" || val == "true" || val == "1" ? std::string("set") : val);
            else if (eff == "opacity") {
                w.opacityActive   = (float)std::atof(args[0].c_str());
                w.opacityInactive = args.size() > 1 ? (float)std::atof(args[1].c_str()) : w.opacityActive;
            }
            // macos wont let us do the rest
        }
    }
    for (auto& g : splitArgs(group, ' ')) {
        if (g == "set" || g == "new") w.groupRule |= Window::GROUP_SET;
        if (g == "new" || g == "barred") w.groupRule |= Window::GROUP_BARRED;
        if (g == "lock") w.groupRule |= Window::GROUP_LOCK;
        if (g == "deny") w.groupRule |= Window::GROUP_DENY;
        if (g == "invade") w.groupRule |= Window::GROUP_INVADE;
        if (g == "override" || g == "unset") w.groupRule = 0;
    }
    if (w.persistentSize && size.empty())
        if (auto it = m_sizes.find(w.cls); it != m_sizes.end()) size = std::format("{} {}", it->second.first, it->second.second);
    if (!size.empty() || !move.empty() || center) placeFloating(w, size, move, center);
}

// workspace rules
bool WindowManager::matchesWorkspace(const std::string& in, int ws) const {
    const std::string s = trim(in);
    if (s.empty()) return true;
    if (std::ranges::all_of(s, [](unsigned char c) { return std::isdigit(c); })) return std::atoi(s.c_str()) == ws;
    if (s.starts_with("name:")) return workspaceName(ws) == s.substr(5);
    if (s.starts_with("special")) return workspaceName(ws) == (s == "special" ? "special:special" : s);
    auto range = [](const std::string& p, long& from, long& to) {
        const auto d = p.find('-', 1);
        from = std::atol(p.c_str());
        to   = d == std::string::npos ? from : std::atol(p.c_str() + d + 1);
        return !p.empty() && std::isdigit((unsigned char)p[0]) && to >= from;
    };
    for (size_t i = 0; i < s.size(); ++i) {
        const char what = s[i];
        if (std::isspace((unsigned char)what)) continue;
        const auto end = s.find(']', i);
        if (end == std::string::npos || i + 1 >= s.size() || s[i + 1] != '[') return false;
        std::string p = s.substr(i + 2, end - i - 2);
        i = end;
        long from = 0, to = 0;
        if (what == 'r') { if (!range(p, from, to) || ws < from || ws > to) return false; }
        else if (what == 's') { if (truthy(p) != isSpecialId(ws)) return false; }
        else if (what == 'n') {
            const std::string name = workspaceName(ws);
            if (p.starts_with("s:")) { if (!name.starts_with(p.substr(2))) return false; }
            else if (p.starts_with("e:")) { if (!name.ends_with(p.substr(2))) return false; }
            else if (truthy(p) != (ws <= NAMED_WORKSPACE_START)) return false;
        } else if (what == 'm') {
            auto* self = const_cast<WindowManager*>(this);
            const Monitor* m = self->selectMonitor(p);
            if (!m || self->monitorFor(ws).id != m->id) return false;
        } else if (what == 'w') {
            int tiled = -1;
            bool pinned = false, groups = false, seen = false;
            size_t k = 0;
            for (; k < p.size() && std::isalpha((unsigned char)p[k]); ++k) {
                if (p[k] == 't') tiled = 1; else if (p[k] == 'f') tiled = 0; else if (p[k] == 'p') pinned = true; else if (p[k] == 'g') groups = true; else if (p[k] == 'v') seen = true; else return false;
            }
            if (!range(p.substr(k), from, to)) return false;
            // monocle shows one at a time
            const auto lay = m_layoutOf.find(ws);
            const bool oneAtATime = lay != m_layoutOf.end() && lay->second == m_monocle.get();
            WindowID   front = 0;
            for (auto& [id, w] : m_windows) if (w.workspace == ws && !w.floating && (!front || w.focusSerial > m_windows.at(front).focusSerial)) front = id;
            const long n = std::ranges::count_if(m_windows, [&](auto& x) {
                const Window& w = x.second;
                return w.workspace == ws && (tiled < 0 || w.floating != (tiled == 1)) && (!pinned || w.pinned) && (!groups || (w.group && !w.behind)) && (!seen || (!w.behind && (w.floating || !oneAtATime || w.id == front)));
            });
            if (n < from || n > to) return false;
        } else if (what == 'f') {
            int mode = 0;
            for (auto& [id, w] : m_windows) if (w.workspace == ws && w.fullscreen) mode = w.fullscreen;
            const int want = std::atoi(p.c_str()); // -1 none 0 fullscreen 1 maximized
            if (want == -1 ? mode != 0 : want == 1 ? mode != 1 : mode != 2) return false;
        } else return false;
    }
    return true;
}

WorkspaceRule WindowManager::ruleFor(int ws) const {
    WorkspaceRule all;
    for (auto& r : m_cfg.workspaceRules()) {
        if (!r.enabled || !matchesWorkspace(r.selector, ws)) continue;
        if (r.gapsIn) all.gapsIn = r.gapsIn;
        if (r.gapsOut) all.gapsOut = r.gapsOut;
        if (r.borderSize) all.borderSize = r.borderSize;
        if (r.border) all.border = r.border;
        if (r.rounding) all.rounding = r.rounding;
        if (r.persistent) all.persistent = r.persistent;
        if (!r.monitor.empty()) all.monitor = r.monitor;
        if (!r.onCreatedEmpty.empty()) all.onCreatedEmpty = r.onCreatedEmpty;
        if (!r.defaultName.empty()) all.defaultName = r.defaultName;
        if (!r.layout.empty()) all.layout = r.layout;
        for (auto& [k, v] : r.layoutOpts) all.layoutOpts[k] = v;
    }
    return all;
}

// 0 if the rule isnt for a single workspace
int WindowManager::ruleTarget(const WorkspaceRule& r) const {
    const std::string s = trim(r.selector);
    if (!s.empty() && std::ranges::all_of(s, [](unsigned char c) { return std::isdigit(c); })) return std::atoi(s.c_str());
    if (s.starts_with("name:") && s.size() > 5) return const_cast<WindowManager*>(this)->namedWorkspace(s.substr(5));
    return 0;
}

Monitor* WindowManager::boundMonitor(int ws) {
    for (auto& r : m_cfg.workspaceRules())
        if (r.enabled && !r.monitor.empty() && ruleTarget(r) == ws)
            if (Monitor* m = selectMonitor(r.monitor)) return m;
    return nullptr;
}

bool WindowManager::isForeign(int ws, const Monitor& m) const {
    const Monitor* b = const_cast<WindowManager*>(this)->boundMonitor(ws);
    return b && b->id != m.id;
}

void WindowManager::applyWorkspaceNames() {
    for (auto& r : m_cfg.workspaceRules()) if (const int id = ruleTarget(r); id > 0 && !r.defaultName.empty()) m_names.try_emplace(id, r.defaultName);
}

// on created empty
void WindowManager::createdEmpty(int ws) {
    if (auto r = ruleFor(ws); !r.onCreatedEmpty.empty()) dispatch("exec", r.onCreatedEmpty);
}

std::array<double, 4> WindowManager::gapsIn(int ws) const { auto r = ruleFor(ws); return r.gapsIn ? *r.gapsIn : m_cfg.getGaps("general:gaps_in"); }
std::array<double, 4> WindowManager::gapsOut(int ws) const { auto r = ruleFor(ws); return r.gapsOut ? *r.gapsOut : m_cfg.getGaps("general:gaps_out"); }
double WindowManager::borderOn(int ws) const {
    auto r = ruleFor(ws);
    if (r.border && !*r.border) return 0;
    return r.borderSize ? *r.borderSize : (double)m_cfg.getInt("general:border_size");
}

// monitors
void WindowManager::applyReserved() {
    for (auto& m : m_monitors) {
        if (m.work.empty()) m.work = m.usable;
        std::array<double, 4> space{};
        for (auto& r : m_cfg.monitorRules())
            if (r.output.empty() || r.output == m.name || (r.output.starts_with("desc:") && m.description.starts_with(trim(r.output.substr(5)))))
                space = r.reserved;
        for (auto& [pid, on] : m_bars) // may be in the config too so dont add them up
            for (auto& [name, bar] : on)
                if (name.empty() || name == m.name) {
                    space[0] = std::max(space[0], bar[0]);
                    space[1] = std::max(space[1], bar[3]);
                    space[2] = std::max(space[2], bar[1]);
                    space[3] = std::max(space[3], bar[2]);
                }
        m.usable = m.work.inset(space[0], space[1], space[2], space[3]);
    }
}

void WindowManager::reserve(pid_t pid, const std::string& monitor, const std::array<double, 4>& space) {
    const auto [it, fresh] = m_bars.try_emplace(pid);
    if (fresh && pid) m_backend.whenGone(pid, [this, pid] {
        const auto had = m_bars.extract(pid);
        if (had && !had.mapped().empty()) { applyReserved(); retileAll(); }
    });
    const auto now = it->second.find(monitor);
    const bool none = space == std::array<double, 4>{};
    if (now == it->second.end() ? none : now->second == space) return;
    if (none) it->second.erase(now);
    else it->second[monitor] = space;
    applyReserved();
    retileAll();
}

} // namespace hm
