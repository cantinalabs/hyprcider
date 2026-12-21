#include "IPC.hpp"
#include "Log.hpp"
#include <cerrno>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <fcntl.h>
#include <filesystem>
#include <fstream>
#include <future>
#include <poll.h>
#include <random>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0 // macOS: SO_NOSIGPIPE is set per socket instead
#endif

namespace hm {

static void noSigpipe(int fd) {
#ifdef SO_NOSIGPIPE
    int one = 1;
    setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof(one));
#endif
}

std::string IPCServer::runtimeDir() {
    if (const char* x = std::getenv("XDG_RUNTIME_DIR"); x && *x) return x;
    std::string d = std::format("/tmp/hypr-runtime-{}", getuid());
    mkdir(d.c_str(), 0700);
    return d;
}

static int listenOn(const std::string& path) {
    int fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) return -1;
    sockaddr_un addr{};
    addr.sun_family = AF_UNIX;
    if (path.size() >= sizeof(addr.sun_path)) { log(LogLevel::Err, "socket path too long: {}", path); close(fd); return -1; }
    std::strncpy(addr.sun_path, path.c_str(), sizeof(addr.sun_path) - 1);
    unlink(path.c_str());
    if (bind(fd, (sockaddr*)&addr, sizeof(addr)) < 0 || listen(fd, 32) < 0) {
        log(LogLevel::Err, "cannot listen on {}: {}", path, std::strerror(errno));
        close(fd);
        return -1;
    }
    chmod(path.c_str(), 0600);
    fcntl(fd, F_SETFD, FD_CLOEXEC);
    return fd;
}

IPCServer::IPCServer(Handler h, RunOnMain onMain) : m_handler(std::move(h)), m_onMain(std::move(onMain)) {
    std::random_device rd;
    m_signature = std::format("hyprmac_{}_{:08x}", (long long)std::time(nullptr), rd());
}

IPCServer::~IPCServer() { stop(); }

bool IPCServer::start() {
    m_dir = std::format("{}/hypr/{}", runtimeDir(), m_signature);
    std::error_code ec;
    std::filesystem::create_directories(m_dir, ec);
    if (ec) { log(LogLevel::Err, "cannot create {}: {}", m_dir, ec.message()); return false; }
    m_reqFd = listenOn(m_dir + "/.socket.sock");
    m_evFd  = listenOn(m_dir + "/.socket2.sock");
    if (m_reqFd < 0 || m_evFd < 0) return false;
    std::ofstream(m_dir + "/hyprland.lock") << getpid() << "\nhyprmac\n";
    if (pipe(m_wake) != 0) return false;
    m_running = true;
    m_thread  = std::thread([this] { serve(); });
    log(LogLevel::Info, "IPC at {} (HYPRLAND_INSTANCE_SIGNATURE={})", m_dir, m_signature);
    return true;
}

void IPCServer::stop() {
    if (!m_running.exchange(false)) return;
    (void)!write(m_wake[1], "x", 1);
    if (m_thread.joinable()) m_thread.join();
    for (int fd : {m_reqFd, m_evFd, m_wake[0], m_wake[1]}) if (fd >= 0) close(fd);
    {
        std::lock_guard lk(m_evMutex);
        for (int c : m_evClients) close(c);
        m_evClients.clear();
    }
    std::error_code ec;
    std::filesystem::remove_all(m_dir, ec);
}

void IPCServer::broadcast(const std::string& name, const std::string& data) {
    std::string line = name + ">>" + data + "\n";
    std::lock_guard lk(m_evMutex);
    std::erase_if(m_evClients, [&](int fd) {
        ssize_t n = send(fd, line.data(), line.size(), MSG_NOSIGNAL);
        if (n == (ssize_t)line.size()) return false;
        if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) return false; // slow reader: drop this line, keep client
        close(fd);
        return true;
    });
}

void IPCServer::serve() {
    while (m_running) {
        pollfd fds[3] = {{m_reqFd, POLLIN, 0}, {m_evFd, POLLIN, 0}, {m_wake[0], POLLIN, 0}};
        if (poll(fds, 3, 1000) <= 0) continue;
        if (fds[2].revents) break;
        if (fds[1].revents & POLLIN) {
            int c = accept(m_evFd, nullptr, nullptr);
            if (c >= 0) {
                fcntl(c, F_SETFL, fcntl(c, F_GETFL) | O_NONBLOCK);
                fcntl(c, F_SETFD, FD_CLOEXEC);
                noSigpipe(c);
                std::lock_guard lk(m_evMutex);
                m_evClients.push_back(c);
            }
        }
        if (fds[0].revents & POLLIN) {
            int c = accept(m_reqFd, nullptr, nullptr);
            if (c < 0) continue;
            noSigpipe(c);
            std::string req;
            char        buf[8192];
            pollfd      p{c, POLLIN, 0};
            // hyprctl and socat send the whole request in one write and then wait,
            // so read until the peer pauses (or closes).
            while (poll(&p, 1, req.empty() ? 1000 : 20) > 0) {
                ssize_t n = read(c, buf, sizeof(buf));
                if (n <= 0) break;
                req.append(buf, n);
                if (req.size() > (1 << 20)) break;
            }
            while (!req.empty() && (req.back() == '\n' || req.back() == '\r')) req.pop_back();
            std::string reply;
            if (!req.empty()) {
                auto pr  = std::make_shared<std::promise<std::string>>();
                auto fut = pr->get_future();
                m_onMain([pr, req, h = m_handler] { pr->set_value(h(req)); });
                if (fut.wait_for(std::chrono::seconds(5)) == std::future_status::ready) reply = fut.get();
                else reply = "error: main thread busy";
            }
            size_t off = 0;
            while (off < reply.size()) {
                ssize_t n = send(c, reply.data() + off, reply.size() - off, MSG_NOSIGNAL);
                if (n <= 0) break;
                off += n;
            }
            close(c);
        }
    }
}

} // namespace hm
