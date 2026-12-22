#pragma once
#include <functional>
#include <string>
#include <utility>
namespace hm {
class WindowManager;
class MacBackend;

struct WelcomeAsk {
    bool permission = false; // accessibility isnt allowed yet
    bool guide      = false; // show the whole guide
    std::string marker;      // written after the guide was seen
    // starts tiling
    std::function<std::pair<WindowManager*, MacBackend*>()> start;
};
void showWelcome(WelcomeAsk ask);                         // before we tile
void showGuide(WindowManager& wm, MacBackend& backend);   // from the menu
bool welcomeHasKeys();
} // namespace hm
