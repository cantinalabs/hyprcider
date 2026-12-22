#include "Borders.hpp"
#include "AXMover.hpp"
#include "SkyLight.h"
#import <AppKit/AppKit.h>
#import <QuartzCore/QuartzCore.h>
#include <algorithm>
#include <cmath>
#include <dlfcn.h>

namespace hm {

static constexpr double UNDER = 14; // how far the line goes on beneath its window, where nobody sees it

struct Borders::Line {
    NSPanel*         panel = nil;
    CAGradientLayer* color = nil;
    CAShapeLayer*    ring  = nil;
    Border           want;
    CGRect           window = CGRectZero;
    double           radius = 10, drawnRadius = 0, drawnSize = 0;
    ~Line() { [panel orderOut:nil]; }
};

// The window's own corner radius; macOS 26 has several, and tells.
static double cornerRadius(WindowID id) {
    static void* lib = dlopen("/System/Library/PrivateFrameworks/SkyLight.framework/SkyLight", RTLD_LAZY);
    static auto  query   = (CFTypeRef(*)(int, CFArrayRef, int))dlsym(lib, "SLSWindowQueryWindows");
    static auto  windows = (CFTypeRef(*)(CFTypeRef))dlsym(lib, "SLSWindowQueryResultCopyWindows");
    static auto  advance = (bool (*)(CFTypeRef))dlsym(lib, "SLSWindowIteratorAdvance");
    static auto  radii   = (CFArrayRef(*)(CFTypeRef))dlsym(lib, "SLSWindowIteratorGetCornerRadii");
    double r = 10; // what windows had before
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

void Borders::place(Line& l) { // the layers' geometry never animates: it has to be where the window is, now
    const double s = l.want.size;
    const CGRect outer = CGRectMake(l.window.origin.x - s, l.window.origin.y - s, l.window.size.width + 2 * s, l.window.size.height + 2 * s);
    const double top = NSScreen.screens.count ? NSScreen.screens[0].frame.size.height : 0;
    const NSRect to  = NSMakeRect(outer.origin.x, top - outer.origin.y - outer.size.height, outer.size.width, outer.size.height);
    const bool resized = !NSEqualSizes(l.panel.frame.size, to.size) || l.drawnRadius != l.radius || l.drawnSize != s;
    if (!resized) { [l.panel setFrameOrigin:to.origin]; return; }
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
}

void Borders::show(const std::vector<Border>& borders, const AnimationSpec& spec) {
    std::map<WindowID, std::shared_ptr<Line>> keep;
    for (auto& b : borders) {
        std::shared_ptr<Line> l;
        if (auto it = m_lines.find(b.id); it != m_lines.end()) l = it->second;
        const bool fresh = !l;
        if (fresh) {
            if (b.outOfSight) continue; // a panel would open on the Desktop in view
            l = std::make_shared<Line>();
            CGRect r{};
            if (SLSGetWindowBounds(SLSMainConnectionID(), b.id, &r) != kCGErrorSuccess) continue;
            l->panel = [[NSPanel alloc] initWithContentRect:NSMakeRect(0, 0, 10, 10) styleMask:NSWindowStyleMaskBorderless | NSWindowStyleMaskNonactivatingPanel backing:NSBackingStoreBuffered defer:NO];
            l->panel.releasedWhenClosed = NO;
            l->panel.hidesOnDeactivate  = NO;
            l->panel.opaque             = NO;
            l->panel.backgroundColor    = NSColor.clearColor;
            l->panel.hasShadow          = NO;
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
            const double a = b.color.angle * M_PI / 180, c = std::cos(a), s = -std::sin(a), k = (std::abs(c) + std::abs(s)) / 2; // layers count y upwards
            [CATransaction begin];
            if (fresh || !spec.enabled) [CATransaction setDisableActions:YES];
            else [CATransaction setAnimationDuration:std::min(spec.durationMs, 2000.0) / 1000];
            l->color.startPoint = CGPointMake(0.5 - c * k, 0.5 - s * k);
            l->color.endPoint   = CGPointMake(0.5 + c * k, 0.5 + s * k);
            l->color.colors     = cgColors(b.color);
            [CATransaction commit];
        }
        if (fresh || resize) place(*l);
        if (fresh || back || (recolor && !b.outOfSight)) [l->panel orderWindow:NSWindowBelow relativeTo:(NSInteger)b.id];
    }
    m_lines = std::move(keep);
    poke();
}

// False once everything has been still for a while.
bool Borders::step() {
    const double now = CACurrentMediaTime();
    std::vector<Line*> moved;
    const bool steady = AXMover::whileSteady([&] {
        for (auto& [id, l] : m_lines) {
            CGRect r{};
            if (l->want.outOfSight || SLSGetWindowBounds(SLSMainConnectionID(), id, &r) != kCGErrorSuccess || CGRectEqualToRect(r, l->window)) continue;
            l->window = r;
            moved.push_back(l.get());
        }
    });
    if (!steady || !moved.empty()) m_moved = now;
    for (auto* l : moved) place(*l);
    const bool rest = now - m_moved >= 0.6;
    if (rest || now - m_ordered > 0.12) { m_ordered = now; order(); }
    return !rest;
}

// Whatever was raised meanwhile has left its border behind.
void Borders::order() {
    for (auto& [id, l] : m_lines) {
        if (l->want.outOfSight || !l->panel.onActiveSpace) continue;
        if (const double q = cornerRadius(id); q != l->radius) { l->radius = q; place(*l); }
        [l->panel orderWindow:NSWindowBelow relativeTo:(NSInteger)id];
    }
}

void Borders::stepped() {
    if (!m_asked.exchange(true)) dispatch_async(dispatch_get_main_queue(), ^{ m_asked = false; if (!m_lines.empty()) this->step(); });
}

void Borders::poke() {
    m_moved = CACurrentMediaTime();
    if (m_ticking || m_lines.empty()) return;
    m_ticking = true;
    NSTimer* t = [NSTimer timerWithTimeInterval:1.0 / 120 repeats:YES block:^(NSTimer* timer) {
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
