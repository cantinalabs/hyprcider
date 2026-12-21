// Portable tests for hyprmac's core. They run on Linux or macOS:
//   cmake -B build && cmake --build build && (cd tests && ../build/hyprmac_tests)
#include "core/Config.hpp"
#include "core/Bezier.hpp"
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

int main() {
    testBezier();
    testConfig();
    std::printf("%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
