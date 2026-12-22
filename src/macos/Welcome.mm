// What people see the first time: how tiling works, the permission macOS wants, which key Super is,
// the shortcuts their config has, and a few choices. Also in the menu, for later.
#include "Welcome.hpp"
#include "LoginItem.hpp"
#include "MacBackend.hpp"
#include "SettingsUI.hpp"
#include "UI.hpp"
#include "core/Log.hpp"
#include "core/Settings.hpp"
#include "core/WindowManager.hpp"
#import <QuartzCore/QuartzCore.h>
#include <fstream>
#include <unistd.h>

using namespace hm;

// ------------------------------------------------------------------ the picture on the first page
@interface HMTiles : NSView
@end
@implementation HMTiles {
    NSMutableArray<CALayer*>* _tiles;
    NSTimer* _timer;
    int _count, _step;
}
- (instancetype)initWithFrame:(NSRect)r {
    if ((self = [super initWithFrame:r])) { self.wantsLayer = YES; _tiles = [NSMutableArray new]; _count = 1; self.accessibilityElement = NO; }
    return self;
}
- (BOOL)isFlipped { return YES; }
- (void)viewDidMoveToWindow {
    [_timer invalidate];
    _timer = nil;
    if (!self.window) return;
    if (NSWorkspace.sharedWorkspace.accessibilityDisplayShouldReduceMotion) { _count = 4; [self place:NO]; return; }
    [self place:NO];
    __weak HMTiles* me = self;
    _timer = [NSTimer scheduledTimerWithTimeInterval:1.3 repeats:YES block:^(NSTimer*) { [me next]; }];
}
- (void)next { // one more until there are five, then one fewer
    _step  = (_step + 1) % 8;
    _count = _step < 5 ? _step + 1 : 9 - _step;
    [self place:YES];
}
- (void)viewDidChangeEffectiveAppearance { [self place:NO]; }
- (void)layout { [super layout]; [self place:NO]; }
- (void)place:(BOOL)animated {
    NSRect rest = NSInsetRect(self.bounds, 8, 8);
    [CATransaction begin];
    [CATransaction setAnimationDuration:animated ? 0.45 : 0];
    [CATransaction setAnimationTimingFunction:[CAMediaTimingFunction functionWithControlPoints:0.23:1:0.32:1]];
    [self.effectiveAppearance performAsCurrentDrawingAppearance:^{
        self.layer.backgroundColor = NSColor.quaternarySystemFillColor.CGColor;
        self.layer.cornerRadius    = 12;
        NSRect r = rest;
        for (int i = 0; i < 5; ++i) {
            if ((int)self->_tiles.count <= i) {
                CALayer* l = [CALayer layer];
                l.cornerRadius = 6;
                [self.layer addSublayer:l];
                [self->_tiles addObject:l];
            }
            NSRect mine = r;
            if (i + 1 < self->_count) {
                const BOOL wide = r.size.width > r.size.height;
                if (wide) { mine.size.width = r.size.width / 2; r.origin.x += r.size.width / 2; r.size.width /= 2; }
                else { mine.size.height = r.size.height / 2; r.origin.y += r.size.height / 2; r.size.height /= 2; }
            }
            CALayer* l = self->_tiles[(NSUInteger)i];
            l.backgroundColor = [NSColor.controlAccentColor colorWithAlphaComponent:i + 1 == self->_count ? 0.9 : 0.35].CGColor;
            l.opacity = i < self->_count ? 1 : 0;
            if (i < self->_count) l.frame = NSInsetRect(mine, 4, 4);
        }
    }];
    [CATransaction commit];
}
@end

// ------------------------------------------------------------------ the window
@interface HMWelcome : NSObject <NSWindowDelegate>
- (instancetype)initWith:(WelcomeAsk)ask manager:(WindowManager*)wm backend:(MacBackend*)backend;
- (void)build;
- (void)show;
- (void)go:(NSInteger)page;
@property(strong) NSWindow* window;
@property(readonly) NSArray<NSString*>* pages;
@end

