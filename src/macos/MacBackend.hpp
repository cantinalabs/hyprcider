#pragma once
#include "AXMover.hpp"
#include "Animator.hpp"
#include "Borders.hpp"
#include "GroupBar.hpp"
#include "SAClient.hpp"
#include "core/Backend.hpp"
#include "core/Config.hpp"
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
    std::set<pid_t> onlyPids; // --only-pid: leave every other app alone (for trying things out)

    // IBackend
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
    void notify(const std::string& text, int ms) override;
    void quit() override;
    void showGroups(const std::vector<GroupBar>& bars, const AnimationSpec& spec) override { m_bars.show(bars, spec); }
    void showBorders(const std::vector<Border>& b, const AnimationSpec& spec) override { m_borders.show(b, spec); }
    GroupBars& bars() { return m_bars; }
    void after(int ms, std::function<void()> fn) override;
    void signalProcess(pid_t pid, int sig) override;
    void sendKey(uint32_t mods, const std::string& key, WindowID to, int state) override;
    void setDisplays(bool on) override;

    // called from C callbacks
    void onAXEvent(AXUIElementRef el, CFStringRef notif);
    bool onKey(CGEventType type, CGEventRef ev);
    bool onMouse(CGEventType type, CGEventRef ev);
    void tapRestarted();
    void watchApp(pid_t pid);
    void unwatchApp(pid_t pid);
    void appActivated(pid_t pid);
    void refreshMonitors();
    CFMachPortRef tap = nullptr;
    // The settings window: while it records a shortcut the next key goes to keyCapture and nowhere else;
    // while it has the keyboard, binds rest, so Cmd+C there copies instead of closing a window behind it.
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
    // Apps don't report every window that goes or comes: many only hide the window you close, tabs
    // swap one window for another, some start too slowly to be asked. So compare what we tile with
    // what macOS says is on each Desktop, twice a second and right after anything that hints at a
    // change. Desktops out of sight are included: they are laid out before the user gets there.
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
    bool     throughDock(); // animate with the Dock payload rather than Accessibility
    void     settled(WindowID id, const Box& asked, const Box& got, bool refused);
    void     startEventTap();
    uint32_t modsFrom(CGEventFlags f) const;
    CGEventFlags flagsFor(uint32_t mods) const;       // the other way round
    std::string  keyNameFor(uint16_t code);           // what Hyprland calls it on the keyboard layout in use
    void         readLayout();
    std::string  asSuper(const std::string& modifier) const; // the key hyprmac:super_key makes of this one
    void     flushMotion();
    void     queueMotion(CGPoint p, bool hovering);
    void     watchConfig();
    void     userMoved(WindowID id, int serial, int wait);
    void     controlToCommand(CGEventRef ev, const std::string& key); // hyprmac:control_shortcuts
    void     titleDrag(CGPoint p);
    void     titleRelease(CGPoint p);
    std::string method() const;

    Config&                           m_cfg;
    WindowManager*                    m_wm = nullptr;
    SAClient                          m_sa;
    AXMover                           m_mover;
    Animator                          m_anim;
    GroupBars                         m_bars;
    Borders                           m_borders;
    // A window being dragged by its own title bar. macOS moves it; we watch where it is let go.
    struct TitleDrag { WindowID id = 0; CGPoint down{}; CGRect was{}; bool started = false; };
    TitleDrag                         m_title;
    bool                              m_leftHeld = false;
    CFAbsoluteTime                    m_titleChecked = 0;
    std::map<WindowID, Tracked>       m_windows;
    std::map<pid_t, AXObserverRef>    m_observers;
    std::map<pid_t, AXUIElementRef>   m_apps;
    std::map<WindowID, Box>           m_expected; // frames we set, so our own moves aren't taken for the user's
    struct Presence { bool seen = false; int missing = 0; CFAbsoluteTime since = 0; };
    std::map<WindowID, Presence>      m_presence;
    std::map<WindowID, int>           m_untaken;  // on screen, but not (yet) a window we tile: times looked at
    bool                              m_soon = false;
    std::set<uint64_t>                m_desktops;       // showing now
    std::vector<Window>*              m_batch = nullptr; // set while windows that were there already are collected
    CFAbsoluteTime                    m_desktopSince = 0;
    std::set<WindowID>                m_parked;   // hidden with their workspace
    std::map<WindowID, int>           m_moveSerial;
    // Focus and raise wait for the app to answer. The mouse and keys come in on the main thread, and
    // macOS cuts them off when that is kept waiting, so ask from here, in order.
    dispatch_queue_t                  m_axQueue = dispatch_queue_create("hyprmac.focus", dispatch_queue_attr_make_with_qos_class(DISPATCH_QUEUE_SERIAL, QOS_CLASS_USER_INTERACTIVE, 0));
    std::shared_ptr<std::atomic<uint64_t>> m_focusSerial = std::make_shared<std::atomic<uint64_t>>(0);
    std::string                       m_methodOverride;
    std::map<uint16_t, std::string>   m_layoutKeys; // where the layout differs from a US keyboard
    CGPoint                           m_mouse{};            // newest position, handled at most once per frame
    bool                              m_mouseQueued = false, m_hovering = false;
    CFAbsoluteTime                    m_mouseHandled = 0;
    void*                             m_errorPanel = nullptr; // NSPanel*, bridged
    void*                             m_notifyPanel = nullptr;
    uint64_t                          m_notifySerial = 0;
    void*                             m_configSource = nullptr;
};
} // namespace hm
