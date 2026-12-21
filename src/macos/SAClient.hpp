#pragma once
#include <functional>
#include <string>

namespace hm {
// Talks to hyprmac-sa inside Dock over /tmp/hyprmac-sa_$USER.socket.
class SAClient {
  public:
    SAClient();
    bool        available(bool recheck = false);
    // Blocking request with a timeout; returns "" on failure.
    std::string send(const std::string& line, int timeoutMs = 500);
    // Runs on a background thread; the callback runs on the main queue.
    void        sendAsync(const std::string& line, int timeoutMs, std::function<void(std::string)> done);

  private:
    std::string m_path;
    int         m_known = -1; // -1 unknown, 0 no, 1 yes
};
} // namespace hm
