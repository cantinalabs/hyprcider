#pragma once
#include "Config.hpp"
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace hm {

// a window rule made in the settings window
struct AppRule {
    std::string app, title, effects; // bundle id or empty and part of the title or empty
    bool operator==(const AppRule&) const = default;
};

// settings somebody else may have made
struct Import {
    std::vector<std::pair<std::string, std::string>> lines;
    std::vector<std::string> skipped, commands; // what isnt a setting and what its shortcuts would run
};

// changes from the settings window
// kept in a separate file so we never touch the user config
class Settings {
  public:
    explicit Settings(std::string path) : m_path(std::move(path)) { load(); }
    static std::string pathFor(const std::string& configPath);
    static bool        carryOver(const std::string& configPath); // take over the files hyprmac left

    void load();
    bool save() const; // deletes the file when its empty
    bool empty() const { return m_lines.empty(); }
    void clear() { m_lines.clear(); }

    void set(const std::string& option, const std::string& value);
    void unset(const std::string& option);
    void setAnimation(const std::string& leaf, bool on, double speed, const std::string& curve, const std::string& style);
    void setSetup(const std::string& displays, const std::string& option, const std::string& value);
    void unsetSetup(const std::string& displays, const std::string& option = ""); // no option is all of them
    void addBind(uint32_t mods, const std::string& key, const std::string& dispatcher, const std::string& arg);
    void removeBind(uint32_t mods, const std::string& key);
    void moveBind(uint32_t mods, const std::string& key, uint32_t newMods, const std::string& newKey);
    void addAppRule(const AppRule& rule);
    void removeAppRule(size_t index);
    void removeAppRule(const AppRule& rule);
    std::vector<AppRule> appRules() const;
    void setWorkspaceLayout(int workspace, const std::string& layout); // empty is the usual one
    std::string workspaceLayout(int workspace) const;
    void setSwipe(int fingers, const std::string& value); // workspace or unset for a sideways swipe or empty

    // backup and presets
    static Import read(const std::string& path);
    void replace(std::vector<std::pair<std::string, std::string>> lines) { m_lines = std::move(lines); }
    struct Preset { const char* name; std::vector<std::pair<std::string, std::string>> lines; };
    static const std::vector<Preset>& presets();
    void apply(const Preset& p);

    const std::vector<std::pair<std::string, std::string>>& lines() const { return m_lines; }
    static std::vector<std::pair<std::string, std::string>> parse(const std::string& path);

  private:
    std::string                                      m_path;
    std::vector<std::pair<std::string, std::string>> m_lines;
};

// readable names for binds
std::string describeAction(const std::string& dispatcher, const std::string& arg);
std::string describeRule(const std::string& effects);
std::string shortcutText(uint32_t mods, const std::string& key);
std::string macShortcut(const Config& cfg, uint32_t mods, const std::string& key); // the real keys as signs

} // namespace hm
