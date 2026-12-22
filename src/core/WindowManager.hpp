#pragma once
#include "Backend.hpp"
#include "Config.hpp"
#include "Layout.hpp"
#include "Window.hpp"
#include <chrono>
#include <functional>
#include <map>
#include <set>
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
    // Windows that were there already, on any Desktop (their desktop and monitor are set). They are laid
    // out together and put in place at once: nobody opened them just now, so nothing is animated.
    void windowsFound(std::vector<Window> found);
    void windowClosed(WindowID id);
    void windowReplaced(WindowID old, WindowID now, const std::string& title, const Box& frame); // switched tabs: same place, other window
    // macOS Desktops. A workspace lives on the Desktop its windows are on, and each Desktop shows its own.
    void desktopChanged(int monitor, uint64_t desktop);             // the user went to another Desktop
    void windowOnDesktop(WindowID id, int monitor, uint64_t desktop); // a window turned out to be on this one
    uint64_t desktopOf(int workspace) const { auto it = m_desktopOf.find(workspace); return it == m_desktopOf.end() ? 0 : it->second; }
    void windowFocused(WindowID id);              // the user or macOS focused it
    void windowTitleChanged(WindowID id, const std::string& title);
    void windowFrameChanged(WindowID id, const Box& b, bool byUser);
    void windowRefused(WindowID id, double minW, double minH); // sizes an app won't go below (0 = no news)
    void windowSettled(WindowID id, const Box& got); // the size an app really took after we placed it
    // Returns true when a bind consumed the key. key uses Hyprland names.
    bool handleKey(uint32_t mods, const std::string& key, bool pressed, bool isRepeat);
    // Mouse, in the same coordinates as window frames. button is a Linux code: 272 left, 273 right, 274 middle.
    // True when a bind took it, and then the app under the cursor shouldn't see it.
    bool handleButton(uint32_t mods, int button, bool pressed, double x, double y);
    void handleMotion(double x, double y);  // while dragging
    void handleHover(double x, double y);   // otherwise: input:follow_mouse
    bool handleScroll(uint32_t mods, bool up);
    // Stacks (Hyprland's groups)
    struct Drop { enum Kind { Back, Stack, Beside } kind = Back; WindowID target = 0; Box box; };
    Drop dropAt(WindowID id, double x, double y);                  // what letting go of its title bar here would do
    void titleDrop(WindowID id, const Box& now, double x, double y);
    void tabDrop(WindowID id, double x, double y);
    void showTab(WindowID id);
    std::vector<WindowID> groupOf(const Window& w) const;          // in the order of the tabs
    bool dragging() const { return m_drag.id != 0; }
    void endDrag();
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
    struct Group { std::vector<WindowID> members; WindowID front = 0; bool keep = false; }; // keep: stays with one window left
    std::map<int, Group> m_groups;
    int                  m_groupSerial = 0;
    bool                 m_hadBars = false;
    double               barHeight() const;
    Box                  barBox(const Window& front) const;
    std::vector<Window*> fellows(const Window& w);
    std::pair<double, double> leastSize(const Window& w);
    void                 setFront(Window& w);
    void                 detach(Window& w);
    void                 makeGroup(Window& w, bool keep);
    void                 addToGroup(Window& w, Window& onto);
    void                 toggleGroup(Window& w);
    std::string          groupDispatch(const std::string& name, const std::string& arg, Window* w);
    void                 updateGroups(const AnimationSpec& spec = {.enabled = false});
    bool                 shows(const Window& w) const { return !w.behind && visible(w); }
    void   arrange(int workspace, bool animate = true, const char* moveAnim = "windowsMove");
    void   growToMinimum(int workspace, const Monitor& m);
    void   arrangeMonitor(Monitor& m, bool animate = true);
    void   applyRules(Window& w);
    bool   matchRule(const WindowRule& r, const Window& w) const;
    void   focus(Window* w, bool warp = false);
    void   switchWorkspace(Monitor& m, int id);
    Box    slideOffset(const Monitor& m, const AnimationSpec& spec, int dir) const;
    void   moveToWorkspace(Window& w, int id, bool follow);
    bool   elsewhere(int workspace) const;            // has windows, on a Desktop that isn't showing
    bool   laidOut(int workspace) const;              // showing, or what a hidden Desktop will show
    WindowID admit(Window w, bool found);
    void   prepareDesktop(int workspace);             // make its hidden Desktop show this one
    bool   goToDesktopOf(int workspace);              // macOS only goes there by focusing a window
    int    workspaceForDesktop(int monitor, uint64_t desktop);
    void   settleOnDesktop(int workspace);            // it belongs to the Desktop its monitor shows now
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
    std::map<int, uint64_t>    m_desktopOf;               // ws id -> macOS Desktop
    std::map<std::pair<int, uint64_t>, std::pair<int, int>> m_shownOn; // monitor, Desktop -> workspace and special it showed last
    std::map<uint64_t, int>    m_wantedOn;                // Desktop -> workspace to show once macOS gets there
    std::map<int, std::string> m_specialNames;            // special ws id -> name
    WindowID                   m_focused = 0;
    int                        m_focusedMonitor = 0;
    int                        m_previousWorkspace = 0;
    uint64_t                   m_focusSerial = 0;
    std::string                m_submap;
    std::vector<Bind>          m_heldReleaseBinds;
    bool                       m_reloadPending = false;
    void                       runBind(const Bind& b);
    bool                       bindMatches(const Bind& b, uint32_t mods, const std::string& key) const;

    // SUPER+drag. A tiled window leaves the layout while it is carried and is tiled again where it is dropped.
    struct Drag {
        WindowID id = 0;
        bool     resize = false, started = false, wasTiled = false, left = false, top = false;
        int      button = 0;
        double   x0 = 0, y0 = 0, x = 0, y = 0; // where the button went down; last position
        Box      box, oldFloatBox;             // geometry at the start; to restore after a tiled drag
        bool     hadFloatBox = false;
    };
    Drag                       m_drag;
    WindowID                   m_hover = 0; // window the mouse was over last
    void                       raiseFloating(const Window& above);
    struct { int button = 0; double x = 0, y = 0; } m_press; // set while mouse binds run
    std::set<int>              m_heldButtons;                // presses we took, whose release is ours too
    std::chrono::steady_clock::time_point m_lastScroll{};
    void                       beginDrag(bool resize);
    void                       placeNow(Window& w);
    Window*                    windowUnder(double x, double y);
    Monitor*                   monitorAt(double x, double y);
};

} // namespace hm
