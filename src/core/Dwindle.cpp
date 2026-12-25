// dwindle layout
// each new window splits the focused one
#include "Layout.hpp"
#include "WindowManager.hpp"
#include <algorithm>
#include <map>
#include <memory>
#include <sstream>

namespace hm {

namespace {

struct Node {
    Node*                 parent = nullptr;
    std::unique_ptr<Node> child[2];
    WindowID              wid      = 0; // set on leaves
    bool                  splitTop = false; // split top and bottom
    bool                  locked   = false; // fixed by togglesplit
    double                ratio    = 1.0;   // 0.1 to 1.9
    bool                  top      = false; // direction actually used
    double                used     = 1.0;   // ratio after minimum sizes
    Box                   box;
    bool                  leaf() const { return wid != 0; }
};

class Dwindle final : public Layout {
  public:
    const char* name() const override { return "dwindle"; }

    void add(WindowManager& wm, Window& w, Window* focused, const Cursor* cursor) override {
        auto& root = m_roots[w.workspace];
        auto  leaf = std::make_unique<Node>();
        leaf->wid  = w.id;
        if (!root) { root = std::move(leaf); return; }

        auto&      cfg    = wm.config();
        Node*      target = nullptr;
        const bool drop   = cursor && cursor->drop;
        if (drop) target = leafAt(root.get(), cursor->x, cursor->y);
        else if (cursor && !cfg.getInt("dwindle:use_active_for_splits")) target = leafAt(root.get(), cursor->x, cursor->y);
        else if (focused && focused->workspace == w.workspace && !focused->floating && focused->id != w.id) target = find(root.get(), focused->id);
        if (!target) target = lastLeaf(root.get());

        auto  split    = std::make_unique<Node>();
        split->box     = target->box;
        split->ratio   = std::clamp(cfg.getFloat("dwindle:default_split_ratio"), 0.1, 1.9);
        const double mult = std::max(0.01, cfg.getFloat("dwindle:split_width_multiplier"));
        split->splitTop = split->box.h * mult > split->box.w;
        const int force = (int)cfg.getInt("dwindle:force_split");
        // force_split 1 is left or top and 2 is right or bottom
        // 0 follows the mouse
        bool newFirst = force == 1;
        char& chosen = m_preselect[w.workspace];
        const char side = m_towards ? m_towards : chosen;
        if (side) { // preselect or a swap with the neighbour
            split->splitTop = side == 'u' || side == 'd';
            split->locked   = !m_towards;
            newFirst        = side == 'u' || side == 'l';
            if (!m_towards && !trial && !cfg.getInt("dwindle:permanent_direction_override")) chosen = 0;
        } else if (cursor && (cfg.getInt("dwindle:smart_split") || (drop && cfg.getInt("dwindle:precise_mouse_move")))) {
            // which quarter the cursor is in
            const Box& b = split->box;
            const double dx = cursor->x - b.cx(), dy = cursor->y - b.cy();
            split->splitTop = std::abs(dy) * b.w >= std::abs(dx) * b.h;
            split->locked   = true;
            newFirst        = split->splitTop ? dy <= 0 : dx <= 0;
        } else if (cursor && (force == 0 || drop)) {
            const Box& b = split->box;
            const double h = split->splitTop ? b.h / 2 : b.h, v = split->splitTop ? b.w : b.w / 2;
            newFirst = cursor->x >= b.x && cursor->x < b.x + v && cursor->y >= b.y && cursor->y < b.y + h;
        }
        if (newFirst && cfg.getInt("dwindle:split_bias")) split->ratio = 2 - split->ratio;

        Node* parent = target->parent;
        std::unique_ptr<Node> targetOwned = parent ? std::move(parent->child[parent->child[0].get() == target ? 0 : 1]) : std::move(root);
        targetOwned->parent = split.get();
        leaf->parent        = split.get();
        split->child[newFirst ? 1 : 0] = std::move(targetOwned);
        split->child[newFirst ? 0 : 1] = std::move(leaf);
        split->parent = parent;
        if (parent) parent->child[parent->child[0] ? 1 : 0] = std::move(split);
        else root = std::move(split);
    }