@implementation HMWelcome {
    WelcomeAsk     _ask;
    WindowManager* _wm;
    MacBackend*    _backend;
    NSInteger      _at;
    NSView*        _holder;
    NSButton *     _back, *_next;
    NSTextField*   _where;
    NSTimer*       _poll;
}

- (instancetype)initWith:(WelcomeAsk)ask manager:(WindowManager*)wm backend:(MacBackend*)backend {
    if ((self = [super init])) {
        _ask = std::move(ask); _wm = wm; _backend = backend;
        NSMutableArray* p = [NSMutableArray new];
        if (_ask.guide) [p addObject:@"welcome"];
        if (_ask.permission) [p addObject:@"permission"];
        if (_ask.guide) [p addObjectsFromArray:@[@"super", @"basics", @"choices", @"macos", @"done"]];
        _pages = p;
    }
    return self;
}

// ---------------------------------------------------------------- building blocks
- (NSTextField*)text:(NSString*)s { return [self text:s color:NSColor.labelColor]; }
- (NSTextField*)hint:(NSString*)s { return [self text:s color:NSColor.secondaryLabelColor]; }
- (NSTextField*)text:(NSString*)s color:(NSColor*)c {
    NSTextField* t = [NSTextField wrappingLabelWithString:s];
    t.textColor  = c;
    t.selectable = NO;
    [t.widthAnchor constraintLessThanOrEqualToConstant:540].active = YES;
    return t;
}
- (NSStackView*)page:(NSString*)title views:(NSArray<NSView*>*)views {
    NSTextField* t = [NSTextField labelWithString:title];
    t.font = [NSFont systemFontOfSize:22 weight:NSFontWeightSemibold];
    NSStackView* s = [NSStackView stackViewWithViews:[@[t] arrayByAddingObjectsFromArray:views]];
    s.orientation = NSUserInterfaceLayoutOrientationVertical;
    s.alignment   = NSLayoutAttributeLeading;
    s.spacing     = 12;
    for (NSUInteger i = 1; i < views.count; ++i) if ([views[i].identifier isEqual:@"indent"]) [s setCustomSpacing:4 afterView:views[i - 1]];
    return s;
}
- (NSView*)indent:(NSView*)v {
    NSStackView* s = [NSStackView stackViewWithViews:@[v]];
    s.edgeInsets = NSEdgeInsetsMake(0, 20, 4, 0);
    s.identifier = @"indent";
    return s;
}
- (NSButton*)button:(NSString*)title action:(void (^)(id))block {
    NSButton* b = [NSButton buttonWithTitle:title target:nil action:nil];
    onAction(b, block);
    return b;
}
- (void)change:(const std::function<void(Settings&)>&)edit {
    Settings s(Settings::pathFor(_wm->config().path()));
    edit(s);
    if (s.save()) { _wm->reloadConfig(); return; }
    NSAlert* a = [NSAlert new];
    a.messageText     = @"The change couldn’t be saved";
    a.informativeText = [NSString stringWithFormat:@"hyprmac can’t write to %@.", ns(Settings::pathFor(_wm->config().path()))];
    [a beginSheetModalForWindow:self.window completionHandler:nil];
}
- (NSButton*)check:(NSString*)title option:(const char*)option {
    NSButton* b = [NSButton checkboxWithTitle:title target:nil action:nil];
    const std::string opt = option;
    b.state = _wm->config().getInt(option) ? NSControlStateValueOn : NSControlStateValueOff;
    __weak HMWelcome* me = self;
    onAction(b, ^(NSButton* x) { [me change:[&](Settings& s) { s.set(opt, x.state == NSControlStateValueOn ? "1" : "0"); }]; });
    return b;
}

