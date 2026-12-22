#pragma once
#include "Types.hpp"
#include <functional>
#include <set>
#include <string>
#include <sys/types.h>
#include <vector>

namespace hm {

constexpr int SPECIAL_WORKSPACE_START = -99;   // Hyprland: special:NAME ids count up from -98
constexpr int NAMED_WORKSPACE_START   = -1337; // named workspaces count down from here
inline bool   isSpecialId(int id) { return id > SPECIAL_WORKSPACE_START && id < 0; }

struct Window {
    WindowID    id = 0;
    pid_t       pid = 0;
    std::string bundleID, appName, title, initialTitle;
    std::string cls, initialClass; // Hyprland-style class: the Linux name if we know one, else the bundle ID
    int         workspace = 1;
    int         monitor   = 0;
    bool        floating = false, pseudo = false, pinned = false, hidden = false;
    int         fullscreen = 0;  // 0 none, 1 maximized, 2 fullscreen (Hyprland's fullscreen modes)
    Box         frame;           // last frame we set or saw (top-left origin, global points)
    Box         target;          // where the layout wants it
    double      openW = 0, openH = 0; // size it opened with: what pseudotiling keeps
    Box         arriving;        // set while its workspace slides in: the offset it starts from
    Box         floatBox;        // remembered floating geometry
    double      minW = 0, minH = 0; // smallest size the app has accepted when asked for less; 0 = never refused
    bool        hasFloatBox = false;
    bool        isNew = true;    // not laid out yet: drives windowsIn
    uint64_t    focusSerial = 0; // bigger = more recently focused
    uint64_t    zSerial = 0;     // raised or lowered by hand
    float       opacityActive = 1.f, opacityInactive = 1.f;
    bool        noInitialFocus = false, noAnim = false, noFocus = false, noFollowMouse = false, stayFocused = false, keepRatio = false, persistentSize = false;
    int         group = 0;       // shares its tile with the others in this group; 0 = none
    bool        away = false;    // scrolled off the screen
    double      scrollWidth = 0; // from a rule: its column's share of the screen in the scrolling layout
    bool        behind = false;  // in a group, but not the one in front
    bool        goThere = false;         // a rule opened it on a workspace, to be shown
    enum { GROUP_SET = 1, GROUP_BARRED = 2, GROUP_LOCK = 4, GROUP_DENY = 8, GROUP_INVADE = 16 };
    int         groupRule = 0;
    std::pair<double, double> minSize{0, 0}, maxSize{0, 0}; // from rules; 0 = none
    int         borderSize = -1, rounding = -1;             // from rules; -1 = none
    std::string borderColor;
    std::vector<std::pair<std::string, std::string>> props; // hyprctl setprop
    std::set<std::string> tags;  // ones set by a window rule end in *
    int         fullscreenClient = 0;
    bool        modal = false;
    uint64_t    desktop = 0;     // when it was found there: the macOS Desktop it is on

    std::string address() const { return addressOf(id); }
};

struct Monitor {
    int         id = 0;
    std::string name, description, make = "Apple", serial;
    int         mmW = 0, mmH = 0;     // physical size
    std::vector<std::string> modes;   // 3456x2234@120.00Hz
    Box         full;   // whole display, global points, top-left origin
    Box         usable; // minus menu bar, Dock and what `monitor = ..., addreserved` keeps free
    Box         work;   // the same without addreserved
    double      scale = 1, refreshRate = 60;
    int         activeWorkspace = 1;
    int         activeSpecial   = 0; // 0 = none open
    bool        builtin = false;
    uint64_t    desktop = 0; // the macOS Desktop (Space) it shows; 0 = the platform doesn't have them
};

struct Workspace {
    int         id = 1;
    std::string name;
    int         monitor = 0;
    bool        special() const { return isSpecialId(id); }
    std::string layoutName; // set when this workspace overrides general:layout
};

// Linux class names that should match a Mac app, so rules written for
// `class:^(kitty)$` keep working. Users can extend it with hyprmac:class_alias.
std::vector<std::string> linuxClassesFor(const std::string& bundleID);
// hyprmac:control_shortcuts: what Control with this key should be in that app.
enum class ControlKey { Leave, Command, CommandWithoutShift };
ControlKey controlShortcut(const std::string& key, bool shift, const std::string& bundleID);
std::string              preferredClassFor(const std::string& bundleID, const std::string& appName);
// `exec, firefox` on a Mac: the bundle ID of the app a Linux command name stands for, or "".
std::string              bundleForLinuxCommand(const std::string& cmd);
// The same, but when that app isn't installed, one that does the same job: another terminal for `kitty`,
// the Mac's app launcher for `hyprlauncher` or `rofi`.
std::string              macAppFor(const std::string& cmd, const std::function<bool(const std::string&)>& installed);

} // namespace hm
