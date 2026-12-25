// overview window search and cheat sheet
#include "Panels.hpp"
#include "MacBackend.hpp"
#include "UI.hpp"
#include "core/WindowManager.hpp"
#import <QuartzCore/QuartzCore.h>
#include <algorithm>
#include <cmath>

using namespace hm;

static WindowManager* g_wm;
static MacBackend*    g_be;

static NSImage* iconOf(const Window& w) { return [NSRunningApplication runningApplicationWithProcessIdentifier:w.pid].icon; }
static NSString* nameOf(int ws) {
    const std::string n = g_wm->workspaceName(ws);
    if (n == "special" || n == "special:special") return @"Scratchpad";
    if (n.starts_with("special")) return n.size() > 8 ? [@"Scratchpad " stringByAppendingString:ns(n.substr(8))] : @"Scratchpad";
    return n == std::to_string(ws) ? [@"Workspace " stringByAppendingString:ns(n)] : ns(n);
}
// the way a dispatcher wants it
static std::string argOf(int ws) {
    const std::string n = g_wm->workspaceName(ws);
    return ws > 0 ? std::to_string(ws) : n.starts_with("special") ? n : "name:" + n;
}
static void run(const std::string& name, const std::string& arg) {
    const std::string r = g_wm->dispatch(name, arg);
    if (r != "ok") g_be->notify(r, 2500);
    g_wm->flushPending();
}
static std::string address(WindowID id) { return std::format("address:0x{:x}", id); }

@class HMOverview, HMSearch, HMSheet;

// takes the keys without making us the active app
@interface HMPanel : NSPanel <NSWindowDelegate>
@property(copy) BOOL (^onKey)(NSEvent*);
- (void)dismiss;
@end
static HMPanel*  g_panel; // only one at a time
static NSString* g_kind;

@implementation HMPanel
- (BOOL)canBecomeKeyWindow { return YES; }
- (void)dismiss {
    if (g_panel == self) { g_panel = nil; g_kind = nil; }
    self.delegate = nil;
    [self orderOut:nil];
}
- (void)cancelOperation:(id)sender { [self dismiss]; }
- (void)windowDidResignKey:(NSNotification*)n { [self dismiss]; }
- (void)sendEvent:(NSEvent*)e {
    if (e.type == NSEventTypeKeyDown && self.onKey && self.onKey(e)) return;
    [super sendEvent:e];
}
@end

static HMPanel* makePanel(NSRect frame, NSString* title) {
    HMPanel* p = [[HMPanel alloc] initWithContentRect:frame styleMask:NSWindowStyleMaskBorderless | NSWindowStyleMaskNonactivatingPanel backing:NSBackingStoreBuffered defer:NO];
    p.title              = title;
    p.opaque             = NO;
    p.backgroundColor    = NSColor.clearColor;
    p.hasShadow          = YES;
    p.level              = NSModalPanelWindowLevel;
    p.releasedWhenClosed = NO;
    p.hidesOnDeactivate  = NO;
    p.collectionBehavior = NSWindowCollectionBehaviorMoveToActiveSpace | NSWindowCollectionBehaviorTransient | NSWindowCollectionBehaviorFullScreenAuxiliary;
    NSVisualEffectView* v = [NSVisualEffectView new];
    v.material     = NSVisualEffectMaterialHUDWindow;
    v.blendingMode = NSVisualEffectBlendingModeBehindWindow;
    v.state        = NSVisualEffectStateActive;
    v.wantsLayer   = YES;
    v.layer.cornerRadius  = 14;
    v.layer.masksToBounds = YES;
    p.contentView = v;
    return p;
}
static void present(HMPanel* p, NSString* kind) {
    [g_panel dismiss];
    g_panel    = p;
    g_kind     = kind;
    p.delegate = p;
    [p makeKeyAndOrderFront:nil];
}
// where the focus is
static NSScreen* screenNow() {
    if (const Monitor* m = g_wm->focusedMonitor()) {
        const double top = NSMaxY(NSScreen.screens.firstObject.frame);
        for (NSScreen* s in NSScreen.screens) if (std::abs(s.frame.origin.x - m->full.x) < 1 && std::abs(top - NSMaxY(s.frame) - m->full.y) < 1) return s;
    }
    return NSScreen.mainScreen ?: NSScreen.screens.firstObject;
}
static NSRect centered(NSSize s) {
    const NSRect u = screenNow().visibleFrame;
    s.width = MIN(s.width, u.size.width - 20); s.height = MIN(s.height, u.size.height - 20);
    return NSMakeRect(std::round(NSMidX(u) - s.width / 2), std::round(NSMidY(u) - s.height / 2), s.width, s.height);
}
static NSTextField* text(NSString* s, double size, NSFontWeight weight, NSColor* color) {
    NSTextField* t = [NSTextField labelWithString:s];
    t.font          = [NSFont systemFontOfSize:size weight:weight];
    t.textColor     = color;
    t.lineBreakMode = NSLineBreakByTruncatingTail;
    return t;
}

