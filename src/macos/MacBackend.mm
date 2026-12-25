#include "MacBackend.hpp"
#include "AXFind.hpp"
#include "KeyNames.hpp"
#include "Rescue.hpp"
#include "SettingsUI.hpp"
#include "SkyLight.h"
#include "System.hpp"
#include "core/Log.hpp"
#include "core/WindowManager.hpp"
#import <AppKit/AppKit.h>
#import <ImageIO/ImageIO.h>
#import <Carbon/Carbon.h>
#include <cmath>
#include <csignal>
#include <dlfcn.h>
#include <fcntl.h>
#include <fstream>
#include <sstream>
#include <IOKit/hidsystem/IOLLEvent.h>
#include <IOKit/hidsystem/ev_keymap.h>
#include <libproc.h>
#include <regex>
#include <spawn.h>
#include <unistd.h>

extern char** environ;

namespace hm {

static MacBackend* g_backend = nullptr;
constexpr int64_t OWN_EVENT = 0x68797072; // marks our own key events

// helpers
static std::string str(CFStringRef s) {
    if (!s) return "";
    char buf[1024];
    if (CFStringGetCString(s, buf, sizeof(buf), kCFStringEncodingUTF8)) return buf;
    return "";
}
static std::string axString(AXUIElementRef el, CFStringRef attr) {
    CFTypeRef v = nullptr;
    if (AXUIElementCopyAttributeValue(el, attr, &v) != kAXErrorSuccess || !v) return "";
    std::string s = CFGetTypeID(v) == CFStringGetTypeID() ? str((CFStringRef)v) : "";
    CFRelease(v);
    return s;
}
static bool axBool(AXUIElementRef el, CFStringRef attr) {
    CFTypeRef v = nullptr;
    if (AXUIElementCopyAttributeValue(el, attr, &v) != kAXErrorSuccess || !v) return false;
    bool b = CFGetTypeID(v) == CFBooleanGetTypeID() && CFBooleanGetValue((CFBooleanRef)v);
    CFRelease(v);
    return b;
}
static double primaryHeight() { return NSScreen.screens.count ? NSScreen.screens[0].frame.size.height : 0; }
static Box flip(NSRect r) { return {r.origin.x, primaryHeight() - r.origin.y - r.size.height, r.size.width, r.size.height}; }

// c callbacks
static void axCallback(AXObserverRef, AXUIElementRef el, CFStringRef notif, void*) {
    if (g_backend) g_backend->onAXEvent(el, notif);
}
static CGEventRef tapCallback(CGEventTapProxy, CGEventType type, CGEventRef ev, void*) {
    if (!g_backend) return ev;
    if (type == kCGEventTapDisabledByTimeout || type == kCGEventTapDisabledByUserInput) {
        if (g_backend->tap) CGEventTapEnable(g_backend->tap, true);
        g_backend->tapRestarted();
        return ev;
    }
    if (CGEventGetIntegerValueField(ev, kCGEventSourceUserData) == OWN_EVENT) return ev;
    if (type == (CGEventType)NX_SYSDEFINED) return g_backend->onMediaKey(ev) ? nullptr : ev;
    const bool key = type == kCGEventKeyDown || type == kCGEventKeyUp || type == kCGEventFlagsChanged;
    return (key ? g_backend->onKey(type, ev) : g_backend->onMouse(type, ev)) ? nullptr : ev;
}

// setup
MacBackend::MacBackend(Config& cfg)
    : m_cfg(cfg), m_mover([this](WindowID id, const Box& asked, const Box& got, bool refused) { settled(id, asked, got, refused); },
                              [this](WindowID id, double w, double h) { if (m_wm && !m_parked.contains(id)) m_wm->windowRefused(id, w, h); },
                              [this](WindowID id, const Box& asked, const Box& got, bool fixed) { if (m_wm && !m_parked.contains(id)) m_wm->windowLimited(id, asked, got, fixed); }), m_anim(m_sa, [this](WindowID id, const Box& b) { setFrame(id, b); }) {
    m_mover.stepped = [this] { m_borders.stepped(); };
    m_mover.landed  = [](WindowID id) { Borders::landed(id); };
    g_backend = this;
    AXUIElementSetMessagingTimeout(AXUIElementCreateSystemWide(), 1.0);
}

std::string MacBackend::method() const {
    if (!m_methodOverride.empty()) return m_methodOverride;
    auto m = m_cfg.getStr("hyprcider:animation_method");
    return m.empty() ? "live" : m;
}

void MacBackend::refreshMonitors() {
    std::vector<Monitor> mons;
    int ext = 1, idx = 0;
    for (NSScreen* s in NSScreen.screens) {
        Monitor m;
        m.id = idx++;
        CGDirectDisplayID did = [s.deviceDescription[@"NSScreenNumber"] unsignedIntValue];
        m.builtin     = CGDisplayIsBuiltin(did);
        m.name        = m.builtin ? "eDP-1" : "DP-" + std::to_string(ext++); // hyprland style names
        m.description = [s.localizedName UTF8String] ?: "";
        m.full        = flip(s.frame);
        m.usable      = flip(s.visibleFrame);
        const CGSize mm = CGDisplayScreenSize(did);
        m.mmW = (int)std::lround(mm.width); m.mmH = (int)std::lround(mm.height);
        m.make        = m.builtin ? "Apple" : "";
        if (NSArray* modes = CFBridgingRelease(CGDisplayCopyAllDisplayModes(did, nullptr)))
            for (id one in modes) {
                auto mode = (__bridge CGDisplayModeRef)one;
                const std::string t = std::format("{}x{}@{:.2f}Hz", CGDisplayModeGetPixelWidth(mode), CGDisplayModeGetPixelHeight(mode), CGDisplayModeGetRefreshRate(mode));
                if (std::ranges::find(m.modes, t) == m.modes.end()) m.modes.push_back(t);
            }
        m.scale       = s.backingScaleFactor;
        m.refreshRate = s.maximumFramesPerSecond > 0 ? s.maximumFramesPerSecond : 60;
        mons.push_back(m);
    }
    if (m_wm) m_wm->setMonitors(mons);
}

static std::vector<uint64_t> desktopsOf(WindowID id) {
    std::vector<uint64_t> out;
    NSArray* a = CFBridgingRelease(SLSCopySpacesForWindows(SLSMainConnectionID(), 7, (__bridge CFArrayRef) @[@(id)]));
    for (NSNumber* n in a) out.push_back(n.unsignedLongLongValue);
    return out;
}

// which desktop each monitor shows
// fullscreen apps have their own so keep the last one
void MacBackend::refreshDesktops() {
    if (!m_wm) return;
    std::map<std::string, std::pair<uint64_t, bool>> now; // display to desktop
    NSArray* displays = CFBridgingRelease(SLSCopyManagedDisplaySpaces(SLSMainConnectionID()));
    std::set<uint64_t> showing;
    for (NSDictionary* d in displays) {
        NSDictionary* cur = d[@"Current Space"];
        const uint64_t id = [cur[@"id64"] unsignedLongLongValue];
        if (!id) continue;
        now[[d[@"Display Identifier"] UTF8String] ?: ""] = {id, [cur[@"type"] intValue] == 0};
        showing.insert(id);
    }
    if (now.empty()) return;
    if (showing != m_desktops) { m_desktops = showing; m_desktopSince = CFAbsoluteTimeGetCurrent(); }
    const auto monitors = m_wm->monitors(); // copy since desktopChanged changes it
    int i = 0;
    for (NSScreen* s in NSScreen.screens) {
        const int id = i++;
        if (id >= (int)monitors.size()) break;
        std::string uuid;
        if (CFUUIDRef u = CGDisplayCreateUUIDFromDisplayID([s.deviceDescription[@"NSScreenNumber"] unsignedIntValue])) {
            uuid = [CFBridgingRelease(CFUUIDCreateString(nullptr, u)) UTF8String];
            CFRelease(u);
        }
        auto it = now.find(uuid);
        if (it == now.end()) it = now.find("Main"); // displays share one desktop
        if (it != now.end() && it->second.second) m_wm->desktopChanged(id, it->second.first);
    }
}

// small copy of a picture as 0xRRGGBB
static std::vector<uint32_t> pixelsOf(NSURL* url) {
    std::vector<uint32_t> out;
    CGImageSourceRef src = CGImageSourceCreateWithURL((__bridge CFURLRef)url, nullptr);
    if (!src) return out;
    NSDictionary* small = @{(id)kCGImageSourceCreateThumbnailFromImageAlways : @YES, (id)kCGImageSourceThumbnailMaxPixelSize : @96};
    if (CGImageRef im = CGImageSourceCreateThumbnailAtIndex(src, 0, (__bridge CFDictionaryRef)small)) {
        const size_t w = CGImageGetWidth(im), h = CGImageGetHeight(im);
        out.resize(w * h);
        CGColorSpaceRef rgb = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
        CGContextRef    ctx = CGBitmapContextCreate(out.data(), w, h, 8, w * 4, rgb, (uint32_t)kCGImageAlphaNoneSkipFirst | (uint32_t)kCGBitmapByteOrder32Little);
        if (ctx) { CGContextDrawImage(ctx, CGRectMake(0, 0, w, h), im); CGContextRelease(ctx); }
        else out.clear();
        CGColorSpaceRelease(rgb);
        CGImageRelease(im);
    }
    CFRelease(src);
    return out;
}

void MacBackend::checkWallpaper() {
    if (!m_wm) return;
    if (m_cfg.getStr("hyprcider:border_colors") != "wallpaper") { m_wallpapers.clear(); return; }
    int i = 0;
    for (NSScreen* s in NSScreen.screens) {
        const int id  = i++;
        NSURL*    url = [NSWorkspace.sharedWorkspace desktopImageURLForScreen:s];
        NSDate*   at  = nil;
        [url getResourceValue:&at forKey:NSURLContentModificationDateKey error:nil];
        const std::string key = std::format("{} {}", url.path.UTF8String ?: "", at.timeIntervalSince1970);
        if (auto it = m_wallpapers.find(id); it != m_wallpapers.end() && it->second == key) continue;
        m_wallpapers[id] = key;
        // big pictures take a while
        dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{
            auto pixels = std::make_shared<std::vector<uint32_t>>(url ? pixelsOf(url) : std::vector<uint32_t>());
            dispatch_async(dispatch_get_main_queue(), ^{
                auto it = m_wallpapers.find(id);
                if (it == m_wallpapers.end() || it->second != key) return; // changed again
                if (pixels->empty()) log(LogLevel::Info, "cant read the wallpaper of monitor {}", id);
                m_wm->wallpaperChanged(id, *pixels);
            });
        });
    }
}

