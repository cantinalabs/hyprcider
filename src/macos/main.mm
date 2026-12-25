// hyprcider main
#include "LoginItem.hpp"
#include "MacBackend.hpp"
#include "Rescue.hpp"
#include "System.hpp"
#include "SettingsUI.hpp"
#include "Welcome.hpp"
#include "core/HyprCtl.hpp"
#include "core/IPC.hpp"
#include "core/Log.hpp"
#include "core/Quickzsh.hpp"
#include "core/Settings.hpp"
#include "core/WindowManager.hpp"
#import <AppKit/AppKit.h>
#include <csignal>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <filesystem>
#include <functional>
#include <sys/file.h>
#include <mach-o/dyld.h>

using namespace hm;

// lua first like hyprland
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
    std::string     session; // empty keeps nothing
};

// only one instance
// the lock goes away with the process
static bool onlyInstance() {
    const std::string dir = IPCServer::runtimeDir() + "/hypr";
    std::error_code   ec;
    std::filesystem::create_directories(dir, ec);
    for (const char* name : {"/hyprcider.lock", "/hyprmac.lock"}) { // hyprmac is the old name
        const int fd = open((dir + name).c_str(), O_CREAT | O_RDWR | O_CLOEXEC, 0600);
        if (fd >= 0 && flock(fd, LOCK_EX | LOCK_NB) != 0) return false;
    }
    return true;
}

static std::function<void()> g_stop; // set once tiling runs

// needs accessibility by now
static std::pair<WindowManager*, MacBackend*> start(Options& o) {
    if (!o.ownPath && !std::filesystem::exists(o.cfgPath)) { // like hyprland on first start
        o.cfgPath = std::filesystem::path(o.cfgPath).replace_extension(".lua").string();
        if (writeDefaultConfig(o.cfgPath)) log(LogLevel::Info, "wrote Hyprland's default config to {}", o.cfgPath);
        else log(LogLevel::Warn, "could not write a default config to {}", o.cfgPath);
    }
    signal(SIGCHLD, SIG_IGN); // children are reaped automatically
    signal(SIGPIPE, SIG_IGN);

    static Config        cfg(o.cfgPath);
    auto                 errors = cfg.load();
    static MacBackend    backend(cfg);
    static WindowManager wm(cfg, backend);
    backend.attach(&wm);
    backend.onlyPids = o.onlyPids;
    backend.sessionPath = o.session;
    startRescue(o.onlyPids);
    if (cfg.getStr("hyprcider:animation_method") == "snapshot" && !CGPreflightScreenCaptureAccess()) CGRequestScreenCaptureAccess();

    HyprCtlExtras extras;
    extras.integrations = integrationsDir();
    extras.quickzshDir  = Quickzsh::configDir();
    if (!extras.integrations.empty()) // the connector has to match this version
        if (const auto wrong = Quickzsh(extras.quickzshDir, extras.integrations + "/quickzsh").update(); !wrong.empty()) log(LogLevel::Warn, "quickzsh files not updated: {}", wrong);
    extras.platformCommand = [](const std::string& r) { return backend.platformCommand(r); };
    static IPCServer ipc([extras](const std::string& r) mutable { extras.signature = ipc.signature(); return handleHyprCtl(wm, r, extras); },
                         [](std::function<void()> f) { dispatch_async(dispatch_get_main_queue(), ^{ f(); }); });
    wm.onEvent = [](const std::string& n, const std::string& d) { ipc.broadcast(n, d); menuBarChanged(); };
    if (!ipc.start()) log(LogLevel::Err, "IPC sockets could not be created; hyprctl will not work");
    backend.signature  = ipc.signature();
    backend.runtimeDir = IPCServer::runtimeDir();
    setenv("HYPRLAND_INSTANCE_SIGNATURE", ipc.signature().c_str(), 1);
    std::printf("Hyprcider running. For hyprctl and scripts in other shells:\n");
    if (!getenv("XDG_RUNTIME_DIR")) std::printf("  export XDG_RUNTIME_DIR=%s\n", IPCServer::runtimeDir().c_str());
    std::printf("  export HYPRLAND_INSTANCE_SIGNATURE=%s\n", ipc.signature().c_str());
    std::fflush(stdout);

    backend.start();
    for (auto& w : cfg.warnings()) log(LogLevel::Warn, "config: {}", w);
    backend.showErrorBar(errors);
    installMenuBarItem(wm, backend);
    wm.startup();

    // put windows back when quit or killed
    g_stop = [] {
        log(LogLevel::Info, "stopping");
        backend.shutdown();
        ipc.stop();
        endRescue();
    };
    for (int sig : {SIGINT, SIGTERM, SIGHUP}) {
        signal(sig, SIG_IGN);
        dispatch_source_t s = dispatch_source_create(DISPATCH_SOURCE_TYPE_SIGNAL, sig, 0, dispatch_get_main_queue());
        dispatch_source_set_event_handler(s, ^{
            g_stop();
            exit(0);
        });
        dispatch_resume(s);
        CFBridgingRetain(s); // keep it alive
    }
    return {&wm, &backend};
}