// overview
@interface HMTile : NSView
@property WindowID windowID;
@property(strong) NSImage*  icon;
@property(copy) NSString*   name;
@property BOOL focused;
@end
@interface HMCard : NSView
@property int workspace; // 0 is a new one
@property(copy) NSString* name;
@property BOOL current, picked;
@end
@interface HMOverview : NSView
- (void)fill;
- (BOOL)key:(NSEvent*)e;
- (HMCard*)cardAt:(NSPoint)p;
- (void)go:(int)ws;
- (void)drop:(HMTile*)t at:(NSPoint)p;
@property BOOL dragging;
@end

constexpr double CARD_HEAD = 26;

@implementation HMTile { NSPoint _grab; BOOL _moved; }
- (BOOL)isFlipped { return YES; }
- (BOOL)acceptsFirstMouse:(NSEvent*)e { return YES; }
- (void)drawRect:(NSRect)r {
    NSBezierPath* p = [NSBezierPath bezierPathWithRoundedRect:NSInsetRect(self.bounds, 1, 1) xRadius:5 yRadius:5];
    [[NSColor.windowBackgroundColor colorWithAlphaComponent:0.92] setFill];
    [p fill];
    [(self.focused ? NSColor.controlAccentColor : NSColor.separatorColor) setStroke];
    p.lineWidth = self.focused ? 2 : 1;
    [p stroke];
    const double w = self.bounds.size.width, h = self.bounds.size.height, icon = std::clamp(std::min(w, h) * 0.45, 12.0, 48.0);
    const bool   label = h > icon + 26 && w > 50;
    const NSRect at = NSMakeRect((w - icon) / 2, (h - icon - (label ? 18 : 0)) / 2, icon, icon);
    [self.icon drawInRect:at fromRect:NSZeroRect operation:NSCompositingOperationSourceOver fraction:1 respectFlipped:YES hints:nil];
    if (!label) return;
    NSMutableParagraphStyle* st = [NSMutableParagraphStyle new];
    st.alignment = NSTextAlignmentCenter; st.lineBreakMode = NSLineBreakByTruncatingTail;
    [self.name drawInRect:NSMakeRect(6, NSMaxY(at) + 3, w - 12, 15) withAttributes:@{NSFontAttributeName : [NSFont systemFontOfSize:11], NSForegroundColorAttributeName : NSColor.labelColor, NSParagraphStyleAttributeName : st}];
}
- (HMOverview*)overview { return (HMOverview*)self.window.contentView.subviews.firstObject; }
- (void)mouseDown:(NSEvent*)e { _grab = [self convertPoint:e.locationInWindow fromView:nil]; _moved = NO; }
- (void)mouseDragged:(NSEvent*)e {
    HMOverview* o = self.overview;
    const NSPoint p = [o convertPoint:e.locationInWindow fromView:nil];
    if (!_moved) {
        const NSPoint here = [self convertPoint:e.locationInWindow fromView:nil];
        if (std::hypot(here.x - _grab.x, here.y - _grab.y) < 4) return;
        _moved = o.dragging = YES;
        [o addSubview:self]; // above every card
        self.alphaValue = 0.85;
    }
    [self setFrameOrigin:NSMakePoint(p.x - _grab.x, p.y - _grab.y)];
    HMCard* over = [o cardAt:p];
    for (HMCard* c in o.subviews) if ([c isKindOfClass:HMCard.class] && c.picked != (c == over)) { c.picked = c == over; c.needsDisplay = YES; }
}
- (void)mouseUp:(NSEvent*)e {
    HMOverview* o = self.overview;
    if (_moved) { [o drop:self at:[o convertPoint:e.locationInWindow fromView:nil]]; return; }
    const WindowID id = self.windowID;
    [(HMPanel*)self.window dismiss];
    run("focuswindow", address(id));
}
- (BOOL)isAccessibilityElement { return YES; }
- (NSAccessibilityRole)accessibilityRole { return NSAccessibilityButtonRole; }
- (NSString*)accessibilityLabel { return self.name; }
- (BOOL)accessibilityPerformPress {
    const WindowID id = self.windowID;
    [(HMPanel*)self.window dismiss];
    run("focuswindow", address(id));
    return YES;
}
@end

