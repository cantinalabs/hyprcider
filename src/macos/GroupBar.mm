#include "GroupBar.hpp"
#include "common/Curve.hpp"
#import <AppKit/AppKit.h>
#include <cmath>

using namespace hm;

static NSRect toCocoa(const Box& b) {
    const double h = NSScreen.screens.count ? NSScreen.screens[0].frame.size.height : 0;
    return NSMakeRect(std::round(b.x), std::round(h - b.y - b.h), std::round(b.w), std::round(b.h));
}

static NSPanel* bare(NSRect r) {
    NSPanel* p = [[NSPanel alloc] initWithContentRect:r styleMask:NSWindowStyleMaskBorderless | NSWindowStyleMaskNonactivatingPanel backing:NSBackingStoreBuffered defer:NO];
    p.releasedWhenClosed = NO;
    p.hidesOnDeactivate  = NO;
    p.opaque             = NO;
    p.backgroundColor    = NSColor.clearColor;
    p.hasShadow          = NO;
    p.animationBehavior  = NSWindowAnimationBehaviorNone;
    return p;
}

// ------------------------------------------------------------------ one tab
@interface HMTab : NSView
@property(nonatomic) WindowID windowID;
@property(nonatomic) BOOL front, focused, hover;
@property(nonatomic) int pid;
@property(nonatomic, copy) NSString* title;
@property(nonatomic, strong) NSImage* icon;
@property(nonatomic) GroupBars* owner;
@end

@implementation HMTab {
    NSPoint  _down;
    NSPanel* _ghost;
}
- (BOOL)acceptsFirstMouse:(NSEvent*)e { return YES; }
- (BOOL)mouseDownCanMoveWindow { return NO; }
- (void)updateTrackingAreas {
    [super updateTrackingAreas];
    for (NSTrackingArea* a in self.trackingAreas) [self removeTrackingArea:a];
    [self addTrackingArea:[[NSTrackingArea alloc] initWithRect:NSZeroRect options:NSTrackingMouseEnteredAndExited | NSTrackingActiveAlways | NSTrackingInVisibleRect owner:self userInfo:nil]];
}
- (void)mouseEntered:(NSEvent*)e { self.hover = YES; self.needsDisplay = YES; }
- (void)mouseExited:(NSEvent*)e { self.hover = NO; self.needsDisplay = YES; }

- (void)drawRect:(NSRect)dirty {
    NSBezierPath* p = [NSBezierPath bezierPathWithRoundedRect:NSInsetRect(self.bounds, 1, 1) xRadius:6 yRadius:6];
    if (_front) {
        [(_focused ? NSColor.controlAccentColor : NSColor.unemphasizedSelectedContentBackgroundColor) setFill];
        [p fill];
    } else if (_hover) {
        [[NSColor.labelColor colorWithAlphaComponent:0.09] setFill];
        [p fill];
    }
    NSColor* ink = !_front ? NSColor.secondaryLabelColor : _focused ? NSColor.alternateSelectedControlTextColor : NSColor.labelColor;
    NSMutableParagraphStyle* one = [NSMutableParagraphStyle new];
    one.lineBreakMode = NSLineBreakByTruncatingTail;
    NSDictionary* look = @{NSFontAttributeName : [NSFont systemFontOfSize:11.5 weight:_front ? NSFontWeightMedium : NSFontWeightRegular], NSForegroundColorAttributeName : ink, NSParagraphStyleAttributeName : one};
    const CGFloat icon = _icon ? 14 : 0, gap = _icon ? 5 : 0, room = self.bounds.size.width - 16 - icon - gap;
    const NSSize  text = [_title sizeWithAttributes:look];
    const CGFloat w = std::max<CGFloat>(0, std::min(text.width + 1, room));
    CGFloat x = std::max<CGFloat>(6, std::round((self.bounds.size.width - w - icon - gap) / 2));
    if (_icon) [_icon drawInRect:NSMakeRect(x, std::round((self.bounds.size.height - icon) / 2), icon, icon) fromRect:NSZeroRect operation:NSCompositingOperationSourceOver fraction:_front ? 1 : 0.75];
    x += icon + gap;
    if (w > 8) [_title drawInRect:NSMakeRect(x, std::round((self.bounds.size.height - text.height) / 2), w, text.height) withAttributes:look];
}

