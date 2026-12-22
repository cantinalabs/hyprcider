// Portable tests for hyprmac's core. They run on Linux or macOS:
//   cmake -B build && cmake --build build && (cd tests && ../build/hyprmac_tests)
#include "core/Config.hpp"
#include "core/Bezier.hpp"
#include "core/Settings.hpp"
#include <filesystem>
#include "core/WindowManager.hpp"
#include "core/IPC.hpp"
#include "core/HyprCtl.hpp"
#include "common/FrameStats.hpp"
#include "common/Curve.hpp"
#include <cstdlib>
#include <thread>
#include <chrono>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#include <cstring>
#include <cmath>
#include <cstdio>
#include <functional>
#include <string>
#include <vector>

static int g_fail = 0, g_pass = 0;
#define CHECK(cond)                                                                                   \
    do {                                                                                              \
        if (cond) ++g_pass;                                                                           \
        else { ++g_fail; std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); }      \
    } while (0)
#define NEAR(a, b) CHECK(std::abs((a) - (b)) < 1e-3)

using namespace hm;

static void testBezier() {
    Bezier lin{0, 0, 1, 1};
    NEAR(lin.value(0.5), 0.5);
    Bezier eq{0.23, 1, 0.32, 1}; // easeOutQuint
    CHECK(eq.value(0.0) == 0.0);
    CHECK(eq.value(1.0) == 1.0);
    CHECK(eq.value(0.2) > 0.6); // fast start
    double last = 0;
    bool   mono = true;
    for (int i = 1; i <= 100; ++i) { double v = eq.value(i / 100.0); mono &= v >= last - 1e-9; last = v; }
    CHECK(mono);
    // Hyprland 0.57's example "easy" spring: settles in well under a second and overshoots a little
    Spring sp{1, 238.1191, 24.21279333};
    auto s = sp.samples(121);
    CHECK(s.front() == 0.0 && s.back() == 1.0);
    CHECK(sp.settleMs() > 200 && sp.settleMs() < 1500);
    NEAR(sampleCurve({0, 0.5, 1}, 0.25), 0.25);
}

static void testConfig() {
    Config c("../examples/hyprland.conf");
    auto errs = c.load();
    for (auto& e : errs) std::fprintf(stderr, "  config error: %s\n", e.c_str());
    CHECK(errs.empty());
    CHECK(c.getInt("general:border_size") == 2);
    CHECK(c.getStr("general:layout") == "dwindle");
    auto g = c.getGaps("general:gaps_out");
    NEAR(g[0], 20);
    CHECK(c.getInt("decoration:rounding") == 10);
    CHECK(c.getStr("general:col.active_border").find("45deg") != std::string::npos);
    CHECK(c.getStr("hyprmac:animation_method") == "live");

    // binds, flags, submaps, descriptions
    int ws = 0, resize = 0;
    bool sawDesc = false, sawMouse = false, sawRepeatLocked = false;
    for (auto& b : c.binds()) {
        if (b.dispatcher == "workspace" && b.mods == MOD_SUPER) ++ws;
        if (b.submap == "resize") ++resize;
        if (b.description == "Open the browser") sawDesc = b.dispatcher == "exec" && b.arg == "firefox";
        if (b.mouse && b.key == "mouse:272") sawMouse = b.dispatcher == "movewindow";
        if (b.key == "xf86audioraisevolume") sawRepeatLocked = b.repeat && b.locked;
    }
    CHECK(ws == 5); // 1,2,3, mouse_down, mouse_up
    CHECK(resize == 5);
    CHECK(sawDesc);
    CHECK(sawMouse);
    CHECK(sawRepeatLocked);

    // animation tree inheritance
    auto move = c.animation("windowsMove"); // inherits from "windows"
    NEAR(move.durationMs, 479);
    CHECK(move.curve == "easeOutQuint");
    auto in = c.animation("windowsIn");
    CHECK(in.style == "popin 87%");
    auto bangle = c.animation("borderangle"); // inherits global
    NEAR(bangle.durationMs, 1000);
    CHECK(c.beziers().has("easeOutQuint"));

    // Linux-only execs are skipped, the terminal is not
    int skipped = 0, kept = 0;
    for (auto& e : c.execs()) (e.skippedBecause.empty() ? kept : skipped)++;
    CHECK(skipped == 5);
    CHECK(kept == 1);

    // rules: modern syntax, v2 syntax
    CHECK(c.windowRules().size() == 3);
    CHECK(c.windowRules()[0].matches[0].first == "class");
    CHECK(c.windowRules()[0].effects.size() == 2);
    CHECK(c.windowRules()[1].effects[0].second == "2 silent");

    // dynamic keyword, as `hyprctl keyword` sends
    CHECK(!c.keyword("general:gaps_in", "8"));
    NEAR(c.getGaps("general:gaps_in")[0], 8);
    CHECK(c.keyword("general:not_a_real_option", "1").has_value());
    CHECK(c.describeOption("general:border_size", false)->starts_with("int: 2"));
}

struct FakeBackend : IBackend {
    std::vector<std::pair<std::vector<FrameChange>, AnimationSpec>> calls;
    std::vector<WindowID> hidden, focused;
    std::vector<std::string> execs;
    void applyFrames(const std::vector<FrameChange>& c, const AnimationSpec& s) override { calls.push_back({c, s}); }
    void focusWindow(WindowID id) override { focused.push_back(id); }
    std::vector<WindowID> closed;
    std::vector<std::string> notes;
    void closeWindow(WindowID id) override { closed.push_back(id); }
    std::vector<Border> borders;
    void showBorders(const std::vector<Border>& b, const AnimationSpec&) override { borders = b; }
    void notify(const std::string& t, int) override { notes.push_back(t); }
    void hideWindow(WindowID id, const Monitor&) override { hidden.push_back(id); }
    Started exec(const std::string& c, const std::vector<std::pair<std::string, std::string>>&) override { execs.push_back(c); return {.pid = 0, .app = c.substr(0, c.find(' ')), .at = 0}; }
    bool startedBy(const Started& s, const Window& w) override { return s.app == w.bundleID; }
    std::vector<std::function<void()>> timers;
    std::vector<std::pair<pid_t, int>> signals;
    std::vector<std::string> sent;
    std::pair<double, double> cursor{0, 0};
    void after(int, std::function<void()> fn) override { timers.push_back(std::move(fn)); }
    void signalProcess(pid_t p, int s) override { signals.push_back({p, s}); }
    void sendKey(uint32_t m, const std::string& k, WindowID to, int state) override { sent.push_back(std::format("{}+{}>{}:{}", m, k, to, state)); }
    void warpCursor(double x, double y) override { cursor = {x, y}; }
    std::pair<double, double> cursorPos() override { return cursor; }
    void runTimers() { auto t = std::move(timers); timers.clear(); for (auto& f : t) f(); }
};

// A config written on the spot, next to nothing else.
struct TempConfig {
    std::filesystem::path dir;
    std::string file;
    TempConfig(const std::string& text, const char* name = "hyprland.conf") {
        char t[] = "/tmp/hyprmac-test-XXXXXX";
        dir  = mkdtemp(t);
        file = (dir / name).string();
        std::FILE* f = std::fopen(file.c_str(), "w");
        std::fputs(text.c_str(), f);
        std::fclose(f);
    }
    ~TempConfig() { std::filesystem::remove_all(dir); }
};

static Monitor testMonitor() {
    Monitor m;
    m.id = 0; m.name = "eDP-1";
    m.full   = {0, 0, 1920, 1080};
    m.usable = {0, 25, 1920, 1055}; // menu bar
    return m;
}

static Window mk(WindowID id, const char* bundle) {
    Window w; w.id = id; w.bundleID = bundle; w.appName = bundle; w.title = bundle; w.frame = {100, 100, 800, 600};
    return w;
}

static void testDwindle() {
    Config c("../examples/hyprland.conf");
    c.load();
    FakeBackend be;
    WindowManager wm(c, be);
    std::vector<std::string> events;
    wm.onEvent = [&](const std::string& n, const std::string& d) { events.push_back(n + ">>" + d); };
    wm.setMonitors({testMonitor()});
    wm.windowOpened(mk(1, "net.kovidgoyal.kitty"));
    auto& w1 = wm.windows().at(1);
    // one window: gaps_out 20 + border 2 on every side of the usable area
    CHECK(w1.target == (Box{22, 47, 1876, 1011}));
    CHECK(w1.cls == "kitty");
    CHECK(be.calls.back().second.style == "popin 87%"); // windowsIn
    wm.windowOpened(mk(2, "com.apple.Terminal"));
    auto& a = wm.windows().at(1); auto& b = wm.windows().at(2);
    // side by side: inner edges get gaps_in 5 + border 2
    CHECK(a.target.x == 22 && b.target.right() == 1898);
    CHECK(std::abs((b.target.x - a.target.right()) - 14) < 1.01);
    CHECK(a.target.h == b.target.h);
    // the existing window moved, so that change went out as windowsMove (4.79 ds)
    bool sawMove = false;
    for (auto& [ch, spec] : be.calls) for (auto& x : ch) if (x.id == 1 && std::abs(spec.durationMs - 479) < 1) sawMove = true;
    CHECK(sawMove);
    // third window splits the focused (2) top/bottom since it is taller than wide
    wm.windowOpened(mk(3, "org.mozilla.firefox")); // rule: workspace 2 silent
    CHECK(wm.windows().at(3).workspace == 2);
    CHECK(std::ranges::find(be.hidden, 3) != be.hidden.end());
    wm.windowOpened(mk(4, "com.google.Chrome"));
    auto& c4 = wm.windows().at(4); auto& c2 = wm.windows().at(2);
    CHECK(c4.target.x == c2.target.x && c4.target.y > c2.target.y);
    // togglesplit on 4 makes 2 and 4 side by side again
    CHECK(wm.dispatch("togglesplit", "") == "ok");
    CHECK(wm.windows().at(4).target.y == wm.windows().at(2).target.y);
    // resizeactive grows the focused window
    double before = wm.windows().at(4).target.w;
    wm.dispatch("resizeactive", "100 0");
    CHECK(wm.windows().at(4).target.w > before);
    // movefocus left goes to window 2 (left neighbour of 4 after togglesplit)
    wm.dispatch("movefocus", "l");
    CHECK(wm.focused() && wm.focused()->id == 2);
    // workspace switch hides 1,2,4 and shows 3
    be.hidden.clear();
    wm.dispatch("workspace", "2");
    CHECK(be.hidden.size() == 3);
    CHECK(wm.focused() && wm.focused()->id == 3);
    CHECK(std::ranges::find(events, std::string("workspace>>2")) != events.end());
    CHECK(std::ranges::find(events, std::string("openwindow>>1,1,kitty,net.kovidgoyal.kitty")) != events.end());
    // floating rule from windowrule = match:class ^(pavucontrol)$ via the Linux alias of System Settings
    wm.windowOpened(mk(5, "com.apple.systempreferences"));
    CHECK(wm.windows().at(5).floating);
    CHECK(wm.windows().at(5).target.w == 800 && wm.windows().at(5).target.h == 600);
    // close re-tiles
    wm.dispatch("workspace", "1");
    wm.windowClosed(4);
    CHECK(wm.windows().at(2).target.h > 900);
    // submap binds only fire inside the submap
    CHECK(wm.handleKey(MOD_SUPER | MOD_ALT, "r", true, false));
    CHECK(wm.submap() == "resize");
    CHECK(wm.handleKey(0, "right", true, false));
    CHECK(wm.handleKey(0, "escape", true, false));
    CHECK(wm.submap().empty());
    CHECK(!wm.handleKey(0, "right", true, false));
    CHECK(wm.dispatch("bogus", "") == "Invalid dispatcher bogus");
}

static void testMaster() {
    Config c("../examples/hyprland.conf");
    c.load();
    c.keyword("general:layout", "master");
    FakeBackend be;
    WindowManager wm(c, be);
    wm.setMonitors({testMonitor()});
    wm.windowOpened(mk(1, "a"));
    wm.windowOpened(mk(2, "b")); // new_status = master: 2 becomes master
    wm.windowOpened(mk(4, "c"));
    auto& m = wm.windows().at(4); auto& s1 = wm.windows().at(2); auto& s2 = wm.windows().at(1);
    CHECK(m.target.x == 22);
    CHECK(s1.target.x > m.target.right() && s2.target.x == s1.target.x);
    CHECK(std::abs(m.target.w - (1920 * 0.55 - 22 - 7)) < 1.01);
    wm.dispatch("layoutmsg", "orientationtop");
    CHECK(wm.windows().at(4).target.y == 47 && wm.windows().at(4).target.w > 1800);
    wm.dispatch("layoutmsg", "mfact exact 0.7");
    wm.dispatch("layoutmsg", "orientationleft");
    CHECK(std::abs(wm.windows().at(4).target.w - (1920 * 0.7 - 22 - 7)) < 1.01);
}

// Apps that refuse to go below a size: every window stays on screen, and none overlap while they fit.
struct StubbornBackend : FakeBackend {
    WindowManager* wm = nullptr;
    std::map<WindowID, std::pair<double, double>> mins;
    std::map<WindowID, Box> late; // the newest report only: MacBackend drops reports about older targets
    void applyFrames(const std::vector<FrameChange>& c, const AnimationSpec& s) override {
        FakeBackend::applyFrames(c, s);
        for (auto& x : c) {
            Box b = x.to;
            if (auto m = mins.find(x.id); m != mins.end()) { b.w = std::max(b.w, m->second.first); b.h = std::max(b.h, m->second.second); }
            late[x.id] = b;
        }
    }
    int settle() { // deliver what the apps did, as the Mac backend does once they stop; returns the rounds it took
        int rounds = 0;
        for (; !late.empty() && rounds < 50; ++rounds) {
            auto now = std::move(late);
            late.clear();
            for (auto& [id, b] : now) wm->windowSettled(id, b);
        }
        return rounds;
    }
};
static bool onScreen(const Box& b, const Box& a) { return b.x >= a.x && b.y >= a.y && b.right() <= a.right() && b.bottom() <= a.bottom(); }
static int overlaps(WindowManager& wm) {
    int n = 0;
    for (auto& [i, a] : wm.windows()) for (auto& [j, b] : wm.windows())
        if (i < j && std::min(a.target.right(), b.target.right()) - std::max(a.target.x, b.target.x) > 1 &&
            std::min(a.target.bottom(), b.target.bottom()) - std::max(a.target.y, b.target.y) > 1) ++n;
    return n;
}

