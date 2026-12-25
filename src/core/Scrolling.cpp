// scrolling layout
// columns on a tape that can be wider than the screen
// along is the scroll direction and across is the other one
#include "Layout.hpp"
#include "WindowManager.hpp"
#include <algorithm>
#include <cmath>
#include <map>
#include <sstream>
#include <vector>

namespace hm {

namespace {

constexpr double MIN_COLUMN = 0.05, MAX_COLUMN = 1, MIN_ROW = 0.1;

struct Column {
    std::vector<WindowID> ids;
    std::vector<double>   sizes; // shares of the column height
    double                width = 0.5;
    WindowID              last  = 0; // last focused

    long find(WindowID id) const { auto it = std::ranges::find(ids, id); return it == ids.end() ? -1 : it - ids.begin(); }
    void insert(WindowID id, size_t at) {
        const double n = (double)ids.size();
        for (auto& s : sizes) s *= n / (n + 1);
        at = std::min(at, ids.size());
        ids.insert(ids.begin() + (long)at, id);
        sizes.insert(sizes.begin() + (long)at, 1 / (n + 1));
    }
    void erase(size_t i) {
        ids.erase(ids.begin() + (long)i);
        sizes.erase(sizes.begin() + (long)i);
        double sum = 0;
        for (double s : sizes) sum += s;
        if (sum > 0) for (auto& s : sizes) s /= sum;
    }
};

struct Tape {
    std::vector<Column> cols;
    double              offset    = 0;
    bool                inhibited = false;
    void scrollTo(double o) { if (!inhibited) offset = o; }
};

class Scrolling final : public Layout {
  public:
    const char* name() const override { return "scrolling"; }

    void add(WindowManager& wm, Window& w, Window* beside, const Cursor* cursor) override {
        Tape& t = m_tapes[w.workspace];
        const View v = view(wm, w.workspace);
        const double width = w.scrollWidth > 0 ? std::clamp(w.scrollWidth, MIN_COLUMN, MAX_COLUMN) : defaultWidth(wm);
        long col = beside ? columnOf(t, beside->id) : -1;
        if (cursor && cursor->drop && !t.cols.empty()) {
            // near the side it gets its own column otherwise above or below
            const WindowID on = nearest(t, cursor->x, cursor->y);
            col = columnOf(t, on);
            const Box&   b  = m_boxes[on];
            const double at = v.horizontal ? cursor->x : cursor->y, from = v.horizontal ? b.x : b.y, len = v.horizontal ? b.w : b.h;
            const bool   nearLow = at <= from + len * 0.3, nearHigh = at >= from + len * 0.7;
            if (!nearLow && !nearHigh) {
                Column&    c     = t.cols[(size_t)col];
                const bool above = v.horizontal ? cursor->y < b.cy() : cursor->x < b.cx();
                c.insert(w.id, (size_t)c.find(on) + (above ? 0 : 1));
            } else {
                col += nearLow != v.reversed ? 0 : 1;
                t.cols.insert(t.cols.begin() + col, Column{{w.id}, {1}, defaultWidth(wm), w.id});
            }
        } else {
            col = col < 0 ? (long)t.cols.size() : col + 1;
            t.cols.insert(t.cols.begin() + col, Column{{w.id}, {1}, width, w.id});
        }
        fit(wm, t, v, col);
    }

    void remove(WindowManager& wm, Window& w) override {
        Tape& t = m_tapes[w.workspace];
        const long c = columnOf(t, w.id);
        m_boxes.erase(w.id);
        if (c < 0) return;
        const View v = view(wm, w.workspace);
        Column& col = t.cols[(size_t)c];
        if (col.ids.size() > 1) { col.erase((size_t)col.find(w.id)); return; }
        if (c == (long)t.cols.size() - 1) t.scrollTo(t.offset - length(wm, t, v, c));
        t.cols.erase(t.cols.begin() + c);
        t.scrollTo(std::clamp(t.offset, 0.0, std::max(extent(wm, t, v) - v.along, 0.0)));
    }

    void arrange(WindowManager& wm, int ws, const Box& area) override {
        // a limit may only hold for the old row height
        for (int i = 0; i < 2 && !place(wm, ws); ++i) {}
    }