// ---------------------------------------------------------------- pages
- (NSView*)welcomePage {
    HMTiles* tiles = [HMTiles new];
    [tiles.widthAnchor constraintEqualToConstant:540].active = YES;
    [tiles.heightAnchor constraintEqualToConstant:190].active = YES;
    return [self page:@"Welcome to hyprmac" views:@[
        tiles,
        [self text:@"hyprmac brings Hyprland’s tiling to the Mac. Windows share the screen without overlapping: open one and the others make room, close one and they fill the space."],
        [self text:@"You move between windows and workspaces with the keyboard, from the same config file Hyprland uses."],
        [self hint:_wm ? @"" : [NSString stringWithFormat:@"%@, hyprmac arranges the windows you have open. Quitting it leaves them where they are.", _ask.permission ? @"After the next step" : @"When you continue"]],
    ]];
}

- (NSView*)permissionPage {
    const bool terminal = isatty(STDERR_FILENO);
    NSImageView* icon  = [NSImageView new];
    NSTextField* state = [NSTextField labelWithString:@""];
    NSStackView* row   = [NSStackView stackViewWithViews:@[icon, state]];
    __weak HMWelcome* me = self;
    void (^look)(void) = ^{
        const bool ok = AXIsProcessTrusted();
        icon.image = [NSImage imageWithSystemSymbolName:ok ? @"checkmark.circle.fill" : @"circle.dashed" accessibilityDescription:nil];
        icon.contentTintColor = ok ? NSColor.systemGreenColor : NSColor.secondaryLabelColor;
        state.stringValue = ok ? @"Allowed" : @"Not allowed yet";
        [me permissionIs:ok];
    };
    look();
    [_poll invalidate];
    _poll = [NSTimer scheduledTimerWithTimeInterval:0.7 repeats:YES block:^(NSTimer*) { look(); }];
    return [self page:@"Let hyprmac move your windows" views:@[
        [self text:@"macOS only lets an app move other apps’ windows, and see the shortcuts you press, once you allow it under Accessibility."],
        [self text:terminal ? @"Turn on the terminal app you started hyprmac from: macOS gives the permission to that app." : @"Turn on hyprmac in the list. If it’s there and already on, but hyprmac was rebuilt or updated since, remove it with the minus button and allow it again."],
        [self button:@"Open Accessibility Settings" action:^(id) {
            AXIsProcessTrustedWithOptions((__bridge CFDictionaryRef) @{(__bridge id)kAXTrustedCheckOptionPrompt : @YES}); // puts us in the list
            [NSWorkspace.sharedWorkspace openURL:[NSURL URLWithString:@"x-apple.systempreferences:com.apple.preference.security?Privacy_Accessibility"]];
        }],
        row,
        [self hint:@"hyprmac sends nothing anywhere. It works with System Integrity Protection on."],
    ]];
}
- (void)permissionIs:(bool)ok {
    if (![_pages[(NSUInteger)_at] isEqual:@"permission"]) return;
    _next.enabled = ok;
    if (ok && !_ask.guide) [self finish]; // only this was missing
}

