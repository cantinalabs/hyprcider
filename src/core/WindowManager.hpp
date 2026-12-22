#pragma once
#include "Backend.hpp"
#include "Config.hpp"
#include "Layout.hpp"
#include "Window.hpp"
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace hm {

// Where a window of a hidden workspace waits: AeroSpace's trick of a bottom corner with only a
// sliver left on screen. The corner is on a side with no monitor next to it; otherwise the
// "hidden" window would lie across that monitor.
Box parkedFrame(const Monitor& m, const std::vector<Monitor>& all, const Box& size);

// Everything Hyprland-specific that does not depend on macOS: windows,
// emulated workspaces, monitors, layouts, rules, binds, dispatchers and the
// events that go out on .socket2.sock.
class WindowManager {
  public:
    WindowManager(Config& cfg, IBackend& backend);

    // ---- platform -> core
    void setMonitors(std::vector<Monitor> mons);
    void windowOpened(Window w);
    void windowClosed(WindowID id);
    void windowFocused(WindowID id);              // the user or macOS focused it
    void windowTitleChanged(WindowID id, const std::string& title);
    void windowFrameChanged(WindowID id, const Box& b, bool byUser);
    void windowRefused(WindowID id, double minW, double minH); // sizes an app won't go below (0 = no news)
    void windowSettled(WindowID id, const Box& got); // the size an app really took after we placed it
    // Returns true when a bind consumed the key. key uses Hyprland names.
    bool handleKey(uint32_t mods, const std::string& key, bool pressed, bool isRepeat);
    void reloadConfig();
    void retileAll() { for (auto& m : m_monitors) arrangeMonitor(m); }
    // hyprland.lua can ask for a reload from inside a bind; it runs once the Lua call returns.
    void flushPending() { if (m_reloadPending) { m_reloadPending = false; reloadConfig(); } }
    void startup();                               // exec-once etc.

    // ---- dispatchers (hyprctl dispatch NAME ARG and binds)
    std::string dispatch(const std::string& name, const std::string& arg);

    // ---- queries for hyprctl
    const std::map<WindowID, Window>&   windows() const { return m_windows; }
    const std::vector<Monitor>&         monitors() const { return m_monitors; }
    std::vector<Workspace>              workspaces() const;
    Window*                             focused();
    Monitor*                            focusedMonitor();
    Monitor*                            monitorById(int id);
    const std::string&                  submap() const { return m_submap; }
    Config&                             config() { return m_cfg; }
    IBackend&                           backend() { return m_backend; }
    std::string                         workspaceName(int id) const;
    Layout*                             layoutFor(int workspace);

    // ---- used by layouts
    Window*      window(WindowID id);
    std::vector<Window*> tiledOn(int workspace);
    Box          applyGaps(const Box& nodeBox, const Box& area) const;
    // Smallest tile (gaps included) this window fits in. The flags say which edges of the area it touches.
    struct Edges { bool t = false, r = false, b = false, l = false; };
    std::pair<double, double> minTile(WindowID id, Edges e);

    // events: name, data  (written as name>>data on socket2)
    std::function<void(const std::string&, const std::string&)> onEvent;

  private:
    void   arrange(int workspace, bool animate = true, const char* moveAnim = "windowsMove");
    void   growToMinimum(int workspace, const Monitor& m);
    void   arrangeMonitor(Monitor& m, bool animate = true);
    void   applyRules(Window& w);
    bool   matchRule(const WindowRule& r, const Window& w) const;
    void   focus(Window* w, bool warp = false);
    void   switchWorkspace(Monitor& m, int id);
    Box    slideOffset(const Monitor& m, const AnimationSpec& spec, int dir) const;
    void   moveToWorkspace(Window& w, int id, bool follow);
    int    resolveWorkspace(const std::string& arg, Monitor& m, bool* isSpecial = nullptr);
    int    specialIdFor(const std::string& name);
    bool   visible(const Window& w) const;
    Window* neighbour(const Window& from, char dir);
    void   emit(const std::string& n, const std::string& d) { if (onEvent) onEvent(n, d); }
    void   emitActive();
    Monitor& monitorFor(int workspace);
    Box    areaFor(const Monitor& m) const;

    Config&                    m_cfg;
    IBackend&                  m_backend;
    std::unique_ptr<Layout>    m_dwindle = makeDwindleLayout(), m_master = makeMasterLayout();
    std::map<WindowID, Window> m_windows;
    std::vector<Monitor>       m_monitors;
    std::map<int, int>         m_workspaceMonitor;        // ws id -> monitor id
    std::map<int, std::string> m_specialNames;            // special ws id -> name
    WindowID                   m_focused = 0;
    int                        m_focusedMonitor = 0;
    int                        m_previousWorkspace = 0;
    uint64_t                   m_focusSerial = 0;
    std::string                m_submap;
    std::vector<Bind>          m_heldReleaseBinds;
    bool                       m_reloadPending = false;
    void                       runBind(const Bind& b);
};

} // namespace hm
