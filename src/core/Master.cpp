// Master: Hyprland's second layout. Masters take mfact of the screen on one
// side; the other windows stack on the rest.
#include "Layout.hpp"
#include "WindowManager.hpp"
#include <algorithm>
#include <map>
#include <vector>

namespace hm {

namespace {

struct WsState {
    std::vector<WindowID> order;   // masters first, in order
    int                   masters = 1;
    double                mfact   = -1; // -1: use master:mfact
    std::string           orientation;  // empty: use master:orientation
    std::map<WindowID, double> weight;  // share of its column, once resized with the mouse
};

class Master final : public Layout {
  public:
    const char* name() const override { return "master"; }

    void add(WindowManager& wm, Window& w, Window* focused, const Cursor* cursor) override {
        auto& s   = m_ws[w.workspace];
        s.weight.clear();
        if (cursor && cursor->drop && wm.config().getInt("master:drop_at_cursor")) {
            // take the place of the window under the cursor, or the one after it from its far half
            const std::string o = s.orientation.empty() ? wm.config().getStr("master:orientation") : s.orientation;
            const bool vertical = o != "top" && o != "bottom";
            for (size_t i = 0; i < s.order.size(); ++i) {
                auto* t = wm.window(s.order[i]);
                if (!t || cursor->x < t->target.x || cursor->x > t->target.right() || cursor->y < t->target.y || cursor->y > t->target.bottom()) continue;
                const bool after = vertical ? cursor->y > t->target.cy() : cursor->x > t->target.cx();
                s.order.insert(s.order.begin() + i + (after && (int)i >= s.masters ? 1 : 0), w.id);
                return;
            }
        }
        auto  st  = wm.config().getStr("master:new_status");
        bool  top = wm.config().getInt("master:new_on_top");
        if (s.order.empty() || st == "master") s.order.insert(s.order.begin(), w.id);
        else if (top) s.order.insert(s.order.begin() + std::min<size_t>(s.masters, s.order.size()), w.id);
        else s.order.push_back(w.id);
    }

    void remove(WindowManager& wm, Window& w) override {
        auto it = m_ws.find(w.workspace);
        if (it == m_ws.end()) return;
        std::erase(it->second.order, w.id);
        it->second.weight.clear();
    }

    void arrange(WindowManager& wm, int ws, const Box& area) override {
        auto& s = m_ws[ws];
        std::erase_if(s.order, [&](WindowID id) { auto* w = wm.window(id); return !w || w->workspace != ws || w->floating; });
        const size_t n = s.order.size();
        if (!n) return;
        const size_t masters = std::clamp<size_t>(s.masters, 1, n);
        const double mfact   = s.mfact > 0 ? s.mfact : std::clamp(wm.config().getFloat("master:mfact"), 0.05, 0.95);
        std::string  orient  = s.orientation.empty() ? wm.config().getStr("master:orientation") : s.orientation;
        const size_t slaves  = n - masters;
        if (orient == "center" && slaves < (size_t)std::max<int64_t>(1, wm.config().getInt("master:slave_count_for_center_master")))
            orient = wm.config().getStr("master:center_master_fallback");

        // Room each window needs if its app refuses to go smaller (0 when it never has).
        auto needs = [&](size_t i, bool h) { auto [mw, mh] = wm.minTile(s.order[i], {true, true, true, true}); return h ? mh : mw; };
        auto widest = [&](size_t from, size_t count, bool h) {
            double m = 0;
            for (size_t i = 0; i < count; ++i) m = std::max(m, needs(from + i, h));
            return m;
        };
        auto stack = [&](size_t from, size_t count, Box b, bool vertical) {
            std::vector<double> mins, weights;
            for (size_t i = 0; i < count; ++i) {
                mins.push_back(needs(from + i, vertical));
                auto k = s.weight.find(s.order[from + i]);
                weights.push_back(k == s.weight.end() ? 1.0 : k->second);
            }
            const auto sizes = shareOut(vertical ? b.h : b.w, weights, mins);
            double at = vertical ? b.y : b.x;
            for (size_t i = 0; i < count; ++i) {
                Box c = b;
                if (vertical) { c.h = sizes[i]; c.y = at; }
                else { c.w = sizes[i]; c.x = at; }
                at += sizes[i];
                if (auto* w = wm.window(s.order[from + i])) w->target = wm.applyGaps(c, area);
            }
        };

        if (!slaves) { stack(0, masters, area, orient == "left" || orient == "right" || orient == "center"); return; }
        // The master's share, moved off mfact only as far as minimum sizes force it.
        auto masterSize = [&](double total, bool h) { return shareOut(total, {mfact, 1 - mfact}, {widest(0, masters, h), widest(masters, slaves, h)})[0]; };
        Box m = area, r = area;
        if (orient == "right") { m.w = masterSize(area.w, false); m.x = area.right() - m.w; r.w = area.w - m.w; }
        else if (orient == "top") { m.h = masterSize(area.h, true); r.y = area.y + m.h; r.h = area.h - m.h; }
        else if (orient == "bottom") { m.h = masterSize(area.h, true); m.y = area.bottom() - m.h; r.h = area.h - m.h; }
        else if (orient == "center") {
            const double sideNeed = widest(masters, slaves, false);
            m.w = shareOut(area.w, {(1 - mfact) / 2, mfact, (1 - mfact) / 2}, {sideNeed, widest(0, masters, false), sideNeed})[1];
            m.x = area.x + (area.w - m.w) / 2;
            const double side = (area.w - m.w) / 2;
            size_t right = (slaves + 1) / 2, left = slaves - right;
            stack(0, masters, m, true);
            stack(masters, right, Box{m.right(), area.y, side, area.h}, true);
            if (left) stack(masters + right, left, Box{area.x, area.y, side, area.h}, true);
            return;
        } else { m.w = masterSize(area.w, false); r.x = area.x + m.w; r.w = area.w - m.w; } // left
        const bool vertical = orient == "left" || orient == "right";
        stack(0, masters, m, vertical);
        stack(masters, slaves, r, vertical);
    }

