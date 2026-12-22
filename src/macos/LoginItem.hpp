#pragma once
#include <string>
namespace hm {
// Open at login, through a launch agent in ~/Library/LaunchAgents. Nothing runs or stops at once: it
// counts from the next login. `dir` is there for the tests.
std::string launchAgentsDir();
bool        opensAtLogin(const std::string& dir = launchAgentsDir());
bool        setOpensAtLogin(bool on, const std::string& dir = launchAgentsDir());
} // namespace hm