    // false if a column got another length on the way
    bool place(WindowManager& wm, int ws) {
        Tape& t = m_tapes[ws];
        for (auto& c : t.cols)
            for (size_t i = c.ids.size(); i-- > 0;) {
                auto* w = wm.window(c.ids[i]);
                if (!w || w->workspace != ws || w->floating) c.erase(i);
            }
        std::erase_if(t.cols, [](auto& c) { return c.ids.empty(); });
        const View   v     = view(wm, ws);
        const double total = extent(wm, t, v);
        // center them if they all fit
        if (total < v.along) t.scrollTo(std::round((total - v.along) / 2));
        else if (t.offset < 0 && fitMethod(wm)) t.scrollTo(0);
        const auto   gap    = wm.gapsIn(ws);
        const double border = wm.borderOn(ws);
        double start = 0;
        for (size_t c = 0; c < t.cols.size(); ++c) {
            const Column& col = t.cols[c];
            const double  len = length(wm, t, v, (long)c);
            const double  pos = v.reversed ? v.along - start - len + t.offset : start - t.offset;
            start += len;
            std::vector<double> mins;
            for (size_t i = 0; i < col.ids.size(); ++i) {
                auto [mw, mh] = wm.minTile(col.ids[i], v.horizontal ? WindowManager::Edges{i == 0, false, i + 1 == col.ids.size(), false} : WindowManager::Edges{false, i + 1 == col.ids.size(), false, i == 0});
                mins.push_back(v.horizontal ? mh : mw);
            }
            const auto sizes = shareOut(v.across, col.sizes, mins);
            double at = 0;
            for (size_t i = 0; i < col.ids.size(); ++i) {
                const Box b = v.horizontal ? Box{v.box.x + pos, v.box.y + at, len, sizes[i]} : Box{v.box.x + at, v.box.y + pos, sizes[i], len};
                at += sizes[i];
                const bool first = i == 0, last = i + 1 == col.ids.size();
                m_boxes[col.ids[i]] = b;
                Window& w = *wm.window(col.ids[i]);
                w.target = wm.inView(wm.fitMost(b.inset((v.horizontal && first ? 0 : gap[0]) + border, (!v.horizontal && last ? 0 : gap[1]) + border,
                                                        (v.horizontal && last ? 0 : gap[2]) + border, (!v.horizontal && first ? 0 : gap[3]) + border), w).round(), w);
            }
        }
        return std::abs(extent(wm, t, v) - total) < 1;
    }

    std::optional<Box> tile(WindowID id) override { auto it = m_boxes.find(id); return it == m_boxes.end() ? std::nullopt : std::optional(it->second); }
    std::vector<WindowID> order(int ws) override {
        std::vector<WindowID> out;
        for (auto& c : m_tapes[ws].cols) out.insert(out.end(), c.ids.begin(), c.ids.end());
        return out;
    }
    bool fitsMinimums() const override { return true; }

    void swap(WindowManager&, Window& a, Window& b) override {
        if (a.workspace != b.workspace) return;
        Tape& t = m_tapes[a.workspace];
        const long ca = columnOf(t, a.id), cb = columnOf(t, b.id);
        if (ca < 0 || cb < 0) return;
        std::swap(t.cols[(size_t)ca].ids[(size_t)t.cols[(size_t)ca].find(a.id)], t.cols[(size_t)cb].ids[(size_t)t.cols[(size_t)cb].find(b.id)]);
    }
    std::any keep(int ws) override { return m_tapes[ws]; }
    void putBack(int ws, const std::any& kept, const Now& now) override {
        Tape t = std::any_cast<Tape>(kept);
        for (auto& c : t.cols) {
            const long last = c.find(c.last);
            for (auto& id : c.ids) id = now(id);
            c.last = last < 0 ? 0 : c.ids[(size_t)last];
        }
        m_tapes[ws] = std::move(t);
    }
    // offset then every column with its windows
    std::string write(const std::any& kept) const override {
        const auto& t = std::any_cast<const Tape&>(kept);
        std::string out = std::format("{:.1f}", t.offset);
        for (auto& c : t.cols) {
            out += std::format(" | {:.4f} {} {}", c.width, c.last, c.ids.size());
            for (size_t i = 0; i < c.ids.size(); ++i) out += std::format(" {} {:.4f}", c.ids[i], c.sizes[i]);
        }
        return out;
    }
    std::any read(const std::string& text) const override {
        std::istringstream in(text);
        Tape t;
        if (!(in >> t.offset)) return {};
        for (std::string bar; in >> bar;) {
            Column c;
            size_t n = 0;
            if (bar != "|" || !(in >> c.width >> c.last >> n) || !n || n > 1000 || !(c.width >= MIN_COLUMN && c.width <= MAX_COLUMN)) return {};
            for (size_t i = 0; i < n; ++i) {
                WindowID id = 0;
                double   size = 0;
                if (!(in >> id >> size) || !(size > 0 && size <= 1.001)) return {};
                c.ids.push_back(id); c.sizes.push_back(size);
            }
            t.cols.push_back(std::move(c));
        }
        return t;
    }
    void rename(WindowID from, WindowID to) override {
        for (auto& [ws, t] : m_tapes) for (auto& c : t.cols) { std::ranges::replace(c.ids, from, to); if (c.last == from) c.last = to; }
        if (auto n = m_boxes.extract(from)) { n.key() = to; m_boxes.insert(std::move(n)); }
    }

