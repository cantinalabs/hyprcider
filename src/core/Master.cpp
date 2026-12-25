// master layout
#include "Layout.hpp"
#include "WindowManager.hpp"
#include <algorithm>
#include <map>
#include <sstream>
#include <vector>

namespace hm {

namespace {

struct WsState {
    std::vector<WindowID> order;   // masters first
    int                   masters = 1;
    double                mfact   = -1; // -1 uses the config
    std::string           orientation;  // empty uses the config
    WindowID              before = 0;   // for focusmaster previous
    std::map<WindowID, double> weight;  // share of its column
};

const char* const ORIENTS[] = {"left", "top", "right", "bottom", "center"};

class Master final : public Layout {
    static std::string orientationOf(WindowManager& wm, int ws, const WsState& s) {
        const std::string o = s.orientation.empty() ? wm.layoutOption(ws, "orientation", "master:orientation") : s.orientation;
        return std::ranges::find(ORIENTS, o) == std::end(ORIENTS) ? "left" : o;
    }
    // centered master so the rest go left and right in turn
    static bool rightSide(WindowManager& wm, size_t slave) { return (slave % 2 == 0) == (wm.config().getStr("master:center_master_fallback") == "right"); }
    static bool centred(WindowManager& wm, const WsState& s, const std::string& o) { return o == "center" && (int64_t)s.order.size() - s.masters >= wm.config().getInt("master:slave_count_for_center_master"); }

  public:
    const char* name() const override { return "master"; }

    void add(WindowManager& wm, Window& w, Window* focused, const Cursor* cursor) override {
        auto& s   = m_ws[w.workspace];
        s.weight.clear();
        if (cursor && cursor->drop && wm.config().getInt("master:drop_at_cursor")) {
            // take the spot of the window under the cursor
            const std::string o = orientationOf(wm, w.workspace, s);
            const bool vertical = o != "top" && o != "bottom";
            for (size_t i = 0; i < s.order.size(); ++i) {
                auto* t = wm.window(s.order[i]);
                if (!t || cursor->x < t->target.x || cursor->x > t->target.right() || cursor->y < t->target.y || cursor->y > t->target.bottom()) continue;
                const bool after = vertical ? cursor->y > t->target.cy() : cursor->x > t->target.cx();
                s.order.insert(s.order.begin() + i + (after && (int)i >= s.masters ? 1 : 0), w.id);
                return;
            }
        }
        auto        st = wm.config().getStr("master:new_status");
        const auto  on = wm.config().getStr("master:new_on_active");
        const long  at = focused ? std::ranges::find(s.order, focused->id) - s.order.begin() : (long)s.order.size();
        const bool  hasFocus = at < (long)s.order.size(), focusOnMaster = hasFocus && at < s.masters;
        if (st == "inherit") st = !hasFocus || focusOnMaster ? "master" : "slave";
        if (s.order.empty() || st == "master") s.order.insert(s.order.begin(), w.id);
        else if (on != "none" && hasFocus && !focusOnMaster) s.order.insert(s.order.begin() + at + (on == "before" ? 0 : 1), w.id);
        else if (wm.config().getInt("master:new_on_top")) s.order.insert(s.order.begin() + std::min<size_t>((size_t)s.masters, s.order.size()), w.id);
        else s.order.push_back(w.id);
    }

    void remove(WindowManager& wm, Window& w) override {
        auto it = m_ws.find(w.workspace);
        if (it == m_ws.end()) return;
        auto& s = it->second;
        const long at = std::ranges::find(s.order, w.id) - s.order.begin();
        if (at >= (long)s.order.size()) return;
        if (at < s.masters && s.masters > 1 && !wm.config().getInt("master:allow_small_split")) --s.masters;
        s.order.erase(s.order.begin() + at);
        s.masters = std::clamp<int>(s.masters, 1, std::max<int>(1, (int)s.order.size() - 1));
        s.weight.clear();
    }

