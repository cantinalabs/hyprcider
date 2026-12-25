#pragma once
#include "AXMover.hpp"
#include "Animator.hpp"
#include "Borders.hpp"
#include "GroupBar.hpp"
#include "SAClient.hpp"
#include "core/Backend.hpp"
#include "core/Config.hpp"
#include "core/Gestures.hpp"
#include "core/Window.hpp"
#import <ApplicationServices/ApplicationServices.h>
#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>

namespace hm {
class WindowManager;

class MacBackend final : public IBackend {
  public:
    explicit MacBackend(Config& cfg);
    void attach(WindowManager* wm) { m_wm = wm; }
    void start();
    void shutdown();
    std::string platformCommand(const std::string& req);
    std::string signature, runtimeDir;
    std::set<pid_t> onlyPids; // only touch this app for testing
    std::string sessionPath;  // where the arrangement is kept or empty
    std::function<void(const std::string&)> onPanel;
    void pickUp();

    // backend interface
    void applyFrames(const std::vector<FrameChange>& changes, const AnimationSpec& spec) override;
    void focusWindow(WindowID id) override;
    void raiseWindow(WindowID id) override;
    void closeWindow(WindowID id) override;
    void hideWindow(WindowID id, const Monitor& m) override;
    void slideOut(WindowID id, const Monitor& m, const Box& to, const AnimationSpec& spec) override;
    Started exec(const std::string& cmd, const std::vector<std::pair<std::string, std::string>>& env) override;
    bool startedBy(const Started& what, const Window& w) override;
    bool onMediaKey(CGEventRef ev);
    bool locked() override;
    void layoutSwitched();
    Layouts keyboardLayouts() override;
    void useLayout(int index) override;
    void warpCursor(double x, double y) override;
    std::pair<double, double> cursorPos() override;
    std::optional<WindowID> windowAt(double x, double y) override;
    bool menuOpen() override;
    void showErrorBar(const std::vector<std::string>& lines) override;
    void showDrop(const Box& box) override { m_bars.highlight(box, ""); }
    void showPanel(const std::string& which) override { if (onPanel) onPanel(which); }
    void notify(const std::string& text, int ms) override;
    void quit() override;
    void showGroups(const std::vector<GroupBar>& bars, const AnimationSpec& spec) override { m_bars.show(bars, spec); }
    void showBorders(const std::vector<Border>& b, const AnimationSpec& spec) override { m_borders.show(b, spec); }
    GroupBars& bars() { return m_bars; }
    void after(int ms, std::function<void()> fn) override;
    std::optional<Box> frameNow(WindowID id) override;
    void signalProcess(pid_t pid, int sig) override;
    void whenGone(pid_t pid, std::function<void()> fn) override;
    void sendKey(uint32_t mods, const std::string& key, WindowID to, int state) override;
    void setDisplays(bool on) override;

    // called from c callbacks
    void onAXEvent(AXUIElementRef el, CFStringRef notif);
    bool onKey(CGEventType type, CGEventRef ev);
    bool onMouse(CGEventType type, CGEventRef ev);
    void tapRestarted();
    void watchApp(pid_t pid);
    void unwatchApp(pid_t pid);
    bool appActivated(pid_t pid); // true if we asked for it
    void refreshMonitors();
    void onGesture(CGEventRef ev);
    CFMachPortRef tap = nullptr, gestureTap = nullptr;
    // for the settings window
    // binds are off while it has the keyboard
    std::function<void(uint32_t mods, const std::string& key)> keyCapture;
    std::function<bool()>                                      ownWindowHasKeys;

