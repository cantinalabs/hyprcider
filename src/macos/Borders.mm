#include "Borders.hpp"
#include "AXMover.hpp"
#include "SkyLight.h"
#import <AppKit/AppKit.h>
#import <QuartzCore/QuartzCore.h>
#include <algorithm>
#include <cmath>
#include <dlfcn.h>
#include <mutex>
#include <pthread/qos.h>
#include <ranges>
#include <thread>

namespace hm {

static constexpr double UNDER = 14; // how far it goes under the window

struct Borders::Line {
    NSPanel*         panel = nil;
    CAGradientLayer* color = nil;
    CAShapeLayer*    ring  = nil;
    Border           want;
    CGRect           window = CGRectZero;
    double           radius = 10, drawnRadius = 0, drawnSize = 0;
    ~Line() { [panel orderOut:nil]; }
};

// macos 26 has different corner radii
static double cornerRadius(WindowID id) {
    static void* lib = dlopen("/System/Library/PrivateFrameworks/SkyLight.framework/SkyLight", RTLD_LAZY);
    static auto  query   = (CFTypeRef(*)(int, CFArrayRef, int))dlsym(lib, "SLSWindowQueryWindows");
    static auto  windows = (CFTypeRef(*)(CFTypeRef))dlsym(lib, "SLSWindowQueryResultCopyWindows");
    static auto  advance = (bool (*)(CFTypeRef))dlsym(lib, "SLSWindowIteratorAdvance");
    static auto  radii   = (CFArrayRef(*)(CFTypeRef))dlsym(lib, "SLSWindowIteratorGetCornerRadii");
    double r = 10; // older radius
    if (!query || !windows || !advance || !radii) return r;
    CFTypeRef q = query(SLSMainConnectionID(), (__bridge CFArrayRef)@[@(id)], 1), it = q ? windows(q) : nullptr;
    if (it && advance(it)) if (CFArrayRef a = radii(it)) if (NSArray* list = (__bridge NSArray*)a; list.count) r = [list[0] doubleValue];
    if (it) CFRelease(it);
    if (q) CFRelease(q);
    return r;
}

static NSArray* cgColors(const Gradient& g) {
    NSMutableArray* out = [NSMutableArray array];
    for (uint32_t c : g.colors) [out addObject:(__bridge id)[NSColor colorWithSRGBRed:(c >> 16 & 255) / 255.0 green:(c >> 8 & 255) / 255.0 blue:(c & 255) / 255.0 alpha:(c >> 24) / 255.0].CGColor];
    if (out.count == 1) [out addObject:out[0]];
    return out;
}

// moves the panels from its own thread so a busy main thread cant hold them up
class Follower {
  public:
    struct Tail { uint32_t panel; double size; };
    std::function<void(uint32_t)> resized; // set before anything moves
    bool works() const { return m_conn != 0; }
    static Follower& get() { static Follower* f = new Follower; return *f; }

    void set(std::map<uint32_t, Tail> tails) {
        std::lock_guard lock(m_mutex);
        std::vector<uint32_t> ids;
        for (auto& [id, t] : tails) ids.push_back(id);
        const bool same = ids.size() == m_tails.size() && std::ranges::equal(ids, m_tails | std::views::keys);
        m_tails = std::move(tails);
        std::erase_if(m_showing, [&](auto& p) { return std::ranges::none_of(m_tails, [&](auto& t) { return t.second.panel == p.first; }); });
        if (!same && m_conn) SLSRequestNotificationsForWindows(m_conn, ids.data(), (int)ids.size());
    }
    void screens(std::vector<CGRect> all) { std::lock_guard lock(m_mutex); m_screens = std::move(all); }
    bool showing(uint32_t panel) { std::lock_guard lock(m_mutex); const auto it = m_showing.find(panel); return it != m_showing.end() && it->second; }
    void follow(uint32_t id) {
        std::lock_guard lock(m_mutex); // or an older position could win
        const auto it = m_tails.find(id);
        CGRect r{};
        if (it == m_tails.end() || SLSGetWindowBounds(SLSMainConnectionID(), id, &r) != kCGErrorSuccess) return;
        CGPoint at = CGPointMake(r.origin.x - it->second.size, r.origin.y - it->second.size);
        SLSMoveWindow(SLSMainConnectionID(), it->second.panel, &at);
        // hidden while its window waits at the edge
        const bool seen = m_screens.empty() || std::ranges::any_of(m_screens, [&](CGRect s) { const CGRect in = CGRectIntersection(s, r); return !CGRectIsNull(in) && in.size.width > 2 && in.size.height > 2; });
        const auto was = m_showing.find(it->second.panel);
        if (was != m_showing.end() && was->second == seen) return;
        if (SLSSetWindowAlpha(SLSMainConnectionID(), it->second.panel, seen ? 1 : 0) == kCGErrorSuccess) m_showing[it->second.panel] = seen;
    }

