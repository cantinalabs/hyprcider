#pragma once
#include <cstdio>
#include <format>
#include <string>

namespace hm {
enum class LogLevel { Trace, Info, Warn, Err };
extern LogLevel g_logLevel;
void logLine(LogLevel lvl, const std::string& msg);
std::string rollingLog(); // the last few hundred lines, for hyprctl rollinglog

template <class... A> void log(LogLevel lvl, std::format_string<A...> fmt, A&&... a) {
    if (lvl < g_logLevel) return;
    logLine(lvl, std::format(fmt, std::forward<A>(a)...));
}
} // namespace hm
