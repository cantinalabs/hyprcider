#pragma once
#include <functional>
#include <string>

namespace hm {
class WindowManager;

// Answers hyprctl requests with Hyprland's text and JSON shapes.
struct HyprCtlExtras {
    std::string                                      signature;
    std::function<std::string(const std::string&)>   platformCommand; // hyprmac-only commands (animtest, animstats)
};

std::string handleHyprCtl(WindowManager& wm, const std::string& request, const HyprCtlExtras& extras);
} // namespace hm