    void arrange(WindowManager& wm, int ws, const Box& area) override {
        auto& s = m_ws[ws];
        std::erase_if(s.order, [&](WindowID id) { auto* w = wm.window(id); return !w || w->workspace != ws || w->floating; });
        const size_t n = s.order.size();
        if (!n) return;
        const size_t masters = std::clamp<size_t>(s.masters, 1, n);
        const double mfact   = s.mfact > 0 ? s.mfact : std::clamp(wm.config().getFloat("master:mfact"), 0.05, 0.95);
        std::string  orient  = orientationOf(wm, ws, s);
        const size_t slaves  = n - masters;
        const bool   middle  = centred(wm, s, orient);
        if (orient == "center" && !middle) orient = wm.config().getStr("master:center_master_fallback");

        // 0 if it never refused a size
        auto needs = [&](size_t i, bool h) { auto [mw, mh] = wm.minTile(s.order[i], {true, true, true, true}); return h ? mh : mw; };
        auto widest = [&](size_t from, size_t count, bool h) {
            double m = 0;
            for (size_t i = 0; i < count; ++i) m = std::max(m, needs(from + i, h));
            return m;
        };
        auto stack = [&](std::vector<size_t> which, Box b, bool vertical) {
            const size_t count = which.size();
            std::vector<double> mins, weights;
            for (size_t i = 0; i < count; ++i) {
                mins.push_back(needs(which[i], vertical));
                auto k = s.weight.find(s.order[which[i]]);
                weights.push_back(k == s.weight.end() ? 1.0 : k->second);
            }
            const auto sizes = shareOut(vertical ? b.h : b.w, weights, mins);
            double at = vertical ? b.y : b.x;
            for (size_t i = 0; i < count; ++i) {
                Box c = b;
                if (vertical) { c.h = sizes[i]; c.y = at; }
                else { c.w = sizes[i]; c.x = at; }
                at += sizes[i];
                if (auto* w = wm.window(s.order[which[i]])) w->target = wm.applyGaps(c, area);
            }
        };

        auto run = [](size_t from, size_t count) { std::vector<size_t> v; for (size_t i = 0; i < count; ++i) v.push_back(from + i); return v; };
        const bool sideways = orient != "top" && orient != "bottom";
        if (!slaves && !(orient == "center")) {
            Box all = area;
            if (n == 1 && wm.config().getInt("master:always_keep_position")) {
                all.w = area.w * mfact;
                const std::string o = orientationOf(wm, ws, s);
                all.x = o == "right" ? area.right() - all.w : o == "center" ? area.cx() - all.w / 2 : area.x;
            }
            stack(run(0, masters), all, sideways);
            return;
        }
        // mfact unless minimum sizes push it
        auto masterSize = [&](double total, bool h) { return shareOut(total, {mfact, 1 - mfact}, {widest(0, masters, h), widest(masters, slaves, h)})[0]; };
        Box m = area, r = area;
        if (orient == "right") { m.w = masterSize(area.w, false); m.x = area.right() - m.w; r.w = area.w - m.w; }
        else if (orient == "top") { m.h = masterSize(area.h, true); r.y = area.y + m.h; r.h = area.h - m.h; }
        else if (orient == "bottom") { m.h = masterSize(area.h, true); m.y = area.bottom() - m.h; r.h = area.h - m.h; }
        else if (orient == "center") {
            const double sideNeed = slaves ? widest(masters, slaves, false) : 0;
            m.w = shareOut(area.w, {(1 - mfact) / 2, mfact, (1 - mfact) / 2}, {sideNeed, widest(0, masters, false), sideNeed})[1];
            m.x = area.x + (area.w - m.w) / 2;
            if (wm.config().getInt("master:center_ignores_reserved")) if (auto* mon = wm.monitorById(wm.window(s.order[0])->monitor)) m.x = std::clamp(mon->full.cx() - m.w / 2, area.x, area.right() - m.w);
            std::vector<size_t> left, right;
            for (size_t i = 0; i < slaves; ++i) (rightSide(wm, i) ? right : left).push_back(masters + i);
            stack(run(0, masters), m, true);
            if (!right.empty()) stack(right, Box{m.right(), area.y, area.right() - m.right(), area.h}, true);
            if (!left.empty()) stack(left, Box{area.x, area.y, m.x - area.x, area.h}, true);
            return;
        } else { m.w = masterSize(area.w, false); r.x = area.x + m.w; r.w = area.w - m.w; } // left
        const bool vertical = orient == "left" || orient == "right";
        stack(run(0, masters), m, vertical);
        stack(run(masters, slaves), r, vertical);
    }