    void remove(WindowManager& wm, Window& w) override {
        auto it = m_roots.find(w.workspace);
        if (it == m_roots.end() || !it->second) return;
        Node* n = find(it->second.get(), w.id);
        if (!n) return;
        Node* parent = n->parent;
        if (!parent) { it->second.reset(); return; }
        const int idx = parent->child[0].get() == n ? 0 : 1;
        std::unique_ptr<Node> sibling = std::move(parent->child[1 - idx]);
        Node* grand = parent->parent;
        sibling->parent = grand;
        if (!grand) it->second = std::move(sibling);
        else grand->child[grand->child[0].get() == parent ? 0 : 1] = std::move(sibling);
    }

    void arrange(WindowManager& wm, int ws, const Box& area) override {
        auto it = m_roots.find(ws);
        if (it == m_roots.end() || !it->second) return;
        const bool preserve = wm.config().getInt("dwindle:preserve_split");
        const double mult   = std::max(0.01, wm.config().getFloat("dwindle:split_width_multiplier"));
        it->second->box = area;
        layout(wm, it->second.get(), area, preserve, mult, {true, true, true, true});
    }

    std::optional<Box> tile(WindowID id) override {
        for (auto& [ws, root] : m_roots) if (auto* n = root ? find(root.get(), id) : nullptr; n && !n->box.empty()) return n->box;
        return std::nullopt;
    }

    void rename(WindowID from, WindowID to) override {
        for (auto& [ws, root] : m_roots) if (auto* n = root ? find(root.get(), from) : nullptr) n->wid = to;
    }

    std::any keep(int ws) override { return std::shared_ptr<Node>(copy(m_roots[ws].get(), [](WindowID id) { return id; })); }
    void putBack(int ws, const std::any& kept, const Now& now) override { m_roots[ws] = copy(std::any_cast<const std::shared_ptr<Node>&>(kept).get(), now); }

    // splits first then both halves
    std::string write(const std::any& kept) const override {
        std::string out;
        auto walk = [&](auto& self, const Node* n) -> void {
            if (!n) return;
            if (n->leaf()) { out += std::format("w {} ", n->wid); return; }
            out += std::format("s {}{}{} {:.4f} ", (int)n->splitTop, (int)n->locked, (int)n->top, n->ratio);
            self(self, n->child[0].get());
            self(self, n->child[1].get());
        };
        walk(walk, std::any_cast<const std::shared_ptr<Node>&>(kept).get());
        return out;
    }
    std::any read(const std::string& text) const override {
        std::istringstream in(text);
        bool ok = true;
        auto walk = [&](auto& self, int depth) -> std::unique_ptr<Node> {
            std::string kind;
            if (depth > 200 || !(in >> kind)) { ok = false; return nullptr; }
            auto n = std::make_unique<Node>();
            if (kind == "w") { if (!(in >> n->wid) || !n->wid) ok = false; return n; }
            std::string flags;
            if (kind != "s" || !(in >> flags >> n->ratio) || flags.size() != 3 || !(n->ratio >= 0.1 && n->ratio <= 1.9)) { ok = false; return nullptr; }
            n->splitTop = flags[0] == '1'; n->locked = flags[1] == '1'; n->top = flags[2] == '1';
            for (int i : {0, 1}) { if (ok) n->child[i] = self(self, depth + 1); if (!ok) return nullptr; n->child[i]->parent = n.get(); }
            return n;
        };
        if (trim(text).empty()) return std::shared_ptr<Node>();
        std::shared_ptr<Node> root = walk(walk, 0);
        return ok ? std::any(root) : std::any();
    }

    void swap(WindowManager& wm, Window& a, Window& b) override {
        if (a.workspace != b.workspace) return;
        auto it = m_roots.find(a.workspace);
        if (it == m_roots.end()) return;
        Node* na = find(it->second.get(), a.id);
        Node* nb = find(it->second.get(), b.id);
        if (na && nb) std::swap(na->wid, nb->wid);
    }