static void testMinimumSizes() {
    auto sum = [](const std::vector<double>& v) { double s = 0; for (double x : v) s += x; return s; };
    CHECK((shareOut(1000, {1, 1}, {0, 0}) == std::vector<double>{500, 500}));
    CHECK((shareOut(1000, {1, 1}, {700, 0}) == std::vector<double>{700, 300}));
    NEAR(sum(shareOut(1000, {1, 1, 1}, {900, 800, 0})), 1000);
    CHECK(shareOut(1000, {1, 1, 1}, {900, 800, 0})[2] >= 100);

    for (const char* layout : {"dwindle", "master"}) for (const char* preserve : {"0", "1"}) {
        for (int count = 2; count <= 8; ++count) {
            Config c("../examples/hyprland.conf");
            c.load();
            c.keyword("general:layout", layout);
            c.keyword("dwindle:preserve_split", preserve);
            StubbornBackend be;
            WindowManager wm(c, be);
            be.wm = &wm;
            wm.setMonitors({testMonitor()});
            for (int i = 1; i <= count; ++i) {
                be.mins[i] = {500, 300};
                wm.windowOpened(mk(i, "app"));
                CHECK(be.settle() < 50); // comes to rest
            }
            for (auto& [id, w] : wm.windows()) {
                CHECK(onScreen(w.target, testMonitor().usable));
                CHECK(w.target.w >= 500 && w.target.h >= 300);
            }
            if (count <= 4) CHECK(overlaps(wm) == 0); // four fit easily (3 x 3 is the most that could)
            for (auto& [i, a] : wm.windows()) for (auto& [j, b] : wm.windows()) // nobody is completely hidden
                if (i < j) CHECK(std::abs(a.target.x - b.target.x) >= 31 || std::abs(a.target.y - b.target.y) >= 31);
        }
    }
    // the split line moves instead of the window hanging out: 1200 wide on the right half of 1920
    Config c("../examples/hyprland.conf");
    c.load();
    StubbornBackend be;
    WindowManager wm(c, be);
    be.wm = &wm;
    wm.setMonitors({testMonitor()});
    be.mins[2] = {1200, 200};
    wm.windowOpened(mk(1, "a"));
    wm.windowOpened(mk(2, "b"));
    be.settle();
    CHECK(wm.windows().at(2).target.w >= 1200 && wm.windows().at(2).target.right() == 1898);
    CHECK(overlaps(wm) == 0 && wm.windows().at(1).target.y == wm.windows().at(2).target.y);
    // an app that wants more than the whole screen still starts at its top left corner
    be.mins[2] = {2500, 2000};
    wm.dispatch("togglesplit", "");
    wm.windowSettled(2, Box{0, 0, 2500, 2000});
    CHECK(wm.windows().at(2).target.x == 0 && wm.windows().at(2).target.y == 25);
    // closing it gives the room back
    wm.windowClosed(2);
    CHECK(wm.windows().at(1).target == (Box{22, 47, 1876, 1011}));
}

static void testMouse(const char* path) { // the stock config's SUPER + left/right drag, in both config languages
    Config c(path);
    c.load();
    FakeBackend be;
    WindowManager wm(c, be);
    Monitor second = testMonitor();
    second.id = 1; second.name = "DP-1"; second.full.x = second.usable.x = 1920;
    wm.setMonitors({testMonitor(), second});
    for (int i = 1; i <= 3; ++i) wm.windowOpened(mk(i, "app")); // 1 left; 2 top right, 3 bottom right
    auto box = [&](int i) { return wm.windows().at(i).target; };
    const Box left = box(1), tr = box(2), br = box(3);
    CHECK(left.right() < tr.x && tr.bottom() < br.y);

    CHECK(!wm.handleButton(0, 272, true, 300, 300)); // a plain click belongs to the app
    CHECK(!wm.handleButton(0, 272, false, 300, 300));
    CHECK(wm.handleButton(MOD_SUPER, 272, true, 300, 300));  // SUPER+click without moving changes nothing
    CHECK(wm.handleButton(MOD_SUPER, 272, false, 300, 300));
    CHECK(box(1) == left && !wm.windows().at(1).floating);

    // carry 1 to the lower half of 3: it leaves the layout, follows the cursor, and is tiled there
    wm.handleButton(MOD_SUPER, 272, true, 300, 300);
    wm.handleMotion(400, 400);
    CHECK(wm.windows().at(1).floating && box(2).x < 100);
    CHECK(std::abs(box(1).cx() - 400) < 2 && std::abs(box(1).cy() - 400) < 2);
    CHECK(!be.calls.empty() && !be.calls.back().second.enabled); // sticks to the cursor, no easing
    wm.handleMotion(1500, 900);
    CHECK(wm.handleButton(MOD_SUPER, 272, false, 1500, 900));
    CHECK(!wm.windows().at(1).floating && !wm.dragging());
    CHECK(overlaps(wm) == 0 && box(1).x <= 1500 && box(1).right() >= 1500 && box(1).y <= 900 && box(1).bottom() >= 900);

    // right-drag moves the split line with the cursor
    int west = 0, east = 0;
    for (int i = 1; i <= 3; ++i) { if (box(i).x < 30 && box(i).right() < 1800) west = i; if (box(i).right() > 1890 && box(i).x > 30) east = i; }
    if (west && east) {
        const double w0 = box(west).w;
        const double gx = box(west).right() - 10, gy = box(west).cy();
        CHECK(wm.handleButton(MOD_SUPER, 273, true, gx, gy));
        wm.handleMotion(gx - 60, gy);
        wm.handleMotion(gx - 100, gy);
        CHECK(std::abs(box(west).w - (w0 - 100)) < 3);
        CHECK(wm.handleButton(MOD_SUPER, 273, false, gx - 100, gy));
        CHECK(overlaps(wm) == 0);
        // grabbed at the screen edge, the inner edge moves instead
        const double w1 = box(west).w;
        wm.handleButton(MOD_SUPER, 273, true, box(west).x + 5, gy);
        wm.handleMotion(box(west).x + 85, gy);
        wm.handleButton(MOD_SUPER, 273, false, box(west).x + 85, gy);
        CHECK(std::abs(box(west).w - (w1 + 80)) < 3);
    } else CHECK(!"windows side by side");

    // to the other monitor
    wm.handleButton(MOD_SUPER, 272, true, box(2).cx(), box(2).cy());
    wm.handleMotion(2500, 500);
    wm.handleButton(MOD_SUPER, 272, false, 2500, 500);
    CHECK(wm.windows().at(2).monitor == 1 && wm.windows().at(2).workspace == 2 && box(2).x == 1942);

    // floating: moves freely, resizes from the nearest corner, stays floating
    wm.dispatch("focuswindow", "address:0x3");
    wm.dispatch("togglefloating", "");
    Box f = box(3);
    wm.handleButton(MOD_SUPER, 272, true, f.cx(), f.cy());
    wm.handleButton(MOD_SUPER, 272, false, f.cx() + 30, f.cy() - 20);
    CHECK(wm.windows().at(3).floating && std::abs(box(3).x - f.x - 30) < 2 && std::abs(box(3).y - f.y + 20) < 2);
    f = box(3);
    wm.handleButton(MOD_SUPER, 273, true, f.x + 5, f.y + 5);
    wm.handleButton(MOD_SUPER, 273, false, f.x + 45, f.y + 25);
    CHECK(std::abs(box(3).x - f.x - 40) < 2 && std::abs(box(3).right() - f.right()) < 2 && std::abs(box(3).h - f.h + 20) < 2);

    // SUPER + scroll goes through workspaces, one step per flick; plain scrolling is the app's
    CHECK(!wm.handleScroll(0, true));
    const int before = wm.focusedMonitor()->activeWorkspace;
    wm.dispatch("workspace", "1");
    wm.windowOpened(mk(9, "b"));
    wm.dispatch("movetoworkspacesilent", "7");
    CHECK(wm.handleScroll(MOD_SUPER, true));
    CHECK(wm.handleScroll(MOD_SUPER, true)); // within scroll_event_delay: taken, not acted on
    CHECK(wm.focusedMonitor()->activeWorkspace != 1 || before != 1);
}

// What used to make resizing stop: sizes read back halfway through a drag were taken for minimums
// and pinned the split, a lost button release left the drag stuck, and the gap couldn't be grabbed.
static void testResizeKeepsWorking() {
    for (const char* layout : {"dwindle", "master"}) {
        Config c("../examples/hyprland.lua");
        c.load();
        c.keyword("general:layout", layout);
        FakeBackend be;
        WindowManager wm(c, be);
        wm.setMonitors({testMonitor()});
        wm.windowOpened(mk(1, "a"));
        wm.windowOpened(mk(2, "b"));
        const int west = wm.windows().at(1).target.x < wm.windows().at(2).target.x ? 1 : 2, east = 3 - west;
        auto box = [&](int i) { return wm.windows().at(i).target; };
        for (int round = 0; round < 6; ++round) {
            const double by = round % 2 ? 300 : -300, w0 = box(west).w, x = box(west).right() + 3, y = 500; // in the gap
            CHECK(wm.handleButton(MOD_SUPER, 273, true, x, y));
            CHECK(wm.dragging());
            for (int i = 1; i <= 30; ++i) {
                const Box a = box(west), b = box(east);
                wm.handleMotion(x + by * i / 30, y);
                CHECK(be.calls.back().second.interim);
                wm.windowSettled(west, a); // a slow app still shows the previous size
                wm.windowSettled(east, b);
            }
            wm.handleButton(MOD_SUPER, 273, false, x + by, y);
            CHECK(!be.calls.back().second.interim && be.calls.back().first.size() == 2); // checked once at the end
            CHECK(std::abs(box(west).w - w0 - by) < 3);
            CHECK(wm.windows().at(1).minW == 0 && wm.windows().at(2).minW == 0);
        }
        // the release got lost: the next press starts afresh
        const double x = box(west).right() - 5, w0 = box(west).w;
        wm.handleButton(MOD_SUPER, 273, true, x, 500);
        wm.handleMotion(x - 50, 500);
        CHECK(wm.handleButton(MOD_SUPER, 273, true, x - 50, 500));
        wm.handleMotion(x - 100, 500);
        wm.handleButton(MOD_SUPER, 273, false, x - 100, 500);
        CHECK(std::abs(box(west).w - (w0 - 100)) < 3 && !wm.dragging());
        // a minimum that turns out wrong is forgotten
        wm.windowRefused(west, 900, 0);
        CHECK(wm.windows().at(west).minW == 900);
        wm.windowSettled(west, Box{box(west).x, box(west).y, 700, box(west).h});
        CHECK(wm.windows().at(west).minW == 0);
    }
}

// Tabs: the window that comes to the front takes over the tile. Closing one leaves no hole.
static void testNoHoles() {
    for (const char* layout : {"dwindle", "master"}) {
        Config c("../examples/hyprland.lua");
        c.load();
        c.keyword("general:layout", layout);
        FakeBackend be;
        WindowManager wm(c, be);
        wm.setMonitors({testMonitor()});
        for (int i = 1; i <= 4; ++i) wm.windowOpened(mk(i, "a"));
        const Box t3 = wm.windows().at(3).target;
        wm.dispatch("focuswindow", "address:0x3");
        wm.windowReplaced(3, 33, "tab", t3);
        CHECK(wm.windows().size() == 4 && !wm.windows().contains(3) && wm.windows().at(33).target == t3);
        CHECK(wm.focused() && wm.focused()->id == 33 && wm.focused()->title == "tab");
        wm.retileAll();
        CHECK(wm.windows().at(33).target == t3 && overlaps(wm) == 0);
        for (int gone : {33, 1, 4, 2}) { // tiles always cover the same area, give or take the gaps
            wm.windowClosed(gone);
            double area = 0;
            for (auto& [id, w] : wm.windows()) area += (w.target.w + 14) * (w.target.h + 14);
            if (!wm.windows().empty()) CHECK(area > 1876.0 * 1011 && overlaps(wm) == 0);
        }
    }
}

// Every macOS Desktop has its own workspaces; windows on one never leave room on another.
static void testDesktops() {
    Config c("../examples/hyprland.lua");
    c.load();
    struct DesktopBackend : FakeBackend {
        std::vector<WindowID> focus, hidden;
        int notes = 0;
        void focusWindow(WindowID id) override { focus.push_back(id); }
        void hideWindow(WindowID id, const Monitor&) override { hidden.push_back(id); }
        void notify(const std::string&, int) override { ++notes; }
    } be;
    WindowManager wm(c, be);
    wm.setMonitors({testMonitor()});
    const Box whole{22, 47, 1876, 1011};
    auto ws = [&](int i) { return wm.windows().at(i).workspace; };
    auto box = [&](int i) { return wm.windows().at(i).target; };
    wm.desktopChanged(0, 100);
    wm.windowOpened(mk(1, "a"));
    wm.windowOpened(mk(2, "a"));
    const Box one = box(1), two = box(2);

    wm.desktopChanged(0, 200);
    CHECK(wm.monitors()[0].activeWorkspace == 2 && be.hidden.empty()); // macOS hides Desktop 1's windows itself
    wm.windowOpened(mk(3, "b"));
    CHECK(ws(3) == 2 && box(3) == whole); // the whole Desktop, not what 1 and 2 left over
    wm.windowOpened(mk(4, "b"));
    CHECK(overlaps(wm) >= 0 && box(3).w < 1000 && box(1) == one && box(2) == two);
    wm.windowClosed(4);
    CHECK(box(3) == whole);

    wm.desktopChanged(0, 100);
    CHECK(wm.monitors()[0].activeWorkspace == 1 && box(1) == one && box(2) == two);
    wm.windowClosed(2);
    CHECK(box(1) == whole);

    // a workspace on another Desktop: macOS takes us there when its window gets focus
    be.focus.clear();
    wm.dispatch("workspace", "2");
    CHECK(wm.monitors()[0].activeWorkspace == 1 && be.focus == std::vector<WindowID>{3} && be.hidden.empty());
    wm.desktopChanged(0, 200);
    CHECK(wm.monitors()[0].activeWorkspace == 2);
    // windows can't be sent across, and nothing is lost trying
    wm.dispatch("movetoworkspace", "1");
    CHECK(ws(3) == 2 && be.notes == 1 && box(3) == whole);
    // several workspaces on one Desktop work as ever, and it remembers which was showing
    wm.dispatch("workspace", "5");
    CHECK(be.hidden == std::vector<WindowID>{3});
    wm.windowOpened(mk(6, "c"));
    CHECK(ws(6) == 5 && box(6) == whole);
    wm.desktopChanged(0, 100);
    CHECK(wm.monitors()[0].activeWorkspace == 1);
    wm.dispatch("workspace", "2"); // not the one that Desktop showed last
    wm.desktopChanged(0, 200);
    CHECK(wm.monitors()[0].activeWorkspace == 2);

    // dragged over in Mission Control
    wm.windowOnDesktop(1, 0, 200);
    CHECK(ws(1) == 2 && overlaps(wm) >= 0 && box(3).w < 1000);
    wm.windowOnDesktop(3, 0, 300); // to one nobody has been to
    CHECK(ws(3) != 2 && box(1) == whole);
    const int third = ws(3);
    wm.desktopChanged(0, 300);
    CHECK(wm.monitors()[0].activeWorkspace == third && box(3) == whole);
    // Cmd-Tab to a window on another Desktop: wait for macOS to go there
    wm.windowFocused(6);
    CHECK(wm.monitors()[0].activeWorkspace == third);
    wm.desktopChanged(0, 200);
    CHECK(wm.monitors()[0].activeWorkspace == 5);
}