@implementation HMCard
- (BOOL)isFlipped { return YES; }
- (BOOL)acceptsFirstMouse:(NSEvent*)e { return YES; }
- (void)drawRect:(NSRect)r {
    NSRect b = self.bounds;
    [self.name drawAtPoint:NSMakePoint(4, 4) withAttributes:@{NSFontAttributeName : [NSFont systemFontOfSize:13 weight:self.current ? NSFontWeightSemibold : NSFontWeightRegular], NSForegroundColorAttributeName : self.current ? NSColor.controlAccentColor : NSColor.labelColor}];
    b.origin.y += CARD_HEAD; b.size.height -= CARD_HEAD;
    NSBezierPath* p = [NSBezierPath bezierPathWithRoundedRect:NSInsetRect(b, 1.5, 1.5) xRadius:8 yRadius:8];
    [[NSColor.labelColor colorWithAlphaComponent:self.picked ? 0.16 : 0.07] setFill];
    [p fill];
    [(self.picked || self.current ? NSColor.controlAccentColor : NSColor.separatorColor) setStroke];
    p.lineWidth = self.picked || self.current ? 2.5 : 1;
    [p stroke];
    if (self.workspace) return;
    NSDictionary* a = @{NSFontAttributeName : [NSFont systemFontOfSize:30 weight:NSFontWeightLight], NSForegroundColorAttributeName : NSColor.secondaryLabelColor};
    const NSSize s = [@"+" sizeWithAttributes:a];
    [@"+" drawAtPoint:NSMakePoint(NSMidX(b) - s.width / 2, NSMidY(b) - s.height / 2) withAttributes:a];
}
- (void)mouseUp:(NSEvent*)e { [(HMOverview*)self.superview go:self.workspace]; }
- (BOOL)isAccessibilityElement { return YES; }
- (NSAccessibilityRole)accessibilityRole { return NSAccessibilityButtonRole; }
- (NSString*)accessibilityLabel { return self.name; }
- (NSArray*)accessibilityChildren { return self.subviews; }
- (BOOL)accessibilityPerformPress { [(HMOverview*)self.superview go:self.workspace]; return YES; }
@end