// The Mac shortcuts (with ⌘ or ⌃) this config's Super shortcuts take away.
- (NSString*)lost:(const std::vector<std::pair<const char*, const char*>>&)known sign:(NSString*)sign {
    NSMutableArray* out = [NSMutableArray new];
    for (auto& [key, what] : known)
        for (auto& b : _wm->config().binds())
            if (b.enabled && b.submap.empty() && b.mods == MOD_SUPER && b.key == key) { [out addObject:[NSString stringWithFormat:@"%@%@ (%s)", sign, @(key).uppercaseString, what]]; break; }
    return [out componentsJoinedByString:@", "];
}
- (NSView*)superPage {
    NSString* cmd  = [self lost:{{"c", "Copy"}, {"v", "Paste"}, {"x", "Cut"}, {"z", "Undo"}, {"a", "Select All"}, {"s", "Save"}, {"q", "Quit"}, {"w", "Close"}, {"t", "New Tab"}, {"f", "Find"}, {"n", "New"}, {"p", "Print"}, {"r", "Reload"}} sign:@"⌘"];
    NSString* ctrl = [self lost:{{"c", "stop a program"}, {"z", "suspend it"}, {"d", "end of input"}, {"r", "search history"}, {"a", "start of line"}, {"e", "end of line"}, {"v", "insert a control character"}} sign:@"⌃"];
    NSArray* choices = @[
        @[@"Command ⌘", @"cmd", cmd.length ? [NSString stringWithFormat:@"Sits where Super does on a PC keyboard. While hyprmac runs, your shortcuts replace the Mac’s own %@.", cmd] : @"Sits where Super does on a PC keyboard. Your shortcuts don’t collide with the Mac’s common ones."],
        @[@"Control ⌃", @"ctrl", ctrl.length ? [NSString stringWithFormat:@"Copy, paste and the other ⌘ shortcuts stay. In a terminal you lose %@.", ctrl] : @"Copy, paste and the other ⌘ shortcuts stay."],
        @[@"Option ⌥", @"option", @"Both ⌘ and ⌃ shortcuts stay. Special characters typed with Option are lost on the keys your shortcuts use."],
    ];
    NSMutableArray* views = [NSMutableArray arrayWithObject:[self text:@"Every shortcut in a Hyprland config starts with the Super key. Which key should that be on this Mac? All your shortcuts move along, and you can change it later in Settings."]];
    const std::string now = _wm->config().getStr("hyprmac:super_key");
    __weak HMWelcome* me = self;
    for (NSArray* c in choices) {
        NSButton* b = [NSButton radioButtonWithTitle:c[0] target:nil action:nil];
        b.state = now == [c[1] UTF8String] ? NSControlStateValueOn : NSControlStateValueOff;
        b.font  = [NSFont systemFontOfSize:NSFont.systemFontSize weight:NSFontWeightMedium];
        const std::string value = [c[1] UTF8String];
        onAction(b, ^(id) { [me change:[&](Settings& s) { s.set("hyprmac:super_key", value); }]; });
        [views addObject:b];
        [views addObject:[self indent:[self hint:c[2]]]];
    }
    if (now != "ctrl") {
        [views addObject:[self check:@"Use Control for copy, paste, undo and other ⌘ shortcuts" option:"hyprmac:control_shortcuts"]];
        [views addObject:[self indent:[self hint:@"Control + C copies, as on Linux. In terminals it still stops a program, and Control + Shift + C copies."]]];
    }
    NSStackView* p = [self page:@"Choose your Super key" views:views];
    return p;
}

- (NSView*)basicsPage {
    const Config& cfg = _wm->config();
    const std::string super = cfg.getStr("hyprmac:super_key");
    const std::string sign  = super == "ctrl" ? "Control" : super == "option" ? "Option" : "Command";
    struct Want { const char *dispatcher, *arg, *text; bool mouse; };
    static const Want WANT[] = {
        {"exec", "", nullptr, false}, {"killactive", "", "Close the window", false}, {"movefocus", "l", "Focus the window to the left (and so on)", false},
        {"workspace", "1", "Go to workspace 1 (and so on)", false}, {"movetoworkspace", "1", "Take the window to workspace 1", false},
        {"togglefloating", "", "Let the window float, or tile it again", false}, {"togglesplit", "", "Turn the split", false},
        {"movewindow", "", "Drag to rearrange windows", true}, {"resizewindow", "", "Drag to resize windows", true}, {"exit", "", "Quit hyprmac", false}};
    NSMutableArray* rows = [NSMutableArray new];
    for (auto& w : WANT)
        for (auto& b : cfg.binds()) {
            std::string d = b.luaRef >= 0 ? b.shownDispatcher : b.dispatcher, a = b.luaRef >= 0 ? b.shownArg : b.arg;
            if (d == "mouse") { d = a; a.clear(); }
            else if (d == "layoutmsg" && a == "togglesplit") d = a;
            else if (d == "exec" && a.find("hl.dsp.exit") != std::string::npos) d = "exit";
            if (!b.enabled || !b.submap.empty() || d != w.dispatcher || b.mouse != w.mouse || (*w.arg && a != w.arg)) continue;
            if (d == "exec" && isMediaTool(a)) continue;
            std::string keys = shortcutText(b.mods, b.key);
            if (const auto at = keys.find("Super"); at != std::string::npos) keys.replace(at, 5, sign);
            NSTextField* k = [NSTextField labelWithString:ns(keys)];
            k.font = [NSFont systemFontOfSize:NSFont.systemFontSize weight:NSFontWeightMedium];
            NSTextField* t = [NSTextField labelWithString:w.text ? @(w.text) : ns(describeAction(d, a))];
            t.lineBreakMode = NSLineBreakByTruncatingTail;
            [t setContentCompressionResistancePriority:200 forOrientation:NSLayoutConstraintOrientationHorizontal];
            [rows addObject:@[k, t]];
            break;
        }
    if (!rows.count) return [self page:@"Your shortcuts" views:@[[self text:@"Your config has no shortcuts yet. You can add some in Settings, under Keybindings."]]];
    NSGridView* g = [NSGridView gridViewWithViews:rows];
    g.rowSpacing    = 7;
    g.columnSpacing = 18;
    [g.widthAnchor constraintLessThanOrEqualToConstant:540].active = YES;
    return [self page:@"The shortcuts to know" views:@[
        [self text:@"These come from your config. Try them now: hyprmac is running."], g,
        [self hint:@"All of them are in Settings, under Keybindings, where you can also change them."]]];
}

