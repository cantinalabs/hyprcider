#pragma once
namespace hm {
class WindowManager;
class MacBackend;
// The menu bar icon (Settings, Reload, Open Config File, Quit) and the settings window behind it.
void installMenuBarItem(WindowManager& wm, MacBackend& backend);
void openSettings();
} // namespace hm
