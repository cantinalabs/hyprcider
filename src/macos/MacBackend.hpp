#pragma once
#include "Animator.hpp"
#include "SAClient.hpp"
#include "core/Backend.hpp"
#include "core/Config.hpp"
#import <ApplicationServices/ApplicationServices.h>
#include <map>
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

    // IBackend
    void applyFrames(const std::vector<FrameChange>& changes, const AnimationSpec& spec, const Bezier& curve) override;
    void focusWindow(WindowID id) override;
    void closeWindow(WindowID id) override;
    void hideWindow(WindowID id, const Monitor& m) override;
    void exec(const std::string& cmd, const std::vector<std::pair<std::string, std::string>>& env) override;
    void warpCursor(double x, double y) override;
    std::pair<double, double> cursorPos() override;
    void showErrorBar(const std::vector<std::string>& lines) override;
    void notify(const std::string& text, int ms) override;
    void quit() override;

    // called from C callbacks
    void onAXEvent(AXUIElementRef el, CFStringRef notif);
    bool onKey(CGEventType type, CGEventRef ev);
    void watchApp(pid_t pid);
    void unwatchApp(pid_t pid);
    void appActivated(pid_t pid);
    void refreshMonitors();
    CFMachPortRef tap = nullptr;

  private:
    struct Tracked {
        AXUIElementRef ax  = nullptr;
        pid_t          pid = 0;
    };
    void     trackWindow(AXUIElementRef win, pid_t pid);
    void     untrack(WindowID id);
    WindowID idFor(AXUIElementRef el);
    void     setFrame(WindowID id, const Box& b);
    Box      axFrame(AXUIElementRef win);
    void     startEventTap();
    void     watchConfig();
    std::string method() const;

    Config&                           m_cfg;
    WindowManager*                    m_wm = nullptr;
    SAClient                          m_sa;
    Animator                          m_anim;
    std::map<WindowID, Tracked>       m_windows;
    std::map<pid_t, AXObserverRef>    m_observers;
    std::map<pid_t, AXUIElementRef>   m_apps;
    std::map<WindowID, Box>           m_expected; // frames we set, so our own moves aren't taken for the user's
    std::map<WindowID, int>           m_moveSerial;
    std::string                       m_methodOverride;
    uint32_t                          m_lastFlags = 0;
    void*                             m_errorPanel = nullptr; // NSPanel*, bridged
    void*                             m_notifyPanel = nullptr;
    void*                             m_configSource = nullptr;
};
} // namespace hm