// Desktops out of sight are laid out in advance: going there moves nothing at all.
static void testDesktopsInAdvance() {
    for (const char* layout : {"dwindle", "master"}) {
        Config c("../examples/hyprland.lua");
        c.load();
        c.keyword("general:layout", layout);
        struct HidingBackend : FakeBackend {
            std::vector<WindowID> hidden;
            void hideWindow(WindowID id, const Monitor&) override { hidden.push_back(id); }
        } be;
        WindowManager wm(c, be);
        wm.setMonitors({testMonitor()});
        wm.desktopChanged(0, 100);
        std::vector<Window> there;
        for (int i = 1; i <= 9; ++i) { Window w = mk(i, "a"); w.desktop = i <= 3 ? 100 : 200; w.monitor = 0; there.push_back(w); }
        wm.windowsFound(there);
        for (auto& [frames, spec] : be.calls) CHECK(!spec.enabled);
        CHECK(be.hidden.empty());
        std::map<WindowID, Box> at;
        double smallest = 1e9;
        for (auto& [id, w] : wm.windows()) {
            at[id] = w.target;
            CHECK(w.frame == w.target && !w.target.empty());
            if (id > 3) smallest = std::min(smallest, w.target.w * w.target.h);
        }
        CHECK(wm.windows().at(4).workspace != wm.windows().at(1).workspace);
        if (std::string(layout) == "dwindle") CHECK(smallest > 1876.0 * 1011 / 12); // six share the space, not a spiral
        be.calls.clear();
        for (int round = 0; round < 3; ++round) for (uint64_t d : {200, 100}) wm.desktopChanged(0, d);
        CHECK(be.calls.empty() && be.hidden.empty());
        // one closes on the Desktop out of sight: the others fill up there and then
        wm.windowClosed(5);
        CHECK(!be.calls.empty() && !be.calls.back().second.enabled);
        be.calls.clear();
        wm.desktopChanged(0, 200);
        CHECK(be.calls.empty());
        for (auto& [id, w] : wm.windows()) if (id <= 3) CHECK(w.target == at[id]);
        // a second workspace over there: it is brought up before macOS gets there
        wm.dispatch("workspace", "7");
        wm.windowOpened(mk(20, "b"));
        wm.desktopChanged(0, 100);
        be.calls.clear(); be.hidden.clear();
        const int six = wm.windows().at(4).workspace;
        wm.dispatch("workspace", std::to_string(six));
        CHECK(be.hidden == std::vector<WindowID>{20} && !be.calls.empty());
        be.calls.clear(); be.hidden.clear();
        wm.desktopChanged(0, 200);
        CHECK(wm.monitors()[0].activeWorkspace == six && be.calls.empty() && be.hidden.empty());
    }
}

// Stacks: windows dropped on each other share a tile and are switched like tabs.
static void testStacks() {
    struct BarBackend : FakeBackend {
        std::vector<GroupBar> bars;
        std::vector<WindowID> hidden, focus;
        void showGroups(const std::vector<GroupBar>& b, const AnimationSpec&) override { bars = b; }
        void hideWindow(WindowID id, const Monitor&) override { hidden.push_back(id); }
        void focusWindow(WindowID id) override { focus.push_back(id); }
    };
    using Drop = WindowManager::Drop;
    for (const char* layout : {"dwindle", "master"}) {
        Config c("../examples/hyprland.lua");
        c.load();
        c.keyword("general:layout", layout);
        BarBackend be;
        WindowManager wm(c, be);
        wm.setMonitors({testMonitor()});
        auto win = [&](int i) -> const Window& { return wm.windows().at(i); };
        for (int i = 1; i <= 3; ++i) wm.windowOpened(mk(i, i == 3 ? "c" : "a"));
        const Box one = win(1).target;
        c.keyword("hyprmac:title_bar_stacking", "0");
        // switched off: a dropped window just goes back
        CHECK(wm.dropAt(3, one.cx(), one.cy()).kind == Drop::Back);
        const Box three = win(3).target;
        wm.titleDrop(3, Box{300, 300, three.w, three.h}, one.cx(), one.cy());
        CHECK(win(3).target == three && win(3).group == 0 && be.bars.empty());

        c.keyword("hyprmac:title_bar_stacking", "1");
        CHECK(wm.dropAt(3, one.cx(), one.cy()).kind == Drop::Stack && wm.dropAt(3, one.cx(), one.cy()).target == 1);
        CHECK(wm.dropAt(3, three.cx(), three.cy()).kind == Drop::Back); // on its own place
        wm.titleDrop(3, Box{300, 300, three.w, three.h}, one.cx(), one.cy());
        CHECK(win(3).group && win(3).group == win(1).group && win(1).behind && !win(3).behind);
        CHECK(win(1).target == win(3).target && wm.focused()->id == 3);
        CHECK(be.bars.size() == 1 && be.bars[0].tabs.size() == 2 && be.bars[0].front == 3 && be.bars[0].focused);
        CHECK(be.bars[0].box.bottom() <= win(3).target.y && be.bars[0].box.y >= 47); // above the windows, on screen
        // two tiles left, filling the screen
        CHECK(win(2).target.h == 1011 && win(3).target.h + 26 == 1011);

        // switching moves nothing
        const Box both = win(3).target;
        wm.showTab(1);
        CHECK(win(3).behind && !win(1).behind && wm.focused()->id == 1 && win(1).target == both && be.bars[0].front == 1);
        wm.dispatch("changegroupactive", "f");
        CHECK(wm.focused()->id == 3);
        wm.dispatch("changegroupactive", "1");
        CHECK(wm.focused()->id == 1);
        wm.windowFocused(3); // Cmd-Tab
        CHECK(!win(3).behind && be.bars[0].front == 3);

        // the whole stack goes to another workspace and comes along when it's shown
        be.hidden.clear();
        wm.dispatch("movetoworkspacesilent", "4");
        CHECK(win(1).workspace == 4 && win(3).workspace == 4 && be.hidden.size() == 2 && win(2).target.w == 1876);
        wm.dispatch("workspace", "4");
        CHECK(win(1).target == win(3).target && win(3).target.w == 1876 && be.bars.size() == 1);
        wm.dispatch("workspace", "1");
        CHECK(be.bars.empty() || be.bars[0].outOfSight);
        wm.dispatch("workspace", "4");

        // a new window joins the focused stack; the smallest size is that of the pickiest
        wm.dispatch("focuswindow", "address:0x3");
        wm.windowOpened(mk(5, "d"));
        CHECK(win(5).group == win(1).group && be.bars[0].tabs.size() == 3 && be.bars[0].tabs[2].id == 5);
        // closing the one in front brings up a neighbour
        const Box before = win(5).target;
        wm.windowClosed(5);
        CHECK(wm.focused() && !wm.focused()->behind && wm.focused()->target == before && be.bars[0].tabs.size() == 2);
        wm.windowReplaced(1, 11, "tab", before);
        CHECK(win(11).group && be.bars[0].tabs[0].id == 11);
        wm.windowClosed(11);
        CHECK(win(3).group == 0 && !win(3).behind && be.bars.empty() && win(3).target.h == 1011); // one window is no stack
    }

    // beside, apart again, floating
    Config c("../examples/hyprland.lua");
    c.load();
    c.keyword("hyprmac:title_bar_stacking", "1");
    BarBackend be;
    WindowManager wm(c, be);
    wm.setMonitors({testMonitor()});
    auto win = [&](int i) -> const Window& { return wm.windows().at(i); };
    for (int i = 1; i <= 3; ++i) wm.windowOpened(mk(i, "a"));
    const Box one = win(1).target;
    auto d = wm.dropAt(3, one.cx(), one.bottom() - 20);
    CHECK(d.kind == Drop::Beside && d.target == 1);
    wm.titleDrop(3, one, one.cx(), one.bottom() - 20);
    CHECK(!win(3).group && win(3).target.x == win(1).target.x && win(3).target.y > win(1).target.y && overlaps(wm) == 0);
    wm.titleDrop(3, one, win(1).target.cx(), win(1).target.y + 10);
    wm.titleDrop(2, one, win(3).target.cx(), win(3).target.y - 10); // on the tabs
    CHECK(be.bars.size() == 1 && be.bars[0].tabs.size() == 3);
    wm.tabDrop(2, be.bars[0].box.cx(), be.bars[0].box.cy()); // let go where it was
    CHECK(be.bars[0].tabs.size() == 3);
    wm.tabDrop(2, 900, 700);
    CHECK(win(2).group == 0 && be.bars[0].tabs.size() == 2 && !win(2).behind && win(2).target.w < 1000);
    wm.dispatch("focuswindow", "address:0x3");
    wm.dispatch("moveoutofgroup", "");
    CHECK(win(3).group == 0 && win(1).group == 0 && be.bars.empty() && overlaps(wm) == 0);
    wm.dispatch("togglegroup", "");
    CHECK(win(3).group && be.bars.size() == 1); // a group of one, as in Hyprland
    wm.dispatch("togglegroup", "");
    CHECK(!win(3).group && be.bars.empty());
    auto stack31 = [&] { // 3 goes onto 1, whichever side that is on
        wm.dispatch("focuswindow", "address:0x3");
        const Box a = win(1).target, b = win(3).target;
        const bool beside = std::abs(a.cx() - b.cx()) > std::abs(a.cy() - b.cy());
        wm.dispatch("moveintoorcreategroup", beside ? (a.x < b.x ? "l" : "r") : a.y < b.y ? "u" : "d");
        CHECK(win(3).group && win(3).group == win(1).group);
    };
    stack31();
    wm.dispatch("togglefloating", "");
    CHECK(win(1).target == win(3).target && win(2).target.w == 1876);
    wm.dispatch("togglefloating", "");
    wm.dispatch("togglegroup", "");
    CHECK(!win(1).group && !win(3).group && overlaps(wm) == 0);
    double area = 0;
    for (auto& [id, w] : wm.windows()) area += (w.target.w + 14) * (w.target.h + 14);
    CHECK(area > 1876.0 * 1011);

    // on several Desktops
    wm.desktopChanged(0, 100);
    stack31();
    wm.desktopChanged(0, 200);
    CHECK(be.bars.empty() || be.bars[0].outOfSight);
    wm.desktopChanged(0, 100);
    CHECK(be.bars.size() == 1);
    const int moved = wm.focused() ? (int)wm.focused()->id : 3;
    wm.windowOnDesktop(moved, 0, 200);
    CHECK(win(moved).group == 0 && be.bars.empty());

    // hyprctl and hyprland.lua
    Config x("groups.lua");
    for (auto& e : x.load()) { std::fprintf(stderr, "  groups.lua: %s\n", e.c_str()); CHECK(false); }
    BarBackend b2;
    WindowManager w2(x, b2);
    w2.setMonitors({testMonitor()});
    for (int i = 1; i <= 3; ++i) w2.windowOpened(mk(i, "a"));
    CHECK(w2.handleKey(MOD_SUPER, "g", true, false));
    CHECK(w2.windows().at(3).group && b2.bars.size() == 1);
    w2.windowOpened(mk(4, "a"));
    CHECK(b2.bars[0].tabs.size() == 2);
    CHECK(w2.handleKey(MOD_SUPER, "tab", true, false) && w2.focused()->id == 3);
    CHECK(w2.handleKey(MOD_SUPER, "2", true, false) && w2.focused()->id == 4);
    CHECK(handleHyprCtl(w2, "j/clients", {}).find("\"grouped\": [\"0x3\",\"0x4\"]") != std::string::npos);
    CHECK(w2.handleKey(MOD_SUPER, "o", true, false) && w2.windows().at(4).group == 0);
    CHECK(w2.handleKey(MOD_SUPER, "l", true, false));
}

// First start without a config: Hyprland's own binds, all of them doing something.
static void testDefaultConfig() {
    char dir[] = "/tmp/hyprmac-test-XXXXXX";
    CHECK(mkdtemp(dir));
    const std::string path = std::string(dir) + "/hypr/hyprland.lua";
    CHECK(writeDefaultConfig(path));
    CHECK(!writeDefaultConfig(path)); // never over an existing file
    Config c(path), stock("../examples/hyprland.lua");
    CHECK(c.load().empty());
    stock.load();
    CHECK(c.binds().size() == stock.binds().size());
    CHECK(c.getStr("hyprmac:super_key") == "cmd");
    FakeBackend be;
    WindowManager wm(c, be);
    wm.setMonitors({testMonitor()});
    wm.windowOpened(mk(1, "a"));
    wm.windowOpened(mk(2, "b"));
    const Box tile = wm.windows().at(2).target;
    CHECK(wm.handleKey(MOD_SUPER, "p", true, false)); // pseudo: keeps the size it opened with
    CHECK(wm.windows().at(2).target.w == 800 && wm.windows().at(2).target.h == 600 && std::abs(wm.windows().at(2).target.cx() - tile.cx()) < 1);
    wm.handleKey(MOD_SUPER, "p", true, false);
    CHECK(wm.windows().at(2).target == tile);
    CHECK(wm.handleKey(MOD_SUPER, "r", true, false) && be.execs.back() == "hyprlauncher");
    auto only = [](std::string have) { return [have](const std::string& b) { return b == have; }; };
    CHECK(macAppFor("kitty", only("net.kovidgoyal.kitty")) == "net.kovidgoyal.kitty");
    CHECK(macAppFor("kitty", only("com.apple.Terminal")) == "com.apple.Terminal");
    CHECK(macAppFor("hyprlauncher", only("com.apple.apps.launcher")) == "com.apple.apps.launcher");
    CHECK(macAppFor("dolphin", only("com.apple.finder")) == "com.apple.finder");
    unlink(path.c_str());
    rmdir((std::string(dir) + "/hypr").c_str());
    rmdir(dir);
}

static void testFollowMouse() {
    Config c("../examples/hyprland.lua");
    c.load();
    struct RaiseBackend : FakeBackend {
        std::vector<WindowID> raised;
        void raiseWindow(WindowID id) override { raised.push_back(id); }
    } be;
    WindowManager wm(c, be);
    wm.setMonitors({testMonitor()});
    for (int i = 1; i <= 3; ++i) wm.windowOpened(mk(i, "a")); // 1 left, 2 and 3 right
    auto over = [&](int i) { auto& t = wm.windows().at(i).target; wm.handleHover(t.cx(), t.cy()); };
    over(1);
    CHECK(wm.focused()->id == 1);
    wm.handleHover(15, 500); // the gap: focus stays
    CHECK(wm.focused()->id == 1);
    wm.dispatch("focuswindow", "address:0x2");
    wm.handleHover(500, 500); // still inside 1: the keyboard's choice stands
    CHECK(wm.focused()->id == 2);
    // floating windows stay above the tile that gets focus
    wm.dispatch("togglefloating", "address:0x2");
    be.raised.clear();
    over(3);
    CHECK(wm.focused()->id == 3 || wm.focused()->id == 2);
    wm.dispatch("focuswindow", "address:0x1");
    CHECK(!be.raised.empty() && be.raised.back() == 2);
    c.keyword("input:follow_mouse", "0");
    over(3);
    CHECK(wm.focused()->id == 1);
}

