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

// A program that was started, so its window can be told when it comes.
struct Started {
    pid_t       pid = 0;
    std::string app;    // its bundle id, when the command says
    double      at = 0; // seconds since 1970
};

// One window going from `from` to `to`. `from` is where it is on screen now
// (or where an opening animation starts); `to` is its final real frame.
struct FrameChange {
    WindowID id = 0;
    Box      from, to;
};

// The tabs above windows that share a tile.
struct GroupBar {
    struct Tab { WindowID id = 0; pid_t pid = 0; std::string title; bool operator==(const Tab&) const = default; };
    int              group = 0;
    Box              box;
    std::vector<Tab> tabs;
    WindowID         front = 0;
    bool             focused = false, outOfSight = false; // outOfSight: on a Desktop that isn't showing
};

struct Gradient {
    std::vector<uint32_t> colors; // 0xAARRGGBB
    double                angle = 0; // degrees
    bool operator==(const Gradient&) const = default;
};
std::optional<uint32_t> parseColor(const std::string& s);
Gradient                parseGradient(const std::string& s);
std::string             to_string(const Gradient& g); // ee33ccff ee00ff99 45deg

// The coloured line around a window.
struct Border {
    WindowID id = 0;
    double   size = 0;
    Gradient color;
    bool     outOfSight = false; // on a Desktop that isn't showing
    bool operator==(const Border&) const = default;
};

// What the portable core asks the platform to do. The macOS implementation
// lives in src/macos; tests use a recording fake.
class IBackend {
  public:
    virtual ~IBackend() = default;
    // Move/resize windows, animated when spec.enabled and the platform can.
    virtual void applyFrames(const std::vector<FrameChange>& changes, const AnimationSpec& spec) = 0;
    virtual void focusWindow(WindowID id) = 0;
    virtual void raiseWindow(WindowID id) {} // to the front, without focusing it
    virtual void closeWindow(WindowID id) = 0;
    // Emulated workspaces: park a window off-screen (AeroSpace's approach, no SIP needed).
    virtual void hideWindow(WindowID id, const Monitor& m) = 0;
    // Leaving workspace: move to `to` first, then park like hideWindow.
    virtual void slideOut(WindowID id, const Monitor& m, const Box& to, const AnimationSpec& spec) { hideWindow(id, m); }
    virtual Started exec(const std::string& cmd, const std::vector<std::pair<std::string, std::string>>& env) = 0;
    virtual bool startedBy(const Started& what, const Window& w) { return false; }
    virtual void warpCursor(double x, double y) {}
    virtual std::pair<double, double> cursorPos() { return {0, 0}; }
    // The window on top at this point: 0 when it is none of ours, nullopt when the platform can't tell.
    virtual std::optional<WindowID> windowAt(double x, double y) { return std::nullopt; }
    virtual bool menuOpen() { return false; } // an open menu keeps the mouse to itself, even beside it
    virtual void showErrorBar(const std::vector<std::string>& lines) {}
    // All bars there should be; any other goes.
    virtual void showGroups(const std::vector<GroupBar>& bars, const AnimationSpec& spec) {}
    // All borders there should be, likewise; they follow their windows by themselves. spec is how colours change.
    virtual void showBorders(const std::vector<Border>& borders, const AnimationSpec& spec) {}
    virtual void notify(const std::string& text, int ms) {}
    virtual void quit() {}
    virtual void after(int ms, std::function<void()> fn) {}
    virtual void signalProcess(pid_t pid, int sig) {}
    // Type a key into one window's app (0: whatever has the keyboard). state: 1 down, 0 up, 2 both.
    virtual void sendKey(uint32_t mods, const std::string& key, WindowID to, int state) {}
    virtual void setDisplays(bool on) {} // dpms
    virtual bool locked() { return false; } // the screen
    struct Layouts { std::vector<std::string> names; int active = 0; bool capsLock = false; };
    virtual Layouts keyboardLayouts() { return {}; }
    virtual void    useLayout(int index) {}
};

} // namespace hm
