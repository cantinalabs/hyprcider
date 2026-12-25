#pragma once
#include "Types.hpp"
#include <functional>
#include <set>
#include <string>
#include <sys/types.h>
#include <vector>

namespace hm {

constexpr int SPECIAL_WORKSPACE_START = -99;   // special workspaces start here
constexpr int NAMED_WORKSPACE_START   = -1337; // named ones count down from here
inline bool   isSpecialId(int id) { return id > SPECIAL_WORKSPACE_START && id < 0; }

struct Window {
    WindowID    id = 0;
    pid_t       pid = 0;
    std::string bundleID, appName, title, initialTitle;
    std::string cls, initialClass; // linux class if we know it or the bundle id
    int         workspace = 1;
    int         monitor   = 0;
    bool        floating = false, pseudo = false, pinned = false, hidden = false;
    int         fullscreen = 0;  // 0 none 1 maximized 2 fullscreen
    Box         frame;           // last known frame
    Box         target;          // where the layout wants it
    double      openW = 0, openH = 0; // size it opened with
    Box         arriving;        // offset while its workspace slides in
    Box         floatBox;        // last floating geometry
    double      minW = 0, minH = 0; // smallest size the app took or 0
    double      mostW = 0, mostH = 0;     // biggest size the app took or 0
    double      mostWAt = 0, mostHAt = 0; // the other side of its room back then
    Box         room;            // what the layout had for it
    bool        hasFloatBox = false;
    bool        isNew = true;    // not laid out yet
    uint64_t    focusSerial = 0; // higher is more recent
    uint64_t    zSerial = 0;     // raised or lowered by hand
    float       opacityActive = 1.f, opacityInactive = 1.f;
    bool        noInitialFocus = false, noAnim = false, noFocus = false, noFollowMouse = false, stayFocused = false, keepRatio = false, persistentSize = false;
    int         group = 0;       // group id or 0
    bool        away = false;    // scrolled out of view
    Box         strip;           // place on the scrolling strip or empty
    double      scrollWidth = 0; // column width from a rule
    bool        behind = false;  // in a group but not in front
    Box         rest;            // where it stays while tiling is paused
    bool        unmanaged = false; // a rule says to leave it alone
    bool        goThere = false;         // a rule opened it on another workspace
    enum { GROUP_SET = 1, GROUP_BARRED = 2, GROUP_LOCK = 4, GROUP_DENY = 8, GROUP_INVADE = 16 };
    int         groupRule = 0;
    std::pair<double, double> minSize{0, 0}, maxSize{0, 0}; // 0 is none
    int         borderSize = -1, rounding = -1;             // -1 is none
    std::string borderColor;
    std::vector<std::pair<std::string, std::string>> props; // from hyprctl setprop
    std::set<std::string> tags;  // ones from rules end in a star
    int         fullscreenClient = 0;
    bool        modal = false;
    uint64_t    desktop = 0;     // macos desktop it is on

    bool        urgent = false; // its app wants attention
    std::string address() const { return addressOf(id); }
};

struct Monitor {
    int         id = 0;
    std::string name, description, make = "Apple", serial;
    int         mmW = 0, mmH = 0;     // in mm
    std::vector<std::string> modes;
    Box         full;   // whole display
    Box         usable; // without the menu bar and reserved space
    Box         work;   // same but without addreserved
    double      scale = 1, refreshRate = 60;
    int         activeWorkspace = 1;
    int         activeSpecial   = 0; // 0 is none
    bool        builtin = false;
    uint64_t    desktop = 0; // 0 if there are no desktops
};

struct Workspace {
    int         id = 1;
    std::string name;
    int         monitor = 0;
    bool        special() const { return isSpecialId(id); }
    std::string layoutName; // overrides the default layout
};

// linux class names for mac apps
std::vector<std::string> linuxClassesFor(const std::string& bundleID);
// what ctrl does with this key in that app
enum class ControlKey { Leave, Command, CommandWithoutShift };
ControlKey controlShortcut(const std::string& key, bool shift, const std::string& bundleID);
std::string              preferredClassFor(const std::string& bundleID, const std::string& appName);
// mac app for a linux command
std::string              bundleForLinuxCommand(const std::string& cmd);
// same but falls back to something similar
std::string              macAppFor(const std::string& cmd, const std::function<bool(const std::string&)>& installed);

} // namespace hm
