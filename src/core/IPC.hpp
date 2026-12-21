#pragma once
#include <atomic>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace hm {

// Hyprland's two Unix sockets, at the same paths Hyprland uses:
//   $XDG_RUNTIME_DIR/hypr/$HYPRLAND_INSTANCE_SIGNATURE/.socket.sock   requests (hyprctl)
//   $XDG_RUNTIME_DIR/hypr/$HYPRLAND_INSTANCE_SIGNATURE/.socket2.sock  events, "EVENT>>DATA\n"
// macOS has no XDG_RUNTIME_DIR, so when it is unset we use /tmp/hypr-runtime-UID
// (short enough for the 104-byte socket path limit) and our hyprctl does the same.
class IPCServer {
  public:
    using Handler   = std::function<std::string(const std::string&)>;
    using RunOnMain = std::function<void(std::function<void()>)>;

    IPCServer(Handler h, RunOnMain onMain);
    ~IPCServer();
    bool               start();
    void               stop();
    void               broadcast(const std::string& name, const std::string& data);
    const std::string& signature() const { return m_signature; }
    const std::string& instanceDir() const { return m_dir; }
    static std::string runtimeDir();

  private:
    void serve();

    Handler          m_handler;
    RunOnMain        m_onMain;
    std::string      m_signature, m_dir;
    int              m_reqFd = -1, m_evFd = -1, m_wake[2] = {-1, -1};
    std::thread      m_thread;
    std::atomic_bool m_running{false};
    std::mutex       m_evMutex;
    std::vector<int> m_evClients;
};

} // namespace hm
