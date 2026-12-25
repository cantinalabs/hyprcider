#pragma once
#include "Backend.hpp"
#include "Config.hpp"
#include "Layout.hpp"
#include "Window.hpp"
#include <any>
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

// hidden windows wait in a bottom corner with a sliver showing
// picks a corner with no monitor next to it
Box parkedFrame(const Monitor& m, const std::vector<Monitor>& all, const Box& size);

// all the hyprland logic that doesnt need macos
class WindowManager {
  public:
    WindowManager(Config& cfg, IBackend& backend);
    ~WindowManager();
    WindowManager(const WindowManager&) = delete;

    // from the platform
    void setMonitors(std::vector<Monitor> mons);
    void windowOpened(Window w);
    // windows that were open already so no animation
    void windowsFound(std::vector<Window> found);
    void windowClosed(WindowID id);
    void leaveAlone(const std::string& bundleID); // stop managing its windows
    void windowReplaced(WindowID old, WindowID now, const std::string& title, const Box& frame); // native tab switch
    // desktops
    void desktopChanged(int monitor, uint64_t desktop);             // user switched desktops
    void windowOnDesktop(WindowID id, int monitor, uint64_t desktop); // a window turned up on this desktop
    uint64_t desktopOf(int workspace) const { auto it = m_desktopOf.find(workspace); return it == m_desktopOf.end() ? 0 : it->second; }
    void windowFocused(WindowID id);              // the user or macos focused it
    void windowTitleChanged(WindowID id, const std::string& title);
    void windowFrameChanged(WindowID id, const Box& b, bool byUser);
    void windowRefused(WindowID id, double minW, double minH); // minimum size or 0
    void windowLimited(WindowID id, const Box& asked, const Box& got, bool fixed = false); // the app wont grow to that
    void windowSettled(WindowID id, const Box& got); // size it really took
    // let macos handle the media key itself
    bool mediaKeyIsSystems(uint32_t mods, const std::string& key) const;
    // true if a bind took the key
    // phys is the us key for code binds
    bool handleKey(uint32_t mods, const std::string& key, bool pressed, bool isRepeat, const std::string& phys = "");
    void forgetKeys() { m_held.clear(); m_downKeys.clear(); m_downMods.clear(); ++m_longPress; } // we may have missed some releases
    // 272 left 273 right 274 middle
    // true if a bind took it
    bool killMode = false; // next click kills the app
    bool handleButton(uint32_t mods, int button, bool pressed, double x, double y);
    void handleMotion(double x, double y);  // while dragging
    void layoutSwitched(const std::string& name) { emit("activelayout", "macos-keyboard," + name); }
    bool visible(const Window& w) const;
    int  focusHistory(const Window& w) const; // 0 is the focused one
    bool displaysOn() const { return m_displaysOn; }
    const char* layoutNameOf(int workspace) { return layoutFor(workspace)->name(); }
    bool persistent(int workspace) const { return ruleFor(workspace).persistent.value_or(false); }
    std::string getProp(const Window& w, const std::string& prop, bool json) const;
    std::string decorations(const Window& w, bool json) const;
    void handleHover(double x, double y);   // follow mouse
    bool handleScroll(uint32_t mods, bool up);
    bool handleWheel(uint32_t mods, const std::string& key);
    // stacks
    struct Drop { enum Kind { Back, Stack, Beside } kind = Back; WindowID target = 0; Box box; };
    Drop dropAt(WindowID id, double x, double y);                  // where it would go if dropped now
    void titleDrop(WindowID id, const Box& now, double x, double y);
    void tabDrop(WindowID id, double x, double y);
    void showTab(WindowID id);
    std::vector<WindowID> groupOf(const Window& w) const;          // in tab order
    bool dragging() const { return m_drag.id != 0; }
    void endDrag();
    void reloadConfig();
    void reloadAndRetile();                       // also puts back windows that drifted off their tile
    void retileAll() { for (auto& m : m_monitors) arrangeMonitor(m); }
    void applyConfig();                           // apply options and rules to every window
    // keeps windows clear of a bar until its process ends
    // top bottom left right on one monitor or on all without a name
    void reserve(pid_t pid, const std::string& monitor, const std::array<double, 4>& space);
    void wantsAttention(pid_t pid);               // an app asks to be looked at
    std::pair<Gradient, Gradient> colors() const; // of borders on the focused monitor
    // reloads and option changes from lua wait until it returns
    void configChanged() { m_applyPending = true; }
    void flushPending() {
        if (std::exchange(m_reloadPending, false)) reloadConfig();
        else if (std::exchange(m_applyPending, false)) applyConfig();
    }
    void wallpaperChanged(int monitor, const std::vector<uint32_t>& pixels); // empty when it cant be read
    // leaves windows where they are until its turned on again
    void pause(bool on);
    bool paused() const { return m_paused; }
    // the arrangement as text to find it again after a restart
    std::string session();
    // call it before the windows are found
    // same login means window ids are still the same
    void remember(const std::string& text, bool sameLogin);
    bool stillReturning();                        // windows may still come back after a login
    // what a workspace looks like even when hidden
    std::map<WindowID, Box> plan(int workspace);
    std::vector<WindowID> search(const std::string& query) const; // best first
    // true if something is set for it
    // dir is l r u d or i and o for a pinch
    bool gesture(int fingers, char dir, uint32_t mods, bool run = true);
    void quitting();                              // runs exec-shutdown
    void startup();                               // runs exec-once

