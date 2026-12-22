#pragma once
#include "core/Backend.hpp"
#include <atomic>
#include <map>
#include <memory>
#include <vector>

namespace hm {

// border panels sit right behind their window and are a bit bigger
class Borders {
  public:
    void show(const std::vector<Border>& borders, const AnimationSpec& spec);
    void poke(); // follow the windows until they stop
    void stepped(); // same but from the mover thread
    std::vector<uint32_t> windowNumbers() const; // for tests

  private:
    struct Line;
    bool step();
    void watch();
    void place(Line& l);
    void order();
    std::map<WindowID, std::shared_ptr<Line>> m_lines;
    std::atomic<bool> m_asked = false;
    bool   m_ticking = false;
    double m_moved = 0, m_ordered = 0; // last move and last restack
};

} // namespace hm