void MacBackend::start() {
    refreshMonitors();
    refreshDesktops();
    m_sa.available(true);
    m_bars.select = [this](WindowID id) { if (m_wm) m_wm->showTab(id); };
    m_bars.close  = [this](WindowID id) { if (m_cfg.getInt("group:groupbar:middle_click_close")) closeWindow(id); };
    m_bars.drop   = [this](WindowID id, double x, double y) { if (m_wm) m_wm->tabDrop(id, x, y); };

    // fix windows left hidden by a crash
    NSArray* infos = (__bridge_transfer NSArray*)CGWindowListCopyWindowInfo(kCGWindowListOptionAll, kCGNullWindowID);
    std::vector<WindowID> all;
    for (NSDictionary* d in infos) if ([d[(__bridge id)kCGWindowLayer] intValue] == 0) all.push_back([d[(__bridge id)kCGWindowNumber] unsignedIntValue]);
    m_anim.restoreAll(all);

    std::vector<Window> there;
    m_batch = &there;
    for (NSRunningApplication* app in NSWorkspace.sharedWorkspace.runningApplications)
        if (app.activationPolicy == NSApplicationActivationPolicyRegular) watchApp(app.processIdentifier);
    for (pid_t pid : onlyPids) watchApp(pid); // asked for by name so allow it without a dock icon
    reconcile(); // other desktops
    m_batch = nullptr;
    loadSession();
    m_wm->windowsFound(std::move(there));

    NSNotificationCenter* nc = NSWorkspace.sharedWorkspace.notificationCenter;
    [nc addObserverForName:NSWorkspaceDidLaunchApplicationNotification object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification* n) {
        NSRunningApplication* app = n.userInfo[NSWorkspaceApplicationKey];
        if (app.activationPolicy != NSApplicationActivationPolicyRegular) return;
        this->tryWatch(app.processIdentifier, 0);
    }];
    [nc addObserverForName:NSWorkspaceDidTerminateApplicationNotification object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification* n) {
        this->unwatchApp(((NSRunningApplication*)n.userInfo[NSWorkspaceApplicationKey]).processIdentifier);
    }];
    [nc addObserverForName:NSWorkspaceDidActivateApplicationNotification object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification* n) {
        this->appActivated(((NSRunningApplication*)n.userInfo[NSWorkspaceApplicationKey]).processIdentifier);
    }];
    [NSNotificationCenter.defaultCenter addObserverForName:NSApplicationDidChangeScreenParametersNotification object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification*) {
        this->refreshMonitors();
        this->refreshDesktops();
    }];
    [nc addObserverForName:NSWorkspaceActiveSpaceDidChangeNotification object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification*) {
        this->refreshDesktops();
        this->reconcileSoon();
        this->checkWallpaper(); // each desktop can have its own
    }];
    for (NSNotificationName n in @[NSWorkspaceDidHideApplicationNotification, NSWorkspaceDidUnhideApplicationNotification])
        [nc addObserverForName:n object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification*) { this->reconcileSoon(); }];
    [NSTimer scheduledTimerWithTimeInterval:0.5 repeats:YES block:^(NSTimer*) { this->reconcile(); this->every(); if (m_wallpapers.empty() || ++m_wallpaperTick % 6 == 0) this->checkWallpaper(); }];
    // apps close one by one now so keep what we had
    [nc addObserverForName:NSWorkspaceWillPowerOffNotification object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification*) {
        this->saveSession();
        m_sessionHeld = CFAbsoluteTimeGetCurrent() + 60; // it can be cancelled
    }];
    readLayout();
    CFNotificationCenterAddObserver(CFNotificationCenterGetDistributedCenter(), this, [](CFNotificationCenterRef, void* me, CFNotificationName, const void*, CFDictionaryRef) { ((MacBackend*)me)->layoutSwitched(); },
                                    kTISNotifySelectedKeyboardInputSourceChanged, nullptr, CFNotificationSuspensionBehaviorDeliverImmediately);
    watchAttention([this](pid_t pid) { if (m_wm) m_wm->wantsAttention(pid); });
    startEventTap();
    watchConfig();
    if (auto f = NSWorkspace.sharedWorkspace.frontmostApplication) appActivated(f.processIdentifier);
}

// twice a second
void MacBackend::every() {
    if (++m_ticks % 10 == 0) saveSession();
    if (!gestureTap && !m_cfg.gestures().empty()) startGestureTap();
}

void MacBackend::loadSession() {
    if (sessionPath.empty() || !m_wm || !m_cfg.getInt("hyprcider:remember_arrangement")) return;
    std::ifstream f(sessionPath);
    std::string key;
    if (!std::getline(f, key)) return;
    std::stringstream rest;
    rest << f.rdbuf();
    m_wm->remember(rest.str(), key == loginKey());
}

void MacBackend::saveSession() {
    if (sessionPath.empty() || !m_wm) return;
    if (!m_cfg.getInt("hyprcider:remember_arrangement")) { unlink(sessionPath.c_str()); m_sessionSaved.clear(); return; }
    if (CFAbsoluteTimeGetCurrent() < m_sessionHeld || m_wm->dragging() || m_wm->stillReturning() || m_wm->windows().empty()) return;
    const std::string text = loginKey() + "\n" + m_wm->session();
    if (text == m_sessionSaved) return;
    const std::string tmp = sessionPath + ".new";
    const int fd = open(tmp.c_str(), O_CREAT | O_WRONLY | O_TRUNC | O_CLOEXEC, 0600);
    if (fd < 0) return;
    const bool ok = write(fd, text.data(), text.size()) == (ssize_t)text.size();
    close(fd);
    if (ok && rename(tmp.c_str(), sessionPath.c_str()) == 0) m_sessionSaved = text;
}

// windows of apps that shouldnt be left alone any more
void MacBackend::pickUp() {
    std::vector<WindowID> loose;
    for (auto& [id, t] : m_windows) if (!m_wm->window(id)) loose.push_back(id);
    for (WindowID id : loose) untrack(id);
    reconcileSoon();
}

// trackpad
void MacBackend::startGestureTap() {
    gestureTap = CGEventTapCreate(kCGSessionEventTap, kCGHeadInsertEventTap, kCGEventTapOptionListenOnly, NSEventMaskGesture, [](CGEventTapProxy, CGEventType type, CGEventRef ev, void*) -> CGEventRef {
        if (!g_backend) return ev;
        if (type == kCGEventTapDisabledByTimeout || type == kCGEventTapDisabledByUserInput) CGEventTapEnable(g_backend->gestureTap, true);
        else if (type == (CGEventType)NSEventTypeGesture) g_backend->onGesture(ev);
        return ev;
    }, nullptr);
    if (!gestureTap) { log(LogLevel::Warn, "can't watch the trackpad for gestures"); gestureTap = (CFMachPortRef)kCFNull; return; } // dont try again
    CFRunLoopSourceRef src = CFMachPortCreateRunLoopSource(nullptr, gestureTap, 0);
    CFRunLoopAddSource(CFRunLoopGetMain(), src, kCFRunLoopCommonModes);
    CFRelease(src);
    CGEventTapEnable(gestureTap, true);
}

void MacBackend::onGesture(CGEventRef ev) {
    if (!m_wm || m_cfg.gestures().empty()) return;
    NSEvent* e = [NSEvent eventWithCGEvent:ev];
    if (!e || e.type != NSEventTypeGesture) return;
    std::vector<GestureTracker::Touch> now;
    for (NSTouch* t in e.allTouches) {
        if (t.type != NSTouchTypeIndirect || t.resting || !(t.phase & NSTouchPhaseTouching)) continue;
        now.push_back({(uint64_t)[(NSObject*)t.identity hash], t.normalizedPosition.x * t.deviceSize.width, t.normalizedPosition.y * t.deviceSize.height});
    }
    const auto found = m_touches.feed(now);
    if (!found || (ownWindowHasKeys && ownWindowHasKeys())) return;
    const uint32_t mods = modsFrom(CGEventGetFlags(ev));
    if (!m_wm->gesture(found->fingers, found->dir, mods, false)) return;
    const bool pinch = found->dir == 'i' || found->dir == 'o';
    if (!pinch && macosTakesSwipe(found->fingers, found->dir == 'l' || found->dir == 'r')) return; // both would happen
    m_wm->gesture(found->fingers, found->dir, mods);
}

void MacBackend::shutdown() {
    saveSession();
    sessionPath.clear();
    if (m_wm) m_wm->quitting();
    std::vector<WindowID> ids;
    for (auto& [id, t] : m_windows) ids.push_back(id);
    m_anim.restoreAll(ids);
    // bring hidden windows back before quitting
    if (m_wm && !m_wm->monitors().empty()) {
        const Box u = m_wm->monitors().front().usable;
        for (auto& [id, e] : std::map<WindowID, Box>(m_expected)) { // copy since setFrame changes it
            if (m_parked.contains(id)) setFrame(id, Box{u.x + 40, u.y + 40, std::min(e.w, u.w - 80), std::min(e.h, u.h - 80)});
        }
    }
    m_mover.finishAll(1500); // wait for the moves to finish
}

// apps and windows
void MacBackend::watchApp(pid_t pid) {
    if (m_observers.contains(pid) || pid == getpid() || (!onlyPids.empty() && !onlyPids.contains(pid))) return;
    AXObserverRef obs = nullptr;
    if (AXObserverCreate(pid, axCallback, &obs) != kAXErrorSuccess) return;
    AXUIElementRef app = AXUIElementCreateApplication(pid);
    AXUIElementSetMessagingTimeout(app, 0.5); // asked on the main thread
    if (AXObserverAddNotification(obs, app, kAXWindowCreatedNotification, nullptr) != kAXErrorSuccess) { // still starting
        CFRelease(obs);
        CFRelease(app);
        return;
    }
    AXObserverAddNotification(obs, app, kAXFocusedWindowChangedNotification, nullptr);
    CFRunLoopAddSource(CFRunLoopGetMain(), AXObserverGetRunLoopSource(obs), kCFRunLoopDefaultMode);
    m_observers[pid] = obs;
    m_apps[pid]      = app;
    CFArrayRef wins  = nullptr;
    if (AXUIElementCopyAttributeValue(app, kAXWindowsAttribute, (CFTypeRef*)&wins) == kAXErrorSuccess && wins) {
        for (CFIndex i = 0; i < CFArrayGetCount(wins); ++i) trackWindow((AXUIElementRef)CFArrayGetValueAtIndex(wins, i), pid);
        CFRelease(wins);
    }
}