  private:
    Follower() {
        mach_port_t port = 0;
        if (SLSNewConnection(0, &m_conn) != kCGErrorSuccess || SLSGetEventPort(m_conn, &port) != kCGErrorSuccess) { m_conn = 0; return; }
        for (uint32_t moved : {806u, 807u})
            SLSRegisterConnectionNotifyProc(m_conn, [](uint32_t kind, void* data, size_t size, void*, int) {
                if (!data || size < sizeof(uint32_t)) return;
                const uint32_t id = *(uint32_t*)data;
                for (int i = 0; i < 4 && !AXMover::whileSteady([&] { get().follow(id); }); ++i) {} // the screen may be held for a frame
                if (kind == 807 && get().resized) get().resized(id);
            }, moved, nullptr);
        std::thread([this, port] {
            pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0);
            CFMachPortContext ctx{0, this, nullptr, nullptr, nullptr};
            CFMachPortRef p = CFMachPortCreateWithPort(nullptr, port, [](CFMachPortRef, void*, CFIndex, void* me) {
                while (CGEventRef e = SLEventCreateNextEvent(((Follower*)me)->m_conn)) CFRelease(e);
            }, &ctx, nullptr);
            if (!p) return;
            CFRunLoopAddSource(CFRunLoopGetCurrent(), CFMachPortCreateRunLoopSource(nullptr, p, 0), kCFRunLoopDefaultMode);
            CFRunLoopRun();
        }).detach();
    }
    int                      m_conn = 0;
    std::mutex               m_mutex;
    std::map<uint32_t, Tail> m_tails;
    std::map<uint32_t, bool> m_showing; // by panel
    std::vector<CGRect>      m_screens;
};

void Borders::landed(WindowID id) { if (Follower::get().works()) Follower::get().follow(id); }

void Borders::place(Line& l) { // no implicit animations
    const double s = l.want.size;
    const CGRect outer = CGRectMake(l.window.origin.x - s, l.window.origin.y - s, l.window.size.width + 2 * s, l.window.size.height + 2 * s);
    const double top = NSScreen.screens.count ? NSScreen.screens[0].frame.size.height : 0;
    const NSRect to  = NSMakeRect(outer.origin.x, top - outer.origin.y - outer.size.height, outer.size.width, outer.size.height);
    const bool resized = !NSEqualSizes(l.panel.frame.size, to.size) || l.drawnRadius != l.radius || l.drawnSize != s;
    if (!resized) { Follower::get().follow(l.want.id); return; }
    l.drawnRadius = l.radius;
    l.drawnSize   = s;
    [CATransaction begin];
    [CATransaction setDisableActions:YES];
    [l.panel setFrame:to display:NO];
    const CGRect all = CGRectMake(0, 0, to.size.width, to.size.height), hole = CGRectInset(all, s + UNDER, s + UNDER);
    const double r = std::min({l.radius > 0 ? l.radius + s : 0, all.size.width / 2, all.size.height / 2});
    CGMutablePathRef p = CGPathCreateMutable();
    CGPathAddRoundedRect(p, nullptr, all, r, r);
    if (hole.size.width > 0 && hole.size.height > 0) CGPathAddRect(p, nullptr, hole);
    l.color.frame = all;
    l.ring.frame  = all;
    l.ring.path   = p;
    CGPathRelease(p);
    [CATransaction commit];
    Follower::get().follow(l.want.id); // appkit may have an old position
}

