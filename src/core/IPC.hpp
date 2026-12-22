#pragma once
#include <atomic>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace hm {

// the two hyprland sockets
// falls back to a short path in tmp since macos has no XDG_RUNTIME_DIR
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
