#pragma once
#include "core/Backend.hpp"
#include <atomic>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <vector>

namespace hm {

// border panels sit right behind their window and are a bit bigger
class Borders {
  public:
    void show(const std::vector<Border>& borders, const AnimationSpec& spec);
    void poke(); // follow the windows until they stop
    void stepped(); // same but from the mover thread
    void resized(WindowID id); // from any thread
    static void landed(WindowID id); // same and right away
    std::vector<uint32_t> windowNumbers() const; // for tests

  private:
    struct Line;
    bool step(const std::set<WindowID>* only = nullptr);
    void watch();
    void place(Line& l);
    void order(bool radii);
    std::map<WindowID, std::shared_ptr<Line>> m_lines;
    std::atomic<bool> m_asked = false;
    std::mutex         m_mutex;
    std::set<WindowID> m_resized; // since the last step
    bool   m_ticking = false;
    double m_moved = 0, m_ordered = 0; // last move and last restack
};

} // namespace hm