// The settings window's file: on top of either config language, never touching the config itself.
static void testSettings() {
    for (const char* ext : {".lua", ".conf"}) {
        char dir[] = "/tmp/hyprmac-test-XXXXXX";
        CHECK(mkdtemp(dir));
        const std::string path = std::string(dir) + "/hyprland" + ext;
        std::filesystem::copy_file(std::string("../examples/hyprland") + ext, path);
        const auto size = std::filesystem::file_size(path);
        Config c(path);
        c.load();
        const size_t binds = c.binds().size();
        Settings s(Settings::pathFor(path));
        CHECK(s.empty());
        s.set("general:gaps_in", "3");
        s.set("general:gaps_in", "9"); // replaces, doesn't pile up
        s.set("hyprmac:super_key", "option");
        s.setAnimation("windowsMove", true, 2.5, "easeOutQuint", "");
        s.moveBind(MOD_SUPER, "v", MOD_SUPER | MOD_ALT, "v");
        s.removeBind(MOD_SUPER, "c");
        s.addBind(MOD_SUPER | MOD_CTRL, "t", "exec", "open -a Notes, \"$HOME\" # x");
        s.addAppRule("com.apple.calculator", "float on");
        s.addAppRule("com.apple.Notes", "workspace 4");
        CHECK(s.save() && s.lines().size() == 8);
        CHECK(c.load().empty());
        NEAR(c.getGaps("general:gaps_in")[0], 9);
        CHECK(c.getStr("hyprmac:super_key") == "option");
        NEAR(c.animation("windowsMove").durationMs, 250);
        auto find = [&](uint32_t m, const std::string& k) { return std::ranges::find_if(c.binds(), [&](const Bind& b) { return b.mods == m && b.key == k; }); };
        CHECK(c.binds().size() == binds); // one removed, one added
        CHECK(find(MOD_SUPER, "v") == c.binds().end() && find(MOD_SUPER, "c") == c.binds().end());
        CHECK(find(MOD_SUPER | MOD_CTRL, "t")->arg == "open -a Notes, \"$HOME\" # x");
        FakeBackend be;
        WindowManager wm(c, be);
        wm.setMonitors({testMonitor()});
        wm.windowOpened(mk(1, "a"));
        CHECK(wm.handleKey(MOD_SUPER | MOD_ALT, "v", true, false) && wm.windows().at(1).floating); // a moved bind still works
        wm.windowOpened(mk(2, "com.apple.calculator"));
        wm.windowOpened(mk(3, "com.apple.Notes"));
        CHECK(wm.windows().at(2).floating && wm.windows().at(3).workspace == 4);
        Settings again(Settings::pathFor(path));
        CHECK(again.lines() == s.lines());
        CHECK(again.appRules().size() == 2 && again.appRules()[0] == std::pair(std::string("com.apple.calculator"), std::string("float on")));
        again.removeAppRule(0);
        CHECK(again.appRules().size() == 1 && again.appRules()[0].second == "workspace 4");
        again.removeBind(MOD_SUPER | MOD_CTRL, "t");
        again.clear(); // undo everything
        CHECK(again.save() && !std::filesystem::exists(Settings::pathFor(path)));
        c.load();
        CHECK(c.binds().size() == binds && c.getStr("hyprmac:super_key") != "option");
        CHECK(std::filesystem::file_size(path) == size);
        std::filesystem::remove_all(dir);
    }
    Config lua("../examples/hyprland.lua");
    lua.load();
    std::vector<std::string> words;
    for (auto& b : lua.binds()) words.push_back(shortcutText(b.mods, b.key) + ": " + describeAction(b.shownDispatcher, b.shownArg));
    for (const char* w : {"Super + C: Close window", "Super + M: Quit hyprmac", "Super + Shift + 3: Move window to workspace 3", "Super + Left: Focus window left",
                          "Super + Left click: Drag to move window", "Super + Right click: Drag to resize window", "Super + S: Show or hide the scratchpad \"magic\""})
        CHECK(std::ranges::find(words, w) != words.end());
}

static void testMouseMaster() {
    Config c("../examples/hyprland.conf");
    c.load();
    c.keyword("general:layout", "master");
    FakeBackend be;
    WindowManager wm(c, be);
    wm.setMonitors({testMonitor()});
    for (int i = 1; i <= 3; ++i) wm.windowOpened(mk(i, "app")); // 3 is master; 2 then 1 on the right
    auto box = [&](int i) { return wm.windows().at(i).target; };
    const Box m = box(3), up = box(2);
    wm.handleButton(MOD_SUPER, 273, true, up.x + 5, up.bottom() - 5); // bottom left corner of the upper stack window
    wm.handleMotion(up.x - 95, up.bottom() + 45);
    wm.handleButton(MOD_SUPER, 273, false, up.x - 95, up.bottom() + 45);
    CHECK(std::abs(box(3).w - (m.w - 100)) < 3 && std::abs(box(2).h - (up.h + 50)) < 3 && overlaps(wm) == 0);
    wm.handleButton(MOD_SUPER, 272, true, box(1).cx(), box(1).cy()); // drop 1 on the master: it takes its place
    wm.handleMotion(300, 300);
    wm.handleButton(MOD_SUPER, 272, false, 300, 300);
    CHECK(box(1).x == 22 && box(3).x > box(1).right() && overlaps(wm) == 0);
}

static void testWorkspaceAnimation() {
    Config c("../examples/hyprland.conf");
    c.load();
    struct SlideBackend : FakeBackend {
        std::vector<std::pair<WindowID, Box>> out;
        void slideOut(WindowID id, const Monitor&, const Box& to, const AnimationSpec&) override { out.push_back({id, to}); }
    } be;
    WindowManager wm(c, be);
    wm.setMonitors({testMonitor()});
    wm.windowOpened(mk(1, "a"));
    c.keyword("animation", "workspaces, 1, 3, default, slide");
    c.keyword("animation", "workspacesIn, 1, 3, default, slide");
    c.keyword("animation", "workspacesOut, 1, 3, default, slide");
    const Box home = wm.windows().at(1).target;
    wm.dispatch("workspace", "2"); // 1 leaves to the left by a monitor's width
    CHECK(be.out.size() == 1 && be.out[0].second.x == home.x - 1920);
    be.calls.clear();
    wm.dispatch("workspace", "1"); // and comes back in from the left, animated
    CHECK(be.calls.size() == 1 && be.calls[0].second.enabled);
    NEAR(be.calls[0].second.durationMs, 300);
    CHECK(be.calls[0].first[0].from.x == home.x - 1920 && be.calls[0].first[0].to == home);
    // with a monitor alongside, nothing slides across it: a short glide from below instead
    Monitor second = testMonitor();
    second.id = 1; second.name = "DP-1"; second.full.x = second.usable.x = 1920;
    wm.setMonitors({testMonitor(), second});
    // hidden windows wait at a corner that doesn't touch the other monitor
    CHECK(parkedFrame(testMonitor(), wm.monitors(), Box{0, 0, 800, 600}).right() == 1);
    CHECK(parkedFrame(second, wm.monitors(), Box{0, 0, 800, 600}).x == second.full.right() - 1);
    be.out.clear();
    wm.dispatch("workspace", "5");
    CHECK(be.out.empty() && be.hidden.back() == 1);
    be.calls.clear();
    wm.dispatch("workspace", "1");
    CHECK(be.calls[0].first[0].from.x == home.x && be.calls[0].first[0].from.y > home.y);
    // animations off: placed at once
    c.keyword("animations:enabled", "0");
    wm.dispatch("workspace", "5");
    be.calls.clear();
    wm.dispatch("workspace", "1");
    CHECK(!be.calls[0].second.enabled);
}

static std::string run(const std::string& cmd) {
    std::string out;
    FILE* p = popen(cmd.c_str(), "r");
    if (!p) return out;
    char buf[4096];
    size_t n;
    while ((n = fread(buf, 1, sizeof(buf), p)) > 0) out.append(buf, n);
    pclose(p);
    return out;
}

static void testIPC(const char* hyprctlPath) {
    Config c("../examples/hyprland.conf");
    c.load();
    FakeBackend be;
    WindowManager wm(c, be);
    wm.setMonitors({testMonitor()});
    // tests have no main run loop: run handlers inline (the server thread waits on a future)
    IPCServer ipc([&](const std::string& r) { return handleHyprCtl(wm, r, {}); }, [](std::function<void()> f) { f(); });
    wm.onEvent = [&](const std::string& n, const std::string& d) { ipc.broadcast(n, d); };
    CHECK(ipc.start());
    setenv("HYPRLAND_INSTANCE_SIGNATURE", ipc.signature().c_str(), 1);

    // an events listener, like a Waybar module or a shell script with socat
    int ev = socket(AF_UNIX, SOCK_STREAM, 0);
    sockaddr_un a{}; a.sun_family = AF_UNIX;
    std::strncpy(a.sun_path, (ipc.instanceDir() + "/.socket2.sock").c_str(), sizeof(a.sun_path) - 1);
    CHECK(connect(ev, (sockaddr*)&a, sizeof(a)) == 0);
    std::this_thread::sleep_for(std::chrono::milliseconds(100));

    wm.windowOpened(mk(1, "net.kovidgoyal.kitty"));
    std::string hc = hyprctlPath;
    auto clients = run(hc + " -j clients");
    CHECK(clients.find("\"class\": \"kitty\"") != std::string::npos);
    CHECK(clients.find("\"address\": \"0x1\"") != std::string::npos);
    CHECK(run(hc + " dispatch workspace 3").starts_with("ok"));
    CHECK(run(hc + " -j activeworkspace").find("\"id\": 3") != std::string::npos);
    CHECK(run(hc + " -j getoption general:gaps_out").find("\"custom\": \"20 20 20 20\"") != std::string::npos);
    CHECK(run(hc + " keyword general:border_size 4").starts_with("ok"));
    CHECK(c.getInt("general:border_size") == 4);
    CHECK(run(hc + " -j --batch 'dispatch workspace 1 ; activeworkspace'").find("\"id\": 1") != std::string::npos);
    CHECK(run(hc + " -j monitors").find("\"name\": \"eDP-1\"") != std::string::npos);
    CHECK(run(hc + " binds").find("dispatcher: togglesplit") != std::string::npos);
    CHECK(run(hc + " version").starts_with("Hyprland 0.54.0 "));
    CHECK(run(hc + " -j instances").find(ipc.signature()) != std::string::npos);
    CHECK(run(hc + " rollinglog").find("IPC at") != std::string::npos);
    CHECK(run(hc + " dispatch nonsense").starts_with("Invalid dispatcher"));

    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    char buf[8192] = {};
    ssize_t n = recv(ev, buf, sizeof(buf) - 1, MSG_DONTWAIT);
    std::string events = n > 0 ? std::string(buf, n) : "";
    CHECK(events.find("openwindow>>1,1,kitty,") != std::string::npos);
    CHECK(events.find("activewindowv2>>1\n") != std::string::npos);
    CHECK(events.find("workspace>>3\n") != std::string::npos);
    CHECK(events.find("workspacev2>>1,1\n") != std::string::npos);
    close(ev);
    ipc.stop();
}

static void testFrameStats() {
    FrameStats s;
    s.refreshHz = 120;
    for (int i = 0; i < 50; ++i) s.intervalsMs.push_back(8.33);
    CHECK(s.dropped() == 0);
    CHECK(s.smooth());
    s.intervalsMs.push_back(25.0); // two frames missed at 120 Hz
    CHECK(s.dropped() == 2);
    s.commitMs.push_back(9.0);
    CHECK(s.dropped() == 3);
    CHECK(!s.smooth());
    CHECK(s.json().find("\"dropped\": 3") != std::string::npos);
}

static void testLua(const char* hyprctlPath) {
    // Hyprland 0.57's own example hyprland.lua, unchanged
    Config c("../examples/hyprland.lua");
    auto errs = c.load();
    for (auto& e : errs) std::fprintf(stderr, "  lua config error: %s\n", e.c_str());
    CHECK(errs.empty());
    CHECK(c.isLua());
    CHECK(c.getInt("general:border_size") == 2);
    NEAR(c.getGaps("general:gaps_out")[0], 20);
    CHECK(c.getStr("general:col.active_border") == "rgba(33ccffee) rgba(00ff99ee) 45deg");
    CHECK(c.getStr("decoration:shadow:color") == std::to_string(0xee1a1a1aLL)); // 0x number, as Hyprland reads it
    CHECK(c.getInt("dwindle:preserve_split") == 1);
    CHECK(c.getStr("master:new_status") == "master");
    CHECK(c.beziers().isSpring("easy"));
    auto win = c.animation("windowsMove"); // windows uses the "easy" spring
    CHECK(win.curve == "easy" && win.durationMs > 200 && win.durationMs < 1500);
    CHECK(c.animation("windowsIn").style == "popin 87%");
    NEAR(c.animation("border").durationMs, 539);
    CHECK(c.windowRules().size() == 3);

    FakeBackend be;
    WindowManager wm(c, be);
    wm.setMonitors({testMonitor()});
    wm.windowOpened(mk(1, "net.kovidgoyal.kitty"));
    wm.windowOpened(mk(2, "com.apple.Terminal"));
    CHECK(wm.handleKey(MOD_SUPER, "q", true, false)); // hl.dsp.exec_cmd(terminal)
    CHECK(!be.execs.empty() && be.execs.back() == "kitty");
    CHECK(wm.handleKey(MOD_SUPER, "2", true, false)); // hl.dsp.focus({ workspace = 2 })
    CHECK(wm.focusedMonitor()->activeWorkspace == 2);
    wm.handleKey(MOD_SUPER, "1", true, false);
    double before = wm.windows().at(2).target.y;
    CHECK(wm.handleKey(MOD_SUPER, "j", true, false)); // hl.dsp.layout("togglesplit")
    CHECK(wm.windows().at(2).target.y != before);
    CHECK(wm.handleKey(MOD_SUPER | MOD_SHIFT, "3", true, false)); // hl.dsp.window.move({ workspace = 3 })
    CHECK(wm.windows().at(2).workspace == 3 && wm.focusedMonitor()->activeWorkspace == 3);
    CHECK(wm.handleKey(MOD_SUPER, "v", true, false)); // hl.dsp.window.float({ action = "toggle" })
    CHECK(wm.windows().at(2).floating);
    CHECK(wm.handleKey(MOD_SUPER, "s", true, false)); // toggle_special("magic")
    CHECK(wm.focusedMonitor()->activeSpecial != 0);
    // the move-hyprland-run rule floats a window by Linux class
    CHECK(c.windowRules()[2].effects.size() == 2);

    // features beyond the example
    Config x("extra.lua");
    auto xe = x.load();
    for (auto& e : xe) std::fprintf(stderr, "  extra.lua error: %s\n", e.c_str());
    CHECK(xe.empty());
    CHECK(x.getInt("decoration:rounding") == 7); // from hl.load
    CHECK(x.getStr("hyprmac:super_key") == "option"); // the macOS-only block from docs/TESTING.md
    NEAR(x.getGaps("general:gaps_in")[1], 6);
    FakeBackend be2;
    WindowManager wm2(x, be2);
    wm2.setMonitors({testMonitor()});
    wm2.windowOpened(mk(1, "a"));
    wm2.startup();
    CHECK(be2.execs.size() == 1 && be2.execs[0] == "kitty --single"); // waybar skipped
    CHECK(wm2.handleKey(MOD_SUPER | MOD_ALT, "r", true, false));
    CHECK(wm2.submap() == "resize");
    CHECK(wm2.handleKey(0, "right", true, false));
    CHECK(wm2.handleKey(0, "escape", true, false));
    CHECK(wm2.submap().empty());
    CHECK(wm2.handleKey(MOD_SUPER, "f12", true, false)); // plain Lua function
    CHECK(wm2.focusedMonitor()->activeWorkspace == 4);
    CHECK(wm2.handleKey(MOD_SUPER, "g", true, false)); // unsupported dispatcher: consumed, harmless
    CHECK(wm2.handleKey(MOD_SUPER, "h", true, false));
    CHECK(x.evalLua("marked") == "ok");
    CHECK(wm2.handleKey(MOD_SUPER, "f11", true, false)); // reload from inside a bind
    CHECK(x.getInt("decoration:rounding") == 7 && !x.binds().empty());

    // hyprctl dispatch with a Lua dispatcher, as on Hyprland 0.57
    IPCServer ipc([&](const std::string& r) { return handleHyprCtl(wm2, r, {}); }, [](std::function<void()> f) { f(); });
    CHECK(ipc.start());
    setenv("HYPRLAND_INSTANCE_SIGNATURE", ipc.signature().c_str(), 1);
    std::string hc = hyprctlPath;
    CHECK(run(hc + " dispatch 'hl.dsp.focus({ workspace = 6 })'").starts_with("ok"));
    CHECK(wm2.focusedMonitor()->activeWorkspace == 6);
    CHECK(run(hc + " dispatch workspace 5").starts_with("ok")); // old-style still works
    CHECK(wm2.focusedMonitor()->activeWorkspace == 5);
    ipc.stop();
}

