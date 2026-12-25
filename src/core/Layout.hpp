#pragma once
#include "Types.hpp"
#include "Window.hpp"
#include <any>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace hm {

class WindowManager;

// split by weight but respect minimums while they fit
std::vector<double> shareOut(double total, const std::vector<double>& weights, const std::vector<double>& mins);

// a layout only sets targets
// the window manager does the moving
class Layout {
  public:
    virtual ~Layout() = default;
    virtual const char* name() const = 0;
    // cursor is where the mouse is
    // drop means it was dragged there
    struct Cursor { double x = 0, y = 0; bool drop = false; };
    virtual void        add(WindowManager& wm, Window& w, Window* focused, const Cursor* cursor = nullptr) = 0;
    virtual void        remove(WindowManager& wm, Window& w) = 0;
    virtual void        arrange(WindowManager& wm, int workspace, const Box& area) = 0;
    virtual void        swap(WindowManager& wm, Window& a, Window& b) = 0;
    virtual std::optional<Box> tile(WindowID id) { return std::nullopt; } // its tile if the layout knows
    virtual void        rename(WindowID from, WindowID to) = 0; // another window takes its place
    // copy of a workspace to go back to later
    // now gives the window that has the place today
    using Now = std::function<WindowID(WindowID)>;
    virtual std::any    keep(int workspace) = 0;
    virtual void        putBack(int workspace, const std::any& kept, const Now& now) = 0;
    // the same copy as one line of text and back
    // read gives an empty any when it makes no sense
    virtual std::string write(const std::any& kept) const = 0;
    virtual std::any    read(const std::string& text) const = 0;
    bool                trial = false; // only trying something out so remember nothing
    // beside is the neighbour that way
    virtual void        moveInDirection(WindowManager& wm, Window& w, Window* beside, char dir, const Box& area) { if (beside) swap(wm, w, *beside); }
    virtual bool        movesAtEdge() const { return false; } // still does something at the screen edge
    // leave means go to the next monitor
    enum class Move { Default, Done, Leave };
    virtual Move        moveOwnWay(WindowManager& wm, Window& w, char dir) { return Move::Default; }
    virtual bool        cycles() const { return false; }      // picks its own next window
    virtual bool        fitsMinimums() const { return false; } // handles minimum sizes itself
    virtual std::vector<WindowID> order(int workspace) = 0;
    // returns true if it needs arranging
    // soft is hover and click is a real click
    enum class Focus { Hard, Click, Soft };
    virtual bool        focused(WindowManager& wm, Window& w, Focus how) { return false; }
    virtual void        resizeActive(WindowManager& wm, Window& w, double dx, double dy) {}
    // resize from the given edges
    virtual void        dragEdges(WindowManager& wm, Window& w, bool left, bool top, double dx, double dy) {}
    virtual std::string message(WindowManager& wm, Window* focused, const std::string& msg) { return "unknown layoutmsg"; }
    virtual std::string toggleSplit(WindowManager& wm, Window& w) { return "togglesplit is a dwindle dispatcher"; }
    virtual std::string swapSplit(WindowManager& wm, Window& w) { return "swapsplit is a dwindle dispatcher"; }
};

std::unique_ptr<Layout> makeDwindleLayout();
std::unique_ptr<Layout> makeMasterLayout();
std::unique_ptr<Layout> makeScrollingLayout();
std::unique_ptr<Layout> makeMonocleLayout();

} // namespace hm