// new apps may not answer yet so try again soon
void MacBackend::tryWatch(pid_t pid, int attempt) {
    watchApp(pid);
    if (m_observers.contains(pid) || attempt >= 60 || kill(pid, 0) != 0) return;
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (attempt < 40 ? 25 : 500) * NSEC_PER_MSEC), dispatch_get_main_queue(), ^{ this->tryWatch(pid, attempt + 1); });
}

void MacBackend::unwatchApp(pid_t pid) {
    std::vector<WindowID> gone;
    for (auto& [id, t] : m_windows) if (t.pid == pid) gone.push_back(id);
    for (auto id : gone) untrack(id);
    if (auto it = m_observers.find(pid); it != m_observers.end()) {
        CFRunLoopRemoveSource(CFRunLoopGetMain(), AXObserverGetRunLoopSource(it->second), kCFRunLoopDefaultMode);
        CFRelease(it->second);
        m_observers.erase(it);
    }
    if (auto it = m_apps.find(pid); it != m_apps.end()) { CFRelease(it->second); m_apps.erase(it); }
}

void MacBackend::trackWindow(AXUIElementRef win, pid_t pid, uint64_t desktop) {
    uint32_t wid = 0;
    if (_AXUIElementGetWindow(win, &wid) != kAXErrorSuccess || !wid || m_windows.contains(wid)) return;
    if (axString(win, kAXRoleAttribute) != "AXWindow" || axBool(win, kAXMinimizedAttribute)) return;
    const std::string sub = axString(win, kAXSubroleAttribute);
    const bool standard   = sub == "AXStandardWindow";
    if (!standard && sub != "AXDialog" && sub != "AXFloatingWindow") return; // sheets popovers and tooltips

    // reconcile finds out which desktop
    if (const auto on = desktopsOf(wid); !desktop && !on.empty() && !m_desktops.empty() && std::ranges::none_of(on, [&](uint64_t d) { return m_desktops.contains(d); })) return;

    // same spot as another window so its probably a tab
    const Box frame = axFrame(win);
    if (m_untaken[wid] < 4)
        for (auto& [id, t] : m_windows)
            if (auto e = m_expected.find(id); t.pid == pid && !m_parked.contains(id) && e != m_expected.end() && e->second.near(frame, 2)) { reconcileSoon(); return; }

    m_windows[wid] = Tracked{(AXUIElementRef)CFRetain(win), pid};
    listen(wid);

    NSRunningApplication* app = [NSRunningApplication runningApplicationWithProcessIdentifier:pid];
    Boolean settable = false;
    AXUIElementIsAttributeSettable(win, kAXSizeAttribute, &settable);
    Window w;
    w.id       = wid;
    w.pid      = pid;
    w.bundleID = app.bundleIdentifier ? [app.bundleIdentifier UTF8String] : "";
    w.appName  = app.localizedName ? [app.localizedName UTF8String] : "";
    w.title    = axString(win, kAXTitleAttribute);
    w.frame    = frame;
    w.floating = !standard || !settable;
    m_expected[wid] = w.frame;
    if (auto* m = monitorAt(frame)) w.monitor = m->id;
    w.desktop = desktop;
    if (m_batch) m_batch->push_back(w);
    else if (m_wm) m_wm->windowOpened(w);
}

void MacBackend::listen(WindowID id) {
    auto& t = m_windows[id];
    m_presence[id] = {.since = CFAbsoluteTimeGetCurrent()};
    m_untaken.erase(id);
    if (auto it = m_observers.find(t.pid); it != m_observers.end())
        for (CFStringRef n : {kAXUIElementDestroyedNotification, kAXWindowMovedNotification, kAXWindowResizedNotification,
                              kAXTitleChangedNotification, kAXWindowMiniaturizedNotification})
            AXObserverAddNotification(it->second, t.ax, n, nullptr);
}

void MacBackend::reconcileSoon() {
    if (m_soon) return;
    m_soon = true;
    for (int ms : {15, 60, 110, 170, 260})
        dispatch_after(dispatch_time(DISPATCH_TIME_NOW, ms * NSEC_PER_MSEC), dispatch_get_main_queue(), ^{ if (ms == 15) m_soon = false; this->reconcile(); });
}

void MacBackend::reconcile() {
    if (!m_wm || m_wm->dragging()) return;
    // cant tell while the screen is locked
    NSDictionary* session = CFBridgingRelease(CGSessionCopyCurrentDictionary());
    if (!session || [session[@"CGSSessionScreenIsLocked"] boolValue] || ![session[(__bridge NSString*)kCGSessionOnConsoleKey] boolValue]) return;

    refreshDesktops();
    if (m_desktops.empty()) return;
    // windows per desktop without minimized or hidden ones
    std::map<WindowID, std::vector<uint64_t>> on;
    std::set<uint64_t> ordinary; // not a fullscreen app
    NSArray* displays = CFBridgingRelease(SLSCopyManagedDisplaySpaces(SLSMainConnectionID()));
    for (NSDictionary* d in displays)
        for (NSDictionary* sp in d[@"Spaces"]) {
            const uint64_t desk = [sp[@"id64"] unsignedLongLongValue];
            if ([sp[@"type"] intValue] == 0) ordinary.insert(desk);
            uint64_t set = 0, clear = 0;
            CFArrayRef list = SLSCopyWindowsWithOptionsAndTags(SLSMainConnectionID(), 0, (__bridge CFArrayRef) @[@(desk)], 2, &set, &clear);
            if (!list) return; // no answer doesnt mean no windows
            NSArray* ids = CFBridgingRelease(list);
            for (NSNumber* n in ids) on[n.unsignedIntValue].push_back(desk);
        }
    if (on.empty()) return;

    struct Shown { pid_t pid; Box frame; uint64_t desktop; };
    std::map<WindowID, Shown> shown;
    NSArray* infos = CFBridgingRelease(CGWindowListCopyWindowInfo(kCGWindowListOptionAll | kCGWindowListExcludeDesktopElements, kCGNullWindowID));
    for (NSDictionary* d in infos) {
        const WindowID id = [d[(__bridge NSString*)kCGWindowNumber] unsignedIntValue];
        auto where = on.find(id);
        if (where == on.end()) continue;
        CGRect r{};
        CGRectMakeWithDictionaryRepresentation((__bridge CFDictionaryRef)d[(__bridge NSString*)kCGWindowBounds], &r);
        const bool sizeable = [d[(__bridge NSString*)kCGWindowLayer] intValue] == 0 && [d[(__bridge NSString*)kCGWindowAlpha] doubleValue] > 0 && r.size.width > 60 && r.size.height > 60;
        if (!sizeable && !m_windows.contains(id)) continue;
        uint64_t desk = where->second.front(); // on all desktops so use the current one
        for (uint64_t x : where->second) if (m_desktops.contains(x)) desk = x;
        shown[id] = {[d[(__bridge NSString*)kCGWindowOwnerPID] intValue], Box{r.origin.x, r.origin.y, r.size.width, r.size.height}, desk};
    }

    std::vector<WindowID> gone;
    struct Moved { WindowID id; int monitor; uint64_t desktop; };
    std::vector<Moved> moved;
    const auto now = CFAbsoluteTimeGetCurrent();
    for (auto& [id, t] : m_windows) {
        auto& p = m_presence[id];
        const Window* w = m_wm->window(id);
        const uint64_t home = w ? m_wm->desktopOf(w->workspace) : 0;
        auto s = shown.find(id);
        if (s == shown.end()) {
            if (!p.seen && now - p.since < 3) continue; // reported before its shown
            if (++p.missing >= 2) gone.push_back(id);
            continue;
        }
        p.seen = true;
        const auto&    where = on[id];
        const uint64_t desk  = s->second.desktop;
        // we move windows between two visible desktops
        const bool right = !home || std::ranges::find(where, home) != where.end() || (m_desktops.contains(home) && m_desktops.contains(desk)) || m_mover.busy(id);
        if (right) { p.missing = 0; continue; }
        if (++p.missing < 2) continue;
        if (!ordinary.contains(desk)) { gone.push_back(id); continue; } // fullscreen has its own desktop
        const Monitor* m = m_desktops.contains(desk) ? monitorAt(s->second.frame) : nullptr;
        moved.push_back({id, m && m->desktop == desk ? m->id : w->monitor, desk});
    }
    for (auto& mv : moved) {
        m_presence[mv.id].missing = 0;
        m_wm->windowOnDesktop(mv.id, mv.monitor, mv.desktop);
    }

    // windows we dont know yet
    std::erase_if(m_untaken, [&](auto& u) { return !shown.contains(u.first); });
    std::map<pid_t, std::set<WindowID>> wanted;
    for (auto& [id, s] : shown) {
        if (m_windows.contains(id) || !ordinary.contains(s.desktop) || m_untaken[id] >= 12) continue;
        ++m_untaken[id];
        if (m_observers.contains(s.pid)) { wanted[s.pid].insert(id); continue; }
        NSRunningApplication* app = [NSRunningApplication runningApplicationWithProcessIdentifier:s.pid];
        if (app.activationPolicy == NSApplicationActivationPolicyRegular) watchApp(s.pid);
    }
    const bool justArrived = now - m_desktopSince < 1.5;
    std::vector<Window> there;
    for (auto& [pid, ids] : wanted) {
        for (auto& [id, win] : elementsFor(pid, ids)) {
            const Shown s = shown[id];
            auto old = std::ranges::find_if(m_windows, [&](auto& w) {
                return w.second.pid == pid && !shown.contains(w.first) && m_presence[w.first].seen && m_expected.contains(w.first) && m_expected[w.first].near(s.frame, 3);
            });
            if (old == m_windows.end() || !m_wm->window(old->first)) {
                // only new ones animate
                const bool found = m_batch || justArrived || !m_desktops.contains(s.desktop);
                auto* outer = m_batch;
                if (found && !m_batch) m_batch = &there;
                trackWindow(win, pid, s.desktop);
                m_batch = outer;
            } else {
                const WindowID was = old->first;
                m_mover.forget(was);
                CFRelease(old->second.ax);
                m_windows.erase(old);
                m_presence.erase(was); m_expected.erase(was); m_parked.erase(was);
                m_windows[id]  = Tracked{(AXUIElementRef)CFRetain(win), pid};
                m_expected[id] = s.frame;
                listen(id);
                m_wm->windowReplaced(was, id, axString(win, kAXTitleAttribute), s.frame);
            }
            CFRelease(win);
        }
    }
    if (!there.empty()) m_wm->windowsFound(std::move(there));
    for (auto id : gone) untrack(id); // skips the ones just replaced
}

