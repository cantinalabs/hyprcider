#include "Window.hpp"
#include <functional>
#include <unordered_map>

namespace hm {

static const std::unordered_map<std::string, std::vector<std::string>>& table() {
    static const std::unordered_map<std::string, std::vector<std::string>> t = {
        {"net.kovidgoyal.kitty", {"kitty"}},
        {"org.alacritty", {"Alacritty", "alacritty"}},
        {"com.github.wez.wezterm", {"org.wezfurlong.wezterm", "wezterm"}},
        {"com.mitchellh.ghostty", {"com.mitchellh.ghostty", "ghostty"}},
        {"io.alacritty", {"Alacritty"}},
        {"com.apple.Terminal", {"foot", "terminal"}},
        {"com.googlecode.iterm2", {"iterm2"}},
        {"org.mozilla.firefox", {"firefox", "org.mozilla.firefox"}},
        {"org.mozilla.firefoxdeveloperedition", {"firefox-developer-edition", "firefoxdeveloperedition"}},
        {"app.zen-browser.zen", {"zen", "zen-alpha", "zen-browser"}},
        {"com.google.Chrome", {"google-chrome", "Google-chrome"}},
        {"org.chromium.Chromium", {"chromium", "Chromium"}},
        {"com.brave.Browser", {"brave-browser", "Brave-browser"}},
        {"com.microsoft.VSCode", {"code", "Code", "code-oss", "code-url-handler"}},
        {"com.vscodium", {"codium", "VSCodium"}},
        {"dev.zed.Zed", {"dev.zed.Zed", "zed"}},
        {"com.jetbrains.intellij", {"jetbrains-idea"}},
        {"md.obsidian", {"obsidian"}},
        {"com.spotify.client", {"spotify", "Spotify"}},
        {"com.hnc.Discord", {"discord", "vesktop", "WebCord"}},
        {"com.tinyspeck.slackmacgap", {"slack", "Slack"}},
        {"org.telegram.desktop", {"org.telegram.desktop", "telegram-desktop"}},
        {"ru.keepcoder.Telegram", {"org.telegram.desktop", "telegram-desktop"}},
        {"com.apple.finder", {"thunar", "Thunar", "nautilus", "org.gnome.Nautilus", "dolphin", "org.kde.dolphin", "pcmanfm", "nemo"}},
        {"com.apple.Preview", {"imv", "feh", "org.pwmt.zathura", "zathura", "evince"}},
        {"io.mpv", {"mpv"}},
        {"org.videolan.vlc", {"vlc"}},
        {"com.apple.systempreferences", {"pavucontrol", "org.pulseaudio.pavucontrol", "nm-connection-editor", "blueman-manager"}},
        {"com.apple.ActivityMonitor", {"btop", "htop", "gnome-system-monitor"}},
        {"com.valvesoftware.steam", {"steam", "Steam"}},
        {"org.gimp.gimp-2.10", {"gimp", "Gimp"}},
        {"org.blenderfoundation.blender", {"blender", "Blender"}},
        {"com.obsproject.obs-studio", {"com.obsproject.Studio", "obs"}},
        {"org.libreoffice.script", {"libreoffice", "soffice"}},
        {"com.bitwarden.desktop", {"Bitwarden", "bitwarden"}},
        {"com.1password.1password", {"1Password", "1password"}},
    };
    return t;
}

std::vector<std::string> linuxClassesFor(const std::string& bundleID) {
    if (auto it = table().find(bundleID); it != table().end()) return it->second;
    return {};
}

std::string bundleForLinuxCommand(const std::string& cmd) {
    for (auto& [bundle, names] : table())
        for (auto& n : names)
            if (n == cmd) return bundle;
    return "";
}

std::string macAppFor(const std::string& cmd, const std::function<bool(const std::string&)>& installed) {
    static const std::vector<std::string> TERMINALS = {"com.mitchellh.ghostty", "net.kovidgoyal.kitty", "org.alacritty", "com.github.wez.wezterm", "com.googlecode.iterm2", "com.apple.Terminal"};
    static const std::vector<std::string> LAUNCHERS = {"com.apple.apps.launcher", "com.apple.launchpad.launcher"}; // macOS 26; before
    const std::string own = bundleForLinuxCommand(cmd);
    if (!own.empty() && installed(own)) return own;
    auto firstOf = [&](const std::vector<std::string>& l) { for (auto& b : l) if (installed(b)) return b; return own; };
    for (const char* t : {"kitty", "alacritty", "foot", "wezterm", "ghostty", "konsole", "gnome-terminal", "xterm"}) if (cmd == t) return firstOf(TERMINALS);
    for (const char* t : {"hyprlauncher", "rofi", "wofi", "fuzzel", "tofi", "walker", "anyrun", "bemenu", "dmenu"}) if (cmd == t) return firstOf(LAUNCHERS);
    return own;
}

std::string preferredClassFor(const std::string& bundleID, const std::string& appName) {
    auto l = linuxClassesFor(bundleID);
    if (!l.empty()) return l.front();
    return bundleID.empty() ? appName : bundleID;
}

} // namespace hm
