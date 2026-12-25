#pragma once
#include "core/Config.hpp"
#include "core/Settings.hpp"
#include <functional>
#include <string>
namespace hm {
class WindowManager;
class MacBackend;
void installPanels(WindowManager& wm, MacBackend& backend); // overview search and cheat sheet
bool panelHasKeys();
void panelsChanged();                                       // windows or workspaces changed
std::string bindText(const Bind& b);                        // what it does in words
// save then reload and false when it cant be written
bool changeSettings(WindowManager& wm, const std::function<void(Settings&)>& edit);
} // namespace hm