    // take it out and put it back past its edge
    void moveInDirection(WindowManager& wm, Window& w, Window* beside, char dir, const Box& area) override {
        Node* n = findOn(w);
        if (!n || !n->parent) return;
        const Box b = n->box;
        const Cursor c{dir == 'l' ? b.x - 1 : dir == 'r' ? b.right() + 1 : b.cx(), dir == 'u' ? b.y - 1 : dir == 'd' ? b.bottom() + 1 : b.cy(), true};
        // swap when they share a split
        const Node* p = n->parent;
        const bool second = p->child[1].get() == n, vertical = dir == 'u' || dir == 'd', back = dir == 'u' || dir == 'l';
        if (p->top == vertical && second == back && p->child[second ? 0 : 1]->leaf()) m_towards = dir;
        remove(wm, w);
        arrange(wm, w.workspace, area); // close the gap first
        add(wm, w, nullptr, &c);
        m_towards = 0;
    }

    void resizeActive(WindowManager& wm, Window& w, double dx, double dy) override {
        auto it = m_roots.find(w.workspace);
        if (it == m_roots.end()) return;
        Node* n = find(it->second.get(), w.id);
        if (!n) return;
        auto adjust = [&](bool vertical, double delta) {
            if (delta == 0) return;
            for (Node* c = n; c->parent; c = c->parent) {
                Node* p = c->parent;
                if (p->top != vertical) continue;
                const double size = vertical ? p->box.h : p->box.w;
                if (size <= 0) return;
                const bool first = p->child[0].get() == c;
                p->ratio = std::clamp(p->used + (first ? 2 : -2) * delta / size, 0.1, 1.9);
                return;
            }
        };
        adjust(false, dx);
        adjust(true, dy);
    }

    void dragEdges(WindowManager& wm, Window& w, bool left, bool top, double dx, double dy) override {
        Node* n = findOn(w);
        if (!n) return;
        const bool smart = wm.config().getInt("dwindle:smart_resizing");
        dragEdge(n, false, left, dx, smart);
        dragEdge(n, true, top, dy, smart);
    }
    std::vector<WindowID> order(int ws) override {
        std::vector<WindowID> out;
        auto walk = [&](auto& self, Node* n) -> void {
            if (!n) return;
            if (n->leaf()) { out.push_back(n->wid); return; }
            self(self, n->child[0].get());
            self(self, n->child[1].get());
        };
        if (auto it = m_roots.find(ws); it != m_roots.end()) walk(walk, it->second.get());
        return out;
    }

    std::string toggleSplit(WindowManager& wm, Window& w) override {
        Node* n = findOn(w);
        if (!n || !n->parent) return "ok";
        n->parent->splitTop = !n->parent->top;
        n->parent->locked   = true;
        return "ok";
    }

    std::string swapSplit(WindowManager& wm, Window& w) override {
        Node* n = findOn(w);
        if (!n || !n->parent) return "ok";
        std::swap(n->parent->child[0], n->parent->child[1]);
        return "ok";
    }