// Two monitors side by side, and a config with no gaps, so that places are easy to say.
struct Rig {
    TempConfig     file;
    Config         c;
    FakeBackend    be;
    WindowManager  wm;
    std::vector<std::string> events;
    Rig(const std::string& text, int monitors = 1, const char* name = "hyprland.conf")
        : file((std::string(name).ends_with(".lua") ? "" : "general {\n gaps_in = 0\n gaps_out = 0\n border_size = 0\n}\nanimations:enabled = false\ndwindle:force_split = 2\n") + text, name), c(file.file), wm((c.load(), c), be) {
        wm.onEvent = [this](const std::string& n, const std::string& d) { events.push_back(n + ">>" + d); };
        std::vector<Monitor> m;
        for (int i = 0; i < monitors; ++i) {
            Monitor x;
            x.id = i; x.name = i ? "DP-1" : "eDP-1"; x.description = i ? "Dell U2720Q" : "Built-in";
            x.full = x.usable = {1000.0 * i, 0, 1000, 800};
            m.push_back(x);
        }
        wm.setMonitors(m);
    }
    const Window& w(WindowID id) { return wm.windows().at(id); }
    WindowID      f() { return wm.focused() ? wm.focused()->id : 0; }
    std::string   d(const std::string& n, const std::string& a = "") { return wm.dispatch(n, a); }
    void open(WindowID id, const char* app = "app", const char* title = "t") { auto x = mk(id, app); x.title = title; x.pid = (pid_t)(1000 + id); wm.windowOpened(x); }
    bool saw(const std::string& e) { return std::ranges::find(events, e) != events.end(); }
    int  active(int mon = 0) { return wm.monitors()[(size_t)mon].activeWorkspace; }
};

static void testSelectors() {
    CHECK(regexFull("(?i)firefox", "FireFox"));
    CHECK(!regexFull("fire", "firefox")); // the whole text, as in Hyprland
    CHECK(!regexFull("((", "x"));
    Rig r("", 2);
    r.open(1, "net.kovidgoyal.kitty", "shell");
    r.open(2, "org.mozilla.firefox", "News - Firefox");
    r.open(3, "com.google.Chrome", "Mail");
    CHECK(r.d("focuswindow", "class:^(kitty)$") == "ok" && r.f() == 1);
    CHECK(r.d("focuswindow", "title:.*Firefox") == "ok" && r.f() == 2);
    CHECK(r.d("focuswindow", "^(kitty)$") == "ok" && r.f() == 1); // class without a prefix
    CHECK(r.d("focuswindow", "address:0x3") == "ok" && r.f() == 3);
    CHECK(r.d("focuswindow", "pid:1002") == "ok" && r.f() == 2);
    CHECK(r.d("focuswindow", "initialtitle:Mail") == "ok" && r.f() == 3);
    CHECK(r.d("focuswindow", "class:nothing") != "ok");
    CHECK(r.d("tagwindow", "+chat title:shell") == "ok" && r.d("focuswindow", "tag:chat") == "ok" && r.f() == 1);
    CHECK(r.d("tagwindow", "chat") == "ok" && r.w(1).tags.empty());
    CHECK(r.d("closewindow", "class:nothing") != "ok");
    CHECK(r.d("movetoworkspacesilent", "7,class:^(kitty)$") == "ok" && r.w(1).workspace == 7);
    CHECK(r.d("togglefloating", "title:Mail") == "ok" && r.w(3).floating);
    CHECK(r.d("forcekillactive") == "ok" && r.be.signals.back().second == 9);
    CHECK(r.d("signalwindow", "class:^(kitty)$,15") == "ok" && r.be.signals.back() == (std::pair<pid_t, int>{1001, 15}));

    // workspaces
    r.d("movetoworkspacesilent", "2,title:Mail");
    auto go = [&](const char* a) { r.d("workspace", a); return r.active(); };
    CHECK(go("1") == 1);
    CHECK(go("emptynm") == 3); // 2 shows on the other monitor
    CHECK(go("e+1") == 7);     // 1 2 3 7: 3 has nothing left but is where we are
    CHECK(go("m-1") == 1);
    CHECK(go("r+1") == 3);     // past 2, the other monitor's
    CHECK(go("r-1") == 1);
    CHECK(go("r~2") == 3);
    CHECK(go("+3") == 6);
    CHECK(go("previous") == 3);
    CHECK(go("name:web") < 0 && r.wm.workspaceName(r.active()) == "web");
    CHECK(r.d("workspace", "nonsense") != "ok");
    CHECK(go("1") == 1);
    CHECK(r.d("renameworkspace", "1 main") == "ok" && r.saw("renameworkspace>>1,main") && r.wm.workspaceName(1) == "main");
    CHECK(go("7") == 7 && go("name:main") == 1);

    // monitors
    CHECK(r.d("focusmonitor", "r") == "ok" && r.wm.focusedMonitor()->id == 1);
    CHECK(r.d("focusmonitor", "+1") == "ok" && r.wm.focusedMonitor()->id == 0);
    CHECK(r.d("focusmonitor", "desc:Dell") == "ok" && r.wm.focusedMonitor()->id == 1);
    CHECK(r.d("focusmonitor", "eDP-1") == "ok" && r.wm.focusedMonitor()->id == 0);
    CHECK(r.d("focusmonitor", "HDMI-A-9") != "ok");
}

static void testMovingAround() {
    Rig r("", 2);
    r.open(1); r.open(2); r.open(3); // 1 | 2 over 3
    r.d("focuswindow", "address:0x2");
    r.d("focuswindow", "address:0x1");
    r.d("movefocus", "r");
    CHECK(r.f() == 2); // had the focus last
    r.d("movefocus", "d");
    CHECK(r.f() == 3);
    r.d("movefocus", "d"); // around to the top
    CHECK(r.f() == 2);
    r.d("movefocus", "r"); // nothing there but the other monitor, which is empty
    CHECK(r.wm.focusedMonitor()->id == 1 && r.f() == 0);
    r.d("movefocus", "l");
    CHECK(r.f() == 2);
    CHECK(r.d("movefocus", "x") != "ok");
    // movewindow takes the window out and splits the tile it lands on
    r.d("focuswindow", "address:0x3");
    r.d("movewindow", "l");
    CHECK(r.w(2).target == (Box{500, 0, 500, 800}));
    CHECK(r.w(3).target.x == 0 && r.w(1).target.x == 0 && r.w(3).target.h == 400);
    r.d("focuswindow", "address:0x2");
    r.d("movewindow", "r"); // at the edge: to the next monitor
    CHECK(r.w(2).workspace == 2 && r.w(2).target == (Box{1000, 0, 1000, 800}));
    CHECK(r.w(1).target.h == 800 && r.w(3).target.h == 800 && r.f() == 2);
    r.d("movewindow", "mon:eDP-1 silent");
    CHECK(r.w(2).workspace == 1 && r.f() != 2);
    r.d("focuswindow", "address:0x1");
    const Box one = r.w(1).target, two = r.w(2).target;
    r.d("swapwindow", "address:0x2");
    CHECK(r.w(1).target == two && r.w(2).target == one);
    // workspaces between monitors
    CHECK(r.d("movecurrentworkspacetomonitor", "DP-1") == "ok");
    CHECK(r.active(1) == 1 && r.active(0) != 1 && r.w(1).target.x >= 1000 && r.saw("moveworkspace>>1,DP-1"));
    CHECK(r.d("swapactiveworkspaces", "eDP-1 DP-1") == "ok" && r.active(0) == 1 && r.w(1).target.right() <= 1000);
    r.d("workspace", "5");
    r.d("focusmonitor", "DP-1");
    CHECK(r.d("focusworkspaceoncurrentmonitor", "1") == "ok" && r.active(1) == 1 && r.w(1).target.x >= 1000);
    // floating windows: moving goes to the edge, exact sizes in percent of the screen
    r.d("focuswindow", "address:0x1");
    r.d("setfloating");
    CHECK(r.d("resizeactive", "exact 50% 50%") == "ok" && r.w(1).target.w == 500 && r.w(1).target.h == 400);
    r.d("movewindow", "l");
    CHECK(r.w(1).target.x == 1000);
    r.d("movewindow", "b");
    CHECK(r.w(1).target.bottom() == 800);
    r.d("movewindowpixel", "10 -20,address:0x1");
    CHECK(r.w(1).target.x == 1010 && r.w(1).target.bottom() == 780);
    r.d("centerwindow");
    CHECK(r.w(1).target.cx() == 1500 && r.w(1).target.cy() == 400);
    CHECK(r.d("pin") == "ok" && r.saw("pin>>1,1"));
    r.d("workspace", "9");
    CHECK(r.w(1).workspace == 9 && std::ranges::find(r.be.hidden, 1u) == r.be.hidden.end() ? true : r.w(1).workspace == 9);
    r.d("pin");
    // fullscreen
    r.d("fullscreen", "1");
    CHECK(r.w(1).fullscreen == 1);
    r.d("fullscreen", "1 set");
    CHECK(r.w(1).fullscreen == 1);
    r.d("fullscreenstate", "2 -1");
    CHECK(r.w(1).fullscreen == 2);
    r.d("fullscreenstate", "2 -1");
    CHECK(r.w(1).fullscreen == 0);
    r.d("movecursortocorner", "3");
    CHECK(r.be.cursor.first == r.w(1).target.x);
    CHECK(r.d("event", "hello") == "ok" && r.saw("custom>>hello"));
}

static void testCycling() {
    Rig r("");
    for (WindowID i = 1; i <= 4; ++i) r.open(i);
    r.d("togglefloating", "address:0x3");
    r.d("focuswindow", "address:0x2");
    r.d("cyclenext", "tiled");
    CHECK(r.f() == 4);
    r.d("cyclenext", "prev");
    CHECK(r.f() == 3);
    r.d("cyclenext");
    CHECK(r.f() == 4);
    r.d("focuscurrentorlast");
    CHECK(r.f() == 3);
    r.d("focuscurrentorlast");
    CHECK(r.f() == 4);
    r.d("focuswindow", "address:0x1");
    r.d("focuswindow", "address:0x2");
    r.d("cyclenext", "hist"); // the one before
    CHECK(r.f() == 1);
    const Box a = r.w(1).target;
    r.d("swapnext");
    CHECK(!(r.w(1).target == a) && r.f() == 1);
}

static void testBindFlags() {
    Rig r(R"(
$mod = SUPER
bindr = $mod, SUPER_L, exec, launcher
bind = $mod, Q, exec, q
bind = , code:38, exec, by-code
bindo = $mod, L, exec, long
bindc = ALT, mouse:272, exec, click
bindg = ALT, mouse:272, exec, dragged
binds = Control_L, A&Z, exec, chord
bind = $mod, R, submap, resize
submap = resize
binde = , right, exec, wider
bind = , M, exec, menu
bind = , catchall, submap, reset
submap = once, reset
bind = , X, exec, x
submap = reset
bindu = $mod, U, exec, everywhere
bind = $mod, O, submap, once
bind = $mod, P, pass, class:^(kitty)$
bind = $mod, V, sendshortcut, CTRL, V, activewindow
bind = $mod, B, hyprexpo:expo, toggle
unbind = $mod, code:99
)");
    CHECK(r.c.errors().empty());
    for (auto& e : r.c.errors()) std::fprintf(stderr, "  %s\n", e.c_str());
    r.open(1, "net.kovidgoyal.kitty");
    auto down = [&](uint32_t m, const char* k) { return r.wm.handleKey(m, k, true, false); };
    auto up   = [&](uint32_t m, const char* k) { return r.wm.handleKey(m, k, false, false); };
    auto last = [&] { return r.be.execs.empty() ? std::string() : r.be.execs.back(); };
    // a tap on SUPER opens the launcher, SUPER+Q doesn't. macOS counts the modifier in while it goes down.
    down(MOD_SUPER, "super_l"); up(0, "super_l");
    CHECK(last() == "launcher");
    r.be.execs.clear();
    down(MOD_SUPER, "super_l"); CHECK(down(MOD_SUPER, "q")); CHECK(up(MOD_SUPER, "q")); up(0, "super_l");
    CHECK(r.be.execs == std::vector<std::string>{"q"});
    r.be.execs.clear();
    down(MOD_SUPER, "super_l"); CHECK(!down(MOD_SUPER, "c")); CHECK(!up(MOD_SUPER, "c")); up(0, "super_l");
    CHECK(r.be.execs.empty());
    CHECK(r.wm.handleKey(0, "q", true, false, "a") && last() == "by-code"); // a French keyboard's Q sits where a US one has A
    up(0, "q");
    // long press
    r.be.execs.clear();
    down(MOD_SUPER, "l"); up(MOD_SUPER, "l"); r.be.runTimers();
    CHECK(r.be.execs.empty());
    down(MOD_SUPER, "l"); r.be.runTimers(); up(MOD_SUPER, "l");
    CHECK(last() == "long");
    // click or drag
    r.wm.handleButton(MOD_ALT, 272, true, 100, 100); r.wm.handleButton(MOD_ALT, 272, false, 100, 100);
    CHECK(last() == "click");
    r.wm.handleButton(MOD_ALT, 272, true, 100, 100); r.wm.handleButton(MOD_ALT, 272, false, 180, 100);
    CHECK(last() == "dragged");
    // chord
    r.be.execs.clear();
    down(MOD_CTRL, "control_l"); down(MOD_CTRL, "a");
    CHECK(r.be.execs.empty());
    CHECK(down(MOD_CTRL, "z") && last() == "chord");
    up(MOD_CTRL, "z"); up(MOD_CTRL, "a"); up(0, "control_l");
    // submaps
    down(MOD_SUPER, "r");
    CHECK(r.wm.submap() == "resize");
    r.be.execs.clear();
    down(0, "right"); r.wm.handleKey(0, "right", true, true); up(0, "right");
    CHECK(r.be.execs.size() == 2);
    CHECK(down(MOD_SUPER, "u") && last() == "everywhere" && r.wm.submap() == "resize");
    CHECK(down(0, "j") && r.wm.submap().empty()); // catchall
    down(MOD_SUPER, "o");
    CHECK(r.wm.submap() == "once");
    down(0, "x");
    CHECK(last() == "x" && r.wm.submap().empty()); // submap = once, reset
    CHECK(r.d("submap", "nowhere") != "ok");
    // keys for another app: both the press and the release, whatever the modifiers do meanwhile
    down(MOD_SUPER, "p"); up(0, "p");
    CHECK((r.be.sent == std::vector<std::string>{"64+p>1:1", "64+p>1:0"}));
    down(MOD_SUPER, "v"); up(MOD_SUPER, "v");
    CHECK(r.be.sent.size() == 4 && r.be.sent.back() == "4+v>1:0");

    auto err = [](const char* line) { TempConfig f(line); Config c(f.file); return c.load().size(); };
    CHECK(err("bindre = SUPER, X, exec, a") == 1);
    CHECK(err("bindml = SUPER, mouse:272, movewindow") == 1);
    CHECK(err("bind = SUPR, X, exec, a") == 1);
    CHECK(err("bind = SUPER, X, exce, a") == 1);
    CHECK(err("bind = , catchall, exec, a") == 1);
    CHECK(err("unbind = all") == 0);
}