// finder opens and quits us through this
@interface HMAppDelegate : NSObject <NSApplicationDelegate>
@end
@implementation HMAppDelegate
- (BOOL)applicationShouldHandleReopen:(NSApplication*)app hasVisibleWindows:(BOOL)visible {
    if (g_stop) openSettings();
    else [app activateIgnoringOtherApps:YES]; // the guide is up
    return NO;
}
- (void)applicationWillTerminate:(NSNotification*)n {
    if (g_stop) g_stop();
}
@end

// started from finder nobody sees stderr
static void sayAlreadyRunning() {
    std::fprintf(stderr, "Hyprcider, or hyprmac as it was called, is already running. Quit it from its menu bar icon first.\n");
    const char* job = getenv("XPC_SERVICE_NAME");
    if (isatty(STDERR_FILENO) || ![NSBundle.mainBundle.bundlePath.pathExtension isEqual:@"app"] || (job && !strcmp(job, "local.hyprcider.login"))) return;
    NSAlert* a = [NSAlert new];
    a.messageText     = @"Hyprcider is already running";
    a.informativeText = @"Another copy is open. Quit it from its menu bar icon, then open this one again.";
    [NSApp activateIgnoringOtherApps:YES];
    [a runModal];
}

int main(int argc, char** argv) {
    if (argc > 1 && !strcmp(argv[1], "--rescue")) return rescueMain(argc, argv);
    @autoreleasepool {
        static Options o; // the guide can start tiling later
        for (int i = 1; i < argc; ++i) {
            std::string a = argv[i];
            if ((a == "-c" || a == "--config") && i + 1 < argc) { o.cfgPath = argv[++i]; o.ownPath = true; }
            else if (a == "--only-pid" && i + 1 < argc) o.onlyPids.insert(std::atoi(argv[++i]));
            else if (a == "--session" && i + 1 < argc) o.session = argv[++i];
            else if (a == "-v" || a == "--verbose") g_logLevel = LogLevel::Trace;
            else if (a == "--version") { std::puts("Hyprcider " HM_VERSION); return 0; }
            else if (a == "-h" || a == "--help") {
                std::puts("hyprcider [-c PATH] [-v] [--only-pid PID] [--session PATH] [--version]\n  Tiles macOS windows from your Hyprland config.\n  Default: ~/.config/hypr/hyprland.lua, else ~/.config/hypr/hyprland.conf\n  --only-pid: manage just this app's windows, to try something out (repeatable)\n  --session: keep the window arrangement in this file, which -c and --only-pid otherwise turn off");
                return 0;
            }
        }
        if (o.ownPath && !std::filesystem::exists(o.cfgPath)) log(LogLevel::Warn, "no config at {}: running with Hyprland's defaults", o.cfgPath);

        NSApplication* app = NSApplication.sharedApplication;
        [app setActivationPolicy:NSApplicationActivationPolicyAccessory];
        static HMAppDelegate* delegate = [HMAppDelegate new];
        app.delegate = delegate;

        if (o.onlyPids.empty() && !onlyInstance()) {
            sayAlreadyRunning();
            return 1;
        }
        // guide on first launch
        // skipped with -c and --only-pid
        const std::string marker  = std::filesystem::path(o.cfgPath).parent_path().string() + "/.hyprcider-welcome-done";
        const bool        trying  = o.ownPath || !o.onlyPids.empty();
        const bool        trusted = AXIsProcessTrusted();
        if (trying && !trusted) {
            AXIsProcessTrustedWithOptions((__bridge CFDictionaryRef) @{(__bridge id)kAXTrustedCheckOptionPrompt : @YES});
            std::fprintf(stderr, "Hyprcider needs Accessibility access to move windows.\n"
                                 "Allow it in System Settings > Privacy & Security > Accessibility (for your terminal, or for Hyprcider),\n"
                                 "then run Hyprcider again.\n");
            return 1;
        }
        if (!trying) {
            if (o.session.empty()) o.session = supportDir() + "/session";
            if (Settings::carryOver(o.cfgPath)) log(LogLevel::Info, "moved your settings to {}", Settings::pathFor(o.cfgPath));
            carryOverLogin(launchAgentsDir());
        }
        const bool guide = !trying && !std::filesystem::exists(marker);
        if (guide || !trusted) {
            WelcomeAsk ask;
            ask.permission = !trusted;
            ask.guide      = guide;
            ask.marker     = marker;
            ask.start      = [] { return start(o); };
            // wait for the run loop or the window stays behind
            dispatch_async(dispatch_get_main_queue(), ^{ showWelcome(ask); });
        } else start(o);
        [app run];
    }
    return 0;
}