    bool focused(WindowManager& wm, Window& w, Focus how) override {
        Tape& t = m_tapes[w.workspace];
        const long c = columnOf(t, w.id);
        if (c < 0) return false;
        t.cols[(size_t)c].last = w.id;
        if (how != Focus::Hard && !wm.config().getInt("scrolling:follow_focus")) return false;
        const View v = view(wm, w.workspace);
        if (how != Focus::Hard && inSight(wm, t, v, c, true)) return false;
        if (how == Focus::Soft) { // only once enough of it shows
            const double from = startOf(wm, t, v, c) - t.offset, len = length(wm, t, v, c);
            const double seen = std::min(v.along, from + len) - std::max(0.0, from);
            if (seen < v.along * std::clamp(wm.config().getFloat("scrolling:follow_min_visible"), 0.0, 1.0)) return false;
        }
        const double before = t.offset;
        centerOrFit(wm, t, v, c);
        return t.offset != before;
    }

    Move moveOwnWay(WindowManager& wm, Window& w, char screenDir) override {
        Tape& t = m_tapes[w.workspace];
        const View v = view(wm, w.workspace);
        const long c = columnOf(t, w.id);
        if (c < 0) return Move::Leave;
        const char dir = turned(v, screenDir);
        Column& col = t.cols[(size_t)c];
        const size_t i = (size_t)col.find(w.id);
        if (dir == 'u' || dir == 'd') {
            if (dir == 'u' ? i == 0 : i + 1 == col.ids.size()) return Move::Leave;
            std::swap(col.ids[i], col.ids[dir == 'u' ? i - 1 : i + 1]);
            return Move::Done;
        }
        long to = dir == 'l' ? c - 1 : c + 1;
        const bool past = to < 0 || to >= (long)t.cols.size();
        if (past && col.ids.size() == 1) return Move::Leave; // already alone at the end
        const bool emptied = col.ids.size() == 1;
        col.erase(i);
        if (emptied) { t.cols.erase(t.cols.begin() + c); if (to > c) --to; }
        if (past) {
            to = dir == 'l' ? 0 : (long)t.cols.size();
            t.cols.insert(t.cols.begin() + to, Column{{w.id}, {1}, defaultWidth(wm), w.id});
        } else {
            Column& next = t.cols[(size_t)to];
            next.insert(w.id, rowAt(next, v, wm.backend().cursorPos()) + 1);
        }
        centerOrFit(wm, t, v, to);
        return Move::Done;
    }

    void resizeActive(WindowManager& wm, Window& w, double dx, double dy) override {
        const View v = view(wm, w.workspace);
        Tape& t = m_tapes[w.workspace];
        const long c = columnOf(t, w.id);
        if (c < 0) return;
        const bool last = t.cols[(size_t)c].ids.size() > 1 && t.cols[(size_t)c].find(w.id) > 0;
        // the one above makes room
        if (v.horizontal) dragEdges(wm, w, v.reversed, last, v.reversed ? -dx : dx, last ? -dy : dy);
        else dragEdges(wm, w, last, v.reversed, last ? -dx : dx, v.reversed ? -dy : dy);
    }