    // dispatchers
    std::string dispatch(const std::string& name, const std::string& arg);
    // same but for a given window
    std::string dispatchOn(const std::string& window, const std::string& name, const std::string& arg);
    Window*     selectWindow(const std::string& selector);
    Monitor*    selectMonitor(const std::string& selector);
    Monitor*    monitorAt(double x, double y);
    bool        matchProp(std::string prop, const std::string& val, const Window& w) const;
    static bool hasTag(const Window& w, const std::string& tag);

    // for hyprctl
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
    WorkspaceRule                       ruleFor(int workspace) const; // later ones are on top
    double                              borderOn(int workspace) const;

    // used by the layouts
    Window*      window(WindowID id);
    std::vector<Window*> tiledOn(int workspace);
    Box          applyGaps(const Box& nodeBox, const Box& area) const;
    Box          layoutArea(int workspace);                 // area shared by its tiles
    std::array<double, 4> gapsIn(int workspace) const, gapsOut(int workspace) const;
    std::string  layoutOption(int workspace, const std::string& key, const std::string& option) const; // from the workspace rule or the option
    // macos would push it to the next monitor
    Box          inView(const Box& b, Window& w);
    Strip        stripOf(const Monitor& m, const Box& from, const Box& to) const;
    void         retile(int workspace) { arrange(workspace); }
    void         focusFromLayout(WindowID id, Layout::Focus how, bool warp);
    // smallest tile it fits in with gaps
    struct Edges { bool t = false, r = false, b = false, l = false; };
    std::pair<double, double> minTile(WindowID id, Edges e);
    // biggest size that is known for its room or 0
    std::pair<double, double> mostSize(const Window& w) const;
    Box          fitMost(const Box& room, Window& w); // centered if it cant fill it

    // socket2 events
    std::function<void(const std::string&, const std::string&)> onEvent;

