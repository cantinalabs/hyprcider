#pragma once
#include "core/Backend.hpp"
#include <functional>
#include <map>
#include <string>

namespace hm {

// tab bars and the drop highlight
class GroupBars {
  public:
    std::function<void(WindowID)>                     select, close;
    std::function<void(WindowID, double x, double y)> drop; // tab was dropped here

    void show(const std::vector<GroupBar>& bars, const AnimationSpec& spec);
    void follow(WindowID front, const Box& window); // follow a dragged floating stack
    void raise();                                   // back above their windows
    void highlight(const Box& box, const std::string& label); // empty hides it
    std::vector<uint32_t> windowNumbers() const;    // for tests

  private:
    void step();
    struct Bar;
    std::map<int, std::shared_ptr<Bar>> m_bars;
    void*  m_highlight = nullptr; // nspanel
    Box    m_highlighted;
    bool   m_ticking = false;
};

} // namespace hm
