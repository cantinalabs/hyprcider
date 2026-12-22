#pragma once
#include <functional>
#include <string>

namespace hm {
// talks to hyprcider-sa in dock
class SAClient {
  public:
    SAClient();
    bool        available(bool recheck = false);
    // blocks and returns empty on failure
    std::string send(const std::string& line, int timeoutMs = 500);
    // callback runs on main
    void        sendAsync(const std::string& line, int timeoutMs, std::function<void(std::string)> done);

  private:
    std::string m_path;
    int         m_known = -1; // -1 unknown 0 no 1 yes
};
} // namespace hm
