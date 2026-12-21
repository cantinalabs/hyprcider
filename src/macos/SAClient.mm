#include "SAClient.hpp"
#include "core/Log.hpp"
#import <Foundation/Foundation.h>
#include <cstring>
#include <poll.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

namespace hm {

SAClient::SAClient() {
    const char* user = getenv("USER");
    m_path = std::string("/tmp/hyprmac-sa_") + (user ? user : "unknown") + ".socket";
}

bool SAClient::available(bool recheck) {
    if (m_known < 0 || recheck) {
        m_known = send("ping", 300).starts_with("pong") ? 1 : 0;
        if (m_known)
            log(LogLevel::Info, "Dock payload is loaded: animations on");
        else
            log(LogLevel::Warn, "Dock payload not loaded: windows snap into place. See docs/TESTING.md, step 4");
    }
    return m_known == 1;
}

std::string SAClient::send(const std::string& line, int timeoutMs) {
    int fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) return "";
    int one = 1;
    setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof(one));
    sockaddr_un a{};
    a.sun_family = AF_UNIX;
    std::strncpy(a.sun_path, m_path.c_str(), sizeof(a.sun_path) - 1);
    if (connect(fd, (sockaddr*)&a, sizeof(a)) != 0) { close(fd); return ""; }
    std::string msg = line + "\n";
    if (write(fd, msg.data(), msg.size()) != (ssize_t)msg.size()) { close(fd); return ""; }
    std::string reply;
    char        buf[4096];
    pollfd      p{fd, POLLIN, 0};
    while (poll(&p, 1, timeoutMs) > 0) {
        ssize_t n = read(fd, buf, sizeof(buf));
        if (n <= 0) break;
        reply.append(buf, n);
        if (reply.find('\n') != std::string::npos) break;
    }
    close(fd);
    while (!reply.empty() && reply.back() == '\n') reply.pop_back();
    return reply;
}

void SAClient::sendAsync(const std::string& line, int timeoutMs, std::function<void(std::string)> done) {
    std::string l = line;
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INTERACTIVE, 0), ^{
        std::string r = this->send(l, timeoutMs);
        dispatch_async(dispatch_get_main_queue(), ^{ done(r); });
    });
}

} // namespace hm