- (NSView*)choicesPage {
    NSButton* login = [NSButton checkboxWithTitle:@"Open hyprmac at login" target:nil action:nil];
    login.state = opensAtLogin() ? NSControlStateValueOn : NSControlStateValueOff;
    onAction(login, ^(NSButton* x) { if (!setOpensAtLogin(x.state == NSControlStateValueOn)) x.state = opensAtLogin() ? NSControlStateValueOn : NSControlStateValueOff; });
    return [self page:@"Set it up your way" views:@[
        login, [self indent:[self hint:@"Opened that way, hyprmac needs its own Accessibility permission and asks for it at the next login."]],
        [self check:@"Stack windows by dragging their title bar" option:"hyprmac:title_bar_stacking"],
        [self indent:[self hint:@"Drop a window on the middle of another and both share the tile, with a tab each. Off, a dragged window goes back to its tile."]],
        [self check:@"Focus follows the mouse" option:"input:follow_mouse"],
        [self indent:[self hint:@"The window under the pointer gets the keyboard without a click, as in Hyprland."]],
        [self check:@"Draw a coloured border around windows" option:"hyprmac:borders"],
        [self check:@"Animate windows" option:"animations:enabled"],
    ]];
}

- (NSView*)macosPage {
    auto on = [](NSString* key, NSString* domain, bool standard) {
        id v = CFBridgingRelease(CFPreferencesCopyAppValue((__bridge CFStringRef)key, (__bridge CFStringRef)domain));
        return v ? [v boolValue] : standard;
    };
    for (NSString* d in @[@"com.apple.WindowManager", @"com.apple.dock", (__bridge NSString*)kCFPreferencesAnyApplication]) CFPreferencesAppSynchronize((__bridge CFStringRef)d);
    NSArray* all = @[
        @[@"Stage Manager", @(on(@"GloballyEnabled", @"com.apple.WindowManager", false)), @"It moves windows out of their tiles."],
        @[@"Tile by dragging windows to screen edges", @(on(@"EnableTilingByEdgeDrag", @"com.apple.WindowManager", true)), @"It gets in the way of dragging windows between tiles."],
        @[@"Automatically rearrange Spaces", @(on(@"mru-spaces", @"com.apple.dock", true)), @"It changes the order of your Desktops."],
    ];
    NSMutableArray* views = [NSMutableArray arrayWithObject:[self text:@"A few macOS features arrange windows too. hyprmac works best with them off. It doesn’t change them for you."]];
    for (NSArray* a in all) {
        const bool bad = [a[1] boolValue];
        NSImageView* i = [NSImageView imageViewWithImage:[NSImage imageWithSystemSymbolName:bad ? @"exclamationmark.triangle.fill" : @"checkmark.circle.fill" accessibilityDescription:bad ? @"On" : @"Off"]];
        i.contentTintColor = bad ? NSColor.systemOrangeColor : NSColor.systemGreenColor;
        NSStackView* row = [NSStackView stackViewWithViews:@[i, [NSTextField labelWithString:[NSString stringWithFormat:@"%@ is %@", a[0], bad ? @"on" : @"off"]]]];
        [views addObject:row];
        if (bad) [views addObject:[self indent:[self hint:a[2]]]];
    }
    __weak HMWelcome* me = self;
    [views addObject:[NSStackView stackViewWithViews:@[
        [self button:@"Open Desktop & Dock Settings" action:^(id) { [NSWorkspace.sharedWorkspace openURL:[NSURL URLWithString:@"x-apple.systempreferences:com.apple.Desktop-Settings.extension"]]; }],
        [self button:@"Check Again" action:^(id) { [me go:me.current]; }]]]];
    return [self page:@"macOS settings to check" views:views];
}
- (NSInteger)current { return _at; }