@implementation HMOverview { int _columns; }
- (BOOL)isFlipped { return YES; }
- (BOOL)acceptsFirstResponder { return YES; }
- (NSArray<HMCard*>*)cards {
    return [self.subviews filteredArrayUsingPredicate:[NSPredicate predicateWithBlock:^BOOL(id v, NSDictionary*) { return [v isKindOfClass:HMCard.class]; }]];
}
- (HMCard*)cardAt:(NSPoint)p {
    for (HMCard* c in self.cards) if (NSPointInRect(p, c.frame)) return c;
    return nil;
}
- (void)fill {
    int picked = -1;
    for (HMCard* c in self.cards) if (c.picked) picked = c.workspace;
    for (NSView* v in self.subviews.copy) [v removeFromSuperview];
    auto all = g_wm->workspaces();
    std::ranges::stable_sort(all, [](auto& a, auto& b) { return std::pair(a.special(), a.id < 0 ? INT_MAX : a.id) < std::pair(b.special(), b.id < 0 ? INT_MAX : b.id); });
    std::vector<int> ids;
    for (auto& w : all) ids.push_back(w.id);
    ids.push_back(0);
    const NSSize size = self.bounds.size;
    const NSSize mon  = screenNow().frame.size;
    const double shape = mon.height / mon.width, gap = 18, n = (double)ids.size();
    double best = 0;
    for (int c = 1; c <= (int)n; ++c) { // the biggest cards that fit
        const double rows = std::ceil(n / c), w = std::min((size.width - gap * (c + 1)) / c, ((size.height - gap * (rows + 1)) / rows - CARD_HEAD) / shape);
        if (w > best) { best = w; _columns = c; }
    }
    best = std::floor(std::min(best, 460.0));
    const double h = std::floor(best * shape) + CARD_HEAD, rows = std::ceil(n / _columns);
    const double left = (size.width - _columns * best - (_columns - 1) * gap) / 2, top = (size.height - rows * h - (rows - 1) * gap) / 2;
    int next = 1;
    while (std::ranges::find(ids, next) != ids.end()) ++next;
    std::set<int> shown;
    for (auto& m : g_wm->monitors()) { shown.insert(m.activeWorkspace); if (m.activeSpecial) shown.insert(m.activeSpecial); }
    for (size_t i = 0; i < ids.size(); ++i) {
        HMCard* c = [[HMCard alloc] initWithFrame:NSMakeRect(left + (i % (size_t)_columns) * (best + gap), top + (i / (size_t)_columns) * (h + gap), best, h)];
        c.workspace = ids[i];
        c.name      = ids[i] ? nameOf(ids[i]) : [NSString stringWithFormat:@"New workspace (%d)", next];
        c.current   = ids[i] && shown.contains(ids[i]);
        c.picked    = picked == ids[i];
        [self addSubview:c];
        if (!ids[i]) continue;
        const Monitor* m = nullptr;
        for (auto& o : g_wm->monitors()) if (!m || o.id == all[i].monitor) m = &o;
        if (!m) continue;
        const auto boxes = g_wm->plan(ids[i]);
        const double scale = best / m->full.w, tall = (h - CARD_HEAD) / m->full.h;
        std::vector<std::pair<WindowID, Box>> order(boxes.begin(), boxes.end());
        std::ranges::stable_sort(order, [&](auto& a, auto& b) { auto &x = *g_wm->window(a.first), &y = *g_wm->window(b.first); return std::pair(x.floating, x.focusSerial) < std::pair(y.floating, y.focusSerial); });
        for (auto& [id, box] : order) {
            const Window& w = *g_wm->window(id);
            NSRect r = NSMakeRect((box.x - m->full.x) * scale, CARD_HEAD + (box.y - m->full.y) * tall, box.w * scale, box.h * tall);
            r = NSIntersectionRect(NSInsetRect(r, 1, 1), NSMakeRect(3, CARD_HEAD + 3, best - 6, h - CARD_HEAD - 6));
            if (r.size.width < 14 || r.size.height < 14) r = NSMakeRect(std::clamp(r.origin.x, 3.0, best - 21), std::clamp(r.origin.y, CARD_HEAD + 3, h - 21), 18, 18); // scrolled away
            HMTile* t  = [[HMTile alloc] initWithFrame:r];
            t.windowID = id;
            t.icon     = iconOf(w);
            const long more = w.group ? std::ranges::count_if(g_wm->windows(), [&](auto& p) { return p.second.group == w.group; }) - 1 : 0;
            t.name     = more > 0 ? [NSString stringWithFormat:@"%@ +%ld", ns(w.title.empty() ? w.appName : w.title), more] : ns(w.title.empty() ? w.appName : w.title);
            t.toolTip  = t.name;
            t.focused  = g_wm->focused() && g_wm->focused()->id == id;
            [c addSubview:t];
        }
    }
}
- (int)freeOne {
    std::set<int> used;
    for (auto& w : g_wm->workspaces()) used.insert(w.id);
    int n = 1;
    while (used.contains(n)) ++n;
    return n;
}
- (void)go:(int)ws {
    if (!ws) ws = [self freeOne];
    [(HMPanel*)self.window dismiss];
    const std::string a = argOf(ws);
    if (!isSpecialId(ws)) { run("workspace", a); return; }
    for (auto& m : g_wm->monitors()) if (m.activeSpecial == ws) return; // its open
    run("togglespecialworkspace", a.size() > 8 ? a.substr(8) : "");
}
- (void)drop:(HMTile*)t at:(NSPoint)p {
    self.dragging = NO;
    HMCard* c = [self cardAt:p];
    const Window* w = g_wm->window(t.windowID);
    [t removeFromSuperview];
    for (HMCard* x in self.cards) x.picked = NO;
    if (c && w && w->workspace != c.workspace) run("movetoworkspacesilent", argOf(c.workspace ?: [self freeOne]) + "," + address(t.windowID));
    [self fill];
}
- (BOOL)key:(NSEvent*)e {
    NSArray<HMCard*>* all = self.cards;
    if (e.keyCode == 53) { [(HMPanel*)self.window dismiss]; return YES; }
    NSInteger at = -1;
    for (NSUInteger i = 0; i < all.count; ++i) if (all[i].picked) at = (NSInteger)i;
    const bool none = at < 0;
    if (none) for (NSUInteger i = 0; i < all.count; ++i) if (all[i].current && at < 0) at = (NSInteger)i;
    at = MAX(at, 0);
    if (e.keyCode == 36 || e.keyCode == 76) { [self go:all[(NSUInteger)at].workspace]; return YES; }
    NSInteger to = at;
    switch (e.keyCode) {
        case 123: to = at - 1; break;
        case 124: to = at + 1; break;
        case 125: to = at + _columns; break;
        case 126: to = at - _columns; break;
        default: {
            const unichar ch = e.charactersIgnoringModifiers.length ? [e.charactersIgnoringModifiers characterAtIndex:0] : 0;
            if (ch < '0' || ch > '9' || e.isARepeat) return YES;
            [self go:ch == '0' ? 10 : ch - '0'];
            return YES;
        }
    }
    to = std::clamp<NSInteger>(to, 0, (NSInteger)all.count - 1);
    for (NSUInteger i = 0; i < all.count; ++i) { all[i].picked = (NSInteger)i == to; all[i].needsDisplay = YES; }
    return YES;
}
@end