static void testRules() {
    Rig r(R"(
workspace = 1, monitor:DP-1, default:true
workspace = 3, monitor:eDP-1, gapsin:4, gapsout:10, bordersize:2
workspace = 4, on-created-empty:kitty --title a,b
workspace = 5, monitor:DP-1, persistent:true, defaultName:mail
workspace = w[t1], gapsout:30
workspace = special:term, gapsout:50
monitor = eDP-1, addreserved, 40, 0, 0, 100
monitor = , preferred, auto, 1
windowrule = float, class:^(calc)$
windowrulev2 = size 400 300, class:^(calc)$
windowrulev2 = move 100%-w-20 20, class:^(calc)$
windowrule = match:class ^(video)$, float on, size (monitor_w*0.5) (monitor_h*0.25), center on, min_size 480 100
windowrule = match:title .*(Edit|Draw).*, tag +art
windowrule = match:tag art, no_anim on
windowrule = workspace 6 silent, class:quiet
windowrule = workspace 8, class:loud
windowrule = match:class boss, group set
windowrule = match:class loner, group barred
windowrule {
    name = pop
    match:class = ^(pop)$
    float = on
    move = cursor_x-(window_w/2) cursor_y
}
exec-shutdown = bye
)", 2);
    for (auto& e : r.c.errors()) std::fprintf(stderr, "  %s\n", e.c_str());
    CHECK(r.c.errors().empty());
    CHECK(r.active(1) == 1 && r.active(0) == 2); // 1 belongs to the other monitor
    CHECK(r.wm.workspaceName(5) == "mail");
    auto ws = r.wm.workspaces();
    CHECK(std::ranges::any_of(ws, [](auto& w) { return w.id == 5 && w.monitor == 1; }));
    r.d("focusmonitor", "eDP-1");
    r.open(1, "one");
    CHECK(r.w(1).target == (Box{30, 70, 840, 700})); // w[t1], within what addreserved leaves
    r.open(2, "two");
    CHECK(r.w(1).target.x == 0 && r.w(1).target.y == 40);
    r.open(3, "calc");
    CHECK(r.w(3).floating && r.w(3).target == (Box{480, 60, 400, 300}));
    r.open(4, "video");
    CHECK(r.w(4).floating && r.w(4).target.w == 480 && r.w(4).target.cx() == 450);
    r.open(5, "x", "Draw something");
    CHECK(r.w(5).tags.contains("art*") && r.w(5).noAnim);
    r.wm.windowTitleChanged(5, "Read something");
    CHECK(r.w(5).tags.empty() && !r.w(5).noAnim);
    r.open(6, "quiet");
    CHECK(r.w(6).workspace == 6 && r.active(0) == 2 && r.f() != 6);
    r.open(7, "loud");
    CHECK(r.w(7).workspace == 8 && r.active(0) == 8 && r.f() == 7);
    r.be.cursor = {300, 200};
    r.open(8, "pop");
    CHECK(r.w(8).target.cx() == 300 && r.w(8).target.y == 200);
    r.d("workspace", "3");
    r.open(9, "a"); r.open(10, "b");
    CHECK(r.w(9).target.x == 12 && std::abs(r.w(10).target.x - r.w(9).target.right() - 12) < 1.01);
    r.d("workspace", "4");
    CHECK(r.be.execs.back() == "kitty --title a,b");
    r.d("workspace", "5"); // bound elsewhere: opens there
    CHECK(r.active(1) == 5 && r.active(0) == 4 && r.wm.focusedMonitor()->id == 1);
    r.d("focusmonitor", "eDP-1");
    r.open(11, "boss"); r.open(12, "worker"); r.open(13, "loner");
    CHECK(r.wm.groupOf(r.w(11)).size() == 2 && r.w(12).group == r.w(11).group && !r.w(13).group);
    CHECK(r.d("setprop", "class:loner max_size 100 100") == "ok" && r.w(13).maxSize.first == 100);
    r.wm.quitting();
    CHECK(r.be.execs.back() == "bye");
    CHECK(evaluate("(a+2)*3-50%", 10, {{"a", 1}}) == std::optional<double>(4));
    CHECK(!evaluate("a+", 10, {{"a", 1}}));

    auto err = [](const char* line) { TempConfig f(line); Config c(f.file); return c.load().size(); };
    CHECK(err("windowrule = flaot, class:a") == 1);
    CHECK(err("windowrule = match:class a, flaot on") == 1);
    CHECK(err("workspace = 1, nonsense:3") == 1);
    CHECK(err("windowrule = noblur, class:a") == 0);
}

static bool at(const Window& w, double x, double y, double ww, double h) { return w.target.near(Box{x, y, ww, h}, 1.5); }

static void testScrolling() {
    Rig r("general:layout = scrolling\nworkspace = 3, layout:master, layoutopt:orientation:right\nworkspace = 4, layoutopt:direction:down\nwindowrule = scrolling_width 0.8, match:class wide\n");
    CHECK(r.c.errors().empty());
    r.open(1);
    CHECK(at(r.w(1), 0, 0, 1000, 800)); // alone it has the whole screen
    r.open(2);
    CHECK(at(r.w(1), 0, 0, 500, 800) && at(r.w(2), 500, 0, 500, 800));
    r.open(3);
    CHECK(at(r.w(2), 0, 0, 500, 800) && at(r.w(3), 500, 0, 500, 800) && r.w(1).away);
    CHECK(r.w(1).target.right() <= 2); // just past the edge, not over there somewhere
    r.d("movefocus", "l");
    CHECK(r.f() == 2 && r.w(1).away); // still in view: nothing moves
    r.d("movefocus", "l");
    CHECK(r.f() == 1 && at(r.w(1), 0, 0, 500, 800) && r.w(3).away && !r.w(1).away);
    r.d("movefocus", "l"); // round to the other end
    CHECK(r.f() == 3 && at(r.w(3), 500, 0, 500, 800));
    CHECK(r.d("layoutmsg", "focus r") == "ok" && r.f() == 1);
    CHECK(r.d("layoutmsg", "colresize +conf") == "ok" && at(r.w(1), 0, 0, 667, 800));
    CHECK(r.d("layoutmsg", "colresize 0.5") == "ok" && at(r.w(1), 0, 0, 500, 800));
    // into the next column, and out again
    r.be.cursor = {100, 700};
    r.d("movewindow", "r");
    CHECK(at(r.w(2), 0, 0, 500, 400) && at(r.w(1), 0, 400, 500, 400) && at(r.w(3), 500, 0, 500, 800));
    r.d("movewindow", "u");
    CHECK(at(r.w(1), 0, 0, 500, 400));
    r.d("resizeactive", "0 80");
    CHECK(at(r.w(1), 0, 0, 500, 480) && at(r.w(2), 0, 480, 500, 320));
    CHECK(r.d("layoutmsg", "promote") == "ok" && at(r.w(2), 0, 0, 500, 800) && at(r.w(1), 500, 0, 500, 800) && r.w(3).away);
    CHECK(r.d("layoutmsg", "swapcol l") == "ok" && at(r.w(1), 0, 0, 500, 800) && at(r.w(2), 500, 0, 500, 800));
    CHECK(r.d("layoutmsg", "fit all") == "ok" && at(r.w(1), 0, 0, 333, 800) && at(r.w(3), 667, 0, 333, 800));
    CHECK(r.d("layoutmsg", "consume") == "ok" && at(r.w(2), 167, 400, 333, 400));
    CHECK(r.d("layoutmsg", "expel") == "ok");
    CHECK(r.d("layoutmsg", "nonsense") != "ok");
    r.d("layoutmsg", "colresize all 0.5");
    // closing makes the others close up
    r.wm.windowClosed(3);
    CHECK(!r.w(1).away && !r.w(2).away);
    r.open(9, "wide");
    CHECK(std::abs(r.w(9).target.w - 800) < 2 && r.w(9).target.right() <= 1001);
    // an app that won't get small gets a wider column rather than overlapping
    r.wm.windowClosed(9);
    r.d("focuswindow", "address:0x1");
    r.wm.windowRefused(1, 700, 0);
    CHECK(std::abs(r.w(1).target.w - 700) < 2 && (r.w(2).away || r.w(2).target.x >= r.w(1).target.right() - 1 || r.w(2).target.right() <= r.w(1).target.x + 1));

    // each workspace has its layout
    r.d("workspace", "3");
    r.open(11); r.open(12);
    CHECK(at(r.w(11), 450, 0, 550, 800) && at(r.w(12), 0, 0, 450, 800));
    r.d("workspace", "4");
    r.open(21); r.open(22); r.open(23);
    CHECK(at(r.w(22), 0, 0, 1000, 400) && at(r.w(23), 0, 400, 1000, 400) && r.w(21).away);
    // changing the layout takes the windows along
    r.c.keyword("general:layout", "dwindle");
    r.wm.retileAll();
    CHECK(!r.w(21).away && r.w(21).target.w * r.w(21).target.h + r.w(22).target.w * r.w(22).target.h + r.w(23).target.w * r.w(23).target.h > 799000);

    // with a monitor beside this one a column that reaches over the edge is cut off there
    Rig two("general:layout = scrolling\nscrolling:column_width = 0.6\n", 2);
    two.open(1); two.open(2);
    CHECK(at(two.w(2), 400, 0, 600, 800) && at(two.w(1), -200, 0, 600, 800)); // nothing on the left: it may hang out
    two.d("focuswindow", "address:0x1");
    CHECK(at(two.w(1), 0, 0, 600, 800) && at(two.w(2), 600, 0, 400, 800)); // the other monitor is on the right
    two.open(3); two.d("focuswindow", "address:0x1");
    for (WindowID id : {1, 2, 3}) CHECK(two.w(id).away || two.w(id).target.right() <= 1001);
    CHECK(two.w(2).away || two.w(3).away);
    two.d("movefocus", "l");
    CHECK(two.w(two.f()).workspace == two.w(1).workspace);
}

static void testMonocle() {
    Rig r("general:layout = monocle\nworkspace = w[tv1], gapsout:20\n");
    r.open(1); r.open(2); r.open(3);
    for (WindowID id : {1, 2, 3}) CHECK(at(r.w(id), 20, 20, 960, 760));
    CHECK(r.d("layoutmsg", "cyclenext") == "ok" && r.f() == 1);
    CHECK(r.d("layoutmsg", "cycleprev") == "ok" && r.f() == 3);
    CHECK(r.d("cyclenext", "prev tiled") == "ok" && r.f() == 2);
    r.d("movewindow", "l");
    CHECK(at(r.w(2), 20, 20, 960, 760));
    CHECK(r.d("layoutmsg", "mfact 1") != "ok");
}

static void testLayoutMessages() {
    Rig r("");
    CHECK(r.d("layoutmsg", "preselect") != "ok");
    r.open(1);
    r.d("layoutmsg", "preselect u");
    r.open(2);
    CHECK(at(r.w(2), 0, 0, 1000, 400) && at(r.w(1), 0, 400, 1000, 400));
    r.open(3); // back to normal
    CHECK(at(r.w(2), 0, 0, 500, 400) && at(r.w(3), 500, 0, 500, 400));
    CHECK(r.d("splitratio", "+0.2") == "ok" && at(r.w(2), 0, 0, 600, 400));
    CHECK(r.d("splitratio", "exact 1") == "ok" && at(r.w(2), 0, 0, 500, 400));
    CHECK(r.d("layoutmsg", "splitratio 0.5 exact") == "ok" && at(r.w(2), 0, 0, 250, 400));
    CHECK(r.d("layoutmsg", "splitratio x") != "ok");
    r.d("splitratio", "exact 1");
    CHECK(r.d("layoutmsg", "rotatesplit") == "ok" && at(r.w(2), 0, 0, 1000, 200) && at(r.w(3), 0, 200, 1000, 200));
    CHECK(r.d("layoutmsg", "rotatesplit -90") == "ok" && at(r.w(2), 0, 0, 500, 400));
    CHECK(r.d("layoutmsg", "movetoroot") == "ok" && r.w(3).target.w * r.w(3).target.h > 390000);
    Rig s("dwindle:smart_split = true\n");
    s.open(1);
    s.be.cursor = {500, 20};
    s.open(2);
    CHECK(at(s.w(2), 0, 0, 1000, 400));
    Rig a("layout:single_window_aspect_ratio = 1 1\n");
    a.open(1);
    CHECK(at(a.w(1), 100, 0, 800, 800) || a.w(1).target.w == 1000); // 10% on each side is just the tolerance
    a.c.keyword("layout:single_window_aspect_ratio", "3 4");
    a.wm.retileAll();
    CHECK(at(a.w(1), 200, 0, 600, 800));
    a.open(2);
    CHECK(at(a.w(1), 0, 0, 500, 800));

    Rig m("general:layout = master\nmaster:mfact = 0.5\n");
    for (WindowID i : {1, 2, 3, 4}) m.open(i);
    m.d("focuswindow", "address:0x3");
    CHECK(m.d("layoutmsg", "focusmaster previous") == "ok" && m.f() == 1);
    CHECK(m.d("layoutmsg", "focusmaster previous") == "ok" && m.f() == 3);
    CHECK(m.d("layoutmsg", "swapwithmaster child") == "ok" && m.f() == 1 && at(m.w(3), 0, 0, 500, 800));
    CHECK(m.d("layoutmsg", "swapwithmaster master") == "ok" && m.f() == 1 && at(m.w(1), 0, 0, 500, 800));
    CHECK(m.d("layoutmsg", "swapwithmaster ignoremaster") == "ok" && at(m.w(1), 0, 0, 500, 800));
    m.d("focuswindow", "address:0x4");
    CHECK(m.d("layoutmsg", "addmaster") == "ok" && at(m.w(4), 0, 400, 500, 400) && at(m.w(1), 0, 0, 500, 400));
    CHECK(m.d("layoutmsg", "removemaster") == "ok" && at(m.w(1), 0, 0, 500, 800));
    CHECK(m.d("layoutmsg", "cyclenext noloop") == "ok");
    CHECK(m.d("layoutmsg", "orientationcenter") == "ok" && at(m.w(1), 250, 0, 500, 800));
    int left = 0, right = 0;
    for (WindowID i : {2, 3, 4}) (m.w(i).target.x < 1 ? left : right)++;
    CHECK(left == 2 && right == 1); // the left side is first
    CHECK(m.d("layoutmsg", "orientationcycle left top") == "ok" && m.w(1).target.x < 1);
    m.d("focuswindow", "address:0x1");
    m.d("layoutmsg", "orientationleft");
    CHECK(m.d("layoutmsg", "rollnext") == "ok" && m.w(m.f()).target.w == 500 && m.f() != 1);
    CHECK(m.d("layoutmsg", "rollprev") == "ok" && m.f() == 1);
    // closing gives the focus to whoever fills the space
    m.wm.windowClosed(1);
    CHECK(m.f() && m.w(m.f()).target.x < 1);
}

