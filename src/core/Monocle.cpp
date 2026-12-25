// monocle layout every window gets the full screen
#include "Layout.hpp"
#include "WindowManager.hpp"
#include <algorithm>
#include <map>
#include <sstream>
#include <vector>

namespace hm {

namespace {

class Monocle final : public Layout {
  public:
    const char* name() const override { return "monocle"; }
    void add(WindowManager&, Window& w, Window*, const Cursor*) override { m_order[w.workspace].push_back(w.id); if (!trial) m_shown[w.workspace] = w.id; }
    void remove(WindowManager&, Window& w) override { std::erase(m_order[w.workspace], w.id); }
    void arrange(WindowManager& wm, int ws, const Box& area) override {
        auto& o = m_order[ws];
        std::erase_if(o, [&](WindowID id) { auto* w = wm.window(id); return !w || w->workspace != ws || w->floating; });
        for (WindowID id : o) wm.window(id)->target = wm.applyGaps(area, area);
    }
    void swap(WindowManager&, Window& a, Window& b) override {
        auto& o = m_order[a.workspace];
        auto ia = std::ranges::find(o, a.id), ib = std::ranges::find(o, b.id);
        if (ia != o.end() && ib != o.end()) std::iter_swap(ia, ib);
    }
    std::any keep(int ws) override { return m_order[ws]; }
    void putBack(int ws, const std::any& kept, const Now& now) override {
        auto o = std::any_cast<std::vector<WindowID>>(kept);
        for (auto& id : o) id = now(id);
        m_order[ws] = std::move(o);
    }
    std::string write(const std::any& kept) const override {
        std::string out;
        for (WindowID id : std::any_cast<const std::vector<WindowID>&>(kept)) out += std::to_string(id) + " ";
        return out;
    }
    std::any read(const std::string& text) const override {
        std::istringstream in(text);
        std::vector<WindowID> o;
        for (WindowID id; in >> id;) o.push_back(id);
        return o;
    }
    void rename(WindowID from, WindowID to) override {
        for (auto& [ws, o] : m_order) std::ranges::replace(o, from, to);
        for (auto& [ws, id] : m_shown) if (id == from) id = to;
    }
    std::vector<WindowID> order(int ws) override { return m_order[ws]; }
    bool fitsMinimums() const override { return true; }
    bool cycles() const override { return true; }
    bool focused(WindowManager&, Window& w, Focus) override { m_shown[w.workspace] = w.id; return false; }
    Move moveOwnWay(WindowManager&, Window&, char) override { return Move::Leave; } // nowhere to go
    std::string message(WindowManager& wm, Window* f, const std::string& msg) override {
        const auto a = splitArgs(msg, ' ');
        if (a[0] != "cyclenext" && a[0] != "cycleprev") return "Unknown monocle layoutmsg: " + a[0];
        const int ws = f ? f->workspace : wm.focusedMonitor() ? wm.focusedMonitor()->activeWorkspace : 0;
        auto& o = m_order[ws];
        if (o.empty()) return "ok";
        const long n = (long)o.size(), at = std::ranges::find(o, m_shown[ws]) - o.begin();
        const long to = at >= n ? 0 : (at + (a[0] == "cyclenext" ? 1 : n - 1)) % n;
        wm.focusFromLayout(o[(size_t)to], Focus::Hard, false);
        return "ok";
    }

  private:
    std::map<int, std::vector<WindowID>> m_order;
    std::map<int, WindowID>              m_shown;
};

} // namespace

std::unique_ptr<Layout> makeMonocleLayout() { return std::make_unique<Monocle>(); }

} // namespace hm