    std::string message(WindowManager& wm, Window* f, const std::string& msg) override {
        const auto a = splitArgs(msg, ' ');
        const std::string arg = a.size() > 1 ? a[1] : "";
        if (a[0] == "preselect") {
            if (arg.empty()) return "No direction for preselect";
            const int ws = f ? f->workspace : wm.focusedMonitor() ? wm.focusedMonitor()->activeWorkspace : 0;
            m_preselect[ws] = dirOf(arg.substr(0, 1));
            return "ok";
        }
        if (!f) return "no focused window";
        if (msg == "togglesplit") return toggleSplit(wm, *f);
        if (msg == "swapsplit") return swapSplit(wm, *f);
        if (a[0] == "rotatesplit") {
            Node* n = findOn(*f);
            if (!n || !n->parent) return "ok";
            if (!arg.empty() && !std::isdigit((unsigned char)arg.back())) return "Invalid angle argument";
            Node* p = n->parent;
            const int turns = ((arg.empty() ? 90 : std::atoi(arg.c_str())) / 90 % 4 + 4) % 4;
            if (turns == 2 || (turns == 1 && p->top) || (turns == 3 && !p->top)) std::swap(p->child[0], p->child[1]);
            if (turns % 2) { p->splitTop = !p->top; p->locked = true; }
            return "ok";
        }
        if (a[0] == "movetoroot") {
            Window* w = arg.empty() ? f : wm.selectWindow(arg);
            Node*   n = w ? findOn(*w) : nullptr;
            if (!n || !n->parent || !n->parent->parent) return "can't movetoroot in the current workspace";
            Node *above = n->parent, *root = above;
            while (root->parent) { above = root; root = root->parent; }
            auto& mine  = n->parent->child[n->parent->child[0].get() == n ? 0 : 1];
            auto& other = root->child[root->child[0].get() == above ? 1 : 0];
            std::swap(mine, other);
            std::swap(mine->parent, other->parent);
            if (a.size() < 3 || a[2] != "unstable") std::swap(root->child[0], root->child[1]); // stay on its side of the screen
            return "ok";
        }
        if (a[0] == "splitratio") {
            const bool exact = std::ranges::find(a, "exact") != a.end();
            const std::string v = arg == "exact" ? (a.size() > 2 ? a[2] : "") : arg;
            Node* n = findOn(*f);
            if (!n || !n->parent) return "cannot alter split ratio on no / single node";
            char* end = nullptr;
            const double d = std::strtod(v.c_str(), &end);
            if (v.empty() || *end) return std::format("failed to parse \"{}\" as a delta", v);
            n->parent->ratio = std::clamp(exact ? d : n->parent->ratio + d, 0.1, 1.9);
            return "ok";
        }
        return "Unknown dwindle layoutmsg: " + msg;
    }

