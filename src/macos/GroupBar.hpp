#pragma once
#include "core/Backend.hpp"
#include <functional>
#include <map>
#include <string>

namespace hm {

// The tabs above windows that share a tile, and the highlight that shows where a dragged window will go.
class GroupBars {
  public:
    std::function<void(WindowID)>                     select, close;
    std::function<void(WindowID, double x, double y)> drop; // a tab was pulled off and let go here

    void show(const std::vector<GroupBar>& bars, const AnimationSpec& spec);
    void follow(WindowID front, const Box& window); // the user is dragging this floating stack
    void raise();                                   // back above their windows, after those were raised
    void highlight(const Box& box, const std::string& label); // empty box: none
    std::vector<uint32_t> windowNumbers() const;    // for tests

  private:
    void step();
    struct Bar;
    std::map<int, std::shared_ptr<Bar>> m_bars;
    void*  m_highlight = nullptr; // NSPanel*, bridged
    Box    m_highlighted;
    bool   m_ticking = false;
};

} // namespace hm
