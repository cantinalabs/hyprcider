#include "System.hpp"
#include "UI.hpp"
#include "core/Quickzsh.hpp"
#include "core/WindowManager.hpp"
#import <AppKit/AppKit.h>
#include <dlfcn.h>
#include <fstream>
#include <libproc.h>
#include <sys/sysctl.h>

namespace hm {

static bool pref(CFStringRef app, CFStringRef key, bool usual) {
    CFPreferencesAppSynchronize(app);
    Boolean ok = false;
    const bool v = CFPreferencesGetAppBooleanValue(key, app, &ok);
    return ok ? v : usual;
}

static std::string sys(const char* name) {
    char   buf[256] = "";
    size_t n = sizeof buf;
    return sysctlbyname(name, buf, &n, nullptr, 0) == 0 ? buf : "";
}

bool macosTakesSwipe(int fingers, bool sideways) {
    if (fingers != 3 && fingers != 4) return false;
    NSString* key = [NSString stringWithFormat:@"Trackpad%@Finger%@SwipeGesture", fingers == 3 ? @"Three" : @"Four", sideways ? @"Horiz" : @"Vert"];
    for (CFStringRef app : {CFSTR("com.apple.AppleMultitouchTrackpad"), CFSTR("com.apple.driver.AppleBluetoothMultitouch.trackpad")}) {
        CFPreferencesAppSynchronize(app);
        Boolean ok = false;
        const auto v = CFPreferencesGetAppIntegerValue((__bridge CFStringRef)key, app, &ok);
        if (ok && v != 0) return true;
    }
    return false;
}

static NSArray<NSRunningApplication*>* otherManagers() {
    static NSSet* ids = [NSSet setWithArray:@[@"com.amethyst.Amethyst", @"bobko.aerospace", @"com.knollsoft.Rectangle", @"com.knollsoft.Hookshot", @"com.crowdcafe.windowmagnet", @"com.manytricks.Moom", @"com.hegenberg.BetterSnapTool",
                                              @"co.highlyopinionated.swish", @"com.mizage.direct.Divvy", @"com.divisiblebyzero.Spectacle", @"com.MrKai77.Loop", @"com.sempliva.Tiles", @"com.koekeishiya.yabai", @"com.koekeishiya.kwm", @"com.knth.ring"]];
    NSMutableArray* out = [NSMutableArray new];
    for (NSRunningApplication* a in NSWorkspace.sharedWorkspace.runningApplications) if (a.bundleIdentifier && [ids containsObject:a.bundleIdentifier]) [out addObject:a];
    return out;
}

SystemFacts systemFacts() {
    SystemFacts f;
    f.stageManager = pref(CFSTR("com.apple.WindowManager"), CFSTR("GloballyEnabled"), false);
    const bool has = NSProcessInfo.processInfo.operatingSystemVersion.majorVersion >= 15; // on by default since then
    f.edgeTiling   = has && (pref(CFSTR("com.apple.WindowManager"), CFSTR("EnableTilingByEdgeDrag"), true) || pref(CFSTR("com.apple.WindowManager"), CFSTR("EnableTopTilingByEdgeDrag"), true));
    for (NSRunningApplication* a in otherManagers()) f.managers.push_back(a.localizedName.UTF8String ?: a.bundleIdentifier.UTF8String);
    // yabai has no app
    std::vector<pid_t> pids(4096);
    const int n = proc_listallpids(pids.data(), (int)(pids.size() * sizeof(pid_t)));
    for (int i = 0; i < n && i < (int)pids.size(); ++i) {
        char name[64] = "";
        if (proc_name(pids[(size_t)i], name, sizeof name) > 0 && !strcmp(name, "yabai")) { f.managers.push_back("yabai"); break; }
    }
    for (int k : {3, 4}) { if (macosTakesSwipe(k, true)) f.takenSwipes.push_back(k); if (macosTakesSwipe(k, false)) f.takenVertical.push_back(k); }
    f.system = NSProcessInfo.processInfo.operatingSystemVersionString.UTF8String;
    f.model  = sys("hw.model");
    f.quickzsh = Quickzsh::configDir();
    return f;
}

std::string loginKey() {
    NSRunningApplication* w = [NSRunningApplication runningApplicationsWithBundleIdentifier:@"com.apple.loginwindow"].firstObject;
    return sys("kern.bootsessionuuid") + " " + std::to_string(w ? w.processIdentifier : 0);
}

std::string supportDir() {
    NSString* dir = [NSSearchPathForDirectoriesInDomains(NSApplicationSupportDirectory, NSUserDomainMask, YES).firstObject stringByAppendingPathComponent:@"Hyprcider"];
    [NSFileManager.defaultManager createDirectoryAtPath:dir withIntermediateDirectories:YES attributes:@{NSFilePosixPermissions : @0700} error:nil];
    return dir.UTF8String;
}

std::string integrationsDir() {
    NSString* dir = [NSBundle.mainBundle.resourcePath stringByAppendingPathComponent:@"integrations"];
    return dir && [NSFileManager.defaultManager fileExistsAtPath:dir] ? dir.UTF8String : "";
}

// macos tells which app bounces in the dock
// private so look it up and go without when its gone
void watchAttention(std::function<void(pid_t)> asks) {
    using Asn      = const struct __LSASN*;
    using Schedule = void* (*)(int, CFTypeRef, dispatch_queue_t, void (^)(uint32_t, CFAbsoluteTime, CFDictionaryRef, Asn));
    using Modify   = OSStatus (*)(void*, uint32_t, const uint32_t*, uint32_t, const uint32_t*, CFTypeRef, CFTypeRef);
    using Item     = CFTypeRef (*)(int, Asn, CFStringRef);
    static const auto schedule = (Schedule)dlsym(RTLD_DEFAULT, "_LSScheduleNotificationOnQueueWithBlock");
    static const auto modify   = (Modify)dlsym(RTLD_DEFAULT, "_LSModifyNotification");
    static const auto item     = (Item)dlsym(RTLD_DEFAULT, "_LSCopyApplicationInformationItem");
    constexpr int      SESSION = -2;
    constexpr uint32_t CHANGED = 0x233; // kLSNotifyApplicationWantsAttentionChanged
    if (!schedule || !modify || !item) return;
    void* watch = schedule(SESSION, nullptr, dispatch_get_main_queue(), ^(uint32_t code, CFAbsoluteTime, CFDictionaryRef info, Asn app) {
        if (code != CHANGED || !info || !app || ![((__bridge NSDictionary*)info)[@"LSWantsAttention"] boolValue]) return;
        id pid = CFBridgingRelease(item(SESSION, app, CFSTR("pid")));
        if ([pid isKindOfClass:NSNumber.class]) asks([pid intValue]);
    });
    if (watch) modify(watch, 1, &CHANGED, 0, nullptr, nullptr, nullptr);
}

void openFile(const std::string& path) {
    NSURL* u = [NSURL fileURLWithPath:ns(path)];
    // fall back to textedit
    if (![NSWorkspace.sharedWorkspace URLForApplicationToOpenURL:u] || ![NSWorkspace.sharedWorkspace openURL:u])
        [NSWorkspace.sharedWorkspace openURLs:@[u] withApplicationAtURL:[NSURL fileURLWithPath:@"/System/Applications/TextEdit.app"] configuration:[NSWorkspaceOpenConfiguration configuration] completionHandler:nil];
}

void fixProblem(const Problem& p) {
    auto pane = [](NSString* id) { [NSWorkspace.sharedWorkspace openURL:[NSURL URLWithString:[@"x-apple.systempreferences:" stringByAppendingString:id]]]; };
    switch (p.kind) {
        case Problem::Config:
        case Problem::Clash: openFile(p.file); break;
        case Problem::StageManager:
        case Problem::EdgeTiling: pane(@"com.apple.Desktop-Settings.extension"); break;
        case Problem::Swipe: pane(@"com.apple.Trackpad-Settings.extension"); break;
        case Problem::OtherManager:
            for (NSRunningApplication* a in otherManagers()) if (p.text.starts_with(std::string(a.localizedName.UTF8String ?: "") + " is")) [a terminate];
            break;
    }
}

void saveDiagnostics(WindowManager& wm) {
    NSString* dir = [NSHomeDirectory() stringByAppendingPathComponent:@"Library/Logs/hyprcider"];
    [NSFileManager.defaultManager createDirectoryAtPath:dir withIntermediateDirectories:YES attributes:nil error:nil];
    NSDateFormatter* f = [NSDateFormatter new];
    f.locale     = [NSLocale localeWithLocaleIdentifier:@"en_US_POSIX"];
    f.dateFormat = @"yyyy-MM-dd-HHmmss";
    NSString* path = [dir stringByAppendingPathComponent:[NSString stringWithFormat:@"diagnostics-%@.txt", [f stringFromDate:NSDate.date]]];
    if ([ns(diagnostics(wm, systemFacts(), NSHomeDirectory().UTF8String)) writeToFile:path atomically:YES encoding:NSUTF8StringEncoding error:nil])
        [NSWorkspace.sharedWorkspace activateFileViewerSelectingURLs:@[[NSURL fileURLWithPath:path]]];
    else wm.backend().notify("The diagnostics couldn't be saved.", 4000);
}

} // namespace hm
