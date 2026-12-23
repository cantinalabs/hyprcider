#pragma once
#include <string>
namespace hm {
// open at login with a launch agent
// dir is for tests
std::string launchAgentsDir();
bool        opensAtLogin(const std::string& dir = launchAgentsDir());
bool        setOpensAtLogin(bool on, const std::string& dir = launchAgentsDir());
void        carryOverLogin(const std::string& dir); // from hyprmac or a build folder
} // namespace hm