std::map<WindowID, AXUIElementRef> MacBackend::elementsFor(pid_t pid, const std::set<WindowID>& wanted) {
    // ids are rare so a few tries are enough
    return axWindows(m_apps[pid], pid, wanted, std::ranges::any_of(wanted, [&](WindowID id) { return m_untaken[id] <= 3; }));
}

void MacBackend::untrack(WindowID id) {
    auto it = m_windows.find(id);
    if (it == m_windows.end()) return;
    m_mover.forget(id);
    CFRelease(it->second.ax);
    m_windows.erase(it);
    m_expected.erase(id);
    m_parked.erase(id);
    m_presence.erase(id);
    if (m_wm) m_wm->windowClosed(id);
}

WindowID MacBackend::idFor(AXUIElementRef el) {
    for (auto& [id, t] : m_windows) if (CFEqual(t.ax, el)) return id;
    return 0;
}

bool MacBackend::appActivated(pid_t pid) {
    auto it = m_apps.find(pid);
    if (it == m_apps.end()) { watchApp(pid); it = m_apps.find(pid); if (it == m_apps.end()) return false; }
    AXUIElementRef win = nullptr;
    if (AXUIElementCopyAttributeValue(it->second, kAXFocusedWindowAttribute, (CFTypeRef*)&win) == kAXErrorSuccess && win) {
        WindowID id = idFor(win);
        if (!id) { trackWindow(win, pid); id = idFor(win); }
        CFRelease(win);
        // passing windows quickly gets old answers late and following them would scroll back
        const auto asked = m_focusAsked.find(id);
        const bool ours  = asked != m_focusAsked.end() && CFAbsoluteTimeGetCurrent() - asked->second < 0.7;
        if (ours && id != m_focusLast) return true;
        if (id && m_wm) m_wm->windowFocused(id);
        return ours;
    }
    return false;
}

void MacBackend::onAXEvent(AXUIElementRef el, CFStringRef notif) {
    pid_t pid = 0;
    AXUIElementGetPid(el, &pid);
    if (CFEqual(notif, kAXWindowCreatedNotification)) { trackWindow(el, pid); return; }
    if (CFEqual(notif, kAXFocusedWindowChangedNotification)) { if (!appActivated(pid)) reconcileSoon(); return; }
    WindowID id = idFor(el);
    if (!id || !m_wm) return;
    if (CFEqual(notif, kAXUIElementDestroyedNotification) || CFEqual(notif, kAXWindowMiniaturizedNotification)) { untrack(id); return; }
    if (CFEqual(notif, kAXTitleChangedNotification)) { m_wm->windowTitleChanged(id, axString(el, kAXTitleAttribute)); return; }
    m_borders.poke();
    // ignore our own moves and wait for drags to end
    if (m_anim.busy(id) || m_mover.busy(id) || m_parked.contains(id)) return;
    if (m_wm->dragging()) return;
    userMoved(id, ++m_moveSerial[id], 350);
}

void MacBackend::userMoved(WindowID id, int serial, int wait) {
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, wait * NSEC_PER_MSEC), dispatch_get_main_queue(), ^{
        if (m_moveSerial[id] == serial && m_leftHeld) { this->userMoved(id, serial, 100); return; } // still holding the button
        if (m_moveSerial[id] != serial || !m_windows.contains(id) || !m_wm || m_parked.contains(id) || m_mover.busy(id) || m_wm->dragging()) return;
        Box f = this->axFrame(m_windows[id].ax);
        if (auto e = m_expected.find(id); e != m_expected.end() && f.near(e->second, 2)) return;
        m_expected[id] = f;
        m_wm->windowFrameChanged(id, f, true);
    });
}

// title bar drags
void MacBackend::titleDrag(CGPoint p) {
    const auto now = CFAbsoluteTimeGetCurrent();
    if (!m_title.id || now - m_titleChecked < 0.016) return;
    m_titleChecked = now;
    CGRect r{};
    if (!m_windows.contains(m_title.id) || SLSGetWindowBounds(SLSMainConnectionID(), m_title.id, &r) != kCGErrorSuccess) { m_title = {}; m_bars.highlight({}, ""); return; }
    if (!m_title.started) {
        // its a window drag if the window follows the mouse
        const double wx = r.origin.x - m_title.was.origin.x, wy = r.origin.y - m_title.was.origin.y, mx = p.x - m_title.down.x, my = p.y - m_title.down.y;
        if (!CGSizeEqualToSize(r.size, m_title.was.size)) { m_title = {}; return; }
        if (std::hypot(wx, wy) < 8 || std::hypot(wx - mx, wy - my) > 60 || m_mover.busy(m_title.id)) return;
        m_title.started = true;
    }
    const Window* w = m_wm->window(m_title.id);
    if (w && w->floating && w->group) m_bars.follow(m_title.id, Box{r.origin.x, r.origin.y, r.size.width, r.size.height});
    const auto d = m_wm->dropAt(m_title.id, p.x, p.y);
    std::string label;
    if (d.kind == WindowManager::Drop::Stack) if (auto* t = m_wm->window(d.target)) label = "Stack with " + (t->appName.empty() ? "this window" : t->appName);
    m_bars.highlight(d.kind == WindowManager::Drop::Back ? Box{} : d.box, label);
}

void MacBackend::titleRelease(CGPoint p) {
    const TitleDrag t = m_title;
    m_title = {};
    m_bars.highlight({}, "");
    if (!t.id || !t.started) return;
    ++m_moveSerial[t.id]; // handled here
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 40 * NSEC_PER_MSEC), dispatch_get_main_queue(), ^{ // let macos finish its drag
        auto it = m_windows.find(t.id);
        if (it == m_windows.end() || !m_wm) return;
        ++m_moveSerial[t.id];
        const Box now = this->axFrame(it->second.ax);
        m_expected[t.id] = now;
        m_wm->titleDrop(t.id, now, p.x, p.y);
    });
}

// backend
bool MacBackend::throughDock() {
    const auto m = method();
    return (m == "live" || m == "snapshot") && m_sa.available();
}

const Monitor* MacBackend::monitorAt(const Box& b) {
    if (!m_wm || m_wm->monitors().empty()) return nullptr;
    for (auto& m : m_wm->monitors())
        if (b.cx() >= m.full.x && b.cx() < m.full.right() && b.cy() >= m.full.y && b.cy() < m.full.bottom()) return &m;
    return &m_wm->monitors().front();
}

const Monitor* MacBackend::monitorOf(const FrameChange& c) {
    if (c.strip && m_wm) for (auto& m : m_wm->monitors()) if (m.full == c.strip->screen) return &m;
    return monitorAt(c.to);
}

void MacBackend::setFrame(WindowID id, const Box& b, bool interim) {
    auto it = m_windows.find(id);
    if (it == m_windows.end()) return;
    m_expected[id] = b;
    m_parked.erase(id);
    auto*     mon    = monitorAt(b);
    const Box bounds = mon ? mon->usable : Box{};
    if (throughDock()) {
        AXMover::place(it->second.ax, appFor(it->second.pid), b, bounds);
        if (!interim) m_mover.verify(id, it->second.pid, it->second.ax, b, bounds);
        return;
    }
    AnimationSpec now;
    now.enabled = false;
    m_mover.start({.id = id, .pid = it->second.pid, .win = it->second.ax, .to = b, .bounds = bounds, .hz = mon ? mon->refreshRate : 60, .report = !interim}, now);
}

void MacBackend::applyFrames(const std::vector<FrameChange>& changes, const AnimationSpec& spec) {
    m_borders.poke();
    std::vector<FrameChange> known;
    for (auto& c : changes) if (m_windows.contains(c.id)) known.push_back(c);
    if (method() == "none" || !spec.enabled) { for (auto& c : known) setFrame(c.id, c.to, spec.interim); return; }
    if (throughDock()) {
        for (auto& c : known) m_parked.erase(c.id);
        m_anim.animate(known, spec, method());
        return;
    }
    std::vector<AXMover::Target> all;
    for (auto& c : known) {
        auto& t = m_windows[c.id];
        m_parked.erase(c.id);
        m_expected[c.id] = c.to;
        auto* mon = monitorOf(c);
        all.push_back({.id = c.id, .pid = t.pid, .win = t.ax, .from = c.from, .to = c.to, .bounds = mon ? mon->usable : Box{}, .hz = mon ? mon->refreshRate : 60, .strip = c.strip});
    }
    m_mover.start(all, spec);
}

// remember the real frame so it isnt taken for a user move
void MacBackend::settled(WindowID id, const Box& asked, const Box& got, bool refused) {
    auto e = m_expected.find(id);
    if (e == m_expected.end() || !e->second.near(asked, 2)) return; // already has a new target
    e->second = got;
    // a few pixels off is just rounding
    if (m_wm && !m_parked.contains(id)) m_wm->windowSettled(id, refused ? got : Box{got.x, got.y, std::min(got.w, asked.w), std::min(got.h, asked.h)});
}

void MacBackend::hideWindow(WindowID id, const Monitor& m) {
    AnimationSpec now;
    now.enabled = false;
    slideOut(id, m, Box{}, now);
}

