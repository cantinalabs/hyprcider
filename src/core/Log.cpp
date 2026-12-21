#include "Log.hpp"
#include <chrono>
#include <mutex>

namespace hm {
LogLevel g_logLevel = LogLevel::Info;

void logLine(LogLevel lvl, const std::string& msg) {
    static std::mutex m;
    static const char* tag[] = {"TRACE", "INFO", "WARN", "ERR"};
    std::lock_guard lk(m);
    auto now = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
    std::fprintf(stderr, "[%lld.%03lld] %-5s %s\n", (long long)(now / 1000), (long long)(now % 1000), tag[(int)lvl], msg.c_str());
}
} // namespace hm