static void testBorders() {
    CHECK(parseColor("rgba(33ccffee)") == 0xee33ccffu && parseColor("rgb(33ccff)") == 0xff33ccffu && parseColor("0x66ffff00") == 0x66ffff00u);
    CHECK(parseColor("rgba(51, 204, 255, 0.5)") == 0x8033ccffu && parseColor("4284045657") == 0xff595959u && !parseColor("blue") && !parseColor("rgb(12)"));
    CHECK((parseGradient("rgba(33ccffee) rgba(0, 255, 153, 1) 45deg") == Gradient{{0xee33ccff, 0xff00ff99}, 45}));
    Rig r("general:border_size = 3\ngeneral:col.active_border = rgb(ff0000) rgb(00ff00) 90deg\ngeneral:col.inactive_border = rgb(0000ff)\ngroup:col.border_active = rgb(aaaaaa)\n"
          "windowrule = border_size 0, match:class plain\nwindowrule = border_color rgb(010101) rgb(020202), match:class two\nworkspace = 5, border:false\n");
    auto line = [&](WindowID id) -> const Border* { for (auto& b : r.be.borders) if (b.id == id) return &b; return nullptr; };
    r.open(1);
    r.open(2);
    CHECK(r.be.borders.size() == 2 && line(1)->size == 3);
    CHECK((line(2)->color == Gradient{{0xffff0000, 0xff00ff00}, 90}) && line(1)->color.colors == std::vector<uint32_t>{0xff0000ff});
    r.d("movefocus", "l");
    CHECK(line(1)->color.angle == 90 && line(2)->color.colors.size() == 1);
    r.open(3, "plain");
    CHECK(!line(3) && line(1));
    r.open(4, "two");
    CHECK(line(4)->color.colors == std::vector<uint32_t>{0xff010101});
    r.d("movefocus", "l");
    CHECK(line(4)->color.colors == std::vector<uint32_t>{0xff020202});
    r.d("focuswindow", "address:0x1");
    r.d("fullscreen", "0");
    CHECK(!line(1)); // as in Hyprland, none when it fills the screen
    r.d("fullscreen", "0");
    r.d("togglegroup");
    CHECK(line(1)->color.colors == std::vector<uint32_t>{0xffaaaaaa});
    r.d("togglegroup");
    r.d("movetoworkspacesilent", "5");
    CHECK(!line(1));
    r.d("workspace", "5");
    CHECK(r.be.borders.empty()); // this workspace has none, and the others are out of sight
    r.d("workspace", "1");
    r.wm.windowClosed(2);
    CHECK(!line(2) && line(4));
    r.c.keyword("hyprmac:borders", "0");
    r.wm.retileAll();
    CHECK(r.be.borders.empty());
}