- (void)mouseDown:(NSEvent*)e {
    _down = NSEvent.mouseLocation;
    if (_owner->select) _owner->select(_windowID);
}
- (void)mouseDragged:(NSEvent*)e {
    const NSPoint at = NSEvent.mouseLocation;
    if (!_ghost) {
        if (std::hypot(at.x - _down.x, at.y - _down.y) < 8) return;
        NSBitmapImageRep* rep = [self bitmapImageRepForCachingDisplayInRect:self.bounds];
        [self cacheDisplayInRect:self.bounds toBitmapImageRep:rep];
        NSImage* img = [[NSImage alloc] initWithSize:self.bounds.size];
        [img addRepresentation:rep];
        _ghost = bare(NSMakeRect(0, 0, self.bounds.size.width, self.bounds.size.height));
        _ghost.level = NSPopUpMenuWindowLevel;
        _ghost.ignoresMouseEvents = YES;
        _ghost.alphaValue = 0.85;
        _ghost.contentView = [NSImageView imageViewWithImage:img];
        [_ghost orderFrontRegardless];
    }
    [_ghost setFrameOrigin:NSMakePoint(at.x - self.bounds.size.width / 2, at.y - self.bounds.size.height / 2)];
}
- (void)mouseUp:(NSEvent*)e {
    if (!_ghost) return;
    [_ghost orderOut:nil];
    _ghost = nil;
    const NSPoint at = NSEvent.mouseLocation;
    const WindowID w = _windowID;
    GroupBars* o = _owner;
    // afterwards: this may take the tab itself away
    dispatch_async(dispatch_get_main_queue(), ^{ if (o->drop) o->drop(w, at.x, NSScreen.screens[0].frame.size.height - at.y); });
}
- (void)otherMouseUp:(NSEvent*)e { if (e.buttonNumber == 2 && _owner->close) _owner->close(_windowID); }

- (BOOL)isAccessibilityElement { return YES; }
- (NSAccessibilityRole)accessibilityRole { return NSAccessibilityRadioButtonRole; }
- (NSAccessibilitySubrole)accessibilitySubrole { return NSAccessibilityTabButtonSubrole; }
- (NSString*)accessibilityLabel { return _title; }
- (id)accessibilityValue { return @(_front); }
- (BOOL)accessibilityPerformPress { if (_owner->select) _owner->select(_windowID); return YES; }
@end

// ------------------------------------------------------------------ the bar
@interface HMTabBar : NSVisualEffectView
@end
@implementation HMTabBar
- (void)layout {
    [super layout];
    const NSUInteger n = self.subviews.count;
    for (NSUInteger i = 0; i < n; ++i) {
        const CGFloat w = self.bounds.size.width / (CGFloat)n;
        const CGFloat x = std::round(w * (CGFloat)i);
        self.subviews[i].frame = NSMakeRect(x, 0, std::round(w * (CGFloat)(i + 1)) - x, self.bounds.size.height);
    }
}
- (void)resizeSubviewsWithOldSize:(NSSize)s { self.needsLayout = YES; }
- (BOOL)isAccessibilityElement { return YES; }
- (NSAccessibilityRole)accessibilityRole { return NSAccessibilityTabGroupRole; }
- (NSString*)accessibilityLabel { return @"Stacked windows"; }
- (NSArray*)accessibilityChildren { return self.subviews; }
@end