static void readScreens() {
    std::vector<CGRect> screens;
    for (NSScreen* s in NSScreen.screens) screens.push_back(CGRectMake(s.frame.origin.x, NSScreen.screens[0].frame.size.height - NSMaxY(s.frame), s.frame.size.width, s.frame.size.height));
    Follower::get().screens(std::move(screens));
}

void Borders::watch() {
    readScreens();
    if (!Follower::get().resized) Follower::get().resized = [this](uint32_t id) { this->resized(id); };
    std::map<uint32_t, Follower::Tail> tails;
    for (auto& [id, l] : m_lines) if (!l->want.outOfSight) tails[id] = {(uint32_t)l->panel.windowNumber, l->want.size};
    Follower::get().set(std::move(tails));
}

void Borders::show(const std::vector<Border>& borders, const AnimationSpec& spec) {
    std::map<WindowID, std::shared_ptr<Line>> keep;
    for (auto& b : borders) {
        std::shared_ptr<Line> l;
        if (auto it = m_lines.find(b.id); it != m_lines.end()) l = it->second;
        const bool fresh = !l;
        if (fresh) {
            if (b.outOfSight) continue; // or it opens on the current desktop
            l = std::make_shared<Line>();
            CGRect r{};
            if (SLSGetWindowBounds(SLSMainConnectionID(), b.id, &r) != kCGErrorSuccess) continue;
            l->panel = [[NSPanel alloc] initWithContentRect:NSMakeRect(0, 0, 10, 10) styleMask:NSWindowStyleMaskBorderless | NSWindowStyleMaskNonactivatingPanel backing:NSBackingStoreBuffered defer:NO];
            l->panel.releasedWhenClosed = NO;
            l->panel.hidesOnDeactivate  = NO;
            l->panel.opaque             = NO;
            l->panel.backgroundColor    = NSColor.clearColor;
            l->panel.hasShadow          = NO;
            l->panel.alphaValue         = 0; // until we know that its window is on screen
            l->panel.ignoresMouseEvents = YES;
            l->panel.animationBehavior  = NSWindowAnimationBehaviorNone;
            l->panel.collectionBehavior = NSWindowCollectionBehaviorTransient | NSWindowCollectionBehaviorIgnoresCycle | NSWindowCollectionBehaviorFullScreenNone;
            [l->panel.contentView setAccessibilityElement:NO];
            l->color = [CAGradientLayer layer];
            l->ring  = [CAShapeLayer layer];
            l->ring.fillRule = kCAFillRuleEvenOdd;
            l->color.mask = l->ring;
            NSView* v = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, 10, 10)];
            v.layer = [CALayer layer];
            v.wantsLayer = YES;
            [v.layer addSublayer:l->color];
            l->panel.contentView = v;
            l->window = r;
            l->radius = cornerRadius(b.id);
        }
        const bool recolor = fresh || !(l->want.color == b.color);
        const bool back    = l->want.outOfSight && !b.outOfSight;
        const bool resize  = l->want.size != b.size;
        l->want = b;
        keep[b.id] = l;
        if (recolor) {
            const double a = b.color.angle * M_PI / 180, c = std::cos(a), s = -std::sin(a), k = (std::abs(c) + std::abs(s)) / 2; // layers are flipped
            [CATransaction begin];
            if (fresh || !spec.enabled) [CATransaction setDisableActions:YES];
            else [CATransaction setAnimationDuration:std::min(spec.durationMs, 2000.0) / 1000];
            l->color.startPoint = CGPointMake(0.5 - c * k, 0.5 - s * k);
            l->color.endPoint   = CGPointMake(0.5 + c * k, 0.5 + s * k);
            l->color.colors     = cgColors(b.color);
            [CATransaction commit];
        }
        if (fresh || resize) place(*l);
        if (fresh || back) [l->panel orderWindow:NSWindowBelow relativeTo:(NSInteger)b.id];
    }
    m_lines = std::move(keep);
    watch();
    for (auto& [id, l] : m_lines) if (!l->want.outOfSight) Follower::get().follow(id); // the width may have changed
    poke();
}