void MacBackend::slideOut(WindowID id, const Monitor& m, const Box& to, const AnimationSpec& spec) {
    auto it = m_windows.find(id);
    if (it == m_windows.end()) return;
    auto& t    = it->second;
    Box   cur  = m_expected.contains(id) ? m_expected[id] : axFrame(t.ax);
    Box   park = parkedFrame(m, m_wm ? m_wm->monitors() : std::vector<Monitor>{m}, cur);
    if (throughDock()) { setFrame(id, park); m_parked.insert(id); return; }
    m_parked.insert(id);
    m_expected[id]  = park;
    const bool slide = spec.enabled && !to.empty() && method() != "none";
    AnimationSpec s  = spec;
    s.enabled        = slide;
    m_mover.start({.id = id, .pid = t.pid, .win = t.ax, .from = cur, .to = slide ? to : park, .park = park, .hz = m.refreshRate}, s);
}

void MacBackend::focusWindow(WindowID id) {
    m_borders.poke();
    auto it = m_windows.find(id);
    if (it == m_windows.end()) return;
    AXUIElementRef win = (AXUIElementRef)CFRetain(it->second.ax);
    const pid_t    pid = it->second.pid;
    auto           serial = m_focusSerial;
    const uint64_t mine = ++*serial;
    // while a key is held only the window it ends on gets raised
    const auto now = CFAbsoluteTimeGetCurrent();
    const auto last = m_focusAsked.find(m_focusLast);
    const bool passing = id != m_focusLast && last != m_focusAsked.end() && now - last->second < 0.15;
    std::erase_if(m_focusAsked, [&](auto& a) { return now - a.second > 0.7; });
    m_focusAsked[id] = now;
    m_focusLast      = id;
    dispatch_after(passing ? dispatch_time(DISPATCH_TIME_NOW, 90 * NSEC_PER_MSEC) : DISPATCH_TIME_NOW, m_axQueue, ^{
        if (*serial == mine) { // focus already moved on
            AXUIElementSetAttributeValue(win, kAXMainAttribute, kCFBooleanTrue);
            AXUIElementPerformAction(win, kAXRaiseAction);
            if (NSRunningApplication* app = [NSRunningApplication runningApplicationWithProcessIdentifier:pid]; app && !app.active)
                [app activateWithOptions:NSApplicationActivateIgnoringOtherApps];
        }
        CFRelease(win);
    });
}

void MacBackend::raiseWindow(WindowID id) {
    m_borders.poke();
    auto it = m_windows.find(id);
    if (it == m_windows.end()) return;
    AXUIElementRef win = (AXUIElementRef)CFRetain(it->second.ax);
    dispatch_async(m_axQueue, ^{ AXUIElementPerformAction(win, kAXRaiseAction); CFRelease(win); });
}

void MacBackend::closeWindow(WindowID id) {
    auto it = m_windows.find(id);
    if (it == m_windows.end()) return;
    AXUIElementRef btn = nullptr;
    if (AXUIElementCopyAttributeValue(it->second.ax, kAXCloseButtonAttribute, (CFTypeRef*)&btn) == kAXErrorSuccess && btn) {
        AXUIElementPerformAction(btn, kAXPressAction);
        CFRelease(btn);
    }
}

// opening a folder can jump to a finder window on another desktop but the menu item never does
static bool newFinderWindow() {
    auto get = [](id el, CFStringRef attr) -> id {
        CFTypeRef v = nullptr;
        AXUIElementCopyAttributeValue((__bridge AXUIElementRef)el, attr, &v);
        return CFBridgingRelease(v);
    };
    NSRunningApplication* finder = [NSRunningApplication runningApplicationsWithBundleIdentifier:@"com.apple.finder"].firstObject;
    if (!finder) return false;
    id app = CFBridgingRelease(AXUIElementCreateApplication(finder.processIdentifier));
    AXUIElementSetMessagingTimeout((__bridge AXUIElementRef)app, 1);
    id bar = get(app, kAXMenuBarAttribute);
    if (!bar) return false;
    for (id title in get(bar, kAXChildrenAttribute))
        for (id menu in get(title, kAXChildrenAttribute))
            for (id item in get(menu, kAXChildrenAttribute))
                // cmd n so it works in any language
                if ([get(item, kAXMenuItemCmdCharAttribute) isEqual:@"N"] && [get(item, kAXMenuItemCmdModifiersAttribute) isEqual:@0])
                    return AXUIElementPerformAction((__bridge AXUIElementRef)item, kAXPressAction) == kAXErrorSuccess;
    return false;
}

Started MacBackend::exec(const std::string& cmdIn, const std::vector<std::pair<std::string, std::string>>& env) {
    std::string cmd = trim(cmdIn);
    Started started{.pid = 0, .app = "", .at = [NSDate date].timeIntervalSince1970};
    if (cmd.empty()) return started;
    const std::string here = [NSBundle.mainBundle.executablePath.stringByDeletingLastPathComponent UTF8String];
    const std::string path = std::string(getenv("PATH") ?: "/usr/bin:/bin") + ":/opt/homebrew/bin:/usr/local/bin:" + here; // and our hyprctl
    // open the mac app if the command isnt installed
    std::string first = cmd.substr(0, cmd.find(' '));
    bool onPath = first.find('/') != std::string::npos;
    for (auto& dir : splitArgs(path, ':')) if (!onPath && access((dir + "/" + first).c_str(), X_OK) == 0) onPath = true;
    auto installed = [](const std::string& b) { return [NSWorkspace.sharedWorkspace URLForApplicationWithBundleIdentifier:[NSString stringWithUTF8String:b.c_str()]] != nil; };
    const std::string bundle = macAppFor(first.substr(first.rfind('/') + 1), installed);
    if (!bundle.empty() && installed(bundle)) started.app = bundle;
    bool finder = false;
    if (!onPath && cmd.find("dmenu") == std::string::npos) { // pipes go to the stand in
        if (bundle == "com.apple.finder") finder = true;
        else if (!bundle.empty()) cmd = "open -b " + bundle + (cmd.size() > first.size() ? " --args" + cmd.substr(first.size()) : "");
    }
    if (first == "open") { // open -a and open -b
        static const std::regex APP(R"re(\s-(\w*[ab])\s+("[^"]*"|'[^']*'|(?:\\.|[^\s\\])+))re");
        if (std::smatch m; std::regex_search(cmd, m, APP)) {
            std::string name = std::regex_replace(m[2].str(), std::regex(R"(^["']|["']$|\\)"), "");
            if (m[1].str().back() == 'b') started.app = name;
            else if (NSString* p = [NSWorkspace.sharedWorkspace fullPathForApplication:[NSString stringWithUTF8String:name.c_str()]]) started.app = [[NSBundle bundleWithPath:p].bundleIdentifier UTF8String] ?: "";
            finder = started.app == "com.apple.finder" && m.prefix() == "open" && trim(m.suffix()).empty(); // no folder given
        }
    }
    if (finder) {
        log(LogLevel::Info, "exec: new finder window");
        dispatch_async(m_axQueue, ^{
            if (!newFinderWindow()) [NSWorkspace.sharedWorkspace openURL:NSFileManager.defaultManager.homeDirectoryForCurrentUser];
        });
        return started;
    }
    std::vector<std::string> envs;
    for (char** e = environ; *e; ++e) {
        std::string s = *e;
        if (!s.starts_with("PATH=")) envs.push_back(s);
    }
    envs.push_back("PATH=" + path + ":" + NSBundle.mainBundle.resourcePath.UTF8String + "/linux"); // stand ins go last
    envs.push_back("HYPRLAND_INSTANCE_SIGNATURE=" + signature);
    if (!getenv("XDG_RUNTIME_DIR")) envs.push_back("XDG_RUNTIME_DIR=" + runtimeDir);
    for (auto& [k, v] : env) envs.push_back(k + "=" + v);
    std::vector<char*> envp;
    for (auto& s : envs) envp.push_back(s.data());
    envp.push_back(nullptr);
    const char* argv[] = {"/bin/sh", "-c", cmd.c_str(), nullptr};
    pid_t pid;
    // dont pass our ignored signals to children
    posix_spawnattr_t attr;
    posix_spawnattr_init(&attr);
    sigset_t usual;
    sigemptyset(&usual);
    for (int sig : {SIGCHLD, SIGPIPE, SIGINT, SIGTERM, SIGHUP}) sigaddset(&usual, sig);
    posix_spawnattr_setsigdefault(&attr, &usual);
    posix_spawnattr_setflags(&attr, POSIX_SPAWN_SETSIGDEF);
    const int failed = posix_spawn(&pid, "/bin/sh", nullptr, &attr, (char* const*)argv, envp.data());
    posix_spawnattr_destroy(&attr);
    if (failed) log(LogLevel::Warn, "exec failed: {}", cmd);
    else { started.pid = pid; log(LogLevel::Info, "exec: {}", cmd); }
    return started;
}

bool MacBackend::startedBy(const Started& s, const Window& w) {
    if (!s.app.empty() && w.bundleID == s.app) return true;
    struct proc_bsdinfo info;
    pid_t  p     = w.pid;
    double began = 0;
    for (int i = 0; i < 16 && p > 1; ++i) {
        if (s.pid && p == s.pid) return true;
        if (proc_pidinfo(p, PROC_PIDTBSDINFO, 0, &info, sizeof(info)) != sizeof(info)) break;
        if (p == w.pid) began = (double)info.pbi_start_tvsec + (double)info.pbi_start_tvusec / 1e6;
        p = (pid_t)info.pbi_ppid;
    }
    return s.app.empty() && began >= s.at; // unknown app so take the next one
}

void MacBackend::warpCursor(double x, double y) {
    CGWarpMouseCursorPosition(CGPointMake(x, y));
    CGAssociateMouseAndMouseCursorPosition(true);
}

std::pair<double, double> MacBackend::cursorPos() {
    CGEventRef e = CGEventCreate(nullptr);
    CGPoint    p = CGEventGetLocation(e);
    CFRelease(e);
    return {p.x, p.y};
}

void MacBackend::quit() {
    // give hyprctl time to get its answer
    after(50, [this] { shutdown(); endRescue(); exit(0); });
}

// error bar and notifications
static NSPanel* makeBar(NSRect r, NSColor* bg) {
    NSPanel* p = [[NSPanel alloc] initWithContentRect:r styleMask:NSWindowStyleMaskBorderless | NSWindowStyleMaskNonactivatingPanel backing:NSBackingStoreBuffered defer:NO];
    p.level              = NSStatusWindowLevel + 1;
    p.ignoresMouseEvents = YES;
    p.opaque             = NO;
    p.backgroundColor    = bg;
    p.hasShadow          = NO;
    p.collectionBehavior = NSWindowCollectionBehaviorCanJoinAllSpaces | NSWindowCollectionBehaviorStationary;
    NSTextField* t = [NSTextField wrappingLabelWithString:@""];
    t.textColor = NSColor.whiteColor;
    t.font      = [NSFont monospacedSystemFontOfSize:12 weight:NSFontWeightRegular];
    t.frame     = NSInsetRect(NSMakeRect(0, 0, r.size.width, r.size.height), 10, 5);
    t.autoresizingMask = NSViewWidthSizable | NSViewHeightSizable;
    [p.contentView addSubview:t];
    return p;
}

void MacBackend::showErrorBar(const std::vector<std::string>& lines) {
    NSPanel* p = (__bridge NSPanel*)m_errorPanel;
    if (lines.empty()) { [p orderOut:nil]; return; }
    NSScreen* s = NSScreen.mainScreen ?: NSScreen.screens.firstObject;
    std::string text = std::format("Config error{} in {}:", lines.size() > 1 ? "s" : "", m_cfg.path());
    for (size_t i = 0; i < lines.size() && i < 8; ++i) text += "\n" + lines[i];
    if (lines.size() > 8) text += std::format("\n({} more)", lines.size() - 8);
    const CGFloat h = 18 * std::min<size_t>(lines.size() + 1, 10) + 12;
    NSRect r = NSMakeRect(s.frame.origin.x, NSMaxY(s.frame) - h, s.frame.size.width, h);
    if (!p) { p = makeBar(r, [NSColor colorWithSRGBRed:0.78 green:0.16 blue:0.16 alpha:0.92]); m_errorPanel = (__bridge_retained void*)p; }
    [p setFrame:r display:YES];
    ((NSTextField*)p.contentView.subviews.firstObject).stringValue = [NSString stringWithUTF8String:text.c_str()];
    [p orderFrontRegardless];
}

void MacBackend::notify(const std::string& text, int ms) {
    NSScreen* s = NSScreen.mainScreen ?: NSScreen.screens.firstObject;
    NSRect r = NSMakeRect(NSMaxX(s.visibleFrame) - 440, NSMaxY(s.visibleFrame) - 66, 420, 50);
    NSPanel* p = (__bridge NSPanel*)m_notifyPanel;
    const uint64_t shown = ++m_notifySerial;
    if (text.empty()) { [p orderOut:nil]; return; }
    if (!p) { p = makeBar(r, [NSColor colorWithWhite:0.12 alpha:0.92]); m_notifyPanel = (__bridge_retained void*)p; }
    [p setFrame:r display:YES];
    ((NSTextField*)p.contentView.subviews.firstObject).stringValue = [NSString stringWithUTF8String:text.c_str()];
    [p orderFrontRegardless];
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)std::max(500, ms) * NSEC_PER_MSEC), dispatch_get_main_queue(), ^{ if (shown == m_notifySerial) [p orderOut:nil]; }); // unless there is a newer one
}