namespace hm {

struct GroupBars::Bar {
    NSPanel*  panel = nil;
    HMTabBar* view = nil;
    Box       from, to, now;
    WindowID  front = 0;
    std::vector<double> samples;
    double    began = 0, ms = 0;
};

static NSImage* iconFor(int pid) { return [NSRunningApplication runningApplicationWithProcessIdentifier:pid].icon; }

void GroupBars::show(const std::vector<GroupBar>& bars, const AnimationSpec& spec) {
    std::map<int, std::shared_ptr<Bar>> keep;
    for (auto& b : bars) {
        std::shared_ptr<Bar> bar;
        if (auto it = m_bars.find(b.group); it != m_bars.end()) bar = it->second;
        const bool fresh = !bar;
        if (fresh) {
            if (b.outOfSight) continue; // a panel would open on the Desktop in view
            bar = std::make_shared<Bar>();
            bar->panel = bare(toCocoa(b.box));
            bar->panel.collectionBehavior = NSWindowCollectionBehaviorTransient | NSWindowCollectionBehaviorIgnoresCycle | NSWindowCollectionBehaviorFullScreenNone;
            bar->view  = [[HMTabBar alloc] initWithFrame:NSMakeRect(0, 0, b.box.w, b.box.h)];
            bar->view.material     = NSVisualEffectMaterialHeaderView;
            bar->view.blendingMode = NSVisualEffectBlendingModeBehindWindow;
            bar->view.state        = NSVisualEffectStateActive;
            bar->view.wantsLayer   = YES;
            bar->view.layer.cornerRadius  = 7;
            bar->view.layer.masksToBounds = YES;
            bar->panel.contentView = bar->view;
            bar->now = bar->to = b.box;
        }
        keep[b.group] = bar;

        NSArray* tabs = bar->view.subviews;
        for (NSUInteger i = tabs.count; i > b.tabs.size(); --i) [tabs[i - 1] removeFromSuperview];
        for (NSUInteger i = tabs.count; i < b.tabs.size(); ++i) [bar->view addSubview:[HMTab new]];
        if (tabs.count != b.tabs.size()) bar->view.needsLayout = YES;
        for (size_t i = 0; i < b.tabs.size(); ++i) {
            HMTab* t = (HMTab*)bar->view.subviews[i];
            const auto& want = b.tabs[i];
            t.owner = this;
            NSString* title = [NSString stringWithUTF8String:want.title.c_str()] ?: @"";
            const BOOL front = want.id == b.front, focused = front && b.focused;
            if (t.windowID == want.id && t.pid == want.pid && [t.title isEqual:title] && t.front == front && t.focused == focused) continue;
            if (t.pid != want.pid || !t.icon) t.icon = iconFor(want.pid);
            t.windowID = want.id; t.pid = want.pid; t.title = title; t.front = front; t.focused = focused;
            t.toolTip = title;
            t.needsDisplay = YES;
        }

        if (!(bar->to == b.box)) {
            bar->from = bar->now;
            bar->to   = b.box;
            bar->ms   = spec.enabled ? spec.durationMs : 0;
            bar->samples = spec.samples;
            bar->began   = CACurrentMediaTime();
            if (bar->ms <= 0 || bar->samples.empty()) { bar->ms = 0; bar->now = bar->to; [bar->panel setFrame:toCocoa(bar->to) display:YES]; }
        }
        const bool turned = bar->front != b.front;
        bar->front = b.front;
        if (!b.outOfSight && (fresh || turned)) [bar->panel orderWindow:NSWindowAbove relativeTo:(NSInteger)b.front];
        if (fresh) {
            bar->panel.alphaValue = 0;
            [NSAnimationContext runAnimationGroup:^(NSAnimationContext* c) { c.duration = spec.enabled ? 0.18 : 0; bar->panel.animator.alphaValue = 1; }];
        }
    }
    for (auto& [id, bar] : m_bars) if (!keep.contains(id)) [bar->panel orderOut:nil];
    m_bars = std::move(keep);
    step();
}

void GroupBars::step() {
    const double now = CACurrentMediaTime();
    bool moving = false;
    for (auto& [id, b] : m_bars) {
        if (b->ms <= 0) continue;
        const double t = (now - b->began) * 1000 / b->ms;
        if (t >= 1) { b->now = b->to; b->ms = 0; }
        else {
            const double v = sampleCurve(b->samples, t);
            auto mix = [&](double p, double q) { return p + (q - p) * v; };
            b->now = {mix(b->from.x, b->to.x), mix(b->from.y, b->to.y), std::max(20.0, mix(b->from.w, b->to.w)), b->to.h};
            moving = true;
        }
        [b->panel setFrame:toCocoa(b->now) display:YES];
    }
    if (!moving || m_ticking) return;
    m_ticking = true;
    NSTimer* t = [NSTimer timerWithTimeInterval:1.0 / 120 repeats:YES block:^(NSTimer* timer) {
        this->step();
        for (auto& [id, b] : m_bars) if (b->ms > 0) return;
        m_ticking = false;
        [timer invalidate];
    }];
    [NSRunLoop.mainRunLoop addTimer:t forMode:NSRunLoopCommonModes];
}

void GroupBars::follow(WindowID front, const Box& w) {
    for (auto& [id, b] : m_bars) {
        if (b->front != front) continue;
        b->ms  = 0;
        b->now = b->to = {w.x, w.y - b->to.h - 4, w.w, b->to.h};
        [b->panel setFrame:toCocoa(b->now) display:YES];
    }
}

void GroupBars::raise() {
    for (auto& [id, b] : m_bars) if (b->panel.onActiveSpace) [b->panel orderWindow:NSWindowAbove relativeTo:(NSInteger)b->front];
}

std::vector<uint32_t> GroupBars::windowNumbers() const {
    std::vector<uint32_t> out;
    for (auto& [id, b] : m_bars) out.push_back((uint32_t)b->panel.windowNumber);
    return out;
}

void GroupBars::highlight(const Box& box, const std::string& label) {
    NSPanel* p = (__bridge NSPanel*)m_highlight;
    if (box.empty()) {
        if (p) [p orderOut:nil];
        m_highlighted = {};
        return;
    }
    if (!p) {
        p = bare(toCocoa(box));
        p.level              = NSFloatingWindowLevel;
        p.ignoresMouseEvents = YES;
        p.collectionBehavior = NSWindowCollectionBehaviorMoveToActiveSpace | NSWindowCollectionBehaviorTransient;
        NSBox* v = [NSBox new];
        v.boxType      = NSBoxCustom;
        v.titlePosition = NSNoTitle;
        v.cornerRadius = 10;
        v.borderWidth  = 2;
        v.borderColor  = NSColor.controlAccentColor;
        v.fillColor    = [NSColor.controlAccentColor colorWithAlphaComponent:0.22];
        NSTextField* t = [NSTextField labelWithString:@""];
        t.font      = [NSFont systemFontOfSize:13 weight:NSFontWeightSemibold];
        t.textColor = NSColor.whiteColor;
        t.wantsLayer = YES;
        t.layer.backgroundColor = [NSColor colorWithWhite:0 alpha:0.72].CGColor; // readable over any window
        t.layer.cornerRadius    = 5;
        t.translatesAutoresizingMaskIntoConstraints = NO;
        [v addSubview:t];
        [NSLayoutConstraint activateConstraints:@[[t.centerXAnchor constraintEqualToAnchor:v.centerXAnchor], [t.centerYAnchor constraintEqualToAnchor:v.centerYAnchor]]];
        p.contentView = v;
        m_highlight = (__bridge_retained void*)p;
    }
    if (box == m_highlighted) return;
    for (NSView* s in p.contentView.subviews) for (NSView* x in [s isKindOfClass:NSTextField.class] ? @[s] : s.subviews)
        if ([x isKindOfClass:NSTextField.class]) { ((NSTextField*)x).stringValue = [NSString stringWithUTF8String:("  " + label + "  ").c_str()] ?: @""; x.hidden = label.empty(); }
    const bool first = m_highlighted.empty();
    m_highlighted = box;
    if (first) [p setFrame:toCocoa(box) display:YES];
    else [NSAnimationContext runAnimationGroup:^(NSAnimationContext* c) { c.duration = 0.12; [p.animator setFrame:toCocoa(box) display:YES]; }];
    [p orderFrontRegardless];
}

} // namespace hm
