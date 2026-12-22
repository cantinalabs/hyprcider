// hyprmac: Hyprland's tiling, config and IPC on macOS.
//   hyprmac [-c ~/.config/hypr/hyprland.conf] [-v]
#include "MacBackend.hpp"
#include "SettingsUI.hpp"
#include "Welcome.hpp"
#include "core/HyprCtl.hpp"
#include "core/IPC.hpp"
#include "core/Log.hpp"
#include "core/WindowManager.hpp"
#import <AppKit/AppKit.h>
#include <csignal>
#include <cstdio>
#include <fcntl.h>
#include <filesystem>
#include <sys/file.h>
#include <mach-o/dyld.h>

using namespace hm;

// Hyprland 0.57+ reads hyprland.lua; older versions hyprland.conf. Prefer .lua, like Hyprland.
static std::string defaultConfigPath() {
    std::string dir = (getenv("XDG_CONFIG_HOME") && *getenv("XDG_CONFIG_HOME")) ? std::string(getenv("XDG_CONFIG_HOME")) + "/hypr"
                                                                                  : std::string(getenv("HOME") ?: "") + "/.config/hypr";
    if (std::filesystem::exists(dir + "/hyprland.lua")) return dir + "/hyprland.lua";
    return dir + "/hyprland.conf";
}

struct Options {
    std::string     cfgPath = defaultConfigPath();
    bool            ownPath = false;
    std::set<pid_t> onlyPids;
};

// Two of us would fight over every window. The lock goes away with the process.
static bool onlyInstance() {
    const std::string dir = IPCServer::runtimeDir() + "/hypr";
    std::error_code   ec;
    std::filesystem::create_directories(dir, ec);
    const int fd = open((dir + "/hyprmac.lock").c_str(), O_CREAT | O_RDWR | O_CLOEXEC, 0600);
    return fd < 0 || flock(fd, LOCK_EX | LOCK_NB) == 0;
}

// Everything from reading the config to tiling. Accessibility has to be allowed by now.
static std::pair<WindowManager*, MacBackend*> start(Options& o) {
    if (!o.ownPath && !std::filesystem::exists(o.cfgPath)) { // like Hyprland's first start
        o.cfgPath = std::filesystem::path(o.cfgPath).replace_extension(".lua").string();
        if (writeDefaultConfig(o.cfgPath)) log(LogLevel::Info, "wrote Hyprland's default config to {}", o.cfgPath);
        else log(LogLevel::Warn, "could not write a default config to {}", o.cfgPath);
    }
    signal(SIGCHLD, SIG_IGN); // children started by exec are reaped automatically
    signal(SIGPIPE, SIG_IGN);

    static Config        cfg(o.cfgPath);
    auto                 errors = cfg.load();
    static MacBackend    backend(cfg);
    static WindowManager wm(cfg, backend);
    backend.attach(&wm);
    backend.onlyPids = o.onlyPids;
    if (cfg.getStr("hyprmac:animation_method") == "snapshot" && !CGPreflightScreenCaptureAccess()) CGRequestScreenCaptureAccess();

    HyprCtlExtras extras;
    extras.platformCommand = [](const std::string& r) { return backend.platformCommand(r); };
    static IPCServer ipc([extras](const std::string& r) mutable { extras.signature = ipc.signature(); return handleHyprCtl(wm, r, extras); },
                         [](std::function<void()> f) { dispatch_async(dispatch_get_main_queue(), ^{ f(); }); });
    wm.onEvent = [](const std::string& n, const std::string& d) { ipc.broadcast(n, d); };
    if (!ipc.start()) log(LogLevel::Err, "IPC sockets could not be created; hyprctl will not work");
    backend.signature  = ipc.signature();
    backend.runtimeDir = IPCServer::runtimeDir();
    setenv("HYPRLAND_INSTANCE_SIGNATURE", ipc.signature().c_str(), 1);
    std::printf("hyprmac running. For hyprctl and scripts in other shells:\n");
    if (!getenv("XDG_RUNTIME_DIR")) std::printf("  export XDG_RUNTIME_DIR=%s\n", IPCServer::runtimeDir().c_str());
    std::printf("  export HYPRLAND_INSTANCE_SIGNATURE=%s\n", ipc.signature().c_str());
    std::fflush(stdout);

    backend.start();
    for (auto& w : cfg.warnings()) log(LogLevel::Warn, "config: {}", w);
    backend.showErrorBar(errors);
    installMenuBarItem(wm, backend);
    wm.startup();

    // Ctrl-C / kill: never leave windows parked off-screen, hidden or scaled.
    for (int sig : {SIGINT, SIGTERM, SIGHUP}) {
        signal(sig, SIG_IGN);
        dispatch_source_t s = dispatch_source_create(DISPATCH_SOURCE_TYPE_SIGNAL, sig, 0, dispatch_get_main_queue());
        dispatch_source_set_event_handler(s, ^{
            log(LogLevel::Info, "stopping");
            backend.shutdown();
            ipc.stop();
            exit(0);
        });
        dispatch_resume(s);
        CFBridgingRetain(s); // keep the source alive for the life of the process
    }
    return {&wm, &backend};
}

