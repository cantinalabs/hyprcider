#pragma once
#include <cstdint>
#include <map>
#include <optional>
#include <utility>
#include <vector>

namespace hm {

// turns fingers on a trackpad into one swipe or pinch
class GestureTracker {
  public:
    struct Touch { uint64_t id = 0; double x = 0, y = 0; }; // in points with y going up
    struct Found { int fingers = 0; char dir = 0; };        // l r u d or i and o for a pinch
    // every finger thats down now
    std::optional<Found> feed(const std::vector<Touch>& now);

  private:
    std::map<uint64_t, std::pair<double, double>> m_from;
    bool m_done = false; // wait until they are lifted
};

} // namespace hm