  private:
    // screen edges cant move so move the other side
    static void dragEdge(Node* n, bool vertical, bool nearEdge, double d, bool smart) {
        if (d == 0) return;
        auto lineAt = [&](bool atNear) -> Node* {
            for (Node* c = n; c->parent; c = c->parent)
                if (c->parent->top == vertical && (c->parent->child[1].get() == c) == atNear) return c->parent;
            return nullptr;
        };
        Node* line = nullptr;
        if (smart) line = lineAt(nearEdge);
        else for (Node* p = n->parent; p && !line; p = p->parent) if (p->top == vertical) line = p; // only the closest split
        if (!line && smart) { nearEdge = !nearEdge; line = lineAt(nearEdge); }
        if (!line) return;
        const double size = vertical ? line->box.h : line->box.w;
        if (size <= 0) return;
        line->ratio = std::clamp(line->used + 2 * d / size, 0.1, 1.9);
        if (!smart) return;
        d = (line->ratio - line->used) * size / 2;
        // keep the far edge where it is
        for (Node* c = n; c->parent != line; c = c->parent) {
            Node* p = c->parent;
            if (p->top != vertical) continue;
            const double s = vertical ? p->box.h : p->box.w, first = p->used / 2 * s, now = nearEdge ? s - d : s + d;
            if (now > 1) p->ratio = std::clamp(2 * (nearEdge ? first - d : first) / now, 0.1, 1.9);
        }
    }
    static Node* leafAt(Node* n, double x, double y) {
        while (n && !n->leaf()) { // the half the point is in
            const Box& a = n->child[0]->box;
            n = n->child[(n->top ? y >= a.bottom() : x >= a.right()) ? 1 : 0].get();
        }
        return n;
    }
    Node* findOn(Window& w) {
        auto it = m_roots.find(w.workspace);
        return it == m_roots.end() ? nullptr : find(it->second.get(), w.id);
    }
    static Node* find(Node* n, WindowID id) {
        if (!n) return nullptr;
        if (n->leaf()) return n->wid == id ? n : nullptr;
        if (auto* r = find(n->child[0].get(), id)) return r;
        return find(n->child[1].get(), id);
    }
    static std::unique_ptr<Node> copy(const Node* n, const Now& now) {
        if (!n) return nullptr;
        auto c = std::make_unique<Node>();
        if (n->leaf()) c->wid = now(n->wid);
        c->splitTop = n->splitTop; c->locked = n->locked; c->ratio = n->ratio; c->top = n->top; c->used = n->used; c->box = n->box;
        for (int i : {0, 1}) if ((c->child[i] = copy(n->child[i].get(), now))) c->child[i]->parent = c.get();
        return c;
    }
    static Node* lastLeaf(Node* n) {
        while (n && !n->leaf()) n = n->child[1].get();
        return n;
    }
    using Edges = WindowManager::Edges;
    struct Need { double w = 0, h = 0; };
    static Edges sideOf(Edges e, bool top, int child) {
        if (top) (child ? e.t : e.b) = false;
        else (child ? e.l : e.r) = false;
        return e;
    }
    // smallest room a subtree needs
    static Need need(WindowManager& wm, Node* n, Edges e, bool flexible) {
        if (n->leaf()) { auto [w, h] = wm.minTile(n->wid, e); return {w, h}; }
        auto in = [&](bool top) {
            const Need a = need(wm, n->child[0].get(), sideOf(e, top, 0), flexible), b = need(wm, n->child[1].get(), sideOf(e, top, 1), flexible);
            return top ? Need{std::max(a.w, b.w), a.h + b.h} : Need{a.w + b.w, std::max(a.h, b.h)};
        };
        const Need straight = in(n->splitTop);
        if (!flexible || n->locked) return straight;
        const Need turned = in(!n->splitTop);
        return {std::min(straight.w, turned.w), std::min(straight.h, turned.h)};
    }
    void layout(WindowManager& wm, Node* n, const Box& area, bool preserve, double mult, Edges e) {
        if (n->leaf()) {
            if (auto* w = wm.window(n->wid)) w->target = wm.applyGaps(n->box, area);
            return;
        }
        if (!preserve && !n->locked) n->splitTop = n->box.h * mult > n->box.w;
        // keep the split if it fits otherwise turn it
        Need na, nb;
        auto fits = [&](bool top, bool flexible) {
            na = need(wm, n->child[0].get(), sideOf(e, top, 0), flexible);
            nb = need(wm, n->child[1].get(), sideOf(e, top, 1), flexible);
            return top ? na.h + nb.h <= n->box.h && std::max(na.w, nb.w) <= n->box.w : na.w + nb.w <= n->box.w && std::max(na.h, nb.h) <= n->box.h;
        };
        n->top = n->splitTop;
        if (!fits(n->splitTop, false) && !fits(n->splitTop, true)) {
            if (!n->locked && (fits(!n->splitTop, false) || fits(!n->splitTop, true))) n->top = !n->splitTop;
            else fits(n->splitTop, true); // nothing fits so share by need and overlap
        }
        const double size = n->top ? n->box.h : n->box.w, r = n->ratio / 2.0;
        const double first = shareOut(size, {r, 1 - r}, n->top ? std::vector{na.h, nb.h} : std::vector{na.w, nb.w})[0];
        n->used = size > 0 ? 2 * first / size : n->ratio;
        Box a = n->box, b = n->box;
        if (n->top) { a.h = first; b.y = a.y + a.h; b.h = n->box.h - a.h; }
        else { a.w = first; b.x = a.x + a.w; b.w = n->box.w - a.w; }
        n->child[0]->box = a;
        n->child[1]->box = b;
        layout(wm, n->child[0].get(), area, preserve, mult, sideOf(e, n->top, 0));
        layout(wm, n->child[1].get(), area, preserve, mult, sideOf(e, n->top, 1));
    }

    std::map<int, std::unique_ptr<Node>> m_roots;
    std::map<int, char> m_preselect;   // side for the next window
    char                m_towards = 0; // same but for a moved window
};

} // namespace

std::unique_ptr<Layout> makeDwindleLayout() { return std::make_unique<Dwindle>(); }

} // namespace hm
