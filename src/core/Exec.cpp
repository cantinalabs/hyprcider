// Starting programs: `exec = [workspace 2 silent; float] kitty`, and the launch wrappers Linux configs use.
#include "Log.hpp"
#include "WindowManager.hpp"
#include <algorithm>

namespace hm {

static std::string firstWord(const std::string& s) { return s.substr(0, s.find_first_of(" \t")); }
static std::string afterFirst(const std::string& s) { const auto p = s.find_first_of(" \t"); return p == std::string::npos ? "" : trim(s.substr(p)); }
static std::string baseName(const std::string& s) { return s.substr(s.rfind('/') + 1); }

// `[float; size 800 600] kitty`. What isn't made of window rules stays shell: `[ -f x ] && y`.
ExecRequest parseExec(const std::string& line) {
    ExecRequest r{.cmd = trim(line), .rules = {}};
    const auto end = r.cmd.find(']');
    if (!r.cmd.starts_with("[") || end == std::string::npos) return r;
    std::vector<std::pair<std::string, std::string>> rules;
    for (auto& part : splitArgs(r.cmd.substr(1, end - 1), ';')) {
        const std::string rule = trim(part);
        if (rule.empty()) continue;
        std::string name = firstWord(rule);
        if (name == "floating") name = "float";
        if (!isRuleEffect(name)) return r;
        rules.emplace_back(name, afterFirst(rule));
    }
    r.cmd   = trim(r.cmd.substr(end + 1));
    r.rules = std::move(rules);
    return r;
}

// `uwsm app -- firefox` is firefox: systemd isn't there to keep an eye on it.
std::string withoutLauncher(const std::string& line) {
    const std::string cmd = trim(line), first = baseName(firstWord(cmd));
    std::string       rest = afterFirst(cmd);
    if (first == "uwsm") {
        if (firstWord(rest) != "app") return cmd;
        rest = afterFirst(rest);
    } else if (first != "uwsm-app" && first != "app2unit" && first != "systemd-run") return cmd;
    while (rest.starts_with("-")) {
        const std::string flag = firstWord(rest);
        rest = afterFirst(rest);
        if (flag == "--") break;
        if (flag == "-s" || flag == "-a" || flag == "-u" || flag == "-t" || flag == "-p") rest = afterFirst(rest); // these take a value
    }
    return rest.empty() ? cmd : rest;
}

bool isMediaTool(const std::string& cmd) {
    static const char* TOOLS[] = {"wpctl", "pactl", "pamixer", "amixer", "ponymix", "volumectl", "swayosd-client", "brightnessctl", "light", "lightctl", "xbacklight", "playerctl"};
    const std::string  tool = baseName(firstWord(withoutLauncher(cmd)));
    return std::ranges::any_of(TOOLS, [&](const char* t) { return tool == t; });
}

std::string WindowManager::execute(const std::string& line) {
    ExecRequest r = parseExec(line);
    if (r.cmd.empty()) return "exec: no command";
    const Started s = m_backend.exec(withoutLauncher(r.cmd), m_cfg.env());
    if (!r.rules.empty()) m_starting.push_back({std::move(r.rules), s, std::chrono::steady_clock::now() + std::chrono::seconds(30)});
    return "ok";
}

// The rules of the exec that brought this window, if one did. They are for its first window only.
std::vector<std::pair<std::string, std::string>> WindowManager::takeExecRules(const Window& w) {
    const auto now = std::chrono::steady_clock::now();
    std::erase_if(m_starting, [&](auto& s) { return s.until < now; });
    const auto it = std::ranges::find_if(m_starting, [&](auto& s) { return m_backend.startedBy(s.what, w); });
    if (it == m_starting.end()) return {};
    auto rules = std::move(it->rules);
    m_starting.erase(it);
    return rules;
}

} // namespace hm