    void dragEdges(WindowManager& wm, Window& w, bool left, bool top, double dx, double dy) override {
        Tape& t = m_tapes[w.workspace];
        const View v = view(wm, w.workspace);
        const long c = columnOf(t, w.id);
        if (c < 0) return;
        Column& col = t.cols[(size_t)c];
        double along = v.horizontal ? dx : dy, across = v.horizontal ? dy : dx;
        bool   low = v.horizontal ? left : top, upper = v.horizontal ? top : left;
        if (v.reversed) { low = !low; along = -along; }
        const bool alone = t.cols.size() == 1 && wm.config().getInt("scrolling:fullscreen_on_one_column");
        if (along != 0 && !alone) {
            const double from = startOf(wm, t, v, c) - t.offset, len = length(wm, t, v, c), old = len / v.along;
            double grow = std::clamp(old + (low ? -along : along) / v.along, MIN_COLUMN, MAX_COLUMN) - old;
            grow = low ? std::min(grow, std::max(0.0, from / v.along)) : std::min(grow, std::max(0.0, (v.along - from - len) / v.along)); // not off the screen
            col.width = old + grow;
            const double now = length(wm, t, v, c); // an app may refuse
            if (low) t.scrollTo(t.offset + now - len);
        }
        const long i = col.find(w.id), n = (long)col.ids.size();
        if (across == 0 || n < 2) return;
        if (upper && i == 0) upper = false;
        else if (!upper && i == n - 1) upper = true;
        double &mine = col.sizes[(size_t)i], &other = col.sizes[(size_t)(upper ? i - 1 : i + 1)];
        const double lo = MIN_ROW - mine, hi = other - MIN_ROW;
        if (lo > hi) return;
        const double d = std::clamp((upper ? -across : across) / v.across, lo, hi);
        mine += d; other -= d;
    }