// keybinds
void MacBackend::startEventTap() {
    CGEventMask mask = CGEventMaskBit(kCGEventKeyDown) | CGEventMaskBit(kCGEventKeyUp) | CGEventMaskBit(kCGEventFlagsChanged) |
                       CGEventMaskBit(kCGEventLeftMouseDown) | CGEventMaskBit(kCGEventLeftMouseUp) | CGEventMaskBit(kCGEventLeftMouseDragged) |
                       CGEventMaskBit(kCGEventRightMouseDown) | CGEventMaskBit(kCGEventRightMouseUp) | CGEventMaskBit(kCGEventRightMouseDragged) |
                       CGEventMaskBit(kCGEventOtherMouseDown) | CGEventMaskBit(kCGEventOtherMouseUp) | CGEventMaskBit(kCGEventOtherMouseDragged) |
                       CGEventMaskBit(kCGEventScrollWheel) | CGEventMaskBit(kCGEventMouseMoved) | CGEventMaskBit(NX_SYSDEFINED);
    tap = CGEventTapCreate(kCGSessionEventTap, kCGHeadInsertEventTap, kCGEventTapOptionDefault, mask, tapCallback, nullptr);
    if (!tap) { log(LogLevel::Err, "could not create the key event tap: allow Hyprcider in Privacy & Security > Accessibility and Input Monitoring"); return; }
    CFRunLoopSourceRef src = CFMachPortCreateRunLoopSource(nullptr, tap, 0);
    CFRunLoopAddSource(CFRunLoopGetMain(), src, kCFRunLoopCommonModes);
    CFRelease(src);
    CGEventTapEnable(tap, true);
}

uint32_t MacBackend::modsFrom(CGEventFlags f) const {
    // super is cmd unless super_key says otherwise
    const std::string superKey = m_cfg.getStr("hyprcider:super_key");
    const bool cmd = f & kCGEventFlagMaskCommand, opt = f & kCGEventFlagMaskAlternate, ctl = f & kCGEventFlagMaskControl;
    uint32_t mods = 0;
    if (f & kCGEventFlagMaskShift) mods |= MOD_SHIFT;
    if (f & kCGEventFlagMaskAlphaShift) mods |= MOD_CAPS;
    if (superKey == "option") { if (opt) mods |= MOD_SUPER; if (cmd) mods |= MOD_ALT; if (ctl) mods |= MOD_CTRL; }
    else if (superKey == "ctrl") { if (ctl) mods |= MOD_SUPER; if (cmd) mods |= MOD_CTRL; if (opt) mods |= MOD_ALT; }
    else { if (cmd) mods |= MOD_SUPER; if (opt) mods |= MOD_ALT; if (ctl) mods |= MOD_CTRL; }
    return mods;
}

void MacBackend::flushMotion() {
    m_mouseQueued  = false;
    m_mouseHandled = CFAbsoluteTimeGetCurrent();
    if (!m_wm) return;
    if (m_wm->dragging()) m_wm->handleMotion(m_mouse.x, m_mouse.y);
    else if (m_hovering && !(ownWindowHasKeys && ownWindowHasKeys())) m_wm->handleHover(m_mouse.x, m_mouse.y);
}

// mice report way more often than we draw
void MacBackend::queueMotion(CGPoint p, bool hovering) {
    m_mouse    = p;
    m_hovering = hovering;
    if (m_mouseQueued) return;
    m_mouseQueued = true;
    const double gap = hovering ? 0.025 : 0.008, wait = std::clamp(m_mouseHandled + gap - CFAbsoluteTimeGetCurrent(), 0.0, gap);
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(wait * NSEC_PER_SEC)), dispatch_get_main_queue(), ^{ if (m_mouseQueued) this->flushMotion(); });
}

// the tap was off so we may have missed a release
void MacBackend::tapRestarted() {
    if (m_wm) m_wm->forgetKeys();
    m_leftHeld = CGEventSourceButtonState(kCGEventSourceStateCombinedSessionState, kCGMouseButtonLeft);
    if (!m_leftHeld) { m_title = {}; m_bars.highlight({}, ""); }
    if (!m_wm || !m_wm->dragging()) return;
    for (auto b : {kCGMouseButtonLeft, kCGMouseButtonRight, kCGMouseButtonCenter})
        if (CGEventSourceButtonState(kCGEventSourceStateCombinedSessionState, b)) return;
    m_wm->endDrag();
}

bool MacBackend::onMouse(CGEventType type, CGEventRef ev) {
    if (!m_wm) return false;
    const CGPoint  p    = CGEventGetLocation(ev);
    const uint32_t mods = modsFrom(CGEventGetFlags(ev));
    if (type == kCGEventScrollWheel) {
        const int64_t dy = CGEventGetIntegerValueField(ev, kCGScrollWheelEventPointDeltaAxis1);
        const int64_t dx = CGEventGetIntegerValueField(ev, kCGScrollWheelEventPointDeltaAxis2);
        if (std::abs(dx) > std::abs(dy)) return m_wm->handleWheel(mods, dx > 0 ? "mouse_left" : "mouse_right");
        return dy != 0 && m_wm->handleScroll(mods, dy > 0);
    }
    if (type == kCGEventLeftMouseDragged || type == kCGEventRightMouseDragged || type == kCGEventOtherMouseDragged) {
        if (!m_wm->dragging()) { // the apps own drag
            if (type == kCGEventLeftMouseDragged) titleDrag(p);
            return false;
        }
        queueMotion(p, false);
        return true;
    }
    if (type == kCGEventMouseMoved) { queueMotion(p, true); return false; }
    const bool down = type == kCGEventLeftMouseDown || type == kCGEventRightMouseDown || type == kCGEventOtherMouseDown;
    const int64_t n = CGEventGetIntegerValueField(ev, kCGMouseEventButtonNumber);
    m_mouseQueued = false; // the release has the final position
    const bool ours = m_wm->handleButton(mods, 272 + (int)n, down, p.x, p.y);
    if (type == kCGEventLeftMouseUp) { m_leftHeld = false; titleRelease(p); }
    if (type == kCGEventLeftMouseDown) {
        m_leftHeld = true;
        m_focusAsked.clear(); // from here on the mouse decides
        m_title    = {};
        if (!ours && m_cfg.getInt("hyprcider:title_bar_stacking")) {
            m_title = {.id = windowAt(p.x, p.y).value_or(0), .down = p};
            if (m_title.id) SLSGetWindowBounds(SLSMainConnectionID(), m_title.id, &m_title.was);
        }
    }
    return ours;
}

bool MacBackend::menuOpen() {
    NSArray* infos = (__bridge_transfer NSArray*)CGWindowListCopyWindowInfo(kCGWindowListOptionOnScreenOnly | kCGWindowListExcludeDesktopElements, kCGNullWindowID);
    for (NSDictionary* d in infos)
        if ([d[(__bridge id)kCGWindowLayer] intValue] == CGWindowLevelForKey(kCGPopUpMenuWindowLevelKey)) return true;
    return false;
}

