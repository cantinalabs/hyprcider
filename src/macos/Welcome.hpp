#pragma once
#include <functional>
#include <string>
#include <utility>
namespace hm {
class WindowManager;
class MacBackend;

struct WelcomeAsk {
    bool permission = false; // Accessibility isn't allowed yet
    bool guide      = false; // the whole guide, not just that permission
    std::string marker;      // written once the guide was seen
    // Starts tiling. Called when the user goes on from the first pages.
    std::function<std::pair<WindowManager*, MacBackend*>()> start;
};
void showWelcome(WelcomeAsk ask);                         // before hyprmac tiles
void showGuide(WindowManager& wm, MacBackend& backend);   // later, from the menu
bool welcomeHasKeys();
} // namespace hm