    std::string message(WindowManager& wm, Window* f, const std::string& msg) override {
        const auto a = splitArgs(msg, ' ');
        const std::string cmd = a[0], arg = a.size() > 1 ? a[1] : "";
        const int  ws = f && !f->floating ? f->workspace : wm.focusedMonitor() ? wm.focusedMonitor()->activeWorkspace : 0;
        Tape&      t  = m_tapes[ws];
        const View v  = view(wm, ws);
        const long c  = f ? columnOf(t, f->id) : -1, n = (long)t.cols.size();
        auto cfg = [&](const char* k) { return wm.config().getInt(k); };
        auto go  = [&](WindowID id, Focus how) { wm.focusFromLayout(id, how, true); };

        if (cmd == "move") {
            if (arg == "+col" || arg == "col") {
                if (c < 0) return "no window";
                if (c + 1 >= n) { t.scrollTo(std::max(0.0, extent(wm, t, v) - v.along)); return "ok"; } // nothing to see past the end
                centerOrFit(wm, t, v, c + 1);
                go(t.cols[(size_t)c + 1].ids.front(), Focus::Hard);
                return "ok";
            }
            if (arg == "-col") {
                if (c == 0 || !n) return "ok";
                const long to = c < 0 ? n - 1 : c - 1;
                centerOrFit(wm, t, v, to);
                go(t.cols[(size_t)to].ids.back(), Focus::Hard);
                return "ok";
            }
            double d = 0;
            if (!number(arg, d)) return "failed to parse offset";
            t.scrollTo(std::clamp(t.offset - d, 0.0, std::max(0.0, extent(wm, t, v) - v.along)));
            if (const long mid = atCenter(wm, t, v); mid >= 0) wm.focusFromLayout(t.cols[(size_t)mid].ids.front(), Focus::Soft, false);
            return "ok";
        }
        if (cmd == "inhibit_scroll") { t.inhibited = arg.empty() ? !t.inhibited : arg != "0" && arg != "false"; return "ok"; }
        static const char* KNOWN[] = {"colresize", "fit", "focus", "promote", "consume", "expel", "consume_or_expel", "swapcol", "center", "fit_into_view"};
        if (std::ranges::find(KNOWN, cmd) == std::end(KNOWN)) return "no such layoutmsg for scrolling";
        if (c < 0) return cmd == "colresize" ? "ok" : "no window focused";
        Column& col = t.cols[(size_t)c];

        if (cmd == "colresize") {
            double d = 0;
            if (arg == "all") {
                if (a.size() > 2 && number(a[2], d)) for (auto& x : t.cols) x.width = std::clamp(d, MIN_COLUMN, MAX_COLUMN);
                return "ok";
            }
            const auto set = widths(wm);
            if (arg == "+conf") {
                auto it = std::ranges::find_if(set, [&](double w) { return w > col.width + 1e-4; });
                col.width = it == set.end() ? set.front() : *it;
            } else if (arg == "-conf") {
                double to = set.back();
                for (size_t i = set.size(); i-- > 0;) if (set[i] < col.width - 1e-4) { to = set[i]; break; }
                col.width = to;
            } else if (number(arg, d)) col.width = arg[0] == '+' || arg[0] == '-' ? col.width + d : d;
            col.width = std::clamp(col.width, MIN_COLUMN, MAX_COLUMN);
            centerOrFit(wm, t, v, c);
            return "ok";
        }
        if (cmd == "fit") {
            auto spread = [&](long from, long to) { // these fill the screen together
                for (long i = from; i <= to; ++i) t.cols[(size_t)i].width = std::max(MIN_COLUMN, 1.0 / (double)(to - from + 1));
                t.scrollTo(startOf(wm, t, v, from));
            };
            if (arg == "active") spread(c, c);
            else if (arg == "all") spread(0, n - 1);
            else if (arg == "toend") spread(c, n - 1);
            else if (arg == "tobeg") spread(0, c);
            else if (arg == "visible") {
                long from = 0;
                while (from < n && !inSight(wm, t, v, from, false)) ++from;
                long to = from;
                while (to + 1 < n && inSight(wm, t, v, to + 1, false)) ++to;
                if (from < n) spread(from, to);
            } else if (arg == "expand") { // as wide as it goes without pushing the others out
                double used = 0;
                for (long i = 0; i < n; ++i) if (i != c && inSight(wm, t, v, i, false)) used += t.cols[(size_t)i].width;
                if (const double rest = std::clamp(1 - used, 0.0, 1.0); rest >= MIN_COLUMN) col.width = rest;
                centerOrFit(wm, t, v, c);
            }
            return "ok";
        }
        if (cmd == "focus") {
            if (arg.empty()) return "no window to focus";
            const char d = arg[0] == 't' ? 'u' : arg[0] == 'b' ? 'd' : arg[0];
            const bool noFallback = cfg("general:no_focus_fallback");
            const long i = col.find(f->id), rows = (long)col.ids.size();
            // which keys go along depends on the direction
            const bool prevRow = v.horizontal ? d == 'u' : d == 'l', nextRow = v.horizontal ? d == 'd' : d == 'r';
            const bool prevCol = v.horizontal ? d == 'l' : d == 'u', nextCol = v.horizontal ? d == 'r' : d == 'd';
            if (prevRow || nextRow) {
                const long to = prevRow ? i - 1 : i + 1;
                if ((to < 0 || to >= rows) && noFallback) return "fallback disabled (no target)";
                go(col.ids[(size_t)((to + rows) % rows)], Focus::Hard);
            } else if (prevCol || nextCol) {
                long to = prevCol ? c - 1 : c + 1;
                if (to < 0 || to >= n) {
                    if (noFallback) to = c;
                    else if (cfg("scrolling:wrap_focus") == 1) to = (to + n) % n;
                    else to = c;
                }
                centerOrFit(wm, t, v, to);
                go(to == c ? f->id : facing(t.cols[(size_t)to], f->id, v), Focus::Hard);
            }
            return "ok";
        }
        if (cmd == "swapcol") {
            if (a.size() < 2) return "not enough args";
            if (n < 2) return "not enough columns to swap";
            if (arg != "l" && arg != "r") return "no target (invalid direction?)";
            long to = arg == "l" ? c - 1 : c + 1;
            to = cfg("scrolling:wrap_swapcol") == 1 ? (to + n) % n : std::clamp(to, 0L, n - 1);
            std::swap(t.cols[(size_t)c], t.cols[(size_t)to]);
            centerOrFit(wm, t, v, to);
            return "ok";
        }
        if (cmd == "center") { center(wm, t, v, c); return "ok"; }
        if (cmd == "fit_into_view") { centerOrFit(wm, t, v, c); return "ok"; }

        auto expel = [&](size_t row, long at) { // into its own column
            const WindowID id = t.cols[(size_t)c].ids[row];
            const bool gone = t.cols[(size_t)c].ids.size() == 1;
            t.cols[(size_t)c].erase(row);
            t.cols.insert(t.cols.begin() + at, Column{{id}, {1}, defaultWidth(wm), id});
            if (gone) { const long old = at <= c ? c + 1 : c; t.cols.erase(t.cols.begin() + old); if (old < at) --at; }
            centerOrFit(wm, t, v, at);
        };
        const size_t row = (size_t)col.find(f->id);
        if (cmd == "promote") { expel(row, c + 1); return "ok"; }
        if (cmd == "expel") {
            if (col.ids.size() < 2) return "column has only one window";
            expel(col.ids.size() - 1, c + 1);
            return "ok";
        }
        if (cmd == "consume") {
            if (c + 1 >= n) return "no next column";
            Column& next = t.cols[(size_t)c + 1];
            const WindowID id = next.ids.front();
            next.erase(0);
            col.insert(id, col.ids.size());
            if (next.ids.empty()) t.cols.erase(t.cols.begin() + c + 1);
            centerOrFit(wm, t, v, c);
            return "ok";
        }
        if (arg != "prev" && arg != "next") return a.size() < 2 ? "not enough args" : "invalid direction, expected prev or next";
        if (col.ids.size() > 1) { expel(row, arg == "prev" ? c : c + 1); return "ok"; }
        long to = arg == "prev" ? c - 1 : c + 1;
        if (to < 0 || to >= n) return "no adjacent column";
        t.cols[(size_t)to].insert(f->id, t.cols[(size_t)to].ids.size());
        t.cols.erase(t.cols.begin() + c);
        if (to > c) --to;
        centerOrFit(wm, t, v, to);
        return "ok";
    }