    bool cycles() const override { return true; }
    std::vector<WindowID> order(int ws) override { return m_ws[ws].order; }
    std::any keep(int ws) override { return m_ws[ws]; }
    void putBack(int ws, const std::any& kept, const Now& now) override {
        const auto& old = std::any_cast<const WsState&>(kept);
        if (trial) { m_ws[ws] = old; return; }
        WsState     s   = old;
        s.weight.clear();
        s.before = 0;
        for (auto& id : s.order) {
            const WindowID was = id;
            id = now(was);
            if (auto it = old.weight.find(was); it != old.weight.end()) s.weight[id] = it->second;
        }
        m_ws[ws] = std::move(s);
    }
    std::string write(const std::any& kept) const override {
        const auto& s = std::any_cast<const WsState&>(kept);
        std::string out = std::format("{} {:.4f} {}", s.masters, s.mfact, s.orientation.empty() ? "-" : s.orientation);
        for (WindowID id : s.order) { auto w = s.weight.find(id); out += std::format(" {} {:.4f}", id, w == s.weight.end() ? 0 : w->second); }
        return out;
    }
    std::any read(const std::string& text) const override {
        std::istringstream in(text);
        WsState s;
        if (!(in >> s.masters >> s.mfact >> s.orientation) || s.masters < 1 || !(s.mfact < 1)) return {};
        if (std::ranges::find(ORIENTS, s.orientation) == std::end(ORIENTS)) s.orientation.clear();
        WindowID id = 0;
        for (double w = 0; in >> id >> w;) { s.order.push_back(id); if (w > 0) s.weight[id] = w; }
        return s;
    }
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
        const std::string o = orientationOf(wm, w.workspace, s);
        const long at = std::ranges::find(s.order, w.id) - s.order.begin();
        if (at >= (long)s.order.size()) return;
        // move the edge that has a neighbour
        const bool master = at < s.masters, columns = o != "top" && o != "bottom";
        const bool lastRow = columns ? w.target.bottom() >= wm.layoutArea(w.workspace).bottom() - 40 : w.target.right() >= wm.layoutArea(w.workspace).right() - 40;
        bool low = o == "center" ? !master && w.target.cx() > wm.layoutArea(w.workspace).cx() : (o == "right" || o == "bottom") == master;
        if (columns) dragEdges(wm, w, low, lastRow, low ? -dx : dx, lastRow ? -dy : dy);
        else dragEdges(wm, w, lastRow, low, lastRow ? -dx : dx, low ? -dy : dy);
    }

    void dragEdges(WindowManager& wm, Window& w, bool left, bool top, double dx, double dy) override {
        auto& s   = m_ws[w.workspace];
        auto* mon = wm.monitorById(w.monitor);
        const long i = std::ranges::find(s.order, w.id) - s.order.begin(), n = s.order.size();
        if (!mon || i >= n) return;
        std::string o = orientationOf(wm, w.workspace, s);
        if (o == "center" && !centred(wm, s, o)) o = wm.config().getStr("master:center_master_fallback");
        const bool columns = o != "top" && o != "bottom";
        // line between master and stack
        const double along = columns ? dx / mon->usable.w : dy / mon->usable.h;
        if (n > s.masters && along != 0) {
            double mf = s.mfact > 0 ? s.mfact : wm.config().getFloat("master:mfact");
            if (o == "center") mf += 2 * ((i < s.masters ? left : w.target.cx() < mon->usable.cx()) ? -along : along);
            else mf += o == "right" || o == "bottom" ? -along : along;
            s.mfact = std::clamp(mf, 0.05, 0.95);
        }
        // line between two in a column
        std::vector<long> group;
        long me = 0;
        for (long k = 0; k < n; ++k) {
            if ((k < s.masters) != (i < s.masters)) continue;
            if (o == "center" && i >= s.masters && rightSide(wm, (size_t)(k - s.masters)) != rightSide(wm, (size_t)(i - s.masters))) continue;
            if (k == i) me = (long)group.size();
            group.push_back(k);
        }
        const double d  = columns ? dy : dx;
        const long count = (long)group.size();
        if (d == 0 || count < 2) return;
        bool nearEdge = columns ? top : left;
        if (nearEdge && me == 0) nearEdge = false;
        else if (!nearEdge && me == count - 1) nearEdge = true;
        auto size = [&](long k) { auto* t = wm.window(s.order[k]); return !t ? 1.0 : columns ? t->target.h : t->target.w; };
        const long   j = group[(size_t)(nearEdge ? me - 1 : me + 1)];
        const double grow = std::clamp(nearEdge ? -d : d, -(size(i) - 20), size(j) - 20);
        std::map<WindowID, double> share;
        for (long k : group) share[s.order[k]] = std::max(1.0, size(k) + (k == i ? grow : k == j ? -grow : 0));
        for (auto& [id, v] : share) s.weight[id] = v;
    }

