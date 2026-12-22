#pragma once
#include "Config.hpp"
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace hm {

// What the settings window changes. It never edits hyprland.lua (that's the user's code): changes go
// to hyprmac-settings.conf next to it, which Config applies on top of the config, line by line:
//   general:gaps_in = 8
//   animation = windowsMove, 1, 4, easeOutQuint
//   unbind = SUPER, C            movebind = SUPER, V, SUPER SHIFT, V          bind = SUPER, T, exec, kitty
//   windowrule = float on, match:class ^(com\.apple\.calculator)$
class Settings {
  public:
    explicit Settings(std::string path) : m_path(std::move(path)) { load(); }
    static std::string pathFor(const std::string& configPath); // .../hyprmac-settings.conf

    void load();
    bool save() const; // removes the file when nothing is left in it
    bool empty() const { return m_lines.empty(); }
    void clear() { m_lines.clear(); }

    void set(const std::string& option, const std::string& value);
    void setAnimation(const std::string& leaf, bool on, double speed, const std::string& curve, const std::string& style);
    void addBind(uint32_t mods, const std::string& key, const std::string& dispatcher, const std::string& arg);
    void removeBind(uint32_t mods, const std::string& key);
    void moveBind(uint32_t mods, const std::string& key, uint32_t newMods, const std::string& newKey);
    void addAppRule(const std::string& bundleID, const std::string& effect); // "float on", "workspace 2"
    void removeAppRule(size_t index);
    std::vector<std::pair<std::string, std::string>> appRules() const;       // bundle ID, effect

    const std::vector<std::pair<std::string, std::string>>& lines() const { return m_lines; }
    static std::vector<std::pair<std::string, std::string>> parse(const std::string& path);

  private:
    std::string                                      m_path;
    std::vector<std::pair<std::string, std::string>> m_lines;
};

// Plain words for the settings window: "Close window", "Go to workspace 3", "Super + Shift + 3".
std::string describeAction(const std::string& dispatcher, const std::string& arg);
std::string shortcutText(uint32_t mods, const std::string& key);

} // namespace hm
