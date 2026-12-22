#pragma once
#include "Types.hpp"
#include "Window.hpp"
#include <memory>
#include <string>
#include <vector>

namespace hm {

class WindowManager;

// Divides `total` by weight, but gives nobody less than their minimum while it all fits.
// When it can't fit, sizes are in proportion to the minimums (the windows then overlap).
std::vector<double> shareOut(double total, const std::vector<double>& weights, const std::vector<double>& mins);

// Hyprland's two built-in tiled layouts. A layout only computes w.target for
// the tiled windows of one workspace; the WindowManager turns targets into
// (animated) frame changes.
class Layout {
  public:
    virtual ~Layout() = default;
    virtual const char* name() const = 0;
    virtual void        add(WindowManager& wm, Window& w, Window* focused) = 0;
    virtual void        remove(WindowManager& wm, Window& w) = 0;
    virtual void        arrange(WindowManager& wm, int workspace, const Box& area) = 0;
    virtual void        swap(WindowManager& wm, Window& a, Window& b) = 0;
    virtual void        resizeActive(WindowManager& wm, Window& w, double dx, double dy) {}
    virtual std::string message(WindowManager& wm, Window* focused, const std::string& msg) { return "unknown layoutmsg"; }
    virtual std::string toggleSplit(WindowManager& wm, Window& w) { return "togglesplit is a dwindle dispatcher"; }
    virtual std::string swapSplit(WindowManager& wm, Window& w) { return "swapsplit is a dwindle dispatcher"; }
};

// Each WindowManager owns its own layouts.
std::unique_ptr<Layout> makeDwindleLayout();
std::unique_ptr<Layout> makeMasterLayout();

} // namespace hm