    bool cycles() const override { return true; }
    void rename(WindowID from, WindowID to) override {
        for (auto& [ws, s] : m_ws) {
            std::ranges::replace(s.order, from, to);
            if (auto n = s.weight.extract(from)) { n.key() = to; s.weight.insert(std::move(n)); }
        }
    }

    void swap(WindowManager& wm, Window& a, Window& b) override {
        if (a.workspace != b.workspace) return;
        auto& o = m_ws[a.workspace].order;
        auto ia = std::ranges::find(o, a.id), ib = std::ranges::find(o, b.id);
        if (ia != o.end() && ib != o.end()) std::iter_swap(ia, ib);
    }

    void resizeActive(WindowManager& wm, Window& w, double dx, double dy) override {
        auto& s = m_ws[w.workspace];
        auto* mon = wm.monitorById(w.monitor);
        if (!mon || s.order.size() < 2) return;
        std::string orient = s.orientation.empty() ? wm.config().getStr("master:orientation") : s.orientation;
        const bool horizontal = orient != "top" && orient != "bottom";
        const double delta = horizontal ? dx / mon->usable.w : dy / mon->usable.h;
        const bool isMaster = std::ranges::find(s.order, w.id) - s.order.begin() < s.masters;
        const bool flipped  = orient == "right" || orient == "bottom";
        double mf = s.mfact > 0 ? s.mfact : wm.config().getFloat("master:mfact");
        mf += (isMaster != flipped ? delta : -delta);
        s.mfact = std::clamp(mf, 0.05, 0.95);
    }

    void dragEdges(WindowManager& wm, Window& w, bool left, bool top, double dx, double dy) override {
        auto& s   = m_ws[w.workspace];
        auto* mon = wm.monitorById(w.monitor);
        const long i = std::ranges::find(s.order, w.id) - s.order.begin(), n = s.order.size();
        if (!mon || i >= n) return;
        const std::string o = s.orientation.empty() ? wm.config().getStr("master:orientation") : s.orientation;
        const bool columns = o != "top" && o != "bottom";
        // the line between master and stack
        const double along = columns ? dx / mon->usable.w : dy / mon->usable.h;
        if (n > s.masters && along != 0) {
            double mf = s.mfact > 0 ? s.mfact : wm.config().getFloat("master:mfact");
            if (o == "center") mf += 2 * ((i < s.masters ? left : w.target.cx() < mon->usable.cx()) ? -along : along);
            else mf += o == "right" || o == "bottom" ? -along : along;
            s.mfact = std::clamp(mf, 0.05, 0.95);
        }
        // the line between two windows of the same column
        const long   lo = i < s.masters ? 0 : s.masters, hi = i < s.masters ? std::min<long>(s.masters, n) : n;
        const double d  = columns ? dy : dx;
        if (d == 0 || hi - lo < 2 || o == "center") return;
        bool nearEdge = columns ? top : left;
        if (nearEdge && i == lo) nearEdge = false;
        else if (!nearEdge && i == hi - 1) nearEdge = true;
        auto size = [&](long k) { auto* t = wm.window(s.order[k]); return !t ? 1.0 : columns ? t->target.h : t->target.w; };
        const long   j = nearEdge ? i - 1 : i + 1;
        const double grow = std::clamp(nearEdge ? -d : d, -(size(i) - 20), size(j) - 20);
        std::map<WindowID, double> share;
        for (long k = lo; k < hi; ++k) share[s.order[k]] = std::max(1.0, size(k) + (k == i ? grow : k == j ? -grow : 0));
        for (auto& [id, v] : share) s.weight[id] = v;
    }