    std::string message(WindowManager& wm, Window* f, const std::string& full) override {
        const auto parts = splitArgs(full, ' ', 2);
        const std::string& msg = parts[0];
        const std::string  arg = parts.size() > 1 ? parts[1] : "";
        auto* mon = wm.focusedMonitor();
        if (!mon) return "no monitor";
        int  ws  = f ? f->workspace : mon->activeWorkspace;
        auto& s  = m_ws[ws];
        const long n = (long)s.order.size(), p = f ? std::ranges::find(s.order, f->id) - s.order.begin() : n;
        const bool tiled = p < n;
        auto go = [&](WindowID id) { wm.focusFromLayout(id, Focus::Hard, true); };
        const auto all = splitArgs(full, ' ');

        if (msg == "swapwithmaster") {
            if (!tiled) return f ? "focused window isn't tiled" : "No focused window";
            const WindowID me = f->id;
            if (p != 0) {
                const WindowID child = s.order[0];
                std::swap(s.order[0], s.order[(size_t)p]);
                wm.retile(ws);
                go(all.size() > 1 && all[1] == "child" ? child : me);
            } else if (n > s.masters && std::ranges::find(all, "ignoremaster") == all.end()) {
                const WindowID up = s.order[(size_t)s.masters];
                std::swap(s.order[0], s.order[(size_t)s.masters]);
                wm.retile(ws);
                go(all.size() > 1 && all[1] == "master" ? up : me);
            }
            return "ok";
        }
        if (msg == "focusmaster") {
            if (!f || !n) return f ? "no master" : "no focused window";
            if (p != 0) {
                if (arg == "previous") s.before = f->id;
                go(s.order[0]);
            } else if (arg != "master") {
                const bool back = arg == "previous" && s.before != f->id && std::ranges::find(s.order, s.before) != s.order.end();
                if (back) go(s.before);
                else if (n > s.masters) go(s.order[(size_t)s.masters]);
            }
            return "ok";
        }
        if (msg == "addmaster") {
            if (!tiled) return "no window";
            if (s.masters + (wm.config().getInt("master:allow_small_split") ? 1 : 2) > n) return "nothing to do";
            if (p > s.masters) std::rotate(s.order.begin() + s.masters, s.order.begin() + p, s.order.begin() + p + 1); // focused becomes master
            ++s.masters;
            return "ok";
        }
        if (msg == "removemaster") {
            if (!tiled) return "no window";
            if (s.masters < 2 || n < 2) return "nothing to do";
            if (p < s.masters - 1) std::rotate(s.order.begin() + p, s.order.begin() + p + 1, s.order.begin() + s.masters);
            --s.masters;
            return "ok";
        }
        if (msg.starts_with("orientation")) {
            const std::string o = msg.substr(11), cur = orientationOf(wm, ws, s);
            if (o == "next" || o == "prev" || o == "cycle") {
                std::vector<std::string> ring;
                if (o == "cycle") for (size_t i = 1; i < all.size(); ++i) if (std::ranges::find(ORIENTS, all[i]) != std::end(ORIENTS)) ring.push_back(all[i]);
                if (ring.empty()) ring.assign(std::begin(ORIENTS), std::end(ORIENTS));
                const size_t i = (size_t)(std::ranges::find(ring, cur) - ring.begin());
                s.orientation = i >= ring.size() ? ring[0] : ring[(i + (o == "prev" ? ring.size() - 1 : 1)) % ring.size()];
                return "ok";
            }
            if (std::ranges::find(ORIENTS, o) == std::end(ORIENTS)) return "Unknown master layoutmsg: " + full;
            s.orientation = o;
            return "ok";
        }
        if (msg == "mfact") {
            const bool exact = all.size() > 2 && all[1] == "exact";
            const std::string v = exact ? all[2] : arg;
            char* end = nullptr;
            const double d = std::strtod(v.c_str(), &end);
            if (v.empty() || *end) return "bad ratio";
            s.mfact = std::clamp(exact ? d : (s.mfact > 0 ? s.mfact : wm.config().getFloat("master:mfact")) + d, 0.05, 0.95);
            return "ok";
        }
        if (msg == "cyclenext" || msg == "cycleprev" || msg == "swapnext" || msg == "swapprev") {
            const bool next = msg.ends_with("next");
            if (!f) return "no window";
            if (f->floating && msg.starts_with("swap")) return wm.dispatch("swapnext", next ? "" : "prev");
            const long to = next ? p + 1 : p - 1;
            if (!tiled || n < 2 || ((to < 0 || to >= n) && arg == "noloop")) return "ok";
            const size_t q = (size_t)((to + n) % n);
            if (msg.starts_with("cycle")) { go(s.order[q]); return "ok"; }
            std::swap(s.order[(size_t)p], s.order[q]);
            wm.retile(ws);
            go(f->id);
            return "ok";
        }
        if (msg == "rollnext" || msg == "rollprev") { // next becomes master and the old one goes last
            if (!tiled) return "window couldnt be found";
            if (n <= s.masters) return "ok";
            const size_t m = p < s.masters ? (size_t)p : 0, k = (size_t)s.masters;
            const WindowID old = s.order[m];
            if (msg == "rollnext") {
                s.order[m] = s.order[k];
                s.order.erase(s.order.begin() + (long)k);
                s.order.push_back(old);
            } else {
                s.order[m] = s.order.back();
                s.order.pop_back();
                s.order.insert(s.order.begin() + (long)k, old);
            }
            wm.retile(ws);
            go(s.order[m]);
            return "ok";
        }
        return "Unknown master layoutmsg: " + full;
    }

  private:
    std::map<int, WsState> m_ws;
};

} // namespace

std::unique_ptr<Layout> makeMasterLayout() { return std::make_unique<Master>(); }

} // namespace hm
