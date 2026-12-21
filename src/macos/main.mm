// hyprmac: Hyprland's tiling, config and IPC on macOS.
//   hyprmac [-c ~/.config/hypr/hyprland.conf] [-v]
#include "MacBackend.hpp"
#include "core/HyprCtl.hpp"
#include "core/IPC.hpp"
#include "core/Log.hpp"
#include "core/WindowManager.hpp"
#import <AppKit/AppKit.h>
#include <csignal>
#include <cstdio>
#include <filesystem>

using namespace hm;

static std::string defaultConfigPath() {
    if (const char* x = getenv("XDG_CONFIG_HOME"); x && *x) return std::string(x) + "/hypr/hyprland.conf";
    return std::string(getenv("HOME") ?: "") + "/.config/hypr/hyprland.conf";
}

int main(int argc, char** argv) {
    @autoreleasepool {
        std::string cfgPath = defaultConfigPath();
        for (int i = 1; i < argc; ++i) {
            std::string a = argv[i];
            if ((a == "-c" || a == "--config") && i + 1 < argc) cfgPath = argv[++i];
            else if (a == "-v" || a == "--verbose") g_logLevel = LogLevel::Trace;
            else if (a == "-h" || a == "--help") {
                std::puts("hyprmac [-c PATH] [-v]\n  Tiles macOS windows from your hyprland.conf. Default config: ~/.config/hypr/hyprland.conf");
                return 0;
            }
        }
        if (!std::filesystem::exists(cfgPath)) log(LogLevel::Warn, "no config at {}: running with Hyprland's defaults", cfgPath);

        NSApplication* app = NSApplication.sharedApplication;
        [app setActivationPolicy:NSApplicationActivationPolicyAccessory];

        NSDictionary* opts = @{(__bridge id)kAXTrustedCheckOptionPrompt : @YES};
        if (!AXIsProcessTrustedWithOptions((__bridge CFDictionaryRef)opts)) {
            std::fprintf(stderr, "hyprmac needs Accessibility access to move windows.\n"
                                 "Allow it in System Settings > Privacy & Security > Accessibility (for your terminal, or for hyprmac),\n"
                                 "then run hyprmac again.\n");
            return 1;
        }
        signal(SIGCHLD, SIG_IGN); // children started by exec are reaped automatically
        signal(SIGPIPE, SIG_IGN);

        static Config        cfg(cfgPath);
        auto                 errors = cfg.load();
        static MacBackend    backend(cfg);
        static WindowManager wm(cfg, backend);
        backend.attach(&wm);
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
        [app run];
    }
    return 0;
}
