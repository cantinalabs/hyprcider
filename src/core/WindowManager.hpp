#pragma once
#include "Backend.hpp"
#include "Config.hpp"
#include "Layout.hpp"
#include "Window.hpp"
#include <array>
#include <chrono>
#include <functional>
#include <map>
#include <set>
#include <memory>
#include <optional>
#include <string>
#include <utility>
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
    ~WindowManager();
    WindowManager(const WindowManager&) = delete;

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
    // A volume, brightness or play key whose bind does what macOS does with it anyway, or that has none.
    bool mediaKeyIsSystems(uint32_t mods, const std::string& key) const;
    // Returns true when a bind consumed the key. key uses Hyprland names.
    // phys is what the key would be on a US keyboard, for binds on key codes; "" when that is key itself.
    bool handleKey(uint32_t mods, const std::string& key, bool pressed, bool isRepeat, const std::string& phys = "");
    void forgetKeys() { m_held.clear(); m_downKeys.clear(); m_downMods.clear(); ++m_longPress; } // we may have missed some coming up
    // Mouse, in the same coordinates as window frames. button is a Linux code: 272 left, 273 right, 274 middle.
    // True when a bind took it, and then the app under the cursor shouldn't see it.
    bool killMode = false; // hyprctl kill: the next click ends the app under it
    bool handleButton(uint32_t mods, int button, bool pressed, double x, double y);
    void handleMotion(double x, double y);  // while dragging
    void layoutSwitched(const std::string& name) { emit("activelayout", "macos-keyboard," + name); }
    bool visible(const Window& w) const;
    int  focusHistory(const Window& w) const; // 0: has the focus, 1: had it before that, ...
    bool displaysOn() const { return m_displaysOn; }
    const char* layoutNameOf(int workspace) { return layoutFor(workspace)->name(); }
    bool persistent(int workspace) const { return ruleFor(workspace).persistent.value_or(false); }
    std::string getProp(const Window& w, const std::string& prop, bool json) const;
    std::string decorations(const Window& w, bool json) const;
    void handleHover(double x, double y);   // otherwise: input:follow_mouse
    bool handleScroll(uint32_t mods, bool up);
    bool handleWheel(uint32_t mods, const std::string& key); // mouse_up, mouse_down, mouse_left, mouse_right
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
    void applyConfig();                           // options and rules as they are now, on every window
    // hyprland.lua can ask for a reload, or change options and rules, from inside a bind; that is acted on once the Lua call returns.
    void configChanged() { m_applyPending = true; }
    void flushPending() {
        if (std::exchange(m_reloadPending, false)) reloadConfig();
        else if (std::exchange(m_applyPending, false)) applyConfig();
    }
    void quitting();                              // exec-shutdown
    void startup();                               // exec-once etc.

    // ---- dispatchers (hyprctl dispatch NAME ARG and binds)
    std::string dispatch(const std::string& name, const std::string& arg);
    // The same for a window other than the focused one, as hyprland.lua's { window = ... } asks.
    std::string dispatchOn(const std::string& window, const std::string& name, const std::string& arg);
    Window*     selectWindow(const std::string& selector); // class:..., title:..., address:0x..., activewindow, ...
    Monitor*    selectMonitor(const std::string& selector); // name, id, desc:..., l/r/u/d, +1, current
    Monitor*    monitorAt(double x, double y);
    bool        matchProp(std::string prop, const std::string& val, const Window& w) const;
    static bool hasTag(const Window& w, const std::string& tag);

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
    WorkspaceRule                       ruleFor(int workspace) const; // all that match, later ones on top
    double                              borderOn(int workspace) const;

    // ---- used by layouts
    Window*      window(WindowID id);
    std::vector<Window*> tiledOn(int workspace);
    Box          applyGaps(const Box& nodeBox, const Box& area) const;
    Box          layoutArea(int workspace);                 // the room its tiles share, outer gaps included
    std::array<double, 4> gapsIn(int workspace) const, gapsOut(int workspace) const;
    std::string  layoutOption(int workspace, const std::string& key, const std::string& option) const; // layoutopt of a workspace rule, or the option
    // Where to put a window whose place may be off the screen: macOS would show it on the next monitor.
    Box          inView(const Box& b, Window& w);
    void         retile(int workspace) { arrange(workspace); }
    void         focusFromLayout(WindowID id, Layout::Focus how, bool warp);
    // Smallest tile (gaps included) this window fits in. The flags say which edges of the area it touches.
    struct Edges { bool t = false, r = false, b = false, l = false; };
    std::pair<double, double> minTile(WindowID id, Edges e);

    // events: name, data  (written as name>>data on socket2)
    std::function<void(const std::string&, const std::string&)> onEvent;

  private:
    friend struct LuaApi; // hyprland.lua's objects
    Window               m_gone; // the last one that closed
    struct Group { std::vector<WindowID> members; WindowID front = 0; bool keep = false, locked = false, denied = false; }; // keep: stays with one window left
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
    bool                 takesNew(const Window& front, const Window& w) const; // may w join front's group on its own?
    std::string          groupDispatch(const std::string& name, const std::string& arg, Window* w);
    void                 updateGroups(const AnimationSpec& spec = {.enabled = false});
    bool                 shows(const Window& w) const { return !w.behind && visible(w); }
    void   arrange(int workspace, bool animate = true, const char* moveAnim = "windowsMove");
    void   growToMinimum(int workspace, const Monitor& m);
    void   arrangeMonitor(Monitor& m, bool animate = true);
    void   applyRules(Window& w);
    void   applyDynamicRules(Window& w);
    void   placeFloating(Window& w, const std::string& size, const std::string& move, bool center);
    int    ruleTarget(const WorkspaceRule& r) const;
    Monitor* boundMonitor(int workspace);
    void   applyWorkspaceNames();
    void   createdEmpty(int workspace);
    void   applyReserved();
    std::map<std::string, std::pair<double, double>> m_sizes; // persistent_size: class -> size it last had
    int    m_gapsFor = 0;                             // the workspace being laid out
    bool   matchRule(const WindowRule& r, const Window& w) const;
    void   focus(Window* w, bool warp = false, bool keepHistory = false);
    void   focusMonitor(Monitor& m);
    void   setFloating(Window& w, bool floating);
    void   setFullscreen(Window& w, int mode, int client);
    void   showWorkspaceOf(const Window& w);
    void   moveInDirection(Window& w, char dir, bool silent);
    void   moveWorkspaceToMonitor(int ws, Monitor& to);
    void   swapActiveWorkspaces(Monitor& a, Monitor& b);
    void   toggleSpecial(Monitor& m, int id);
    Window* lastFocusedOn(int workspace);
    Window* cycle(Window& from, bool prev, std::optional<bool> floating, bool anyVisible, bool byHistory);
    void   applyTag(Window& w, const std::string& tag);
    void   swapWindows(Window& a, Window& b);
    std::string setProp(Window& w, const std::string& prop, const std::string& value);
    std::vector<Layout*> allLayouts() { return {m_dwindle.get(), m_master.get(), m_scrolling.get(), m_monocle.get()}; }
    int    namedWorkspace(const std::string& name);
    bool   isForeign(int workspace, const Monitor& m) const; // bound to another monitor
    bool   matchesWorkspace(const std::string& selector, int workspace) const;
    Monitor* monitorInDirection(const Monitor& from, char dir);
    Box    tileOf(const Window& w);
    Window* inDirection(const Box& from, int workspace, int monitor, char dir, WindowID ignore, bool floating);
    void   switchWorkspace(Monitor& m, int id);
    Box    slideOffset(const Monitor& m, const AnimationSpec& spec, int dir) const;
    void   moveToWorkspace(Window& w, int id, bool follow);
    bool   elsewhere(int workspace) const;            // has windows, on a Desktop that isn't showing
    bool   laidOut(int workspace) const;              // showing, or what a hidden Desktop will show
    WindowID admit(Window w, bool found);
    void joinGroup(Window& w, Window& onto) { addToGroup(w, onto); emit("moveintogroup", hexAddr(w.id)); }
    std::string execute(const std::string& line); // a command, maybe with [rules] before it
    std::vector<std::pair<std::string, std::string>> takeExecRules(const Window& w);
    struct Starting { std::vector<std::pair<std::string, std::string>> rules; Started what; std::chrono::steady_clock::time_point until; };
    std::vector<Starting> m_starting;
    void   prepareDesktop(int workspace);             // make its hidden Desktop show this one
    bool   goToDesktopOf(int workspace);              // macOS only goes there by focusing a window
    int    workspaceForDesktop(int monitor, uint64_t desktop);
    void   settleOnDesktop(int workspace);            // it belongs to the Desktop its monitor shows now
    int    resolveWorkspace(const std::string& arg, Monitor& m, bool* isSpecial = nullptr);
    int    specialIdFor(const std::string& name);
    Window* neighbour(const Window& from, char dir);
    void   emit(const std::string& n, const std::string& d);
    void   windowEvent(const char* name, const Window& w); // one that only hyprland.lua hears of
    void   emitActive();
    void   updateBorders();
    double borderSizeOf(const Window& w) const;
    Gradient borderColorOf(const Window& w, bool active) const;
    Gradient borderColorOf(const Window& w) const;
    std::vector<Border> m_borders;
    Monitor& monitorFor(int workspace);
    Box    areaFor(const Monitor& m) const;

    Config&                    m_cfg;
    IBackend&                  m_backend;
    std::unique_ptr<Layout>    m_dwindle = makeDwindleLayout(), m_master = makeMasterLayout(), m_scrolling = makeScrollingLayout(), m_monocle = makeMonocleLayout();
    std::map<int, Layout*>     m_layoutOf;                // the layout that holds a workspace's windows
    Layout::Focus              m_focusHow = Layout::Focus::Hard;
    bool                       scrollTo(Window& w);       // lets the layout bring it into view
    std::map<WindowID, Window> m_windows;
    std::vector<Monitor>       m_monitors;
    std::map<int, int>         m_workspaceMonitor;        // ws id -> monitor id
    std::map<int, uint64_t>    m_desktopOf;               // ws id -> macOS Desktop
    std::map<std::pair<int, uint64_t>, std::pair<int, int>> m_shownOn; // monitor, Desktop -> workspace and special it showed last
    std::map<uint64_t, int>    m_wantedOn;                // Desktop -> workspace to show once macOS gets there
    std::map<int, std::string> m_specialNames;            // special ws id -> name
    std::map<int, std::string> m_names;                   // numbered workspaces that were renamed
    WindowID                   m_focused = 0;
    int                        m_focusedMonitor = 0;
    int                        m_previousWorkspace = 0;
    std::map<int, int>         m_previousOn;              // monitor -> workspace it showed before
    WindowID                   m_actOn = 0;               // the window dispatchOn is about
    WindowID                   m_lastSwapped = 0;         // swapnext goes on from here
    bool                       m_groupsLocked = false, m_displaysOn = true;
    WindowID                   m_urgent = 0;              // asked for attention
    uint64_t                   m_focusSerial = 0;
    std::string                m_submap;
    std::string                setSubmap(const std::string& name);
    struct Held { // a key that is down
        std::string           key;
        uint32_t              mods = 0;
        std::string           submap;
        double                x = 0, y = 0;
        bool                  taken = false, shadowed = false; // a bind used it; another key went down after it
        std::vector<uint64_t> special; // binds that also want its release
    };
    std::vector<Held>          m_held;
    std::set<std::string>      m_downMods, m_downKeys;
    uint64_t                   m_longPress = 0;           // counts key events: a long press ends with the next one
    struct { std::string key, phys; uint32_t mods = 0; int state = -1; } m_event; // what runs the current bind; state 1 down, 0 up
    bool                       onInput(uint32_t mods, const std::string& key, const std::string& phys, bool pressed, bool isRepeat, double x, double y);
    bool                       keyMatches(const Bind& b, const std::string& key, const std::string& phys) const;
    bool                       submapMatches(const Bind& b) const;
    int                        chordMatches(const Bind& b) const;
    bool                       m_reloadPending = false, m_applyPending = false;
    struct Ran { bool ok = true, pass = false; };
    Ran                        runBind(const Bind& b);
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
};

bool   truthy(const std::string& v);
bool   regexFull(const std::string& pattern, const std::string& text);
char   dirOf(const std::string& s); // l, r, u, d, or 0
std::string plainName(std::string s);
std::optional<double> evaluate(const std::string& text, double full, const std::map<std::string, double>& vars);
double parseLen(const std::string& s, double ref);

} // namespace hm