std::optional<WindowID> MacBackend::windowAt(double x, double y) {
    // ask for the window under a click since the list has invisible overlays
    const WindowID hit = (WindowID)[NSWindow windowNumberAtPoint:NSMakePoint(x, primaryHeight() - y) belowWindowWithWindowNumber:0];
    return m_windows.contains(hit) ? hit : 0;
}

static NSArray* inputSources() { // the input menu
    NSDictionary* want = @{(__bridge NSString*)kTISPropertyInputSourceCategory : (__bridge NSString*)kTISCategoryKeyboardInputSource,
                           (__bridge NSString*)kTISPropertyInputSourceIsSelectCapable : @YES};
    return CFBridgingRelease(TISCreateInputSourceList((__bridge CFDictionaryRef)want, false));
}

IBackend::Layouts MacBackend::keyboardLayouts() {
    Layouts out;
    id now = CFBridgingRelease(TISCopyCurrentKeyboardInputSource());
    for (id s in inputSources()) {
        if (CFEqual((__bridge CFTypeRef)s, (__bridge CFTypeRef)now)) out.active = (int)out.names.size();
        out.names.push_back(str((CFStringRef)TISGetInputSourceProperty((__bridge TISInputSourceRef)s, kTISPropertyLocalizedName)));
    }
    out.capsLock = CGEventSourceFlagsState(kCGEventSourceStateHIDSystemState) & kCGEventFlagMaskAlphaShift;
    return out;
}

void MacBackend::useLayout(int i) {
    NSArray* all = inputSources();
    if (i >= 0 && i < (int)all.count) TISSelectInputSource((__bridge TISInputSourceRef)all[(NSUInteger)i]);
}

void MacBackend::layoutSwitched() {
    readLayout();
    const Layouts l = keyboardLayouts();
    if (m_wm && l.active < (int)l.names.size()) m_wm->layoutSwitched(l.names[(size_t)l.active]);
}

bool MacBackend::locked() {
    NSDictionary* d = CFBridgingRelease(CGSessionCopyCurrentDictionary());
    return [d[@"CGSSessionScreenIsLocked"] boolValue];
}

// use the layout so q is where the user expects it
void MacBackend::readLayout() {
    m_layoutKeys.clear();
    TISInputSourceRef src = TISCopyCurrentASCIICapableKeyboardLayoutInputSource(); // use the latin layout for cyrillic
    auto data = src ? (CFDataRef)TISGetInputSourceProperty(src, kTISPropertyUnicodeKeyLayoutData) : nullptr;
    static const std::map<UniChar, const char*> NAMES = {
        {'-', "minus"}, {'=', "equal"}, {'[', "bracketleft"}, {']', "bracketright"}, {'\\', "backslash"}, {';', "semicolon"}, {'\'', "apostrophe"},
        {',', "comma"}, {'.', "period"}, {'/', "slash"}, {'`', "grave"}, {'<', "less"}, {'>', "greater"}, {'&', "ampersand"}, {'"', "quotedbl"},
        {'(', "parenleft"}, {')', "parenright"}, {'_', "underscore"}, {'!', "exclam"}, {'*', "asterisk"}, {'$', "dollar"}, {':', "colon"}, {'+', "plus"},
        {'#', "numbersign"}, {'^', "asciicircum"}, {'~', "asciitilde"}, {'@', "at"}, {'|', "bar"}, {'?', "question"}, {'%', "percent"},
        {0xE9, "eacute"}, {0xE8, "egrave"}, {0xE7, "ccedilla"}, {0xE0, "agrave"}, {0xF9, "ugrave"}, {0xF1, "ntilde"}, {0xE4, "adiaeresis"}, {0xF6, "odiaeresis"},
        {0xFC, "udiaeresis"}, {0xDF, "ssharp"}, {0xE5, "aring"}, {0xE6, "ae"}, {0xF8, "oslash"}, {0xA7, "section"}, {0xB4, "dead_acute"}, {0xA8, "dead_diaeresis"}};
    for (uint16_t code = 0; data && code <= 0x32; ++code) {
        const std::string us = usKeyName(code);
        if (us.empty() || us == "return" || us == "tab" || us == "space") continue;
        UInt32  dead = 0;
        UniChar out[4];
        UniCharCount n = 0;
        if (UCKeyTranslate((const UCKeyboardLayout*)CFDataGetBytePtr(data), code, kUCKeyActionDisplay, 0, LMGetKbdType(), kUCKeyTranslateNoDeadKeysMask, &dead, 4, &n, out) != noErr || n != 1) continue;
        std::string name;
        if ((out[0] >= 'a' && out[0] <= 'z') || (out[0] >= '0' && out[0] <= '9')) name = std::string(1, (char)out[0]);
        else if (auto it = NAMES.find(out[0]); it != NAMES.end()) name = it->second;
        if (!name.empty() && name != us) m_layoutKeys[code] = name;
    }
    if (src) CFRelease(src);
    if (!m_layoutKeys.empty()) log(LogLevel::Info, "keyboard layout: {} keys differ from a US keyboard", m_layoutKeys.size());
}

std::string MacBackend::keyNameFor(uint16_t code) {
    auto it = m_layoutKeys.find(code);
    return it != m_layoutKeys.end() ? it->second : usKeyName(code);
}

std::string MacBackend::asSuper(const std::string& k) const {
    const std::string super = m_cfg.getStr("hyprcider:super_key");
    if ((super != "option" && super != "ctrl") || k.size() < 6) return k;
    const std::string side = k.substr(k.size() - 2), real = super == "option" ? "alt" : "control";
    if (k == real + side) return "super" + side;
    if (k == "super" + side) return real + side;
    return k;
}

bool MacBackend::onKey(CGEventType type, CGEventRef ev) {
    if (!m_wm) return false;
    const uint16_t code  = (uint16_t)CGEventGetIntegerValueField(ev, kCGKeyboardEventKeycode);
    const CGEventFlags f = CGEventGetFlags(ev);
    const uint32_t mods = modsFrom(f);
    const std::string name = keyNameFor(code), us = usKeyName(code);
    if (name.empty()) return false;
    if (keyCapture && type != kCGEventFlagsChanged) {
        if (type == kCGEventKeyDown) { auto done = std::move(keyCapture); keyCapture = nullptr; done(mods & ~(uint32_t)MOD_CAPS, name); }
        return true;
    }
    if (ownWindowHasKeys && ownWindowHasKeys()) { m_wm->forgetKeys(); return false; }
    if (type == kCGEventFlagsChanged) { // modifiers alone always pass through
        struct Bit { uint16_t code; CGEventFlags device, any; };
        static const Bit BITS[] = {{0x37, 0x8, kCGEventFlagMaskCommand}, {0x36, 0x10, kCGEventFlagMaskCommand}, {0x38, 0x2, kCGEventFlagMaskShift}, {0x3C, 0x4, kCGEventFlagMaskShift},
                                   {0x3A, 0x20, kCGEventFlagMaskAlternate}, {0x3D, 0x40, kCGEventFlagMaskAlternate}, {0x3B, 0x1, kCGEventFlagMaskControl}, {0x3E, 0x2000, kCGEventFlagMaskControl}};
        for (auto& b : BITS) {
            if (b.code != code) continue;
            const bool tells = f & 0x207F; // real keyboards say which side
            const std::string key = asSuper(name);
            m_wm->handleKey(mods, key, tells ? f & b.device : f & b.any, false, key);
            return false;
        }
        if (code == 0x39) for (bool down : {true, false}) m_wm->handleKey(mods, name, down, false); // caps lock only reports the switch
        return false;
    }
    const bool repeat = CGEventGetIntegerValueField(ev, kCGKeyboardEventAutorepeat) != 0;
    if (m_wm->handleKey(mods, name, type == kCGEventKeyDown, repeat, us)) return true;
    controlToCommand(ev, name);
    return false;
}

// no bind took it so send it as cmd
void MacBackend::controlToCommand(CGEventRef ev, const std::string& key) {
    CGEventFlags f = CGEventGetFlags(ev);
    if (!(f & kCGEventFlagMaskControl) || f & kCGEventFlagMaskCommand) return;
    if (!m_cfg.getInt("hyprcider:control_shortcuts") || m_cfg.getStr("hyprcider:super_key") == "ctrl") return; // ctrl is super so cmd still works
    const auto to = controlShortcut(key, f & kCGEventFlagMaskShift, str((__bridge CFStringRef)NSWorkspace.sharedWorkspace.frontmostApplication.bundleIdentifier));
    if (to == ControlKey::Leave) return;
    constexpr CGEventFlags LCTL = 0x1, LSHIFT = 0x2, RSHIFT = 0x4, LCMD = 0x8, RCMD = 0x10, RCTL = 0x2000; // left and right bits
    if (f & LCTL) f |= LCMD;
    if (f & RCTL) f |= RCMD;
    f = (f & ~(kCGEventFlagMaskControl | LCTL | RCTL)) | kCGEventFlagMaskCommand;
    if (to == ControlKey::CommandWithoutShift) f &= ~(kCGEventFlagMaskShift | LSHIFT | RSHIFT);
    CGEventSetFlags(ev, f);
}

// media keys are a different event
bool MacBackend::onMediaKey(CGEventRef ev) {
    NSEvent* e = m_wm ? [NSEvent eventWithCGEvent:ev] : nil;
    if (e.type != NSEventTypeSystemDefined || e.subtype != 8) return false;
    static const std::map<int, const char*> NAMES = {
        {NX_KEYTYPE_SOUND_UP, "xf86audioraisevolume"}, {NX_KEYTYPE_SOUND_DOWN, "xf86audiolowervolume"}, {NX_KEYTYPE_MUTE, "xf86audiomute"},
        {NX_KEYTYPE_BRIGHTNESS_UP, "xf86monbrightnessup"}, {NX_KEYTYPE_BRIGHTNESS_DOWN, "xf86monbrightnessdown"}, {NX_KEYTYPE_PLAY, "xf86audioplay"},
        {NX_KEYTYPE_NEXT, "xf86audionext"}, {NX_KEYTYPE_FAST, "xf86audionext"}, {NX_KEYTYPE_PREVIOUS, "xf86audioprev"}, {NX_KEYTYPE_REWIND, "xf86audioprev"},
        {NX_KEYTYPE_ILLUMINATION_UP, "xf86kbdbrightnessup"}, {NX_KEYTYPE_ILLUMINATION_DOWN, "xf86kbdbrightnessdown"}, {NX_KEYTYPE_EJECT, "xf86eject"}};
    const auto it = NAMES.find((int)((e.data1 & 0xFFFF0000) >> 16));
    if (it == NAMES.end() || (ownWindowHasKeys && ownWindowHasKeys())) return false;
    const uint32_t mods = modsFrom(CGEventGetFlags(ev));
    if (m_wm->mediaKeyIsSystems(mods & ~(uint32_t)MOD_CAPS, it->second)) return false;
    return m_wm->handleKey(mods, it->second, ((e.data1 >> 8) & 0xFF) == NX_KEYDOWN, e.data1 & 1);
}

