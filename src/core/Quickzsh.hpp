#pragma once
#include "Config.hpp"
#include <optional>
#include <string>
#include <vector>

namespace hm {

// puts our connector and themes into quickzshs config folder
// only touches files we wrote
class Quickzsh {
  public:
    Quickzsh(std::string config, std::string ours) : m_config(std::move(config)), m_ours(std::move(ours)) {}
    static std::string configDir();       // where quickzsh looks

    bool setUp() const;                   // quickzsh has made its config
    bool available() const;               // we have the files to copy
    bool connected() const;
    bool outdated() const;                // connected with files from another version
    std::string connect();                // empty or what went wrong
    std::string disconnect();
    std::string update();                 // does nothing unless connected and outdated

    struct Hotkey { std::string text; bool cmd = false, alt = false, ctrl = false, shift = false; std::string key; };
    std::optional<Hotkey> pickerHotkey() const; // opens its theme picker
    std::string           shellFile() const { return m_config + "/shell.tsx"; }

  private:
    std::string m_config, m_ours;
};

// our bind with the same keys
const Bind* clashWith(const Config& cfg, const Quickzsh::Hotkey& k);

} // namespace hm
