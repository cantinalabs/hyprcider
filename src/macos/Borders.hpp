#pragma once
#include "core/Backend.hpp"
#include <atomic>
#include <map>
#include <memory>
#include <vector>

namespace hm {

// Hyprland's coloured borders. Each is a click-through panel of ours right behind its window, a
// little bigger than it, so that only the edge shows and it always fits the window's own corners.
class Borders {
  public:
    void show(const std::vector<Border>& borders, const AnimationSpec& spec);
    void poke(); // windows may be about to move: keep up with them until they rest
    void stepped(); // the same, from the thread that has just moved some
    std::vector<uint32_t> windowNumbers() const; // for tests

  private:
    struct Line;
    bool step();
    void place(Line& l);
    void order();
    std::map<WindowID, std::shared_ptr<Line>> m_lines;
    std::atomic<bool> m_asked = false;
    bool   m_ticking = false;
    double m_moved = 0, m_ordered = 0; // when one last did; when they were last put behind their windows
};

} // namespace hm