static void showOverview() {
    const NSRect u = NSInsetRect(screenNow().visibleFrame, 40, 40);
    HMPanel*    p = makePanel(u, @"Workspaces");
    HMOverview* v = [[HMOverview alloc] initWithFrame:NSMakeRect(0, 0, u.size.width, u.size.height)];
    v.autoresizingMask = NSViewWidthSizable | NSViewHeightSizable;
    [p.contentView addSubview:v];
    [v fill];
    __weak HMOverview* weak = v;
    p.onKey = ^BOOL(NSEvent* e) { return [weak key:e]; };
    present(p, @"overview");
}

// search
@interface HMSearch : NSObject <NSTextFieldDelegate, NSTableViewDataSource, NSTableViewDelegate>
@end
@implementation HMSearch {
@public
    HMPanel*              panel;
    NSTextField*          field;
    NSTableView*          table;
    std::vector<WindowID> found;
}
- (void)look {
    found = g_wm->search([field.stringValue UTF8String]);
    [table reloadData];
    if (!found.empty()) { [table selectRowIndexes:[NSIndexSet indexSetWithIndex:0] byExtendingSelection:NO]; [table scrollRowToVisible:0]; }
}
- (void)controlTextDidChange:(NSNotification*)n { [self look]; }
- (void)go {
    const NSInteger r = table.clickedRow >= 0 ? table.clickedRow : table.selectedRow;
    if (r < 0 || r >= (NSInteger)found.size()) return;
    const WindowID id = found[(size_t)r];
    [panel dismiss];
    if (g_wm->window(id)) run("focuswindow", address(id));
}
- (BOOL)control:(NSControl*)c textView:(NSTextView*)t doCommandBySelector:(SEL)s {
    const NSInteger n = (NSInteger)found.size();
    if (s == @selector(cancelOperation:)) { [panel dismiss]; return YES; }
    if (s == @selector(insertNewline:)) { [self go]; return YES; }
    const NSInteger by = s == @selector(moveDown:) || s == @selector(insertTab:) ? 1 : s == @selector(moveUp:) || s == @selector(insertBacktab:) ? -1 : 0;
    if (!by) return NO;
    if (n) {
        const NSInteger r = (table.selectedRow + by + n) % n;
        [table selectRowIndexes:[NSIndexSet indexSetWithIndex:(NSUInteger)r] byExtendingSelection:NO];
        [table scrollRowToVisible:r];
    }
    return YES;
}
- (NSInteger)numberOfRowsInTableView:(NSTableView*)t { return (NSInteger)found.size(); }
- (NSView*)tableView:(NSTableView*)t viewForTableColumn:(NSTableColumn*)col row:(NSInteger)row {
    const Window* w = g_wm->window(found[(size_t)row]);
    if (!w) return nil;
    NSImageView* icon = [NSImageView new];
    icon.image = iconOf(*w);
    [icon.widthAnchor constraintEqualToConstant:26].active = [icon.heightAnchor constraintEqualToConstant:26].active = YES;
    NSTextField* title = text(ns(w->title.empty() ? w->appName : w->title), 13, NSFontWeightRegular, NSColor.labelColor);
    NSTextField* where = text([NSString stringWithFormat:@"%@, %@", ns(w->appName), nameOf(w->workspace)], 11, NSFontWeightRegular, NSColor.secondaryLabelColor);
    NSStackView* both  = [NSStackView stackViewWithViews:@[title, where]];
    both.orientation = NSUserInterfaceLayoutOrientationVertical;
    both.alignment   = NSLayoutAttributeLeading;
    both.spacing     = 1;
    for (NSView* v in @[title, where, both]) [v setContentCompressionResistancePriority:1 forOrientation:NSLayoutConstraintOrientationHorizontal];
    NSStackView* line = [NSStackView stackViewWithViews:@[icon, both]];
    line.edgeInsets = NSEdgeInsetsMake(0, 8, 0, 8);
    line.spacing    = 10;
    return line;
}
@end
static HMSearch* g_search;