- (NSView*)donePage {
    NSImageView* icon = [NSImageView imageViewWithImage:[NSImage imageWithSystemSymbolName:@"rectangle.split.2x1" accessibilityDescription:@"The hyprmac icon"]];
    icon.symbolConfiguration = [NSImageSymbolConfiguration configurationWithPointSize:34 weight:NSFontWeightRegular];
    icon.contentTintColor = NSColor.controlAccentColor;
    return [self page:@"You’re set" views:@[
        icon,
        [self text:@"hyprmac stays in the menu bar under this icon. Settings, your config file, this guide and Quit are all in its menu."],
        [self text:[NSString stringWithFormat:@"Your config is %@. Save it and hyprmac picks up the change right away.", ns(_wm->config().path()).stringByAbbreviatingWithTildeInPath]],
        [self button:@"Open Settings…" action:^(id) { openSettings(); }],
    ]];
}

// ---------------------------------------------------------------- going through them
- (void)go:(NSInteger)page {
    // Tiling starts once the permission is there and the first pages are read.
    NSString* name = _pages[(NSUInteger)page];
    if (!_wm && ![name isEqual:@"welcome"] && ![name isEqual:@"permission"] && ![self start]) return;
    _at = page;
    [_poll invalidate];
    _poll = nil;
    for (NSView* v in _holder.subviews.copy) [v removeFromSuperview];
    _next.enabled = YES;
    NSView* v = [name isEqual:@"welcome"] ? [self welcomePage] : [name isEqual:@"permission"] ? [self permissionPage] : [name isEqual:@"super"] ? [self superPage] : [name isEqual:@"basics"] ? [self basicsPage]
              : [name isEqual:@"choices"] ? [self choicesPage] : [name isEqual:@"macos"] ? [self macosPage] : [self donePage];
    v.translatesAutoresizingMaskIntoConstraints = NO;
    [_holder addSubview:v];
    [NSLayoutConstraint activateConstraints:@[[v.topAnchor constraintEqualToAnchor:_holder.topAnchor], [v.leadingAnchor constraintEqualToAnchor:_holder.leadingAnchor], [v.widthAnchor constraintLessThanOrEqualToAnchor:_holder.widthAnchor]]];
    const NSInteger last = (NSInteger)_pages.count - 1;
    _back.hidden  = page == 0;
    _next.title   = page == last ? (_ask.guide ? @"Done" : @"Start") : @"Continue";
    _where.stringValue = last ? [NSString stringWithFormat:@"%ld of %ld", (long)page + 1, (long)last + 1] : @"";
}
- (bool)start {
    if (_wm) return true;
    if (!_ask.start || !AXIsProcessTrusted()) return false;
    std::tie(_wm, _backend) = _ask.start();
    [self.window makeKeyAndOrderFront:nil];
    return _wm != nullptr;
}
- (void)finish {
    [_poll invalidate];
    _poll = nil;
    [self start];
    [self.window close];
}
- (void)next { if (_at + 1 < (NSInteger)_pages.count) [self go:_at + 1]; else [self finish]; }