// false once nothing moves
bool Borders::step(const std::set<WindowID>* only) {
    const double now = CACurrentMediaTime();
    std::vector<Line*> moved;
    const bool steady = AXMover::whileSteady([&] {
        for (auto& [id, l] : m_lines) {
            CGRect r{};
            if (only && !only->contains(id)) continue;
            if (l->want.outOfSight || SLSGetWindowBounds(SLSMainConnectionID(), id, &r) != kCGErrorSuccess || CGRectEqualToRect(r, l->window)) continue;
            l->window = r;
            moved.push_back(l.get());
        }
    });
    if (!steady || !moved.empty()) m_moved = now;
    for (auto* l : moved) place(*l);
    const bool rest = now - m_moved >= 0.6;
    if (rest || now - m_ordered > 0.06) { m_ordered = now; order(rest); }
    if (rest) for (auto& [id, l] : m_lines) { // let appkit catch up
        if (l->want.outOfSight) continue;
        const double top = NSScreen.screens.count ? NSScreen.screens[0].frame.size.height : 0, s = l->want.size;
        [l->panel setFrameOrigin:NSMakePoint(l->window.origin.x - s, top - CGRectGetMaxY(l->window) - s)];
        if (const double a = Follower::get().showing((uint32_t)l->panel.windowNumber) ? 1 : 0; l->panel.alphaValue != a) l->panel.alphaValue = a;
    }
    return !rest;
}

// restack after windows were raised
// only the ones that need it since every restack can flicker
void Borders::order(bool radii) {
    std::map<uint32_t, uint32_t> below; // what is right behind each window
    if (CFArrayRef all = CGWindowListCreate(kCGWindowListOptionOnScreenOnly, kCGNullWindowID)) {
        for (CFIndex i = 0; i + 1 < CFArrayGetCount(all); ++i)
            below[(uint32_t)(uintptr_t)CFArrayGetValueAtIndex(all, i)] = (uint32_t)(uintptr_t)CFArrayGetValueAtIndex(all, i + 1);
        CFRelease(all);
    }
    for (auto& [id, l] : m_lines) {
        if (l->want.outOfSight || !l->panel.onActiveSpace) continue;
        if (const double q = radii ? cornerRadius(id) : l->radius; q != l->radius) { l->radius = q; place(*l); }
        const auto panel = (uint32_t)l->panel.windowNumber;
        if (const auto it = below.find(id); it != below.end() && it->second == panel) continue;
        if (!Follower::get().showing(panel)) continue; // nothing to see
        [l->panel orderWindow:NSWindowBelow relativeTo:(NSInteger)id];
    }
}

void Borders::resized(WindowID id) {
    {
        std::lock_guard lock(m_mutex);
        const bool asked = !m_resized.empty();
        m_resized.insert(id);
        if (asked) return;
    }
    dispatch_async(dispatch_get_main_queue(), ^{
        std::set<WindowID> ids;
        { std::lock_guard lock(m_mutex); ids.swap(m_resized); }
        this->step(&ids);
    });
}

void Borders::stepped() {
    if (Follower::get().works()) return; // it hears about them itself
    if (!m_asked.exchange(true)) dispatch_async(dispatch_get_main_queue(), ^{ m_asked = false; if (!m_lines.empty()) this->step(); });
}

void Borders::poke() {
    if (!m_ticking) readScreens(); // displays come and go
    m_moved = CACurrentMediaTime();
    if (m_ticking || m_lines.empty()) return;
    m_ticking = true;
    NSTimer* t = [NSTimer timerWithTimeInterval:Follower::get().works() ? 1.0 / 30 : 1.0 / 120 repeats:YES block:^(NSTimer* timer) {
        if (this->step()) return;
        m_ticking = false;
        [timer invalidate];
    }];
    [NSRunLoop.mainRunLoop addTimer:t forMode:NSRunLoopCommonModes];
}

std::vector<uint32_t> Borders::windowNumbers() const {
    std::vector<uint32_t> out;
    for (auto& [id, l] : m_lines) out.push_back((uint32_t)l->panel.windowNumber);
    return out;
}

} // namespace hm
