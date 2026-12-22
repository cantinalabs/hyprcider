#include "Log.hpp"
#include <chrono>
#include <deque>
#include <mutex>

namespace hm {
LogLevel g_logLevel = LogLevel::Info;

static std::mutex              m;
static std::deque<std::string> recent;

void logLine(LogLevel lvl, const std::string& msg) {
    static const char* tag[] = {"TRACE", "INFO", "WARN", "ERR"};
    std::lock_guard lk(m);
    auto now = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
    const std::string line = std::format("[{}.{:03}] {:<5} {}\n", now / 1000, now % 1000, tag[(int)lvl], msg);
    std::fputs(line.c_str(), stderr);
    recent.push_back(line);
    if (recent.size() > 500) recent.pop_front();
}

std::string rollingLog() {
    std::lock_guard lk(m);
    std::string out;
    for (auto& l : recent) out += l;
    return out;
}
} // namespace hm
