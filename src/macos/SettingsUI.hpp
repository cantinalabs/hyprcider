#pragma once
namespace hm {
class WindowManager;
class MacBackend;
// menu bar icon and settings window
void installMenuBarItem(WindowManager& wm, MacBackend& backend);
void openSettings();
} // namespace hm