static void showSearch() {
    HMSearch* s = g_search = [HMSearch new];
    NSRect f = centered(NSMakeSize(620, 420));
    HMPanel* p = s->panel = makePanel(f, @"Search windows");
    s->field = [NSTextField textFieldWithString:@""];
    s->field.placeholderString  = @"Search open windows";
    s->field.accessibilityLabel = @"Search open windows";
    s->field.font               = [NSFont systemFontOfSize:22 weight:NSFontWeightLight];
    s->field.bordered = s->field.drawsBackground = NO;
    s->field.focusRingType      = NSFocusRingTypeNone;
    s->field.delegate           = s;
    s->table = [NSTableView new];
    [s->table addTableColumn:[[NSTableColumn alloc] initWithIdentifier:@"window"]];
    s->table.headerView      = nil;
    s->table.rowHeight       = 42;
    s->table.backgroundColor = NSColor.clearColor;
    s->table.style           = NSTableViewStyleInset;
    s->table.refusesFirstResponder = YES;
    s->table.dataSource      = s;
    s->table.delegate        = s;
    s->table.target          = s;
    s->table.action          = @selector(go);
    NSScrollView* sc = [NSScrollView new];
    sc.documentView        = s->table;
    sc.drawsBackground     = NO;
    sc.hasVerticalScroller = YES;
    NSBox* line = [NSBox new];
    line.boxType = NSBoxSeparator;
    NSView* v = p.contentView;
    for (NSView* x in @[s->field, line, sc]) { x.translatesAutoresizingMaskIntoConstraints = NO; [v addSubview:x]; }
    [NSLayoutConstraint activateConstraints:@[
        [s->field.topAnchor constraintEqualToAnchor:v.topAnchor constant:16], [s->field.leadingAnchor constraintEqualToAnchor:v.leadingAnchor constant:20], [s->field.trailingAnchor constraintEqualToAnchor:v.trailingAnchor constant:-20],
        [line.topAnchor constraintEqualToAnchor:s->field.bottomAnchor constant:12], [line.leadingAnchor constraintEqualToAnchor:v.leadingAnchor], [line.trailingAnchor constraintEqualToAnchor:v.trailingAnchor],
        [sc.topAnchor constraintEqualToAnchor:line.bottomAnchor], [sc.leadingAnchor constraintEqualToAnchor:v.leadingAnchor], [sc.trailingAnchor constraintEqualToAnchor:v.trailingAnchor], [sc.bottomAnchor constraintEqualToAnchor:v.bottomAnchor constant:-6]]];
    [s look];
    present(p, @"windowsearch");
    [p makeFirstResponder:s->field];
}

// cheat sheet
struct SheetLine { std::string keys, does; };
static std::vector<SheetLine> sheetLines() {
    std::vector<SheetLine> out;
    struct Run { size_t line; uint32_t mods; std::string firstKey, before, firstNumber; };
    std::vector<Run> runs; // the number row would take twenty lines
    for (auto& b : g_wm->config().binds()) {
        if (!b.enabled) continue;
        std::string does = bindText(b);
        if (!b.submap.empty()) does += " (in " + b.submap + ")";
        const auto cut = does.find_last_not_of("0123456789");
        const std::string number = cut == std::string::npos ? does : does.substr(cut + 1), before = cut == std::string::npos ? "" : does.substr(0, cut + 1);
        if (b.key.size() == 1 && std::isdigit((unsigned char)b.key[0]) && !number.empty()) {
            const auto r = std::ranges::find_if(runs, [&](auto& x) { return x.mods == b.mods && x.before == before; });
            if (r != runs.end()) {
                out[r->line] = {shortcutText(b.mods, r->firstKey) + " to " + b.key, before + r->firstNumber + " to " + number};
                continue;
            }
            runs.push_back({out.size(), b.mods, b.key, before, number});
        }
        out.push_back({shortcutText(b.mods, b.key), does});
    }
    return out;
}