- (void)build {
    NSWindow* w = [[NSWindow alloc] initWithContentRect:NSMakeRect(0, 0, 600, 470) styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskClosable backing:NSBackingStoreBuffered defer:YES];
    w.title              = @"hyprmac";
    w.releasedWhenClosed = NO;
    w.delegate           = self;
    w.level              = NSFloatingWindowLevel;
    w.collectionBehavior = NSWindowCollectionBehaviorMoveToActiveSpace;
    __weak HMWelcome* me = self;
    _holder = [NSView new];
    _back   = [self button:@"Back" action:^(id) { [me go:me.current - 1]; }];
    _next   = [self button:@"Continue" action:^(id) { [me next]; }];
    _next.keyEquivalent = @"\r";
    _where  = [NSTextField labelWithString:@""];
    _where.textColor = NSColor.secondaryLabelColor;
    NSView* c = w.contentView;
    for (NSView* x in @[_holder, _back, _next, _where]) { x.translatesAutoresizingMaskIntoConstraints = NO; [c addSubview:x]; }
    [NSLayoutConstraint activateConstraints:@[
        [_holder.topAnchor constraintEqualToAnchor:c.topAnchor constant:24], [_holder.leadingAnchor constraintEqualToAnchor:c.leadingAnchor constant:30],
        [_holder.trailingAnchor constraintEqualToAnchor:c.trailingAnchor constant:-30], [_holder.bottomAnchor constraintEqualToAnchor:_next.topAnchor constant:-14],
        [_next.trailingAnchor constraintEqualToAnchor:c.trailingAnchor constant:-20], [_next.bottomAnchor constraintEqualToAnchor:c.bottomAnchor constant:-18],
        [_next.widthAnchor constraintGreaterThanOrEqualToConstant:90],
        [_back.trailingAnchor constraintEqualToAnchor:_next.leadingAnchor constant:-10], [_back.centerYAnchor constraintEqualToAnchor:_next.centerYAnchor],
        [_where.leadingAnchor constraintEqualToAnchor:c.leadingAnchor constant:30], [_where.centerYAnchor constraintEqualToAnchor:_next.centerYAnchor]]];
    self.window = w;
    [self go:0];
    [w center];
}
- (void)show {
    if (!self.window) [self build];
    [NSApp activateIgnoringOtherApps:YES];
    [self.window makeKeyAndOrderFront:nil];
}
- (void)windowWillClose:(NSNotification*)n {
    [_poll invalidate];
    _poll = nil;
    if (!_wm && ![self start]) { // closed without the permission: there is nothing hyprmac could do
        log(LogLevel::Warn, "hyprmac can't move windows without Accessibility access; start it again to allow it");
        [NSApp terminate:nil];
        return;
    }
    if (_ask.guide && !_ask.marker.empty()) std::ofstream(_ask.marker) << "The welcome guide was shown. Without this file it opens again.\n";
}
@end

namespace hm {

static HMWelcome* g_welcome;

bool welcomeHasKeys() { return g_welcome.window.visible && g_welcome.window.keyWindow && NSApp.active; }

void showWelcome(WelcomeAsk ask) {
    g_welcome = [[HMWelcome alloc] initWith:std::move(ask) manager:nullptr backend:nullptr];
    [g_welcome show];
}
void showGuide(WindowManager& wm, MacBackend& backend) {
    if (!g_welcome.window.visible) {
        WelcomeAsk ask;
        ask.guide = true;
        g_welcome = [[HMWelcome alloc] initWith:ask manager:&wm backend:&backend];
    }
    [g_welcome show];
}

} // namespace hm
