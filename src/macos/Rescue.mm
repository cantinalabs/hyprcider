#include "Rescue.hpp"
#include "AXFind.hpp"
#include "core/Log.hpp"
#import <AppKit/AppKit.h>
#include <csignal>
#include <dlfcn.h>
#include <fcntl.h>
#include <spawn.h>
#include <string>
#include <unistd.h>
#include <vector>

extern char** environ;

namespace hm {

static int g_line = -1; // closes by itself when we die

void startRescue(const std::set<pid_t>& onlyPids) {
    int fds[2];
    if (g_line >= 0 || pipe(fds) != 0) return;
    for (int fd : fds) fcntl(fd, F_SETFD, FD_CLOEXEC);
    posix_spawn_file_actions_t files;
    posix_spawn_file_actions_init(&files);
    posix_spawn_file_actions_adddup2(&files, fds[0], 0);
    for (int fd : {1, 2}) posix_spawn_file_actions_addinherit_np(&files, fd);
    posix_spawnattr_t attr;
    posix_spawnattr_init(&attr);
    posix_spawnattr_setflags(&attr, POSIX_SPAWN_CLOEXEC_DEFAULT | POSIX_SPAWN_SETPGROUP);
    // the app has the accessibility permission itself but a bare binary gets it from the terminal
    if ([NSBundle.mainBundle.bundlePath.pathExtension isEqual:@"app"])
        if (auto own = (int (*)(posix_spawnattr_t*, int))dlsym(RTLD_DEFAULT, "responsibility_spawnattrs_setdisclaim")) own(&attr, 1);
    std::vector<std::string> args = {NSBundle.mainBundle.executablePath.UTF8String, "--rescue"};
    for (pid_t p : onlyPids) args.push_back(std::to_string(p));
    std::vector<char*> argv;
    for (auto& a : args) argv.push_back(a.data());
    argv.push_back(nullptr);
    pid_t pid = 0;
    const int failed = posix_spawn(&pid, args[0].c_str(), &files, &attr, argv.data(), environ);
    posix_spawn_file_actions_destroy(&files);
    posix_spawnattr_destroy(&attr);
    close(fds[0]);
    if (failed) { close(fds[1]); log(LogLevel::Warn, "no crash rescue: {}", strerror(failed)); return; }
    g_line = fds[1];
}

void endRescue() {
    if (g_line < 0) return;
    (void)!write(g_line, "q", 1);
    close(g_line);
    g_line = -1;
}

// windows wait with a sliver showing at an edge so look for those
static int bringBack(const std::set<pid_t>& only) {
    struct Screen { CGRect full, usable; };
    std::vector<Screen> screens;
    const double top = NSScreen.screens.count ? NSMaxY(NSScreen.screens[0].frame) : 0;
    auto flip = [&](NSRect r) { return CGRectMake(r.origin.x, top - NSMaxY(r), r.size.width, r.size.height); };
    for (NSScreen* s in NSScreen.screens) screens.push_back({flip(s.frame), flip(s.visibleFrame)});
    if (screens.empty()) return 0;
    std::map<pid_t, std::map<WindowID, CGRect>> lost;
    std::map<WindowID, size_t> near;
    NSArray* infos = CFBridgingRelease(CGWindowListCopyWindowInfo(kCGWindowListOptionAll | kCGWindowListExcludeDesktopElements, kCGNullWindowID));
    for (NSDictionary* d in infos) {
        const pid_t pid = [d[(__bridge NSString*)kCGWindowOwnerPID] intValue];
        CGRect r{};
        CGRectMakeWithDictionaryRepresentation((__bridge CFDictionaryRef)d[(__bridge NSString*)kCGWindowBounds], &r);
        if ([d[(__bridge NSString*)kCGWindowLayer] intValue] != 0 || [d[(__bridge NSString*)kCGWindowAlpha] doubleValue] <= 0 || r.size.width < 60 || r.size.height < 60) continue;
        if (only.empty() ? [NSRunningApplication runningApplicationWithProcessIdentifier:pid].activationPolicy != NSApplicationActivationPolicyRegular : !only.contains(pid)) continue;
        bool sliver = false, seen = false;
        size_t at = 0;
        for (size_t i = 0; i < screens.size(); ++i) {
            const CGRect in = CGRectIntersection(r, screens[i].full);
            if (CGRectIsNull(in) || in.size.width < 0.5 || in.size.height < 0.5) continue;
            if (in.size.width < 4 || in.size.height < 4) { sliver = true; at = i; } else seen = true;
        }
        if (!sliver || seen) continue;
        const WindowID id = [d[(__bridge NSString*)kCGWindowNumber] unsignedIntValue];
        lost[pid][id] = r;
        near[id] = at;
    }
    int n = 0;
    for (auto& [pid, windows] : lost) {
        std::set<WindowID> ids;
        for (auto& [id, r] : windows) ids.insert(id);
        AXUIElementRef app = AXUIElementCreateApplication(pid);
        AXUIElementSetMessagingTimeout(app, 1);
        for (auto& [id, win] : axWindows(app, pid, ids, true)) {
            const CGRect u = screens[near[id]].usable;
            CGPoint p = CGPointMake(u.origin.x + 40 + 28 * (n % 10), u.origin.y + 40 + 28 * (n % 10));
            AXValueRef v = AXValueCreate(kAXValueTypeCGPoint, &p);
            if (AXUIElementSetAttributeValue(win, kAXPositionAttribute, v) == kAXErrorSuccess) ++n;
            CFRelease(v);
            CFRelease(win);
        }
        CFRelease(app);
    }
    return n;
}

int rescueMain(int argc, char** argv) {
    for (int sig : {SIGINT, SIGTERM, SIGHUP}) signal(sig, SIG_IGN); // these are for the first process
    std::set<pid_t> only;
    for (int i = 2; i < argc; ++i) if (const int p = std::atoi(argv[i]); p > 0) only.insert(p);
    char    c = 0;
    ssize_t n;
    while ((n = read(0, &c, 1)) < 0 && errno == EINTR) {}
    if (n > 0) return 0; // it quit properly
    for (int sig : {SIGINT, SIGTERM, SIGHUP}) signal(sig, SIG_DFL);
    @autoreleasepool {
        // after a logout there is nobody to help
        if (NSDictionary* s = CFBridgingRelease(CGSessionCopyCurrentDictionary()); !s) return 0;
        usleep(200000); // moves already sent have to land first
        const int back = AXIsProcessTrusted() ? bringBack(only) : -1;
        log(LogLevel::Err, "Hyprcider stopped unexpectedly; brought {} hidden windows back", std::max(0, back));
        if (!only.empty()) return 0;
        NSString* app  = NSBundle.mainBundle.bundlePath;
        const bool can = [app.pathExtension isEqual:@"app"];
        CFOptionFlags pressed = 0;
        CFUserNotificationDisplayAlert(0, kCFUserNotificationCautionAlertLevel, nullptr, nullptr, nullptr, CFSTR("Hyprcider stopped unexpectedly"),
                                       back > 0 ? CFSTR("Windows that were hidden on other workspaces are back on screen.") : back == 0 ? CFSTR("None of your windows were left hidden.") : CFSTR("Open it again to get hidden windows back on screen."),
                                       can ? CFSTR("Reopen") : CFSTR("OK"), can ? CFSTR("Close") : nullptr, nullptr, &pressed);
        if (can && (pressed & 3) == kCFUserNotificationDefaultResponse) {
            NSTask* t = [NSTask new];
            t.launchPath = @"/usr/bin/open";
            t.arguments  = @[app];
            [t launchAndReturnError:nil];
        }
    }
    return 0;
}

} // namespace hm
