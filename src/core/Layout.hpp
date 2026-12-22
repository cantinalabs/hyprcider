#pragma once
#include "Types.hpp"
#include "Window.hpp"
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace hm {

class WindowManager;

// Divides `total` by weight, but gives nobody less than their minimum while it all fits.
// When it can't fit, sizes are in proportion to the minimums (the windows then overlap).
std::vector<double> shareOut(double total, const std::vector<double>& weights, const std::vector<double>& mins);

// Hyprland's built-in tiled layouts: dwindle, master, scrolling and monocle. A layout only computes w.target for
// the tiled windows of one workspace; the WindowManager turns targets into
// (animated) frame changes.
class Layout {
  public:
    virtual ~Layout() = default;
    virtual const char* name() const = 0;
    // cursor: where the mouse is, if known. drop: the window was dragged there, so it goes where the
    // cursor is rather than next to the focused window.
    struct Cursor { double x = 0, y = 0; bool drop = false; };
    virtual void        add(WindowManager& wm, Window& w, Window* focused, const Cursor* cursor = nullptr) = 0;
    virtual void        remove(WindowManager& wm, Window& w) = 0;
    virtual void        arrange(WindowManager& wm, int workspace, const Box& area) = 0;
    virtual void        swap(WindowManager& wm, Window& a, Window& b) = 0;
    virtual std::optional<Box> tile(WindowID id) { return std::nullopt; } // its place, gaps included, if the layout knows
    virtual void        rename(WindowID from, WindowID to) = 0; // another window takes over this one's place
    // movewindow within the workspace. beside: the window that way, if any.
    virtual void        moveInDirection(WindowManager& wm, Window& w, Window* beside, char dir, const Box& area) { if (beside) swap(wm, w, *beside); }
    virtual bool        movesAtEdge() const { return false; } // moving on at the edge of the screen still does something
    // A layout that moves windows its own way: Leave means on to the next monitor.
    enum class Move { Default, Done, Leave };
    virtual Move        moveOwnWay(WindowManager& wm, Window& w, char dir) { return Move::Default; }
    virtual bool        cycles() const { return false; }      // has its own idea of the next window
    virtual bool        fitsMinimums() const { return false; } // deals with apps that won't get small itself
    virtual std::vector<WindowID> order(int workspace) = 0;   // first to last
    // The window got the focus. True when that moved things, so the workspace has to be arranged again.
    // Soft: the mouse merely went over it. Click: it was clicked or macOS chose it.
    enum class Focus { Hard, Click, Soft };
    virtual bool        focused(WindowManager& wm, Window& w, Focus how) { return false; }
    virtual void        resizeActive(WindowManager& wm, Window& w, double dx, double dy) {}
    // Mouse resize: move the window's left or right and top or bottom edge by dx, dy.
    virtual void        dragEdges(WindowManager& wm, Window& w, bool left, bool top, double dx, double dy) {}
    virtual std::string message(WindowManager& wm, Window* focused, const std::string& msg) { return "unknown layoutmsg"; }
    virtual std::string toggleSplit(WindowManager& wm, Window& w) { return "togglesplit is a dwindle dispatcher"; }
    virtual std::string swapSplit(WindowManager& wm, Window& w) { return "swapsplit is a dwindle dispatcher"; }
};

// Each WindowManager owns its own layouts.
std::unique_ptr<Layout> makeDwindleLayout();
std::unique_ptr<Layout> makeMasterLayout();
std::unique_ptr<Layout> makeScrollingLayout();
std::unique_ptr<Layout> makeMonocleLayout();

} // namespace hm