  private:
    struct Tracked {
        AXUIElementRef ax  = nullptr;
        pid_t          pid = 0;
    };
    void     trackWindow(AXUIElementRef win, pid_t pid, uint64_t desktop = 0);
    std::map<WindowID, AXUIElementRef> elementsFor(pid_t pid, const std::set<WindowID>& wanted);
    void     untrack(WindowID id);
    // apps dont report every change
    // so compare with what macos lists twice a second
    void     reconcile();
    void     reconcileSoon();
    void     refreshDesktops();
    void     tryWatch(pid_t pid, int attempt);
    void     listen(WindowID id);
    WindowID idFor(AXUIElementRef el);
    void     setFrame(WindowID id, const Box& b, bool interim = false);
    Box      axFrame(AXUIElementRef win) { return AXMover::read(win); }
    AXUIElementRef appFor(pid_t pid) { auto it = m_apps.find(pid); return it == m_apps.end() ? nullptr : it->second; }
    const Monitor* monitorAt(const Box& b);
    const Monitor* monitorOf(const FrameChange& c); // its place on a strip may be past the edge
    bool     throughDock(); // use the dock payload
    void     settled(WindowID id, const Box& asked, const Box& got, bool refused);
    void     startEventTap();
    void     startGestureTap();
    void     every();
    void     loadSession();
    void     saveSession();
    uint32_t modsFrom(CGEventFlags f) const;
    CGEventFlags flagsFor(uint32_t mods) const;       // the other way
    std::string  keyNameFor(uint16_t code);           // key name on the current layout
    void         readLayout();
    std::string  asSuper(const std::string& modifier) const; // what super_key turns this key into
    void     flushMotion();
    void     queueMotion(CGPoint p, bool hovering);
    void     watchConfig();
    void     userMoved(WindowID id, int serial, int wait);
    void     controlToCommand(CGEventRef ev, const std::string& key); // for control_shortcuts
    void     titleDrag(CGPoint p);
    void     titleRelease(CGPoint p);
    std::string method() const;

    GestureTracker                    m_touches;
    std::string                       m_sessionSaved;
    CFAbsoluteTime                    m_sessionHeld = 0;
    int                               m_ticks = 0;
    Config&                           m_cfg;
    WindowManager*                    m_wm = nullptr;
    SAClient                          m_sa;
    AXMover                           m_mover;
    Animator                          m_anim;
    GroupBars                         m_bars;
    Borders                           m_borders;
    void                              checkWallpaper(); // for hyprcider:border_colors
    std::map<int, std::string>        m_wallpapers; // the picture we last looked at
    int                               m_wallpaperTick = 0;
    // title bar drag
    // macos moves the window and we watch where it lands
    struct TitleDrag { WindowID id = 0; CGPoint down{}; CGRect was{}; bool started = false; };
    TitleDrag                         m_title;
    bool                              m_leftHeld = false;
    CFAbsoluteTime                    m_titleChecked = 0;
    std::map<WindowID, Tracked>       m_windows;
    std::map<pid_t, AXObserverRef>    m_observers;
    std::map<pid_t, AXUIElementRef>   m_apps;
    std::map<WindowID, Box>           m_expected; // frames we set ourselves
    struct Presence { bool seen = false; int missing = 0; CFAbsoluteTime since = 0; };
    std::map<WindowID, Presence>      m_presence;
    std::map<WindowID, int>           m_untaken;  // seen but not tiled yet
    bool                              m_soon = false;
    std::set<uint64_t>                m_desktops;       // showing now
    std::vector<Window>*              m_batch = nullptr; // set while picking up open windows
    CFAbsoluteTime                    m_desktopSince = 0;
    std::set<WindowID>                m_parked;   // hidden with their workspace
    std::map<WindowID, int>           m_moveSerial;
    // focus waits on the app so keep it off the main thread
    dispatch_queue_t                  m_axQueue = dispatch_queue_create("hyprcider.focus", dispatch_queue_attr_make_with_qos_class(DISPATCH_QUEUE_SERIAL, QOS_CLASS_USER_INTERACTIVE, 0));
    std::map<WindowID, CFAbsoluteTime> m_focusAsked; // lately
    WindowID                          m_focusLast = 0;
    std::shared_ptr<std::atomic<uint64_t>> m_focusSerial = std::make_shared<std::atomic<uint64_t>>(0);
    std::string                       m_methodOverride;
    std::map<uint16_t, std::string>   m_layoutKeys; // keys that differ from a us layout
    CGPoint                           m_mouse{};            // handled once per frame
    bool                              m_mouseQueued = false, m_hovering = false;
    CFAbsoluteTime                    m_mouseHandled = 0;
    void*                             m_errorPanel = nullptr; // nspanel
    void*                             m_notifyPanel = nullptr;
    uint64_t                          m_notifySerial = 0;
    void*                             m_configSource = nullptr;
};
} // namespace hm
