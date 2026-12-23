#pragma once
#include "Config.hpp"
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace hm {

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
    void addAppRule(const std::string& bundleID, const std::string& effect);
    void removeAppRule(size_t index);
    std::vector<std::pair<std::string, std::string>> appRules() const;       // bundle id and effect

    const std::vector<std::pair<std::string, std::string>>& lines() const { return m_lines; }
    static std::vector<std::pair<std::string, std::string>> parse(const std::string& path);

  private:
    std::string                                      m_path;
    std::vector<std::pair<std::string, std::string>> m_lines;
};

// readable names for binds
std::string describeAction(const std::string& dispatcher, const std::string& arg);
std::string shortcutText(uint32_t mods, const std::string& key);

} // namespace hm