  private:
    friend struct LuaApi; // lua objects
    Window               m_gone; // last closed
    struct Group { std::vector<WindowID> members; WindowID front = 0; bool keep = false, locked = false, denied = false; }; // keep it even with one window left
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
    bool                 takesNew(const Window& front, const Window& w) const; // can w join by itself
    std::string          groupDispatch(const std::string& name, const std::string& arg, Window* w);
    void                 updateGroups(const AnimationSpec& spec = {.enabled = false});
    bool                 shows(const Window& w) const { return !w.behind && visible(w); }
    void   arrange(int workspace, bool animate = true, const char* moveAnim = "windowsMove");
    bool   m_paused = false;
    void   stayPut(int workspace, const Monitor& m);  // targets while paused
    std::map<WindowID, Box> tryOut(int workspace, Window* extra, const Layout::Cursor* cursor);
    std::optional<Box> landing(Window& w, double x, double y); // of a carried window
    std::set<WindowID> m_unmanaged;
    WindowID           m_loose = 0;                   // unmanaged window with the focus
    void   swipeWorkspace(Monitor& m, int by);
    // what was open before a restart
    struct Session;
    std::shared_ptr<Session> m_session;
    bool   m_sessionBegun = false;
    std::optional<size_t> returning(const Window& w);
    void   takeBack(const std::vector<size_t>& which, bool start);
    // display setups
    struct Kept { std::any state; std::map<WindowID, WindowID> now; }; // now is who took over since
    std::map<std::pair<int, Layout*>, Kept> m_kept;
    std::map<int, std::string> m_homes;               // workspace to the display it left
    std::map<std::string, int> m_lastShown;           // and what that display showed
    bool     m_switching    = false;                  // waiting for macos to settle
    uint64_t m_switchSerial = 0;
    void   carryOver(std::vector<Monitor>& mons);
    int    welcomeBack(const Monitor& m, const std::set<int>& used);
    void   displaysChanged(bool first);
    void   switchSetup();
    void   putBack(int workspace, Layout& l, const Kept& kept);
    void   renamed(WindowID from, WindowID to);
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
    std::map<pid_t, std::map<std::string, std::array<double, 4>>> m_bars; // by the process that asked and monitor
    std::pair<Gradient, Gradient> m_colors;
    void   seen(Window& w) { w.urgent = false; if (m_urgent == w.id) m_urgent = 0; }
    std::map<std::string, std::pair<double, double>> m_sizes; // for persistent_size
    int    m_gapsFor = 0;                             // workspace being laid out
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
    bool   elsewhere(int workspace) const;            // has windows on a hidden desktop
    bool   laidOut(int workspace) const;              // showing now or once its desktop does
    WindowID admit(Window w, bool found);
    void joinGroup(Window& w, Window& onto) { addToGroup(w, onto); emit("moveintogroup", hexAddr(w.id)); }
    std::string execute(const std::string& line); // command with optional rules
    std::vector<std::pair<std::string, std::string>> takeExecRules(const Window& w);
    struct Starting { std::vector<std::pair<std::string, std::string>> rules; Started what; std::chrono::steady_clock::time_point until; };
    std::vector<Starting> m_starting;
    void   prepareDesktop(int workspace);             // show this one on its hidden desktop
    bool   goToDesktopOf(int workspace);              // macos only switches by focusing a window
    int    workspaceForDesktop(int monitor, uint64_t desktop);
    void   settleOnDesktop(int workspace);            // belongs to the current desktop
    int    resolveWorkspace(const std::string& arg, Monitor& m, bool* isSpecial = nullptr);
    int    specialIdFor(const std::string& name);
    Window* neighbour(const Window& from, char dir);
    void   emit(const std::string& n, const std::string& d);
    void   windowEvent(const char* name, const Window& w); // lua only event
    void   emitActive();
    void   updateBorders();
    double borderSizeOf(const Window& w) const;
    Gradient borderColorOf(const Window& w, bool active) const;
    Gradient borderColorOf(const Window& w) const;
    std::vector<Border> m_borders;
    std::map<int, PictureColors> m_wallpaper; // per monitor
    Monitor& monitorFor(int workspace);
    Box    areaFor(const Monitor& m) const;