  private:
    struct View { Box box; bool horizontal = true, reversed = false; double along = 0, across = 0; };

    static View view(WindowManager& wm, int ws) {
        const std::string d = wm.layoutOption(ws, "direction", "scrolling:direction");
        const auto g = wm.gapsOut(ws);
        View v;
        v.box        = wm.layoutArea(ws).inset(g[0], g[1], g[2], g[3]);
        v.horizontal = d != "up" && d != "down";
        v.reversed   = d == "left" || d == "up";
        v.along      = std::max(1.0, v.horizontal ? v.box.w : v.box.h);
        v.across     = std::max(1.0, v.horizontal ? v.box.h : v.box.w);
        return v;
    }
    static double defaultWidth(WindowManager& wm) { return std::clamp(wm.config().getFloat("scrolling:column_width"), MIN_COLUMN, MAX_COLUMN); }
    static bool   fitMethod(WindowManager& wm) { return wm.config().getInt("scrolling:focus_fit_method") == 1; }
    static std::vector<double> widths(WindowManager& wm) {
        std::vector<double> out;
        for (auto& s : splitArgs(wm.config().getStr("scrolling:explicit_column_widths"), ',')) if (double d = 0; number(s, d)) out.push_back(std::clamp(d, MIN_COLUMN, MAX_COLUMN));
        return out.empty() ? std::vector{0.333, 0.5, 0.667, 1.0} : out;
    }
    static bool number(const std::string& s, double& out) {
        char* end = nullptr;
        out = std::strtod(s.c_str(), &end);
        return !s.empty() && !*end && std::isfinite(out);
    }
    static long columnOf(const Tape& t, WindowID id) {
        for (size_t i = 0; i < t.cols.size(); ++i) if (t.cols[i].find(id) >= 0) return (long)i;
        return -1;
    }
    // directions as if it goes right
    static char turned(const View& v, char d) {
        if (v.horizontal) return !v.reversed ? d : d == 'l' ? 'r' : d == 'r' ? 'l' : d;
        if (d == 'l') return 'u';
        if (d == 'r') return 'd';
        return (d == 'u') != v.reversed ? 'l' : 'r';
    }
    // its share or more if an app needs it
    static double length(WindowManager& wm, const Tape& t, const View& v, long c) {
        const bool alone = t.cols.size() == 1 && wm.config().getInt("scrolling:fullscreen_on_one_column");
        double least = 0, most = 0;
        bool   limited = true; // only if no window in it can fill more
        for (WindowID id : t.cols[(size_t)c].ids) {
            const auto [w, h] = wm.minTile(id, {});
            least = std::max(least, v.horizontal ? w : h);
            const auto* win = wm.window(id);
            if (!win) continue;
            const auto [mw, mh] = wm.mostSize(*win);
            const auto   gap = wm.gapsIn(win->workspace);
            const double top = v.horizontal ? mw : mh;
            limited &= top > 0;
            most = std::max(most, top + (v.horizontal ? gap[1] + gap[3] : gap[0] + gap[2]) + 2 * wm.borderOn(win->workspace));
        }
        const double len = alone ? v.along : std::max(v.along * t.cols[(size_t)c].width, std::min(least, v.along));
        return limited && most > 0 ? std::min(len, std::max(most, std::min(least, v.along))) : len;
    }
    static double startOf(WindowManager& wm, const Tape& t, const View& v, long c) {
        double at = 0;
        for (long i = 0; i < c; ++i) at += length(wm, t, v, i);
        return at;
    }
    static double extent(WindowManager& wm, const Tape& t, const View& v) { return startOf(wm, t, v, (long)t.cols.size()); }
    static bool inSight(WindowManager& wm, const Tape& t, const View& v, long c, bool whole) {
        const double from = startOf(wm, t, v, c) - t.offset, to = from + length(wm, t, v, c);
        return whole ? from >= -1 && to <= v.along + 1 : from < v.along - 1 && to > 1;
    }
    static void center(WindowManager& wm, Tape& t, const View& v, long c) { t.scrollTo(startOf(wm, t, v, c) - (v.along - length(wm, t, v, c)) / 2); }
    static void fit(WindowManager& wm, Tape& t, const View& v, long c) {
        const double from = startOf(wm, t, v, c), len = length(wm, t, v, c);
        t.scrollTo(std::min(std::clamp(t.offset, from + len - v.along, from), std::max(0.0, extent(wm, t, v) - v.along))); // nothing past the end
    }
    static void centerOrFit(WindowManager& wm, Tape& t, const View& v, long c) { fitMethod(wm) ? fit(wm, t, v, c) : center(wm, t, v, c); }
    static long atCenter(WindowManager& wm, const Tape& t, const View& v) {
        double end = 0;
        for (size_t i = 0; i < t.cols.size(); ++i) if ((end += length(wm, t, v, (long)i)) >= t.offset + v.along / 2 - 2) return (long)i;
        return (long)t.cols.size() - 1;
    }
    WindowID nearest(const Tape& t, double x, double y) {
        WindowID best = 0;
        double   dist = 0;
        for (auto& c : t.cols) for (WindowID id : c.ids) {
            const Box& b = m_boxes[id];
            const double dx = std::max({b.x - x, x - b.right(), 0.0}), dy = std::max({b.y - y, y - b.bottom(), 0.0}), d = dx * dx + dy * dy;
            if (!best || d < dist) { best = id; dist = d; }
        }
        return best;
    }
    size_t rowAt(const Column& c, const View& v, std::pair<double, double> cursor) {
        const double at = v.horizontal ? cursor.second : cursor.first;
        for (size_t i = 0; i < c.ids.size(); ++i) {
            const Box& b = m_boxes[c.ids[i]];
            if ((v.horizontal ? b.y : b.x) >= at) return i ? i - 1 : 0;
        }
        return c.ids.size() - 1;
    }
    // the last used window or the first
    WindowID facing(const Column& c, WindowID from, const View& v) {
        const Box a = m_boxes[from];
        WindowID first = 0;
        for (WindowID id : c.ids) {
            const Box& b = m_boxes[id];
            const bool beside = v.horizontal ? b.y < a.bottom() - 1 && b.bottom() > a.y + 1 : b.x < a.right() - 1 && b.right() > a.x + 1;
            if (!beside) continue;
            if (id == c.last) return id;
            if (!first) first = id;
        }
        return first ? first : c.ids.front();
    }

    std::map<int, Tape>     m_tapes;
    std::map<WindowID, Box> m_boxes; // where each tile sits on the tape
};

} // namespace

std::unique_ptr<Layout> makeScrollingLayout() { return std::make_unique<Scrolling>(); }

} // namespace hm