static void showSheet() {
    const auto lines = sheetLines();
    const NSRect u = screenNow().visibleFrame;
    const double row = 21, wide = 380;
    const size_t fit = (size_t)std::max(5.0, (u.size.height - 150) / row), most = (size_t)std::max(1.0, (u.size.width - 80) / wide);
    const size_t cols = std::clamp<size_t>((lines.size() + fit - 1) / fit, 1, most), per = (std::max<size_t>(lines.size(), 1) + cols - 1) / cols;
    NSView* page = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, cols * wide, per * row)];
    for (size_t i = 0; i < lines.size(); ++i) {
        const double x = (double)(i / per) * wide, y = (double)(per - 1 - i % per) * row;
        NSTextField* k = text(ns(lines[i].keys), 12, NSFontWeightSemibold, NSColor.labelColor);
        k.alignment = NSTextAlignmentRight;
        k.frame     = NSMakeRect(x, y, 150, 17);
        NSTextField* d = text(ns(lines[i].does), 12, NSFontWeightRegular, NSColor.labelColor);
        d.frame   = NSMakeRect(x + 162, y, wide - 176, 17);
        d.toolTip = d.stringValue;
        [page addSubview:k];
        [page addSubview:d];
    }
    const NSRect f = centered(NSMakeSize(page.frame.size.width + 40, page.frame.size.height + 90));
    HMPanel* p = makePanel(f, @"Shortcuts");
    NSScrollView* sc = [[NSScrollView alloc] initWithFrame:NSMakeRect(20, 20, f.size.width - 40, f.size.height - 80)];
    sc.documentView        = page;
    sc.drawsBackground     = NO;
    sc.hasVerticalScroller = page.frame.size.height > sc.frame.size.height;
    [page scrollPoint:NSMakePoint(0, page.frame.size.height)];
    NSTextField* head = text(lines.empty() ? @"No shortcuts are set" : @"Shortcuts", 17, NSFontWeightSemibold, NSColor.labelColor);
    head.frame = NSMakeRect(24, f.size.height - 44, 240, 24);
    NSTextField* tip = text(@"Press any key to close", 12, NSFontWeightRegular, NSColor.secondaryLabelColor);
    tip.alignment = NSTextAlignmentRight;
    tip.frame     = NSMakeRect(f.size.width - 224, f.size.height - 42, 200, 18);
    for (NSView* v in @[sc, head, tip]) [p.contentView addSubview:v];
    __weak HMPanel* weak = p;
    p.onKey = ^BOOL(NSEvent* e) { if (!e.isARepeat) [weak dismiss]; return YES; };
    present(p, @"cheatsheet");
}

namespace hm {

void installPanels(WindowManager& wm, MacBackend& backend) {
    g_wm = &wm;
    g_be = &backend;
    backend.onPanel = [](const std::string& which) {
        // a bind can still be in the middle of something
        dispatch_async(dispatch_get_main_queue(), ^{
            if ([g_kind isEqual:ns(which)]) { [g_panel dismiss]; return; } // again closes it
            if (which == "overview") showOverview();
            else if (which == "windowsearch") showSearch();
            else showSheet();
        });
    };
}

bool panelHasKeys() { return g_panel.visible && g_panel.keyWindow; }

void panelsChanged() {
    if ([g_kind isEqual:@"overview"]) {
        HMOverview* o = (HMOverview*)g_panel.contentView.subviews.firstObject;
        if (!o.dragging) [o fill];
    }
}

std::string bindText(const Bind& b) {
    return !b.description.empty() ? b.description : b.luaRef >= 0 ? describeAction(b.shownDispatcher, b.shownArg) : describeAction(b.dispatcher, b.arg);
}

bool changeSettings(WindowManager& wm, const std::function<void(Settings&)>& edit) {
    Settings s(Settings::pathFor(wm.config().path()));
    edit(s);
    if (!s.save()) return false;
    wm.reloadConfig();
    return true;
}

} // namespace hm
