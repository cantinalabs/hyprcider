#pragma once
#include <functional>
#include <string>

namespace hm {
class WindowManager;

// answers hyprctl like hyprland does
struct HyprCtlExtras {
    std::string                                      signature;
    std::function<std::string(const std::string&)>   platformCommand; // our own commands
    std::string                                      integrations;    // folder with what we install into other apps
    std::string                                      quickzshDir;
};

std::string handleHyprCtl(WindowManager& wm, const std::string& request, const HyprCtlExtras& extras);
} // namespace hm
