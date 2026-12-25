#pragma once
#include "Bezier.hpp"
#include "Config.hpp"
#include "Types.hpp"
#include <functional>
#include <optional>
#include <string>
#include <sys/types.h>
#include <utility>
#include <vector>

namespace hm {

struct Monitor;
struct Window;

// terminals round to whole cells so less than this is not a limit
constexpr double STAYS_SMALL = 40;

// a program we started so we can match its window later
struct Started {
    pid_t       pid = 0;
    std::string app;
    double      at = 0; // unix time
};

// a move along the scrolling strip which can be wider than the screen
struct Strip {
    Box  from, to; // places on the strip
    Box  screen, corner;
    bool left = false, right = false; // is there a monitor on that side
    // where a window with this place goes on screen
    // it waits at the edge until its place comes into view
    Box at(Box b) const {
        const bool offLeft = b.right() <= screen.x + 1, offRight = b.x >= screen.right() - 1;
        if ((left && b.x < screen.x - 8) || (right && b.right() > screen.right() + 8)) return {corner.x, corner.y, b.w, b.h};
        if (offLeft) b.x = screen.x + 1 - b.w;
        else if (offRight) b.x = screen.right() - 1;
        return b;
    }
};

// one window moving between two frames
struct FrameChange {
    WindowID             id = 0;
    Box                  from, to;
    std::optional<Strip> strip;
};

// tab bar above stacked windows
struct GroupBar {
    struct Tab { WindowID id = 0; pid_t pid = 0; std::string title; bool operator==(const Tab&) const = default; };
    int              group = 0;
    Box              box;
    std::vector<Tab> tabs;
    WindowID         front = 0;
    bool             focused = false, outOfSight = false; // on a desktop that isnt showing
};

struct Gradient {
    std::vector<uint32_t> colors;
    double                angle = 0;
    bool operator==(const Gradient&) const = default;
};
std::optional<uint32_t> parseColor(const std::string& s);
Gradient                parseGradient(const std::string& s);
std::string             to_string(const Gradient& g);

// border colors picked from a picture given as 0xRRGGBB
struct PictureColors { Gradient active, inactive; };
PictureColors colorsFrom(const std::vector<uint32_t>& pixels);

// colored border around a window
struct Border {
    WindowID id = 0;
    double   size = 0;
    Gradient color;
    bool     outOfSight = false; // on a desktop that isnt showing
    bool operator==(const Border&) const = default;
};

// what the core needs from the platform
// the mac side is in src/macos and tests use a fake
class IBackend {
  public:
    virtual ~IBackend() = default;
    virtual void applyFrames(const std::vector<FrameChange>& changes, const AnimationSpec& spec) = 0;
    virtual void focusWindow(WindowID id) = 0;
    virtual void raiseWindow(WindowID id) {} // raise without focusing
    virtual void closeWindow(WindowID id) = 0;
    // park a window off screen like aerospace does
    virtual void hideWindow(WindowID id, const Monitor& m) = 0;
    // move first then park it
    virtual void slideOut(WindowID id, const Monitor& m, const Box& to, const AnimationSpec& spec) { hideWindow(id, m); }
    virtual Started exec(const std::string& cmd, const std::vector<std::pair<std::string, std::string>>& env) = 0;
    virtual bool startedBy(const Started& what, const Window& w) { return false; }
    virtual void warpCursor(double x, double y) {}
    virtual std::pair<double, double> cursorPos() { return {0, 0}; }
    // 0 if it isnt ours and nullopt if we cant tell
    virtual std::optional<WindowID> windowAt(double x, double y) { return std::nullopt; }
    virtual std::optional<Box> frameNow(WindowID id) { return std::nullopt; } // where it really is
    virtual bool menuOpen() { return false; } // an open menu keeps the mouse
    virtual void showErrorBar(const std::vector<std::string>& lines) {}
    // replaces all bars
    virtual void showGroups(const std::vector<GroupBar>& bars, const AnimationSpec& spec) {}
    // replaces all borders
    virtual void showBorders(const std::vector<Border>& borders, const AnimationSpec& spec) {}
    virtual void showDrop(const Box& box) {} // where a carried window will land or empty
    virtual void showPanel(const std::string& which) {} // overview windowsearch or cheatsheet
    virtual void notify(const std::string& text, int ms) {}
    virtual void quit() {}
    virtual void after(int ms, std::function<void()> fn) {}
    virtual void signalProcess(pid_t pid, int sig) {}
    virtual void whenGone(pid_t pid, std::function<void()> fn) {} // runs when the process ends
    // state is 1 down 0 up 2 both
    virtual void sendKey(uint32_t mods, const std::string& key, WindowID to, int state) {}
    virtual void setDisplays(bool on) {}
    virtual bool locked() { return false; }
    struct Layouts { std::vector<std::string> names; int active = 0; bool capsLock = false; };
    virtual Layouts keyboardLayouts() { return {}; }
    virtual void    useLayout(int index) {}
};

} // namespace hm
