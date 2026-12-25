// tries a layout out without moving anything
#include "WindowManager.hpp"
#include <algorithm>
#include <cctype>

namespace hm {

std::map<WindowID, Box> WindowManager::tryOut(int ws, Window* extra, const Layout::Cursor* cursor) {
    Layout* const l    = layoutFor(ws);
    const auto    kept = l->keep(ws);
    struct Was { Box target, strip; bool away; };
    std::map<WindowID, Was> was;
    for (auto& [id, w] : m_windows) if (w.workspace == ws || &w == extra) was[id] = {w.target, w.strip, w.away};
    const int  gaps     = std::exchange(m_gapsFor, ws), from = extra ? extra->workspace : 0;
    const bool floating = extra && extra->floating;
    l->trial = true;
    for (auto& [id, k] : was) { Window& w = m_windows.at(id); w.away = false; w.strip = Box{}; }
    if (extra) {
        extra->workspace = ws;
        extra->floating  = false;
        l->add(*this, *extra, nullptr, cursor);
    }
    l->arrange(*this, ws, layoutArea(ws));
    std::map<WindowID, Box> out;
    for (auto& [id, k] : was) if (const Window& w = m_windows.at(id); !w.floating) out[id] = w.away && !w.strip.empty() ? w.strip : w.target;
    if (extra) { extra->workspace = from; extra->floating = floating; }
    l->putBack(ws, kept, [](WindowID id) { return id; });
    l->arrange(*this, ws, layoutArea(ws)); // it remembers boxes too
    l->trial = false;
    for (auto& [id, k] : was) { Window& w = m_windows.at(id); w.target = k.target; w.strip = k.strip; w.away = k.away; }
    m_gapsFor = gaps;
    return out;
}

// has to match what endDrag does
std::optional<Box> WindowManager::landing(Window& w, double x, double y) {
    const Monitor* m  = monitorAt(x, y);
    const int      ws = m && m->id != w.monitor && !w.pinned ? (m->activeSpecial ? m->activeSpecial : m->activeWorkspace) : w.workspace;
    const Layout::Cursor cursor{x, y, true};
    const auto all = tryOut(ws, &w, &cursor);
    const auto it  = all.find(w.id);
    return it == all.end() || it->second.empty() ? std::nullopt : std::optional(it->second);
}

std::map<WindowID, Box> WindowManager::plan(int ws) {
    const bool carried = m_drag.id && m_drag.started;
    auto out = carried ? std::map<WindowID, Box>{} : tryOut(ws, nullptr, nullptr);
    const Box u = monitorFor(ws).usable;
    for (auto& [id, w] : m_windows) {
        if (w.workspace != ws) continue;
        if (w.fullscreen) out[id] = u;
        else if (w.floating) out[id] = w.hasFloatBox ? w.floatBox : w.frame.empty() ? Box{u.x + u.w / 4, u.y + u.h / 4, u.w / 2, u.h / 2} : w.frame;
        else if (carried || (m_paused && !w.rest.empty())) out[id] = m_paused ? w.rest : w.target;
        if (w.behind) out.erase(id); // only the front tab shows
    }
    return out;
}

static std::string small(std::string s) {
    std::ranges::transform(s, s.begin(), [](unsigned char c) { return std::tolower(c); });
    return s;
}

// 0 is no match
static int score(const std::string& text, const std::string& word) {
    if (text.empty()) return 0;
    if (const auto at = text.find(word); at != std::string::npos)
        return at == 0 ? 100 : !std::isalnum((unsigned char)text[at - 1]) ? 80 : 60;
    size_t i = 0; // letters in order
    int    gaps = 0;
    for (char c : text) { if (i < word.size() && c == word[i]) ++i; else if (i && i < word.size()) ++gaps; }
    return i == word.size() && word.size() > 1 ? std::max(1, 30 - gaps) : 0;
}

std::vector<WindowID> WindowManager::search(const std::string& query) const {
    std::vector<std::pair<int, const Window*>> found;
    for (auto& [id, w] : m_windows) {
        int all = 1;
        for (auto& word : splitArgs(small(query), ' ')) {
            if (word.empty()) continue;
            const int s = std::max({score(small(w.appName), word) * 2, score(small(w.title), word), score(small(w.cls), word)});
            if (!s) { all = 0; break; }
            all += s;
        }
        if (all) found.push_back({all, &w});
    }
    std::ranges::stable_sort(found, [](auto& a, auto& b) { return std::pair(a.first, a.second->focusSerial) > std::pair(b.first, b.second->focusSerial); });
    std::vector<WindowID> out;
    for (auto& [s, w] : found) out.push_back(w->id);
    return out;
}

} // namespace hm