    Config&                    m_cfg;
    IBackend&                  m_backend;
    std::unique_ptr<Layout>    m_dwindle = makeDwindleLayout(), m_master = makeMasterLayout(), m_scrolling = makeScrollingLayout(), m_monocle = makeMonocleLayout();
    std::map<int, Layout*>     m_layoutOf;
    Layout::Focus              m_focusHow = Layout::Focus::Hard;
    bool                       scrollTo(Window& w);       // lets the layout scroll to it
    std::map<WindowID, Window> m_windows;
    std::vector<Monitor>       m_monitors;
    std::map<int, int>         m_workspaceMonitor;        // workspace to monitor
    std::map<int, uint64_t>    m_desktopOf;               // workspace to desktop
    std::map<std::pair<int, uint64_t>, std::pair<int, int>> m_shownOn; // what each desktop showed last
    std::map<uint64_t, int>    m_wantedOn;                // show this once macos gets there
    std::map<int, std::string> m_specialNames;            // special workspace names
    std::map<int, std::string> m_names;                   // renamed workspaces
    WindowID                   m_focused = 0;
    int                        m_focusedMonitor = 0;
    int                        m_previousWorkspace = 0;
    std::map<int, int>         m_previousOn;              // previous workspace per monitor
    WindowID                   m_actOn = 0;               // window dispatchOn is for
    WindowID                   m_lastSwapped = 0;         // where swapnext continues
    bool                       m_groupsLocked = false, m_displaysOn = true;
    WindowID                   m_urgent = 0;              // wants attention
    uint64_t                   m_focusSerial = 0;
    std::string                m_submap;
    std::string                setSubmap(const std::string& name);
    struct Held { // a key that is down
        std::string           key;
        uint32_t              mods = 0;
        std::string           submap;
        double                x = 0, y = 0;
        bool                  taken = false, shadowed = false; // used by a bind or followed by another key
        std::vector<uint64_t> special; // binds waiting for its release
    };
    std::vector<Held>          m_held;
    std::set<std::string>      m_downMods, m_downKeys;
    uint64_t                   m_longPress = 0;           // any key event ends a long press
    struct { std::string key, phys; uint32_t mods = 0; int state = -1; } m_event; // the bind being run
    bool                       onInput(uint32_t mods, const std::string& key, const std::string& phys, bool pressed, bool isRepeat, double x, double y);
    bool                       keyMatches(const Bind& b, const std::string& key, const std::string& phys) const;
    bool                       submapMatches(const Bind& b) const;
    int                        chordMatches(const Bind& b) const;
    bool                       m_reloadPending = false, m_applyPending = false;
    struct Ran { bool ok = true, pass = false; };
    Ran                        runBind(const Bind& b);
    bool                       bindMatches(const Bind& b, uint32_t mods, const std::string& key) const;

    // a carried window leaves the layout until its dropped
    struct Drag {
        WindowID id = 0;
        bool     resize = false, started = false, wasTiled = false, left = false, top = false;
        int      button = 0;
        double   x0 = 0, y0 = 0, x = 0, y = 0; // where it started and where it is
        Box      box, oldFloatBox;             // to restore after the drag
        bool     hadFloatBox = false;
    };
    Drag                       m_drag;
    WindowID                   m_hover = 0; // last window under the mouse
    void                       raiseFloating(const Window& above);
    struct { int button = 0; double x = 0, y = 0; } m_press; // set while mouse binds run
    std::set<int>              m_heldButtons;                // presses we took
    std::chrono::steady_clock::time_point m_lastScroll{};
    void                       beginDrag(bool resize);
    void                       placeNow(Window& w);
    Window*                    windowUnder(double x, double y);
};

bool   truthy(const std::string& v);
bool   regexFull(const std::string& pattern, const std::string& text);
char   dirOf(const std::string& s); // l r u d or 0
std::string plainName(std::string s);
std::optional<double> evaluate(const std::string& text, double full, const std::map<std::string, double>& vars);
double parseLen(const std::string& s, double ref);

} // namespace hm