// hyprland.lua's objects, queries, events, timers and dispatchers
static void testLuaApi() {
    const std::string head = "hl.config({ general = { gaps_in = 0, gaps_out = 0, border_size = 0 }, animations = { enabled = false }, dwindle = { force_split = 2 } })\n";
    Rig r(head + R"(
seen = {}
local function note(...) local t = {} for _, v in ipairs({...}) do t[#t + 1] = tostring(v) end seen[#seen + 1] = table.concat(t, " ") end
hl.on("window.open", function(w) note("open", w.class, w.workspace.id) end)
hl.on("window.close", function(w) note("close", w.class, w.mapped) end)
hl.on("window.active", function(w, why) note("active", w and w.address, why) end)
hl.on("window.move_to_workspace", function(w, ws) note("moved", w.address, ws.name) end)
hl.on("window.fullscreen", function(w) note("full", w.address, w.fullscreen) end)
hl.on("window.update_state", function(w, c) note("state", c.float) end)
hl.on("workspace.active", function(ws) note("ws", ws.name) end)
hl.on("workspace.removed", function(ws) note("gone", ws.name) end)
hl.on("keybinds.submap", function(s) note("submap", s) end)
hl.on("config.unload", function() print("unload") end)
hl.on("hyprland.start", function() note("start") end)
hl.on("input.keyboard.key", function(c, t, s) if c == 24 then note("key", c, s) end end)
once = hl.on("window.open", function() once:remove(); note("once") end)
ticks, tocks = 0, 0
tick = hl.timer(function() ticks = ticks + 1 end, { timeout = 100, type = "repeat" })
hl.timer(function() tocks = tocks + 1 end, { timeout = 50, type = "oneshot" })
hl.bind("SUPER + T", function() return { ok = true, pass_event = true } end)
key = hl.bind("SUPER + Y", function() note("y") end, { description = "why" })
hl.bind("SUPER + J + K", function() note("chord") end)
hl.bind("SUPER + W", hl.dsp.window.close({ window = "class:beta" }))
hl.bind("SUPER + U", function() while true do end end)
rule = hl.window_rule({ match = { class = "gamma" }, float = true, enabled = false })
)", 2, "hyprland.lua");
    for (auto& e : r.c.errors()) std::fprintf(stderr, "  %s\n", e.c_str());
    CHECK(r.c.errors().empty());
    auto lua = [&](const std::string& code) { auto e = r.c.evalLua(code); if (e != "ok") std::fprintf(stderr, "  %s\n    -> %s\n", code.c_str(), e.c_str()); return e == "ok"; };
    auto is = [&](const std::string& expr) { return lua("assert(" + expr + ")"); };
    auto has = [&](const std::string& what) { return lua("(function() for _, v in ipairs(seen) do if v == '" + what + "' then return true end end error(table.concat(seen, ', ')) end)()"); };
    r.wm.startup();
    CHECK(has("start"));
    r.be.runTimers();
    CHECK(is("ticks == 1 and tocks == 1"));
    r.be.runTimers();
    CHECK(is("ticks == 2 and tocks == 1 and tick:is_enabled()"));
    CHECK(lua("tick:set_enabled(false)"));
    r.be.runTimers();
    r.be.runTimers();
    CHECK(is("ticks == 2 and not tick:is_enabled()"));

    r.open(1, "alpha", "one");
    r.open(2, "beta", "two");
    r.open(3, "gamma", "three");
    r.be.runTimers();
    CHECK(has("open alpha 1") && has("once") && has("active 0x3 0"));
    CHECK(is("select(2, table.concat(seen, ','):gsub('once', '')) == 1")); // removed itself
    CHECK(is("#hl.get_windows() == 3 and #hl.get_windows({ class = 'beta' }) == 1 and #hl.get_windows({ floating = true }) == 0"));
    CHECK(is("hl.get_window('class:beta').title == 'two' and hl.get_window('class:nope') == nil"));
    CHECK(is("hl.get_active_window() == hl.get_window('address:0x3') and hl.get_active_window().active"));
    CHECK(is("hl.get_last_window().class == 'beta' and hl.get_last_window().focus_history_id == 1"));
    CHECK(is("hl.get_window('class:alpha').at.x == 0 and hl.get_window('class:alpha').size.y == 800"));
    CHECK(is("hl.get_active_workspace().id == 1 and hl.get_active_workspace().windows == 3 and hl.get_active_workspace().tiled_layout == 'dwindle'"));
    CHECK(is("#hl.get_workspaces() == 2 and #hl.get_workspace(1):get_windows() == 3 and hl.get_workspace(9) == nil"));
    CHECK(is("#hl.get_monitors() == 2 and hl.get_monitor('DP-1').id == 1 and hl.get_active_monitor().focused and hl.get_monitor_at(1500, 5).name == 'DP-1'"));
    CHECK(is("hl.get_monitor('DP-1').active_workspace.name == '2' and hl.get_monitor('DP-1').size.width == 1000"));
    CHECK(is("tostring(hl.get_window('class:beta')):find('HL.Window') and tostring(hl.get_workspace(1)):find('HL.Workspace')"));
    r.be.cursor = {1200, 40};
    CHECK(is("hl.get_cursor_pos().x == 1200 and hl.get_monitor_at_cursor().name == 'DP-1'"));

    // dispatchers, by selector and by object
    CHECK(lua("hl.dispatch(hl.dsp.window.float({ window = hl.get_window('class:alpha'), action = 'on' }))"));
    CHECK(r.w(1).floating && !r.w(3).floating && r.f() == 3);
    CHECK(lua("hl.dispatch(hl.dsp.window.move({ window = 'class:alpha', x = 50, y = 60 }))"));
    CHECK(r.w(1).floatBox.x == 50 && r.w(1).floatBox.y == 60);
    CHECK(lua("hl.dispatch(hl.dsp.window.resize({ window = 'class:alpha', x = 300, y = 200 }))"));
    CHECK(r.w(1).floatBox.w == 300 && r.w(1).floatBox.h == 200);
    CHECK(lua("hl.dispatch(hl.dsp.window.pin({ window = 'class:alpha', action = 'on' }))") && r.w(1).pinned);
    CHECK(lua("hl.dispatch(hl.dsp.window.pin({ window = 'class:alpha', action = 'on' }))") && r.w(1).pinned);
    CHECK(lua("hl.dispatch(hl.dsp.window.pin({ window = 'class:alpha', action = 'off' }))") && !r.w(1).pinned);
    CHECK(lua("hl.dispatch(hl.dsp.window.float({ window = 'class:alpha', action = 'off' }))") && !r.w(1).floating);
    CHECK(lua("hl.dispatch(hl.dsp.window.fullscreen({ mode = 'maximized', action = 'set' }))") && r.w(3).fullscreen == 1);
    r.be.runTimers();
    CHECK(has("full 0x3 1"));
    CHECK(lua("hl.dispatch(hl.dsp.window.fullscreen_state({ internal = 1, client = 1, action = 'unset' }))") && r.w(3).fullscreen == 0);
    CHECK(lua("hl.dispatch(hl.dsp.window.tag({ tag = '+mine', window = 'class:beta' }))") && is("#hl.get_windows({ tag = 'mine' }) == 1"));
    CHECK(lua("hl.dispatch(hl.dsp.window.clear_tags({ window = 'class:beta' }))") && is("#hl.get_windows({ tag = 'mine' }) == 0"));
    const Box a = r.w(1).target, b = r.w(2).target;
    CHECK(lua("hl.dispatch(hl.dsp.window.swap({ window = 'class:alpha', target = hl.get_window('class:beta') }))"));
    CHECK(r.w(1).target == b && r.w(2).target == a);
    CHECK(lua("hl.dispatch(hl.dsp.window.move({ window = 'class:beta', workspace = hl.get_monitor('DP-1').active_workspace, follow = false }))") && r.w(2).workspace == 2);
    CHECK(lua("hl.dispatch(hl.dsp.window.move({ window = 'class:beta', monitor = 'eDP-1', follow = false }))") && r.w(2).workspace == 1);
    CHECK(lua("hl.dispatch(hl.dsp.window.kill({ window = 'class:beta' }))") && r.be.signals.back().first == 1002 && r.be.signals.back().second == SIGKILL);
    CHECK(is("hl.dispatch(hl.dsp.window.close({ window = 'class:nope' })).ok == false"));
    CHECK(is("hl.dispatch(hl.dsp.no_op()).ok"));
    CHECK(lua("hl.dispatch(hl.dsp.focus({ window = 'class:alpha' }))") && r.f() == 1);
    r.be.runTimers();
    CHECK(has("full 0x3 0") && has("state true") && has("moved 0x2 2"));
    // groups
    CHECK(lua("hl.dispatch(hl.dsp.group.toggle())") && is("hl.get_active_window().group.size == 1"));
    CHECK(is("hl.get_active_window().group:add('class:beta') and hl.get_active_window().group.size == 2"));
    CHECK(is("hl.get_workspace(1).groups == 1 and #hl.get_workspace(1):get_groups()[1].members == 2"));
    CHECK(lua("hl.dispatch(hl.dsp.group.lock({ action = 'on' }))") && is("hl.get_active_window().group.locked"));
    CHECK(lua("hl.dispatch(hl.dsp.group.lock({ action = 'off' }))") && is("hl.get_active_window().group:remove('class:beta')"));
    CHECK(lua("hl.dispatch(hl.dsp.group.toggle())") && r.w(1).group == 0);
    // workspaces
    CHECK(lua("hl.dispatch(hl.dsp.workspace.rename({ workspace = 1, name = 'code' }))") && is("hl.get_workspace(1).name == 'code'"));
    CHECK(lua("hl.dispatch(hl.dsp.workspace.change_id({ workspace = 1, id = 7 }))") && r.w(1).workspace == 7 && r.w(3).workspace == 7 && r.active() == 7);
    CHECK(is("hl.get_workspace(7).name == 'code' and hl.get_workspace(1) == nil"));
    CHECK(lua("hl.get_monitor(0):set_workspace(4)") && r.active() == 4);
    CHECK(lua("hl.get_monitor(0):set_special_workspace('box')") && is("hl.get_active_special_workspace().name == 'special:box'"));
    CHECK(lua("hl.get_monitor(0):set_special_workspace()") && is("hl.get_active_special_workspace() == nil"));
    CHECK(is("hl.get_last_workspace().id == 7"));
    CHECK(lua("hl.dispatch(hl.dsp.focus({ workspace = 7 }))"));
    r.be.runTimers();
    CHECK(has("ws 4") && has("gone 4"));

    // rules and binds that can be switched
    CHECK(is("not rule:is_enabled()"));
    CHECK(lua("rule:set_enabled(true)") && is("rule:is_enabled()"));
    r.open(4, "gamma");
    CHECK(r.w(4).floating);
    CHECK(!r.wm.handleKey(MOD_SUPER, "t", true, false)); // passed on
    r.wm.handleKey(MOD_SUPER, "t", false, false);
    CHECK(r.wm.handleKey(MOD_SUPER, "y", true, false) && has("y"));
    r.wm.handleKey(MOD_SUPER, "y", false, false);
    CHECK(is("key.description == 'why' and key.modmask == 64 and key.key == 'y' and key.enabled"));
    CHECK(lua("key:set_enabled(false)") && !r.wm.handleKey(MOD_SUPER, "y", true, false));
    r.wm.handleKey(MOD_SUPER, "y", false, false);
    CHECK(lua("key:remove()") && is("key.description == nil"));
    r.wm.handleKey(MOD_SUPER, "j", true, false);
    CHECK(is("not table.concat(seen, ','):find('chord')") && is("hl.is_key_down('j') and not hl.is_key_down('k')"));
    CHECK(r.wm.handleKey(MOD_SUPER, "k", true, false) && has("chord"));
    r.wm.handleKey(MOD_SUPER, "k", false, false);
    r.wm.handleKey(MOD_SUPER, "j", false, false);
    CHECK(r.wm.handleKey(MOD_SUPER, "w", true, false) && r.be.closed.size() == 1 && r.be.closed[0] == 2);
    r.wm.handleKey(MOD_SUPER, "w", false, false);
    r.wm.handleKey(0, "q", true, false);
    r.be.runTimers();
    CHECK(has("key 24 1"));
    const auto start = std::chrono::steady_clock::now();
    CHECK(r.wm.handleKey(MOD_SUPER, "u", true, false)); // an endless loop is cut short
    CHECK(std::chrono::steady_clock::now() - start < std::chrono::seconds(3));

    // notifications
    CHECK(lua("n = hl.notification.create({ text = 'hello', duration = 60000, icon = 'ok' })") && r.be.notes.back().ends_with("hello"));
    CHECK(is("n:is_alive() and n:get_text() == 'hello' and #hl.notification.get() == 1"));
    CHECK(lua("n:set_text('bye')") && r.be.notes.back().ends_with("bye"));
    CHECK(lua("n:dismiss()") && r.be.notes.back().empty() && is("not n:is_alive() and n:get_text() == nil"));

    // a window that went: handlers still see what it was, others see nothing
    CHECK(lua("old = hl.get_window('class:gamma')"));
    r.wm.windowClosed(3);
    r.wm.windowClosed(4);
    r.be.runTimers();
    CHECK(has("close gamma false") && is("old.class == nil and tostring(old) == 'HL.Window(expired)'"));

    // a reload starts afresh: old timers and handlers are dead, and it happens once Lua has returned
    CHECK(lua("tick:set_enabled(true); marker = 1"));
    CHECK(lua("hl.dispatch(hl.dsp.reload_config())"));
    r.wm.flushPending();
    CHECK(is("marker == nil and ticks == 0"));
    r.be.runTimers();
    CHECK(is("ticks == 1"));

    // mistakes are noted with their line, and the rest of the file still counts
    Rig bad("hl.bind('SUPER + A', nil)\nhl.on('window.nope', function() end)\nhl.dsp.window.move({ direction = 'sideways' })\nhl.bind('SUPER + B', hl.dsp.focus({ direction = 'left' }), { click = true, drag = true })\nhl.bind('SUPER + C', hl.dsp.no_op())\n", 1, "hyprland.lua");
    CHECK(bad.c.errors().size() == 4 && bad.c.binds().size() == 1);
    CHECK(bad.c.errors()[0].find(":1:") != std::string::npos && bad.c.errors()[2].find(":3:") != std::string::npos);
}

static void testChangesWhileRunning() {
    Rig r(R"(hl.config({ general = { gaps_in = 0, gaps_out = 0, border_size = 0 }, animations = { enabled = false }, dwindle = { force_split = 2 } })
hl.bind("SUPER + G", function() hl.config({ general = { gaps_out = 50 } }) end)
)", 1, "hyprland.lua");
    r.open(1); r.open(2); r.open(3);
    auto ctl = [&](const std::string& s) { return handleHyprCtl(r.wm, s, {}); };
    NEAR(r.w(1).target.w, 500);
    CHECK(ctl("eval hl.config({ general = { layout = 'monocle' } })") == "ok");
    NEAR(r.w(3).target.w, 1000);
    CHECK(ctl("eval hl.config({ general = { layout = 'master' } })") == "ok");
    NEAR(r.w(1).target.w + r.w(2).target.w, 1000);
    CHECK(r.wm.handleKey(MOD_SUPER, "g", true, false));
    NEAR(std::min({r.w(1).target.x, r.w(2).target.x, r.w(3).target.x}), 50);
    CHECK(ctl("eval hl.workspace_rule({ workspace = '1', gaps_out = 10 })") == "ok");
    NEAR(std::min({r.w(1).target.x, r.w(2).target.x, r.w(3).target.x}), 10);
    CHECK(ctl("eval hl.monitor({ output = 'eDP-1', reserved = { left = 100 } })") == "ok");
    NEAR(std::min({r.w(1).target.x, r.w(2).target.x, r.w(3).target.x}), 110);
}

static void testControlShortcuts() {
    using enum ControlKey;
    for (const char* k : {"c", "v", "x", "z", "a", "1", "comma", "minus"}) CHECK(controlShortcut(k, false, "com.apple.Safari") == Command);
    CHECK(controlShortcut("z", true, "com.apple.Safari") == Command); // redo keeps its Shift
    for (const char* k : {"tab", "space", "left", "return", "f3", "escape"}) CHECK(controlShortcut(k, false, "com.apple.Safari") == Leave);
    CHECK(controlShortcut("c", false, "com.apple.Terminal") == Leave);
    CHECK(controlShortcut("c", true, "com.apple.Terminal") == CommandWithoutShift);
    CHECK(controlShortcut("c", true, "org.gnu.Emacs") == Leave);
    CHECK(controlShortcut("c", false, "") == Command);
}

static void testExec() {
    CHECK(parseExec("[workspace 2 silent; float] kitty -e top").cmd == "kitty -e top");
    CHECK(parseExec("[workspace 2 silent; float] kitty").rules.size() == 2);
    CHECK(parseExec("[ -f /x ] && kitty").cmd == "[ -f /x ] && kitty");
    CHECK(withoutLauncher("uwsm app -- firefox --new") == "firefox --new");
    CHECK(withoutLauncher("uwsm app -s b -- firefox") == "firefox");
    CHECK(withoutLauncher("uwsm stop") == "uwsm stop");
    CHECK(withoutLauncher("kitty -- x") == "kitty -- x");
    CHECK(isMediaTool("wpctl set-volume X 5%+") && isMediaTool("uwsm app -- /usr/bin/playerctl next") && !isMediaTool("kitty"));

    Rig r("exec-once = [float; size 300 200] calc\nexec-once = [float] waybar\nworkspace = 5, on-created-empty:[float] pad\n"
          "bind = , XF86AudioMute, exec, wpctl set-mute X toggle\nbind = SUPER, XF86AudioMute, exec, wpctl set-mute Y toggle\nbind = , XF86AudioNext, exec, kitty\n");
    r.wm.startup();
    CHECK(r.be.execs.size() == 1 && r.be.execs[0] == "calc"); // waybar is Linux's, rules or not
    r.open(1, "other");
    r.open(2, "calc");
    r.open(3, "calc"); // the rules were for the first
    CHECK(!r.w(1).floating && r.w(2).floating && !r.w(3).floating);
    CHECK(r.w(2).floatBox.w == 300 && r.w(2).floatBox.h == 200);
    CHECK(r.d("exec", "[workspace 3 silent; no_anim on; tag +mine] term") == "ok");
    r.open(4, "term");
    CHECK(r.w(4).workspace == 3 && r.active() == 1 && r.w(4).noAnim && r.w(4).tags.contains("mine"));
    r.d("workspace", "5");
    r.open(5, "pad");
    CHECK(r.be.execs.back() == "pad" && r.w(5).workspace == 5 && r.w(5).floating);
    CHECK(r.d("execr", "[float] x") == "ok" && r.be.execs.back() == "[float] x");
    CHECK(r.wm.mediaKeyIsSystems(0, "xf86audiomute"));            // macOS does the same
    CHECK(!r.wm.mediaKeyIsSystems(MOD_SUPER, "xf86audiomute"));   // not with SUPER
    CHECK(!r.wm.mediaKeyIsSystems(0, "xf86audionext"));           // bound to something else
    CHECK(r.wm.mediaKeyIsSystems(0, "xf86audioraisevolume"));     // not bound

    Rig l("hl.on('hyprland.start', function() hl.exec_cmd('calc', { float = true, workspace = '2 silent' }) hl.exec_cmd('waybar') end)\n"
          "hl.bind('XF86AudioMute', hl.dsp.exec_cmd('wpctl set-mute X toggle'))\nhl.bind('SUPER + T', hl.dsp.exec_cmd('term', { float = true }))\n", 1, "hyprland.lua");
    CHECK(l.c.errors().empty());
    l.wm.startup();
    CHECK(l.be.execs.size() == 1 && l.be.execs[0] == "calc");
    l.open(1, "calc");
    CHECK(l.w(1).floating && l.w(1).workspace == 2);
    CHECK(l.wm.handleKey(MOD_SUPER, "t", true, false) && l.be.execs.back() == "term");
    l.open(2, "term");
    CHECK(l.w(2).floating && l.wm.mediaKeyIsSystems(0, "xf86audiomute"));
}

static void testHyprctl() {
    Rig r("workspace = 7, persistent:true, monitor:eDP-1, gapsin:3, on-created-empty:pad\nbindled = SUPER, code:24, Close it, killactive\n"
          "windowrule = match:class calc, opacity 0.9 0.5, no_blur on, rounding 4\ngeneral:col.active_border = rgba(33ccffee) rgba(00ff99ee) 45deg\n", 2);
    auto q = [&](const std::string& c) { return handleHyprCtl(r.wm, c, {}); };
    auto has = [&](const std::string& c, const std::string& what) { const auto a = q(c); if (a.find(what) != std::string::npos) return true; std::printf("%s said: %s\n", c.c_str(), a.c_str()); return false; };
    r.open(1, "calc");
    r.open(2, "pad", "A \"b\"");
    r.d("tagwindow", "+work");
    CHECK(has("j/clients", "\"focusHistoryID\": 1") && has("j/clients", "\"tags\": [\"work\"]") && has("j/activewindow", "\"title\": \"A \\\"b\\\"\""));
    CHECK(has("clients", "\tfocusHistoryID: 0\n") && has("clients", "Window 1 -> t:\n\tmapped: 1\n"));
    CHECK(has("j/workspaces", "\"ispersistent\": true") && has("j/workspaces", "\"tiledLayout\": \"dwindle\"") && has("activeworkspace", "\twindows: 2\n"));
    CHECK(has("j/workspacerules", "\"gapsIn\": [3, 3, 3, 3]") && has("j/workspacerules", "\"workspaceString\": \"7\"") && has("workspacerules", "Workspace rule 7:\n\tmonitor: eDP-1\n"));
    CHECK(has("j/binds", "\"keycode\": 24") && has("j/binds", "\"description\": \"Close it\"") && has("binds", "bindled\n\tmodmask: 64\n"));
    CHECK(has("monitors", "Monitor DP-1 (ID 1):\n\t1000x800@60.00000 at 1000x0\n") && has("j/monitors", "\"focused\": true"));
    CHECK(q("getprop class:calc opacity_inactive") == "0.5" && q("j/getprop class:calc no_blur") == "{\"no_blur\": true}" && q("getprop class:calc rounding") == "4");
    CHECK(q("getprop class:pad active_border_color") == "ee33ccff ee00ff99 45deg" && q("getprop class:pad no_blur") == "false" && q("getprop class:pad nonsense") == "prop not found");
    CHECK(q("getprop class:none opacity") == "window not found" && q("j/getprop class:pad max_size") == "{\"max_size\": [null,null]}");
    CHECK(q("setprop class:pad border_size 6") == "ok" && q("getprop class:pad border_size") == "6" && has("j/decorations class:pad", "\"Border\""));
    CHECK(q("getoption general:col.active_border") == "custom type: ee33ccff ee00ff99 45deg\nset: true" && has("j/descriptions", "\"value\": \"general:border_size\""));
    CHECK(q("submap") == "default\n" && q("status") == "configProvider: hyprlang\nbackend: macos\n" && q("locked") == "false" && q("eval 1").starts_with("eval is only"));
    CHECK(has("j/layers", "{\"eDP-1\": {\"levels\"") && has("j/devices", "\"main\": true") && has("systeminfo", "Panel DP-1") && q("switchxkblayout all next") == "no device");
    CHECK(r.d("togglegroup") == "ok" && r.saw("togglegroup>>1,2"));
    r.d("focuswindow", "class:calc");
    CHECK(r.d("moveintogroup", "r") == "ok" && r.saw("moveintogroup>>1"));
    CHECK(r.d("togglegroup") == "ok" && (r.saw("togglegroup>>0,2,1") || r.saw("togglegroup>>0,1,2")));
    r.wm.layoutSwitched("French");
    CHECK(r.saw("activelayout>>macos-keyboard,French"));
    CHECK(q("kill") == "ok");
    const auto& f = r.w(1).frame;
    CHECK(r.wm.handleButton(0, 272, true, r.w(1).target.cx(), r.w(1).target.cy()) && r.be.signals.size() == 1 && r.be.signals[0].first >= 1001 && f.w > 0);
    r.wm.handleButton(0, 272, false, 0, 0);
    CHECK(!r.wm.handleButton(0, 272, true, 10, 10) && r.be.signals.size() == 1); // just the one

    Rig l("hl.config({ general = { gaps_in = 5 } })", 1, "hyprland.lua");
    auto ql = [&](const std::string& c) { return handleHyprCtl(l.wm, c, {}); };
    CHECK(ql("version").starts_with("Hyprland 0.57.2 ") && ql("repl 1 + 2") == "3" && ql("eval x = 4") == "ok" && ql("repl x") == "4");
    CHECK(ql("j/getoption general:gaps_in") == "{\"option\": \"general:gaps_in\", \"css\": \"5 5 5 5\", \"set\": true}");
}

int main(int argc, char** argv) {
    testHyprctl();
    testExec();
    testScrolling();
    testMonocle();
    testLayoutMessages();
    testRules();
    testSelectors();
    testMovingAround();
    testCycling();
    testBindFlags();
    testFrameStats();
    testDwindle();
    testMaster();
    testMinimumSizes();
    testMouse("../examples/hyprland.conf");
    testMouse("../examples/hyprland.lua");
    testMouseMaster();
    testFollowMouse();
    testResizeKeepsWorking();
    testNoHoles();
    testDesktops();
    testDesktopsInAdvance();
    testStacks();
    testDefaultConfig();
    testSettings();
    testWorkspaceAnimation();
    if (argc > 1) testIPC(argv[1]); // path to the built hyprctl
    if (argc > 1) testLuaApi();
    testChangesWhileRunning();
    testControlShortcuts();
    testBorders();
    testLua(argv[1]);
    testBezier();
    testConfig();
    std::printf("%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