CGEventFlags MacBackend::flagsFor(uint32_t mods) const {
    const std::string super = m_cfg.getStr("hyprcider:super_key");
    CGEventFlags f = 0;
    if (mods & MOD_SHIFT) f |= kCGEventFlagMaskShift;
    if (mods & MOD_CAPS) f |= kCGEventFlagMaskAlphaShift;
    if (mods & MOD_SUPER) f |= super == "option" ? kCGEventFlagMaskAlternate : super == "ctrl" ? kCGEventFlagMaskControl : kCGEventFlagMaskCommand;
    if (mods & MOD_ALT) f |= super == "option" ? kCGEventFlagMaskCommand : kCGEventFlagMaskAlternate;
    if (mods & MOD_CTRL) f |= super == "ctrl" ? kCGEventFlagMaskCommand : kCGEventFlagMaskControl;
    return f;
}

void MacBackend::sendKey(uint32_t mods, const std::string& key, WindowID to, int state) {
    const auto it  = m_windows.find(to);
    const pid_t pid = it == m_windows.end() ? 0 : it->second.pid;
    if (to && !pid) return;
    auto post = [&](CGEventRef ev) {
        if (!ev) return;
        CGEventSetFlags(ev, flagsFor(mods));
        CGEventSetIntegerValueField(ev, kCGEventSourceUserData, OWN_EVENT);
        if (pid) CGEventPostToPid(pid, ev);
        else CGEventPost(kCGSessionEventTap, ev);
        CFRelease(ev);
    };
    for (int down : {1, 0}) {
        if (state != 2 && state != down) continue;
        if (key.starts_with("mouse:")) {
            const int n = std::atoi(key.c_str() + 6) - 272;
            const auto [x, y] = cursorPos();
            const CGEventType t = n == 0 ? (down ? kCGEventLeftMouseDown : kCGEventLeftMouseUp) : n == 1 ? (down ? kCGEventRightMouseDown : kCGEventRightMouseUp) : (down ? kCGEventOtherMouseDown : kCGEventOtherMouseUp);
            if (n >= 0 && n < 32) post(CGEventCreateMouseEvent(nullptr, t, CGPointMake(x, y), (CGMouseButton)n));
            continue;
        }
        const std::string name = key.starts_with("code:") ? keyForCode(std::atoi(key.c_str() + 5)) : key;
        int code = -1;
        for (int c = 0; c < 128 && code < 0; ++c) if (!name.empty() && (key == name ? keyNameFor((uint16_t)c) : usKeyName((uint16_t)c)) == name) code = c;
        if (code < 0) { log(LogLevel::Warn, "can't send key {}: a Mac keyboard has none", key); return; }
        post(CGEventCreateKeyboardEvent(nullptr, (CGKeyCode)code, down));
    }
}

std::optional<Box> MacBackend::frameNow(WindowID id) {
    CGRect r{};
    if (!m_windows.contains(id) || SLSGetWindowBounds(SLSMainConnectionID(), id, &r) != kCGErrorSuccess) return std::nullopt;
    return Box{r.origin.x, r.origin.y, r.size.width, r.size.height};
}

void MacBackend::after(int ms, std::function<void()> fn) {
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)ms * (int64_t)NSEC_PER_MSEC), dispatch_get_main_queue(), ^{ fn(); });
}

void MacBackend::whenGone(pid_t pid, std::function<void()> fn) {
    dispatch_source_t s = dispatch_source_create(DISPATCH_SOURCE_TYPE_PROC, (uintptr_t)pid, DISPATCH_PROC_EXIT, dispatch_get_main_queue());
    if (!s) return;
    dispatch_source_set_event_handler(s, ^{
        dispatch_source_cancel(s); // the handler holds the source until then
        fn();
    });
    dispatch_resume(s);
}

void MacBackend::signalProcess(pid_t pid, int sig) {
    if (pid > 1 && pid != getpid()) kill(pid, sig);
}

void MacBackend::setDisplays(bool on) { exec(on ? "/usr/bin/caffeinate -u -t 1" : "/usr/bin/pmset displaysleepnow", {}); }

// live reload
void MacBackend::watchConfig() {
    if (m_configSource) { dispatch_source_cancel((__bridge dispatch_source_t)m_configSource); CFBridgingRelease(m_configSource); m_configSource = nullptr; }
    int fd = open(m_cfg.path().c_str(), O_EVTONLY);
    if (fd < 0) return;
    dispatch_source_t src = dispatch_source_create(DISPATCH_SOURCE_TYPE_VNODE, fd, DISPATCH_VNODE_WRITE | DISPATCH_VNODE_DELETE | DISPATCH_VNODE_RENAME | DISPATCH_VNODE_EXTEND, dispatch_get_main_queue());
    dispatch_source_set_event_handler(src, ^{
        dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 150 * NSEC_PER_MSEC), dispatch_get_main_queue(), ^{
            if (!m_cfg.getInt("misc:disable_autoreload") && m_wm) {
                log(LogLevel::Info, "config changed, reloading");
                m_wm->reloadConfig();
            }
            this->watchConfig(); // editors replace the file so watch the new one
        });
    });
    dispatch_source_set_cancel_handler(src, ^{ close(fd); });
    dispatch_resume(src);
    m_configSource = (__bridge_retained void*)src;
}

// our own hyprctl commands
static std::string macCommand(const std::vector<std::string>& p) {
    const std::string what = p.size() > 1 ? p[1] : "", arg = p.size() > 2 ? p[2] : "";
    if (what == "lock") {
        static auto lock = (int (*)())dlsym(dlopen("/System/Library/PrivateFrameworks/login.framework/login", RTLD_LAZY), "SACLockScreenImmediate");
        if (!lock) return "this macOS has no way to lock the screen from here";
        lock();
        return "ok";
    }
    if (what == "media") {
        const int key = arg == "play" ? NX_KEYTYPE_PLAY : arg == "next" ? NX_KEYTYPE_NEXT : arg == "previous" ? NX_KEYTYPE_PREVIOUS : -1;
        if (key < 0) return "mac media: play, next or previous";
        for (int state : {NX_KEYDOWN, NX_KEYUP}) {
            NSEvent* e = [NSEvent otherEventWithType:NSEventTypeSystemDefined location:NSZeroPoint modifierFlags:(NSUInteger)(state << 8) timestamp:0 windowNumber:0 context:nil subtype:8 data1:(key << 16) | (state << 8) data2:-1];
            CGEventRef ev = e.CGEvent;
            if (!ev) return "could not send the key";
            CGEventSetIntegerValueField(ev, kCGEventSourceUserData, OWN_EVENT);
            CGEventPost(kCGSessionEventTap, ev);
        }
        return "ok";
    }
    if (what == "brightness") {
        static void* lib = dlopen("/System/Library/PrivateFrameworks/DisplayServices.framework/DisplayServices", RTLD_LAZY);
        static auto get = (int (*)(CGDirectDisplayID, float*))dlsym(lib, "DisplayServicesGetBrightness");
        static auto set = (int (*)(CGDirectDisplayID, float))dlsym(lib, "DisplayServicesSetBrightness");
        CGDirectDisplayID on[16], display = CGMainDisplayID();
        uint32_t n = 0;
        CGGetActiveDisplayList(16, on, &n);
        for (uint32_t i = 0; i < n; ++i) if (CGDisplayIsBuiltin(on[i])) display = on[i];
        float now = 0;
        if (!get || !set || get(display, &now) != 0) return "macOS can't set the brightness of this display";
        if (arg.empty() || arg == "get") return std::format("{:.0f}", now * 100);
        const float v = (float)std::atof(arg.c_str()) / 100;
        const float to = arg.ends_with("+") ? now + v : arg.ends_with("-") ? now - v : v;
        return set(display, std::clamp(to, 0.01f, 1.f)) == 0 ? "ok" : "macOS can't set the brightness of this display";
    }
    return "mac: brightness, lock or media";
}

std::string MacBackend::platformCommand(const std::string& req) {
    auto parts = splitArgs(req, ' ');
    if (parts[0] == "animstats")
        return std::format("{{\"method\": \"{}\", \"dockPayload\": {}, \"accessibility\": {}, \"last\": {}, \"summary\": {}, \"log\": \"{}\"}}", method(),
                           m_sa.available(true) ? "true" : "false", m_mover.statsJson(), m_anim.lastJson(), m_anim.summary(), m_anim.logPath());
    if (parts[0] == "settings") { openSettings(); return "ok"; }
    if (parts[0] == "mac") return macCommand(parts);
    if (parts[0] == "animtest") {
        // hyprctl animtest
        std::string m = parts.size() > 1 ? parts[1] : method();
        int n = parts.size() > 2 ? std::max(1, std::atoi(parts[2].c_str())) : 10;
        if (m != "live" && m != "snapshot" && m != "ax") return "animtest: method must be ax, live or snapshot";
        if (m != "ax" && !m_sa.available(true)) m = "ax"; // no payload so its accessibility
        m_methodOverride = m;
        const bool master = m_cfg.getStr("general:layout") == "master";
        for (int i = 0; i < n; ++i)
            dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(i * 1500) * NSEC_PER_MSEC), dispatch_get_main_queue(), ^{
                if (m_wm) m_wm->dispatch(master ? "layoutmsg" : "togglesplit", master ? "orientationnext" : "");
            });
        dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(n * 1500 + 500) * NSEC_PER_MSEC), dispatch_get_main_queue(), ^{ m_methodOverride.clear(); });
        return std::format("animtest: {} retiles with the {} method, one every 1.5 s. Then run: hyprctl animstats", n, m);
    }
    return "unknown request";
}

} // namespace hm