int main(int argc, char** argv) {
    @autoreleasepool {
        static Options o; // the guide may start tiling much later
        for (int i = 1; i < argc; ++i) {
            std::string a = argv[i];
            if ((a == "-c" || a == "--config") && i + 1 < argc) { o.cfgPath = argv[++i]; o.ownPath = true; }
            else if (a == "--only-pid" && i + 1 < argc) o.onlyPids.insert(std::atoi(argv[++i]));
            else if (a == "-v" || a == "--verbose") g_logLevel = LogLevel::Trace;
            else if (a == "-h" || a == "--help") {
                std::puts("hyprmac [-c PATH] [-v] [--only-pid PID]\n  Tiles macOS windows from your Hyprland config.\n  Default: ~/.config/hypr/hyprland.lua, else ~/.config/hypr/hyprland.conf\n  --only-pid: manage just this app's windows, to try something out (repeatable)");
                return 0;
            }
        }
        if (o.ownPath && !std::filesystem::exists(o.cfgPath)) log(LogLevel::Warn, "no config at {}: running with Hyprland's defaults", o.cfgPath);

        NSApplication* app = NSApplication.sharedApplication;
        [app setActivationPolicy:NSApplicationActivationPolicyAccessory];

        if (o.onlyPids.empty() && !onlyInstance()) {
            std::fprintf(stderr, "hyprmac is already running. Quit it from its menu bar icon first.\n");
            return 1;
        }
        // The guide opens the first time; a missing permission is asked for whenever it's missing.
        // Trying something out with -c or --only-pid shows neither.
        const std::string marker  = std::filesystem::path(o.cfgPath).parent_path().string() + "/.hyprmac-welcome-done";
        const bool        trying  = o.ownPath || !o.onlyPids.empty();
        const bool        trusted = AXIsProcessTrusted();
        if (trying && !trusted) {
            AXIsProcessTrustedWithOptions((__bridge CFDictionaryRef) @{(__bridge id)kAXTrustedCheckOptionPrompt : @YES});
            std::fprintf(stderr, "hyprmac needs Accessibility access to move windows.\n"
                                 "Allow it in System Settings > Privacy & Security > Accessibility (for your terminal, or for hyprmac),\n"
                                 "then run hyprmac again.\n");
            return 1;
        }
        const bool guide = !trying && !std::filesystem::exists(marker);
        if (guide || !trusted) {
            WelcomeAsk ask;
            ask.permission = !trusted;
            ask.guide      = guide;
            ask.marker     = marker;
            ask.start      = [] { return start(o); };
            // Once the run loop turns: windows shown before that don't come to the front.
            dispatch_async(dispatch_get_main_queue(), ^{ showWelcome(ask); });
        } else start(o);
        [app run];
    }
    return 0;
}