    std::string message(WindowManager& wm, Window* f, const std::string& full) override {
        auto parts = splitArgs(full, ' ', 2);
        const std::string& msg = parts[0];
        const std::string  arg = parts.size() > 1 ? parts[1] : "";
        auto* mon = wm.focusedMonitor();
        if (!mon) return "no monitor";
        int  ws  = f ? f->workspace : mon->activeWorkspace;
        auto& s  = m_ws[ws];
        auto pos = [&](WindowID id) { return std::ranges::find(s.order, id) - s.order.begin(); };
        static const char* ORIENTS[] = {"left", "top", "right", "bottom", "center"};

        if (msg == "swapwithmaster" || msg == "focusmaster") {
            if (!f || s.order.empty()) return "ok";
            if (msg == "focusmaster") { wm.dispatch("focuswindow", "address:" + addressOf(s.order[0])); return "ok"; }
            auto p = pos(f->id);
            if (p == 0 && s.order.size() > 1) std::swap(s.order[0], s.order[1]);
            else if (p < (long)s.order.size()) std::swap(s.order[0], s.order[p]);
            return "ok";
        }
        if (msg == "addmaster") { s.masters = std::min<int>(s.masters + 1, std::max<int>(1, s.order.size())); return "ok"; }
        if (msg == "removemaster") { s.masters = std::max(1, s.masters - 1); return "ok"; }
        if (msg.starts_with("orientation")) {
            std::string o = msg.substr(11);
            std::string cur = s.orientation.empty() ? wm.config().getStr("master:orientation") : s.orientation;
            int i = std::ranges::find(ORIENTS, cur) - std::begin(ORIENTS);
            if (o == "next") o = ORIENTS[(i + 1) % 5];
            else if (o == "prev") o = ORIENTS[(i + 4) % 5];
            else if (o == "cycle") o = ORIENTS[(i + 1) % 5];
            s.orientation = o;
            return "ok";
        }
        if (msg == "mfact") {
            double cur = s.mfact > 0 ? s.mfact : wm.config().getFloat("master:mfact");
            auto a = splitArgs(arg, ' ');
            if (a[0] == "exact" && a.size() > 1) cur = std::atof(a[1].c_str());
            else cur += std::atof(a[0].c_str());
            s.mfact = std::clamp(cur, 0.05, 0.95);
            return "ok";
        }
        if (msg == "cyclenext" || msg == "cycleprev") {
            if (!f || s.order.empty()) return "ok";
            long p = pos(f->id), n = s.order.size();
            long q = msg == "cyclenext" ? (p + 1) % n : (p + n - 1) % n;
            wm.dispatch("focuswindow", "address:" + addressOf(s.order[q]));
            return "ok";
        }
        if (msg == "swapnext" || msg == "swapprev") {
            if (!f || s.order.size() < 2) return "ok";
            long p = pos(f->id), n = s.order.size();
            long q = msg == "swapnext" ? (p + 1) % n : (p + n - 1) % n;
            std::swap(s.order[p], s.order[q]);
            return "ok";
        }
        if (msg == "rollnext" && !s.order.empty()) { std::rotate(s.order.begin(), s.order.begin() + 1, s.order.end()); return "ok"; }
        if (msg == "rollprev" && !s.order.empty()) { std::rotate(s.order.rbegin(), s.order.rbegin() + 1, s.order.rend()); return "ok"; }
        return "unknown master layoutmsg";
    }

  private:
    std::map<int, WsState> m_ws;
};

} // namespace

std::unique_ptr<Layout> makeMasterLayout() { return std::make_unique<Master>(); }

} // namespace hm
