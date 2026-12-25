#pragma once
#include <string>
namespace hm {
class WindowManager;
class MacBackend;
void installMenuBarItem(WindowManager& wm, MacBackend& backend); // menu bar icon settings and panels
void menuBarChanged();                                           // something it shows may be different
void prepareSettings(WindowManager& wm, MacBackend& backend);
void openSettings(const std::string& tab = "");
bool settingsHaveKeys();
} // namespace hm
