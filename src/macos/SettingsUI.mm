#include "SettingsUI.hpp"
#include "Links.hpp"
#include "LoginItem.hpp"
#include "MacBackend.hpp"
#include "UI.hpp"
#include "Welcome.hpp"
#include "core/Settings.hpp"
#include "core/WindowManager.hpp"
#import <AppKit/AppKit.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>
#include <cmath>
#include <functional>
#include <objc/runtime.h>

using namespace hm;

NSString* ns(const std::string& s) { return [NSString stringWithUTF8String:s.c_str()] ?: @""; }

// target action with a block
@interface HMAction : NSObject
@property(copy) void (^block)(id);
- (void)run:(id)sender;
@end
@implementation HMAction
- (void)run:(id)sender { self.block(sender); }
@end
void onAction(id control, void (^block)(id)) {
    HMAction* a = [HMAction new];
    a.block = block;
    [control setTarget:a];
    [control setAction:@selector(run:)];
    static char key;
    objc_setAssociatedObject(control, &key, a, OBJC_ASSOCIATION_RETAIN_NONATOMIC);
}

struct ActionChoice { const char* title; const char* dispatcher; const char* arg; const char* ask; }; // what to type or app
static const ActionChoice ACTIONS[] = {
    {"Open an app…", "exec", "", "app"},
    {"Run a command", "exec", "", "Command"},
    {"Close window", "killactive", "", nullptr},
    {"Float or tile window", "togglefloating", "", nullptr},
    {"Fullscreen window", "fullscreen", "0", nullptr},
    {"Maximize window", "fullscreen", "1", nullptr},
    {"Focus window left", "movefocus", "l", nullptr},
    {"Focus window right", "movefocus", "r", nullptr},
    {"Focus window up", "movefocus", "u", nullptr},
    {"Focus window down", "movefocus", "d", nullptr},
    {"Move window left", "movewindow", "l", nullptr},
    {"Move window right", "movewindow", "r", nullptr},
    {"Move window up", "movewindow", "u", nullptr},
    {"Move window down", "movewindow", "d", nullptr},
    {"Focus next window", "cyclenext", "", nullptr},
    {"Focus last window", "focuscurrentorlast", "", nullptr},
    {"Turn split", "togglesplit", "", nullptr},
    {"Stack or unstack windows", "togglegroup", "", nullptr},
    {"Next tab in the stack", "changegroupactive", "f", nullptr},
    {"Previous tab in the stack", "changegroupactive", "b", nullptr},
    {"Go to tab in the stack", "changegroupactive", "", "Tab number"},
    {"Stack with window left", "moveintoorcreategroup", "l", nullptr},
    {"Stack with window right", "moveintoorcreategroup", "r", nullptr},
    {"Stack with window above", "moveintoorcreategroup", "u", nullptr},
    {"Stack with window below", "moveintoorcreategroup", "d", nullptr},
    {"Take window out of the stack", "moveoutofgroup", "", nullptr},
    {"Go to workspace", "workspace", "", "Workspace number"},
    {"Move window to workspace", "movetoworkspace", "", "Workspace number"},
    {"Show or hide the scratchpad", "togglespecialworkspace", "", nullptr},
    {"Move window to the scratchpad", "movetoworkspace", "special", nullptr},
    {"Reload config", "reload", "", nullptr},
    {"Quit Hyprcider", "exit", "", nullptr},
};

static void openCoffee() { [NSWorkspace.sharedWorkspace openURL:[NSURL URLWithString:@HM_COFFEE_URL]]; }

@interface HMSettings : NSObject <NSWindowDelegate, NSTableViewDataSource, NSTableViewDelegate>
- (instancetype)initWithManager:(WindowManager*)wm backend:(MacBackend*)backend;
- (void)show;
@property(strong) NSWindow* window;
@end

@implementation HMSettings {
    WindowManager* _wm;
    MacBackend*    _backend;
    NSMutableArray<void (^)(void)>* _refreshers;
    NSTableView *  _binds, *_rules;
    NSButton *     _bindChange, *_bindRemove, *_ruleRemove;
    std::vector<Bind> _shown;
    std::vector<std::pair<std::string, std::string>> _shownRules;
    BOOL _reloading;
    std::string _setup; // picked under displays
}

- (instancetype)initWithManager:(WindowManager*)wm backend:(MacBackend*)backend {
    if ((self = [super init])) { _wm = wm; _backend = backend; _refreshers = [NSMutableArray new]; }
    return self;
}

- (Config&)cfg { return _wm->config(); }
// what applies without a display setup
- (std::string)usual:(const std::string&)option { return [self cfg].usual(option); }

// save then reload
- (void)change:(const std::function<void(Settings&)>&)edit {
    if (_reloading) return;
    Settings s(Settings::pathFor([self cfg].path()));
    edit(s);
    if (!s.save()) {
        NSAlert* a = [NSAlert new];
        a.messageText     = @"The change couldn’t be saved";
        a.informativeText = [NSString stringWithFormat:@"Hyprcider can’t write to %@.", ns(Settings::pathFor([self cfg].path()))];
        [a beginSheetModalForWindow:self.window completionHandler:nil];
        return;
    }
    _wm->reloadConfig();
    [self refresh];
}

- (void)refresh {
    _reloading = YES;
    for (void (^r)(void) in _refreshers) r();
    _shown.clear();
    for (auto& b : [self cfg].binds()) if (b.submap.empty()) _shown.push_back(b);
    _shownRules = Settings(Settings::pathFor([self cfg].path())).appRules();
    const NSInteger b = _binds.selectedRow, r = _rules.selectedRow;
    [_binds reloadData];
    [_rules reloadData];
    if (b >= 0 && b < (NSInteger)_shown.size()) [_binds selectRowIndexes:[NSIndexSet indexSetWithIndex:(NSUInteger)b] byExtendingSelection:NO];
    if (r >= 0 && r < (NSInteger)_shownRules.size()) [_rules selectRowIndexes:[NSIndexSet indexSetWithIndex:(NSUInteger)r] byExtendingSelection:NO];
    _reloading = NO;
    [self selectionChanged];
}

// building blocks
- (NSTextField*)hint:(NSString*)text {
    NSTextField* t = [NSTextField wrappingLabelWithString:text];
    t.font      = [NSFont systemFontOfSize:NSFont.smallSystemFontSize];
    t.textColor = NSColor.secondaryLabelColor;
    t.selectable = NO;
    [t.widthAnchor constraintLessThanOrEqualToConstant:380].active = YES;
    return t;
}
- (NSView*)form:(NSArray<NSArray<NSView*>*>*)rows {
    NSGridView* g = [NSGridView gridViewWithViews:rows];
    g.rowSpacing    = 12;
    g.columnSpacing = 12;
    [g columnAtIndex:0].xPlacement = NSGridCellPlacementTrailing;
    g.rowAlignment = NSGridRowAlignmentFirstBaseline;
    g.translatesAutoresizingMaskIntoConstraints = NO;
    NSView* v = [NSView new];
    [v addSubview:g];
    [NSLayoutConstraint activateConstraints:@[[g.topAnchor constraintEqualToAnchor:v.topAnchor constant:20], [g.centerXAnchor constraintEqualToAnchor:v.centerXAnchor]]];
    return v;
}
- (NSTextField*)label:(NSString*)s { return [NSTextField labelWithString:s]; }

- (NSView*)check:(NSString*)title option:(const char*)option {
    NSButton* b = [NSButton checkboxWithTitle:title target:nil action:nil];
    const std::string opt = option;
    __weak HMSettings* me = self;
    onAction(b, ^(NSButton* x) { [me change:[&](Settings& s) { s.set(opt, x.state == NSControlStateValueOn ? "1" : "0"); }]; });
    [_refreshers addObject:^{ b.state = std::atoi([me usual:opt].c_str()) ? NSControlStateValueOn : NSControlStateValueOff; }];
    return b;
}
// title and value
- (NSView*)popup:(NSArray<NSArray<NSString*>*>*)choices option:(const char*)option label:(NSString*)label {
    NSPopUpButton* p = [NSPopUpButton new];
    for (NSArray* c in choices) { [p addItemWithTitle:c[0]]; p.lastItem.representedObject = c[1]; }
    p.accessibilityLabel = label;
    const std::string opt = option;
    __weak HMSettings* me = self;
    onAction(p, ^(NSPopUpButton* x) { [me change:[&](Settings& s) { s.set(opt, [x.selectedItem.representedObject UTF8String]); }]; });
    [_refreshers addObject:^{
        const NSInteger i = [p indexOfItemWithRepresentedObject:ns([me usual:opt])];
        [p selectItemAtIndex:MAX(i, 0)];
    }];
    return p;
}
// gaps are text and the border is a number
- (int)points:(const std::string&)option {
    const bool gap = option.find("gaps") != std::string::npos;
    const std::string now = [self usual:option];
    return gap ? (int)parseGaps(now)[0] : std::atoi(now.c_str());
}
- (NSView*)gap:(const char*)option label:(NSString*)label {
    NSTextField* f = [NSTextField textFieldWithString:@""];
    NSStepper*   s = [NSStepper new];
    NSNumberFormatter* nf = [NSNumberFormatter new];
    nf.minimum = @0; nf.maximum = @200; nf.allowsFloats = NO;
    f.formatter = nf;
    f.alignment = NSTextAlignmentRight;
    f.accessibilityLabel = s.accessibilityLabel = label;
    [f.widthAnchor constraintEqualToConstant:52].active = YES;
    s.minValue = 0; s.maxValue = 200; s.increment = 1; s.valueWraps = NO;
    const std::string opt = option;
    __weak HMSettings* me = self;
    void (^store)(id) = ^(NSControl* c) {
        const int v = c.intValue;
        if (v == [me points:opt]) return; // nothing changed
        [me change:[&](Settings& x) { x.set(opt, std::to_string(v)); }];
    };
    onAction(f, store);
    onAction(s, store);
    [_refreshers addObject:^{ f.intValue = s.intValue = [me points:opt]; }];
    NSStackView* row = [NSStackView stackViewWithViews:@[f, s, [self label:@"points"]]];
    row.spacing = 6;
    return row;
}
- (NSButton*)button:(NSString*)title action:(void (^)(id))block {
    NSButton* b = [NSButton buttonWithTitle:title target:nil action:nil];
    onAction(b, block);
    return b;
}

// tabs
- (NSView*)generalTab {
    __weak HMSettings* me = self;
    NSSlider*    mfact = [NSSlider sliderWithValue:55 minValue:10 maxValue:90 target:nil action:nil];
    NSTextField* pct   = [self label:@"55%"];
    mfact.continuous = NO;
    mfact.accessibilityLabel = @"Master window width";
    [mfact.widthAnchor constraintEqualToConstant:180].active = YES;
    onAction(mfact, ^(NSSlider* x) { [me change:[&](Settings& s) { s.set("master:mfact", std::format("{:.2f}", x.doubleValue / 100)); }]; });
    [_refreshers addObject:^{
        mfact.doubleValue = std::atof([me usual:"master:mfact"].c_str()) * 100;
        pct.stringValue   = [NSString stringWithFormat:@"%.0f%%", mfact.doubleValue];
    }];
    NSStackView* share = [NSStackView stackViewWithViews:@[mfact, pct]];
    NSButton* login = [NSButton checkboxWithTitle:@"Open Hyprcider at login" target:nil action:nil];
    onAction(login, ^(NSButton* x) { setOpensAtLogin(x.state == NSControlStateValueOn); [me refresh]; });
    [_refreshers addObject:^{ login.state = opensAtLogin() ? NSControlStateValueOn : NSControlStateValueOff; }];
    NSButton* control = (NSButton*)[self check:@"Use Control for copy, paste, undo and other ⌘ shortcuts" option:"hyprcider:control_shortcuts"];
    [_refreshers addObject:^{ control.enabled = [me cfg].getStr("hyprcider:super_key") != "ctrl"; }]; // ctrl is super so cmd is free
    NSView* none = NSGridCell.emptyContentView;
    NSTextField* other = [self hint:@""];
    NSView* form = [self form:@[
        @[[self label:@"Startup:"], login],
        @[[self label:@"Super key:"], [self popup:@[@[@"Command ⌘", @"cmd"], @[@"Option ⌥", @"option"], @[@"Control ⌃", @"ctrl"]] option:"hyprcider:super_key" label:@"Super key"]],
        @[none, [self hint:@"With Command, shortcuts such as Super + C replace the Mac’s own ⌘C while Hyprcider runs. Control and Option keep those."]],
        @[[self label:@"Control key:"], control],
        @[none, [self hint:@"Control + C copies, Control + V pastes, Control + Z undoes, and so on for every ⌘ shortcut with a letter, number or sign. In terminals, add Shift: Control + C still stops a program there."]],
        @[[self label:@"Focus:"], [self check:@"Follows the mouse" option:"input:follow_mouse"]],
        @[[self label:@"Gap between windows:"], [self gap:"general:gaps_in" label:@"Gap between windows"]],
        @[[self label:@"Gap at the screen edge:"], [self gap:"general:gaps_out" label:@"Gap at the screen edge"]],
        @[[self label:@"Layout:"], [self popup:@[@[@"Dwindle (split the focused window)", @"dwindle"], @[@"Master (one main window, a stack beside it)", @"master"], @[@"Scrolling (columns that scroll sideways)", @"scrolling"], @[@"Monocle (one window at a time)", @"monocle"]] option:"general:layout" label:@"Layout"]],
        @[[self label:@"Dwindle:"], [self check:@"Splits keep their direction when resized" option:"dwindle:preserve_split"]],
        @[[self label:@"New windows open:"], [self popup:@[@[@"On the mouse’s side", @"0"], @[@"Left or above", @"1"], @[@"Right or below", @"2"]] option:"dwindle:force_split" label:@"New windows open"]],
        @[[self label:@"Master window width:"], share],
        @[[self label:@"Master is on the:"], [self popup:@[@[@"Left", @"left"], @[@"Right", @"right"], @[@"Top", @"top"], @[@"Bottom", @"bottom"], @[@"Center", @"center"]] option:"master:orientation" label:@"Master side"]],
        @[[self label:@"New windows become:"], [self popup:@[@[@"The master", @"master"], @[@"Part of the stack", @"slave"]] option:"master:new_status" label:@"New windows become"]],
        @[none, other],
    ]];
    [_refreshers addObject:^{ other.stringValue = [me cfg].setupInUse().empty() ? @"" : @"The displays connected now have settings of their own, under Displays."; }];
    return form;
}

// the last one for these displays that isnt empty
- (std::string)setupValue:(const std::string&)option {
    std::string out;
    for (auto& s : [self cfg].setups()) if (s.displays == _setup && s.option == option) out = s.value;
    return out;
}
- (NSPopUpButton*)setupPopup:(NSArray<NSArray<NSString*>*>*)choices option:(const char*)option label:(NSString*)label {
    NSPopUpButton* p = [NSPopUpButton new];
    p.accessibilityLabel = label;
    const std::string opt = option;
    __weak HMSettings* me = self;
    onAction(p, ^(NSPopUpButton* x) {
        HMSettings* s = me;
        const std::string v = [x.selectedItem.representedObject UTF8String], on = s->_setup;
        [s change:[&](Settings& st) { v.empty() ? st.unsetSetup(on, opt) : st.setSetup(on, opt, v); }];
        if (v.empty() && ![s setupValue:opt].empty()) [s change:[&](Settings& st) { st.setSetup(on, opt, ""); }]; // the config file has one too
    });
    [_refreshers addObject:^{
        auto title = [&](const std::string& v) {
            for (NSArray* c in choices) if (v == [c[1] UTF8String]) return (NSString*)c[0];
            return ns(v);
        };
        std::string usual = [me usual:opt];
        if (opt.find("gaps") != std::string::npos) usual = std::format("{:.0f}", parseGaps(usual)[0]);
        const std::string now = [me setupValue:opt];
        [p removeAllItems];
        [p addItemWithTitle:[NSString stringWithFormat:@"As usual (%@)", title(usual)]];
        p.lastItem.representedObject = @"";
        [p.menu addItem:NSMenuItem.separatorItem];
        for (NSArray* c in choices) { [p.menu addItemWithTitle:c[0] action:nil keyEquivalent:@""]; p.lastItem.representedObject = c[1]; }
        if (!now.empty() && [p indexOfItemWithRepresentedObject:ns(now)] < 0) { [p.menu addItemWithTitle:ns(now) action:nil keyEquivalent:@""]; p.lastItem.representedObject = ns(now); }
        [p selectItemAtIndex:MAX([p indexOfItemWithRepresentedObject:ns(now)], 0)];
    }];
    return p;
}
- (NSView*)displaysTab {
    __weak HMSettings* me = self;
    NSPopUpButton* which = [NSPopUpButton new];
    which.accessibilityLabel = @"Displays";
    onAction(which, ^(NSPopUpButton* x) { HMSettings* s = me; s->_setup = [x.selectedItem.representedObject UTF8String]; [s refresh]; });
    NSButton* clear = [self button:@"Use the Usual Settings" action:^(id) {
        HMSettings* s = me;
        const std::string on = s->_setup;
        [s change:[&](Settings& st) { st.unsetSetup(on); }];
        std::set<std::string> left; // from the config file
        for (auto& o : [s cfg].setups()) if (o.displays == on && ![s setupValue:o.option].empty()) left.insert(o.option);
        if (!left.empty()) [s change:[&](Settings& st) { for (auto& o : left) st.setSetup(on, o, ""); }];
    }];
    NSTextField* now = [self hint:@""];
    [_refreshers addObject:^{
        HMSettings* s = me;
        const auto& on = [s cfg].displays();
        const std::string exact = setupName(on);
        std::vector<std::pair<std::string, NSString*>> all = {{"laptop", @"Only the MacBook’s display"}, {"external", @"Only an external display"}, {"multiple", @"More than one display"}};
        auto add = [&](const std::string& d) { if (!d.empty() && std::ranges::none_of(all, [&](auto& a) { return a.first == d; })) all.push_back({d, [@"Exactly: " stringByAppendingString:ns(d)]}); };
        add(exact);
        for (auto& o : [s cfg].setups()) add(o.displays);
        if (std::ranges::none_of(all, [&](auto& a) { return a.first == s->_setup; })) // start with the ones connected
            for (auto& a : all) if (setupMatches(a.first, on)) { s->_setup = a.first; break; }
        if (s->_setup.empty()) s->_setup = "laptop";
        [which removeAllItems];
        for (auto& [d, title] : all) {
            if (which.numberOfItems == 3) [which.menu addItem:NSMenuItem.separatorItem];
            [which.menu addItemWithTitle:title action:nil keyEquivalent:@""];
            which.lastItem.representedObject = ns(d);
        }
        [which selectItemAtIndex:[which indexOfItemWithRepresentedObject:ns(s->_setup)]];
        now.stringValue = [NSString stringWithFormat:@"Connected now: %@.", exact.empty() ? @"unknown" : ns(exact)];
        clear.enabled = std::ranges::any_of([s cfg].setups(), [&](auto& o) { return o.displays == s->_setup && ![s setupValue:o.option].empty(); });
    }];
    [which.widthAnchor constraintLessThanOrEqualToConstant:380].active = YES;
    NSArray* points = @[@[@"0 points", @"0"], @[@"2 points", @"2"], @[@"3 points", @"3"], @[@"5 points", @"5"], @[@"8 points", @"8"], @[@"10 points", @"10"], @[@"15 points", @"15"], @[@"20 points", @"20"], @[@"30 points", @"30"], @[@"40 points", @"40"]];
    NSView* none = NSGridCell.emptyContentView;
    return [self form:@[
        @[[self label:@"With these displays:"], which],
        @[none, now],
        @[[self label:@"Layout:"], [self setupPopup:@[@[@"Dwindle", @"dwindle"], @[@"Master", @"master"], @[@"Scrolling", @"scrolling"], @[@"Monocle", @"monocle"]] option:"general:layout" label:@"Layout with these displays"]],
        @[[self label:@"Scrolling column width:"], [self setupPopup:@[@[@"A third of the screen", @"0.333"], @[@"Half the screen", @"0.5"], @[@"Two thirds of the screen", @"0.667"], @[@"The whole screen", @"1"]] option:"scrolling:column_width" label:@"Column width with these displays"]],
        @[[self label:@"Gap between windows:"], [self setupPopup:points option:"general:gaps_in" label:@"Gap between windows with these displays"]],
        @[[self label:@"Gap at the screen edge:"], [self setupPopup:points option:"general:gaps_out" label:@"Gap at the screen edge with these displays"]],
        @[[self label:@"Border width:"], [self setupPopup:points option:"general:border_size" label:@"Border width with these displays"]],
        @[[self label:@"Focus follows the mouse:"], [self setupPopup:@[@[@"Yes", @"1"], @[@"No", @"0"]] option:"input:follow_mouse" label:@"Focus with these displays"]],
        @[[self label:@"Animations:"], [self setupPopup:@[@[@"On", @"1"], @[@"Off", @"0"]] option:"animations:enabled" label:@"Animations with these displays"]],
        @[none, clear],
        @[none, [self hint:@"These replace your usual settings while the displays are connected. Plug one in or take it away and your windows glide into the other arrangement. An exact set of displays wins over the general ones."]],
    ]];
}

- (NSColorWell*)well:(NSString*)label {
    NSColorWell* w = [NSColorWell new];
    w.accessibilityLabel = label;
    [w.widthAnchor constraintEqualToConstant:46].active  = YES;
    [w.heightAnchor constraintEqualToConstant:24].active = YES;
    return w;
}
- (NSView*)bordersTab {
    __weak HMSettings* me = self;
    static const char *ACTIVE = "general:col.active_border", *INACTIVE = "general:col.inactive_border";
    NSColorWell* first  = [self well:@"Active window colour"];
    NSColorWell* second = [self well:@"Second colour of the active window"];
    NSColorWell* rest   = [self well:@"Colour of other windows"];
    NSButton*    blend  = [NSButton checkboxWithTitle:@"Blend into" target:nil action:nil];
    auto text = [](NSColor* c) {
        c = [c colorUsingColorSpace:NSColorSpace.sRGBColorSpace] ?: NSColor.whiteColor;
        auto n = [](double v) { return (int)std::lround(std::clamp(v, 0.0, 1.0) * 255); };
        return std::format("rgba({:02x}{:02x}{:02x}{:02x})", n(c.redComponent), n(c.greenComponent), n(c.blueComponent), n(c.alphaComponent));
    };
    auto color = [](uint32_t c) { return [NSColor colorWithSRGBRed:(c >> 16 & 255) / 255.0 green:(c >> 8 & 255) / 255.0 blue:(c & 255) / 255.0 alpha:(c >> 24) / 255.0]; };
    void (^storeActive)(id) = ^(id) {
        const Gradient was = parseGradient([me cfg].getStr(ACTIVE));
        std::string v = text(first.color);
        if (blend.state == NSControlStateValueOn) v += " " + text(second.color) + std::format(" {:.0f}deg", was.colors.size() > 1 ? was.angle : 45);
        // stacks have their own colors so change those too
        [me change:[&](Settings& s) { s.set(ACTIVE, v); s.set("group:col.border_active", v); }];
    };
    void (^storeRest)(id) = ^(id) { [me change:[&](Settings& s) { const std::string v = text(rest.color); s.set(INACTIVE, v); s.set("group:col.border_inactive", v); }]; };
    // the color panel reports every step so wait until it pauses
    auto serial = std::make_shared<int>(0);
    auto soon   = [serial](void (^store)(id)) {
        return ^(id) {
            const int mine = ++*serial;
            dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 150 * NSEC_PER_MSEC), dispatch_get_main_queue(), ^{ if (mine == *serial) store(nil); });
        };
    };
    onAction(first, soon(storeActive)); onAction(second, soon(storeActive)); onAction(rest, soon(storeRest));
    onAction(blend, storeActive);
    NSButton* reset = [self button:@"Use the Config’s Colours" action:^(id) {
        [me change:[&](Settings& s) { for (const char* o : {ACTIVE, INACTIVE, "group:col.border_active", "group:col.border_inactive", "hyprcider:border_colors"}) s.unset(o); }];
    }];
    [_refreshers addObject:^{
        const bool own = [me cfg].getStr("hyprcider:border_colors") != "wallpaper";
        const auto on  = parseGradient([me cfg].getStr(ACTIVE)).colors, off = parseGradient([me cfg].getStr(INACTIVE)).colors;
        // leave the one being picked alone
        if (!first.active && !on.empty()) first.color = color(on[0]);
        if (!second.active && !on.empty()) second.color = color(on.back());
        if (!rest.active && !off.empty()) rest.color = color(off[0]);
        blend.state    = on.size() > 1 ? NSControlStateValueOn : NSControlStateValueOff;
        first.enabled  = rest.enabled = blend.enabled = own;
        second.enabled = own && on.size() > 1;
        if (!own) for (NSColorWell* w in @[first, second, rest]) [w deactivate];
    }];
    NSView* none = NSGridCell.emptyContentView;
    NSView* v = [self form:@[
        @[[self label:@"Borders:"], [self check:@"Draw a coloured border around windows" option:"hyprcider:borders"]],
        @[[self label:@"Border width:"], [self gap:"general:border_size" label:@"Border width"]],
        @[[self label:@"Colours:"], [self popup:@[@[@"Choose them here", @"config"], @[@"Match the wallpaper", @"wallpaper"]] option:"hyprcider:border_colors" label:@"Border colours"]],
        @[none, [self hint:@"Matching picks the strongest colours of your wallpaper, for each display on its own, and follows along when you change it."]],
        @[[self label:@"Active window:"], [NSStackView stackViewWithViews:@[first, blend, second]]],
        @[[self label:@"Other windows:"], rest],
        @[none, reset],
    ]];
    NSGridView* g = (NSGridView*)v.subviews.firstObject;
    for (NSInteger i : {4, 5}) { [g rowAtIndex:i].rowAlignment = NSGridRowAlignmentNone; [g rowAtIndex:i].yPlacement = NSGridCellPlacementCenter; }
    return v;
}

// f is next and b is previous
- (const Bind*)tabBind:(char)way {
    for (auto& b : [self cfg].binds()) {
        const std::string &d = b.luaRef >= 0 ? b.shownDispatcher : b.dispatcher, &a = b.luaRef >= 0 ? b.shownArg : b.arg;
        const bool back = a.starts_with("b") || a.starts_with("prev");
        if (b.enabled && b.submap.empty() && d == "changegroupactive" && !(a.size() && std::isdigit((unsigned char)a[0])) && back == (way == 'b')) return &b;
    }
    return nullptr;
}
- (NSView*)tabShortcut:(const char*)arg title:(NSString*)title {
    __weak HMSettings* me = self;
    const std::string way = arg;
    NSTextField* now = [self label:@"Not set"];
    now.accessibilityLabel = title;
    [now.widthAnchor constraintGreaterThanOrEqualToConstant:130].active = YES;
    NSButton* set = [self button:@"Set Shortcut…" action:^(id) {
        const Bind* b = [me tabBind:way[0]];
        [me askShortcut:title text:@"Record the keys that switch to it:" now:b ? *b : Bind{} store:^(Settings& s, uint32_t mods, const std::string& key) {
            if (const Bind* old = [me tabBind:way[0]]) s.moveBind(old->mods, old->key, mods, key);
            else s.addBind(mods, key, "changegroupactive", way);
        }];
    }];
    NSButton* clear = [self button:@"Remove" action:^(id) {
        if (const Bind* b = [me tabBind:way[0]]) { const Bind old = *b; [me change:[&](Settings& s) { s.removeBind(old.mods, old.key); }]; }
    }];
    set.accessibilityLabel   = [title stringByAppendingString:@": set shortcut"];
    clear.accessibilityLabel = [title stringByAppendingString:@": remove shortcut"];
    [_refreshers addObject:^{
        const Bind* b = [me tabBind:way[0]];
        now.stringValue = b ? ns(shortcutText(b->mods, b->key)) : @"Not set";
        clear.enabled   = b != nullptr;
    }];
    return [NSStackView stackViewWithViews:@[now, set, clear]];
}

- (NSView*)stackingTab {
    NSView* none = NSGridCell.emptyContentView;
    return [self form:@[
        @[[self label:@"Stacking:"], [self check:@"Stack windows by dragging their title bar" option:"hyprcider:title_bar_stacking"]],
        @[none, [self hint:@"Drop a window on the middle of another to stack them: both share the tile, with a tab each. Drop it near an edge to put it beside that window instead. Dropped anywhere else, it goes back."]],
        @[[self label:@"Tabs:"], [self check:@"Show tabs above stacked windows" option:"group:groupbar:enabled"]],
        @[none, [self check:@"Middle-click closes a tab’s window" option:"group:groupbar:middle_click_close"]],
        @[none, [self hint:@"Click a tab to switch to its window, or pull it off the bar to take the window out of the stack."]],
        @[[self label:@"Next tab:"], [self tabShortcut:"f" title:@"Next tab"]],
        @[[self label:@"Previous tab:"], [self tabShortcut:"b" title:@"Previous tab"]],
        @[none, [self hint:@"These switch between the tabs of the stack that has focus. More, such as going to a tab by number, can be added under Keybindings."]],
        @[[self label:@"New windows:"], [self check:@"Join the stack that has focus" option:"group:auto_group"]],
    ]];
}

- (NSArray<NSView*>*)animationRow:(NSString*)title leaves:(std::vector<std::string>)leaves styles:(BOOL)styles {
    __weak HMSettings* me = self;
    NSButton*      on    = [NSButton checkboxWithTitle:title target:nil action:nil];
    NSSlider*      time  = [NSSlider sliderWithValue:4 minValue:1 maxValue:15 target:nil action:nil];
    NSTextField*   ms    = [self label:@"0000 ms"];
    NSPopUpButton* curve = [NSPopUpButton new];
    NSPopUpButton* style = styles ? [NSPopUpButton new] : nil;
    time.continuous = NO;
    time.accessibilityLabel  = [title stringByAppendingString:@" duration"];
    curve.accessibilityLabel = [title stringByAppendingString:@" curve"];
    style.accessibilityLabel = [title stringByAppendingString:@" style"];
    ms.font = [NSFont monospacedDigitSystemFontOfSize:NSFont.systemFontSize weight:NSFontWeightRegular];
    [ms.widthAnchor constraintEqualToConstant:62].active = YES;
    [time.widthAnchor constraintEqualToConstant:120].active = YES;
    for (NSArray* s in @[@[@"Slide", @"slide"], @[@"Slide up", @"slidevert"], @[@"Glide", @"fade"]]) { [style addItemWithTitle:s[0]]; style.lastItem.representedObject = s[1]; }
    const std::string first = leaves.front();
    void (^store)(id) = ^(id) {
        const std::string c = curve.titleOfSelectedItem ? [curve.titleOfSelectedItem UTF8String] : "default";
        [me change:[&](Settings& s) {
            for (auto& l : leaves)
                s.setAnimation(l, on.state == NSControlStateValueOn, time.doubleValue, c, style ? [style.selectedItem.representedObject UTF8String] : [me cfg].animation(l).style);
        }];
    };
    onAction(on, store); onAction(time, store); onAction(curve, store);
    if (style) onAction(style, store);
    [_refreshers addObject:^{
        Config& c = [me cfg];
        const bool all = c.getInt("animations:enabled");
        const auto a = c.animation(first);
        const bool spring = c.beziers().isSpring(a.curve);
        [curve removeAllItems];
        std::set<std::string> names;
        for (auto& [n, b] : c.beziers().all()) names.insert(n);
        for (auto& [n, s] : c.beziers().springs()) names.insert(n);
        for (auto& n : names) [curve addItemWithTitle:ns(n)];
        [curve selectItemWithTitle:ns(a.curve)];
        if (all) on.state = a.enabled ? NSControlStateValueOn : NSControlStateValueOff;
        if (!spring) time.doubleValue = a.durationMs / 100;
        ms.stringValue = [NSString stringWithFormat:@"%.0f ms", a.durationMs];
        on.enabled = all;
        curve.enabled = style.enabled = all && a.enabled;
        time.enabled = curve.enabled && !spring; // springs have their own duration
        if (style) {
            const std::string kind = splitArgs(a.style, ' ')[0];
            [style selectItemAtIndex:MAX([style indexOfItemWithRepresentedObject:ns(kind.ends_with("vert") ? "slidevert" : kind.find("fade") != std::string::npos ? "fade" : "slide")], 0)];
        }
    }];
    return @[on, time, ms, curve, style ?: NSGridCell.emptyContentView];
}
- (NSView*)animationsTab {
    NSView*  none = NSGridCell.emptyContentView;
    NSArray* rows = @[
        @[[self check:@"Animate windows" option:"animations:enabled"], none, none, none, none],
        @[none, [self label:@"Duration"], none, [self label:@"Curve"], [self label:@"Style"]],
        [self animationRow:@"Moving and resizing" leaves:{"windowsMove"} styles:NO],
        [self animationRow:@"Opening windows" leaves:{"windowsIn"} styles:NO],
        [self animationRow:@"Switching workspaces" leaves:{"workspaces", "workspacesIn", "workspacesOut"} styles:YES],
        @[[self hint:@"Slide needs a free side: with another display next to this one, workspaces glide up instead. Fading windows isn’t possible while System Integrity Protection is on."], none, none, none, none],
    ];
    NSView*     v = [self form:rows];
    NSGridView* g = (NSGridView*)v.subviews.firstObject;
    [g columnAtIndex:0].xPlacement = NSGridCellPlacementLeading;
    g.rowAlignment = NSGridRowAlignmentNone;
    for (NSInteger i = 0; i < g.numberOfRows; ++i) [g rowAtIndex:i].yPlacement = NSGridCellPlacementCenter;
    [g mergeCellsInHorizontalRange:NSMakeRange(0, 5) verticalRange:NSMakeRange(5, 1)];
    return v;
}

- (NSTableView*)table:(NSArray<NSArray*>*)columns {
    NSTableView* t = [NSTableView new];
    for (NSArray* c in columns) {
        NSTableColumn* col = [[NSTableColumn alloc] initWithIdentifier:c[0]];
        col.title = c[0];
        col.width = [c[1] doubleValue];
        [t addTableColumn:col];
    }
    t.rowHeight = 17;
    t.usesAlternatingRowBackgroundColors = YES;
    t.dataSource = self;
    t.delegate   = self;
    return t;
}
- (NSView*)tableTab:(NSTableView*)table buttons:(NSArray<NSView*>*)buttons hint:(NSString*)hint {
    NSScrollView* sc = [NSScrollView new];
    sc.documentView = table;
    sc.hasVerticalScroller = YES;
    sc.borderType = NSBezelBorder;
    NSStackView* bar = [NSStackView stackViewWithViews:buttons];
    NSTextField* h   = [self hint:hint];
    NSView* v = [NSView new];
    for (NSView* x in @[sc, bar, h]) { x.translatesAutoresizingMaskIntoConstraints = NO; [v addSubview:x]; }
    [NSLayoutConstraint activateConstraints:@[
        [sc.topAnchor constraintEqualToAnchor:v.topAnchor constant:12], [sc.leadingAnchor constraintEqualToAnchor:v.leadingAnchor constant:12],
        [sc.trailingAnchor constraintEqualToAnchor:v.trailingAnchor constant:-12], [bar.topAnchor constraintEqualToAnchor:sc.bottomAnchor constant:10],
        [bar.leadingAnchor constraintEqualToAnchor:sc.leadingAnchor], [h.topAnchor constraintEqualToAnchor:bar.bottomAnchor constant:8],
        [h.leadingAnchor constraintEqualToAnchor:sc.leadingAnchor], [h.trailingAnchor constraintLessThanOrEqualToAnchor:sc.trailingAnchor],
        [h.bottomAnchor constraintEqualToAnchor:v.bottomAnchor constant:-10]]];
    return v;
}
- (NSView*)bindsTab {
    __weak HMSettings* me = self;
    _binds      = [self table:@[@[@"Shortcut", @190], @[@"Action", @450]]];
    _bindChange = [self button:@"Change Shortcut…" action:^(id) { [me changeBind]; }];
    _bindRemove = [self button:@"Remove" action:^(id) { [me removeBind]; }];
    return [self tableTab:_binds buttons:@[[self button:@"Add…" action:^(id) { [me addBind]; }], _bindChange, _bindRemove]
                     hint:@"Super is the key chosen under General. Mouse shortcuts can be removed here, but only changed in the config file."];
}
- (NSView*)rulesTab {
    __weak HMSettings* me = self;
    _rules      = [self table:@[@[@"App", @240], @[@"When it opens a window", @400]]];
    _ruleRemove = [self button:@"Remove" action:^(id) { [me removeRule]; }];
    return [self tableTab:_rules buttons:@[[self button:@"Add App…" action:^(id) { [me addRule]; }], _ruleRemove]
                     hint:@"Applies to windows opened from now on. Rules written in the config file also apply, but aren’t listed."];
}

- (void)build {
    NSWindow* w = [[NSWindow alloc] initWithContentRect:NSMakeRect(0, 0, 720, 710) styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskClosable | NSWindowStyleMaskMiniaturizable backing:NSBackingStoreBuffered defer:YES];
    w.title              = @"Hyprcider Settings";
    NSColorPanel.sharedColorPanel.showsAlpha = YES;
    w.releasedWhenClosed = NO;
    w.delegate           = self;
    w.level              = NSFloatingWindowLevel; // stay above the tiles
    w.collectionBehavior = NSWindowCollectionBehaviorMoveToActiveSpace;
    NSTabView* tabs = [NSTabView new];
    for (NSArray* t in @[@[@"General", [self generalTab]], @[@"Displays", [self displaysTab]], @[@"Borders", [self bordersTab]], @[@"Stacking", [self stackingTab]], @[@"Animations", [self animationsTab]], @[@"Keybindings", [self bindsTab]], @[@"Apps", [self rulesTab]]]) {
        NSTabViewItem* i = [[NSTabViewItem alloc] initWithIdentifier:t[0]];
        i.label = t[0];
        i.view  = t[1];
        [tabs addTabViewItem:i];
    }
    __weak HMSettings* me = self;
    NSTextField* where = [self hint:@""];
    where.maximumNumberOfLines = 2;
    [_refreshers addObject:^{
        const std::string p = [me cfg].path();
        where.stringValue = [NSString stringWithFormat:@"Changes apply at once. They are kept in hyprcider-settings.conf, on top of %@, which is never edited.", ns(p).lastPathComponent];
    }];
    NSTextField* version = [self hint:@"Hyprcider " HM_VERSION];
    version.selectable   = YES;
    NSStackView* info    = [NSStackView stackViewWithViews:@[where, version]];
    info.orientation     = NSUserInterfaceLayoutOrientationVertical;
    info.alignment       = NSLayoutAttributeLeading;
    info.spacing         = 3;
    NSButton* undo = [self button:@"Undo All Changes…" action:^(id) { [me undoAll]; }];
    [_refreshers addObject:^{ undo.enabled = !Settings(Settings::pathFor([me cfg].path())).empty(); }];
    NSButton* coffee = [self button:@"Buy Me a Coffee" action:^(id) { openCoffee(); }];
    coffee.image         = [NSImage imageWithSystemSymbolName:@"cup.and.saucer" accessibilityDescription:nil];
    coffee.imagePosition = NSImageLeading;
    coffee.toolTip       = @HM_COFFEE_URL;
    NSStackView* right = [NSStackView stackViewWithViews:*HM_COFFEE_URL ? @[coffee, undo] : @[undo]];
    for (NSView* x in @[tabs, info, right]) { x.translatesAutoresizingMaskIntoConstraints = NO; [w.contentView addSubview:x]; }
    NSView* c = w.contentView;
    [NSLayoutConstraint activateConstraints:@[
        [tabs.topAnchor constraintEqualToAnchor:c.topAnchor constant:12], [tabs.leadingAnchor constraintEqualToAnchor:c.leadingAnchor constant:14],
        [tabs.trailingAnchor constraintEqualToAnchor:c.trailingAnchor constant:-14], [info.topAnchor constraintEqualToAnchor:tabs.bottomAnchor constant:10],
        [right.trailingAnchor constraintEqualToAnchor:c.trailingAnchor constant:-20], [info.bottomAnchor constraintEqualToAnchor:c.bottomAnchor constant:-12],
        [info.leadingAnchor constraintEqualToAnchor:c.leadingAnchor constant:20], [right.centerYAnchor constraintEqualToAnchor:info.centerYAnchor],
        [info.trailingAnchor constraintLessThanOrEqualToAnchor:right.leadingAnchor constant:-12]]];
    self.window = w;
    [w center];
}

- (void)show {
    if (!self.window) [self build];
    [self refresh];
    [NSApp activateIgnoringOtherApps:YES];
    [self.window makeKeyAndOrderFront:nil];
}
- (void)windowDidBecomeKey:(NSNotification*)n { [self refresh]; } // the config may have changed
- (void)windowWillClose:(NSNotification*)n { _backend->keyCapture = nullptr; }

// tables
- (NSInteger)numberOfRowsInTableView:(NSTableView*)t { return t == _binds ? (NSInteger)_shown.size() : (NSInteger)_shownRules.size(); }
- (NSString*)appName:(const std::string&)bundle {
    NSURL* u = [NSWorkspace.sharedWorkspace URLForApplicationWithBundleIdentifier:ns(bundle)];
    return u ? [NSFileManager.defaultManager displayNameAtPath:u.path] : ns(bundle);
}
- (NSView*)tableView:(NSTableView*)t viewForTableColumn:(NSTableColumn*)col row:(NSInteger)row {
    NSTextField* f = [t makeViewWithIdentifier:col.identifier owner:self];
    if (!f) { f = [NSTextField labelWithString:@""]; f.identifier = col.identifier; f.lineBreakMode = NSLineBreakByTruncatingTail; }
    if (t == _binds) {
        const Bind& b = _shown[(size_t)row];
        if ([col.identifier isEqual:@"Shortcut"]) f.stringValue = ns(shortcutText(b.mods, b.key));
        else f.stringValue = ns(!b.description.empty() ? b.description : b.luaRef >= 0 ? describeAction(b.shownDispatcher, b.shownArg) : describeAction(b.dispatcher, b.arg));
    } else {
        auto& [app, effect] = _shownRules[(size_t)row];
        f.stringValue = [col.identifier isEqual:@"App"] ? [self appName:app] : effect == "float on" ? @"Float it" : effect.starts_with("workspace ") ? [@"Put it on workspace " stringByAppendingString:ns(effect.substr(10))] : ns(effect);
    }
    f.toolTip = f.stringValue;
    return f;
}
- (void)tableViewSelectionDidChange:(NSNotification*)n { if (!_reloading) [self selectionChanged]; }
- (void)selectionChanged {
    const NSInteger r = _binds.selectedRow;
    const bool ok = r >= 0 && r < (NSInteger)_shown.size();
    _bindRemove.enabled = ok;
    _bindChange.enabled = ok && !_shown[(size_t)r].key.starts_with("mouse");
    _ruleRemove.enabled = _rules.selectedRow >= 0;
}

// dialogs
// records the next key pressed
- (NSButton*)recorder:(std::shared_ptr<std::pair<uint32_t, std::string>>)into changed:(void (^)(void))changed {
    MacBackend* be = _backend;
    NSButton*   b  = [self button:@"Click, then press keys" action:^(NSButton* x) {
        if (!be->tap) { x.title = @"Allow Accessibility first"; return; }
        x.title = @"Press the shortcut…";
        be->keyCapture = [x, into, changed](uint32_t mods, const std::string& key) {
            if (key == "escape" && !mods) x.title = into->second.empty() ? @"Click, then press keys" : ns(shortcutText(into->first, into->second));
            else { *into = {mods, key}; x.title = ns(shortcutText(mods, key)); }
            changed();
        };
    }];
    [b.widthAnchor constraintGreaterThanOrEqualToConstant:200].active = YES;
    return b;
}
- (NSAlert*)alert:(NSString*)title text:(NSString*)text ok:(NSString*)ok {
    NSAlert* a = [NSAlert new];
    a.messageText     = title;
    a.informativeText = text;
    [a addButtonWithTitle:ok];
    [a addButtonWithTitle:@"Cancel"];
    return a;
}
- (void)place:(NSView*)v in:(NSAlert*)a {
    [v layoutSubtreeIfNeeded];
    v.frame         = NSMakeRect(0, 0, 320, v.fittingSize.height);
    a.accessoryView = v;
}
// empty when its free
- (std::string)takenBy:(const std::pair<uint32_t, std::string>&)k {
    for (auto& b : _shown) if (b.mods == k.first && b.key == k.second) return b.luaRef >= 0 ? describeAction(b.shownDispatcher, b.shownArg) : describeAction(b.dispatcher, b.arg);
    return "";
}
- (void)describe:(const std::pair<uint32_t, std::string>&)k in:(NSTextField*)note {
    const std::string by = k.second.empty() ? std::string() : [self takenBy:k];
    note.stringValue = !by.empty() ? [NSString stringWithFormat:@"Replaces: %@", ns(by)] : !k.second.empty() && !(k.first & ~(uint32_t)MOD_SHIFT) && k.second.size() == 1 ? @"Without Super, Ctrl or Alt you can no longer type this key." : @" ";
}

- (void)changeBind {
    const NSInteger r = _binds.selectedRow;
    if (r < 0 || r >= (NSInteger)_shown.size()) return;
    const Bind b = _shown[(size_t)r];
    [self askShortcut:@"Change shortcut" text:[NSString stringWithFormat:@"New shortcut instead of %@:", ns(shortcutText(b.mods, b.key))] now:b
                store:^(Settings& s, uint32_t mods, const std::string& key) { s.moveBind(b.mods, b.key, mods, key); }];
}
// takes the keys from whatever had them
- (void)askShortcut:(NSString*)title text:(NSString*)text now:(const Bind&)current store:(void (^)(Settings&, uint32_t, const std::string&))store {
    const Bind b = current;
    auto keys = std::make_shared<std::pair<uint32_t, std::string>>(0, "");
    NSAlert*     a    = [self alert:title text:text ok:@"Change"];
    NSTextField* note = [self hint:@" "];
    __weak NSButton* ok = a.buttons[0];
    ok.enabled = NO;
    __weak HMSettings* me = self;
    NSButton*    rec  = [self recorder:keys changed:^{ [me describe:*keys in:note]; ok.enabled = !keys->second.empty(); }];
    NSStackView* v    = [NSStackView stackViewWithViews:@[rec, note]];
    v.orientation = NSUserInterfaceLayoutOrientationVertical;
    v.alignment   = NSLayoutAttributeLeading;
    [self place:v in:a];
    MacBackend* be = _backend;
    [a beginSheetModalForWindow:self.window completionHandler:^(NSModalResponse resp) {
        be->keyCapture = nullptr;
        if (resp != NSAlertFirstButtonReturn || (keys->first == b.mods && keys->second == b.key)) return;
        [me change:[&](Settings& s) {
            if (![me takenBy:*keys].empty()) s.removeBind(keys->first, keys->second);
            store(s, keys->first, keys->second);
        }];
    }];
}
- (void)removeBind {
    const NSInteger r = _binds.selectedRow;
    if (r < 0 || r >= (NSInteger)_shown.size()) return;
    const Bind b = _shown[(size_t)r];
    [self change:[&](Settings& s) { s.removeBind(b.mods, b.key); }];
}
- (NSURL*)chooseApp {
    NSOpenPanel* p = [NSOpenPanel openPanel];
    p.directoryURL        = [NSURL fileURLWithPath:@"/Applications"];
    p.allowedContentTypes = @[UTTypeApplicationBundle];
    p.prompt              = @"Choose";
    p.level               = NSModalPanelWindowLevel;
    return [p runModal] == NSModalResponseOK ? p.URL : nil;
}
- (void)addBind {
    auto keys = std::make_shared<std::pair<uint32_t, std::string>>(0, "");
    auto app  = std::make_shared<std::string>();
    NSAlert*       a    = [self alert:@"Add a shortcut" text:@"Choose what it does, then record the keys." ok:@"Add"];
    NSPopUpButton* what = [NSPopUpButton new];
    for (auto& c : ACTIONS) [what addItemWithTitle:@(c.title)];
    NSTextField* arg  = [NSTextField textFieldWithString:@""];
    NSTextField* note = [self hint:@" "];
    __weak HMSettings* me = self;
    __weak NSButton*   ok = a.buttons[0];
    [arg.widthAnchor constraintEqualToConstant:300].active = YES;
    void (^update)(void) = ^{
        const auto& c = ACTIONS[what.indexOfSelectedItem];
        const bool isApp = c.ask && std::string(c.ask) == "app";
        arg.hidden = !c.ask || isApp;
        arg.placeholderString = c.ask && !isApp ? @(c.ask) : @"";
        ok.enabled = !keys->second.empty() && (!c.ask || (isApp ? !app->empty() : arg.stringValue.length > 0));
        [me describe:*keys in:note];
    };
    NSButton* pick = [self button:@"Choose App…" action:^(NSButton* x) {
        if (NSURL* u = [me chooseApp]) { *app = [u.path UTF8String]; x.title = [NSFileManager.defaultManager displayNameAtPath:u.path]; }
        update();
    }];
    onAction(what, ^(id) {
        const auto& c = ACTIONS[what.indexOfSelectedItem];
        pick.hidden = !(c.ask && std::string(c.ask) == "app");
        arg.stringValue = @"";
        update();
    });
    id typed = [NSNotificationCenter.defaultCenter addObserverForName:NSControlTextDidChangeNotification object:arg queue:nil usingBlock:^(NSNotification*) { update(); }];
    NSButton*    rec = [self recorder:keys changed:update];
    NSStackView* v   = [NSStackView stackViewWithViews:@[what, pick, arg, rec, note]];
    v.orientation = NSUserInterfaceLayoutOrientationVertical;
    v.alignment   = NSLayoutAttributeLeading;
    v.detachesHiddenViews = NO;
    update();
    [self place:v in:a];
    MacBackend* be = _backend;
    [a beginSheetModalForWindow:self.window completionHandler:^(NSModalResponse resp) {
        be->keyCapture = nullptr;
        [NSNotificationCenter.defaultCenter removeObserver:typed];
        if (resp != NSAlertFirstButtonReturn) return;
        const auto& c = ACTIONS[what.indexOfSelectedItem];
        std::string value = !c.ask ? c.arg : std::string(c.ask) == "app" ? "" : trim([arg.stringValue UTF8String]);
        if (c.ask && std::string(c.ask) == "app") {
            std::string q;
            for (char ch : *app) { if (ch == '\'') q += "'\\''"; else q += ch; } // quote it for the shell
            value = "open -a '" + q + "'";
        }
        [me change:[&](Settings& s) {
            if (![me takenBy:*keys].empty()) s.removeBind(keys->first, keys->second);
            s.addBind(keys->first, keys->second, c.dispatcher, value);
        }];
    }];
}
- (void)addRule {
    NSURL* u = [self chooseApp];
    if (!u) return;
    NSString* bundle = [NSBundle bundleWithURL:u].bundleIdentifier;
    if (!bundle) return;
    NSAlert*       a    = [self alert:[NSFileManager.defaultManager displayNameAtPath:u.path] text:@"When it opens a window:" ok:@"Add"];
    NSPopUpButton* what = [NSPopUpButton new];
    [what addItemWithTitle:@"Float it"];
    for (int i = 1; i <= 10; ++i) [what addItemWithTitle:[NSString stringWithFormat:@"Put it on workspace %d", i]];
    [self place:what in:a];
    __weak HMSettings* me = self;
    [a beginSheetModalForWindow:self.window completionHandler:^(NSModalResponse resp) {
        if (resp != NSAlertFirstButtonReturn) return;
        const NSInteger i = what.indexOfSelectedItem;
        [me change:[&](Settings& s) { s.addAppRule([bundle UTF8String], i == 0 ? "float on" : std::format("workspace {}", i)); }];
    }];
}
- (void)removeRule {
    const NSInteger r = _rules.selectedRow;
    if (r >= 0) [self change:[&](Settings& s) { s.removeAppRule((size_t)r); }];
}
- (void)undoAll {
    NSAlert* a = [self alert:@"Undo all changes made here?" text:@"Every setting goes back to what your config file says. The config file itself isn’t touched." ok:@"Undo All Changes"];
    a.buttons[0].hasDestructiveAction = YES;
    __weak HMSettings* me = self;
    [a beginSheetModalForWindow:self.window completionHandler:^(NSModalResponse resp) {
        if (resp == NSAlertFirstButtonReturn) [me change:[](Settings& s) { s.clear(); }];
    }];
}
@end

// menu bar
namespace hm {

static HMSettings*   g_settings;
static NSStatusItem* g_item;

void openSettings() { [g_settings show]; }

static NSMenuItem* entry(NSString* title, void (^block)(id)) {
    NSMenuItem* i = [[NSMenuItem alloc] initWithTitle:title action:nil keyEquivalent:@""];
    onAction(i, block);
    return i;
}

void installMenuBarItem(WindowManager& wm, MacBackend& backend) {
    WindowManager* w = &wm;
    MacBackend*    b = &backend;
    g_settings = [[HMSettings alloc] initWithManager:w backend:b];
    b->ownWindowHasKeys = [] { return (g_settings.window.visible && g_settings.window.keyWindow && NSApp.active) || welcomeHasKeys(); };

    // text fields need these shortcuts
    NSMenu* main = [NSMenu new];
    NSMenu* edit = [[NSMenu alloc] initWithTitle:@"Edit"];
    [edit addItemWithTitle:@"Undo" action:@selector(undo:) keyEquivalent:@"z"];
    [edit addItemWithTitle:@"Cut" action:@selector(cut:) keyEquivalent:@"x"];
    [edit addItemWithTitle:@"Copy" action:@selector(copy:) keyEquivalent:@"c"];
    [edit addItemWithTitle:@"Paste" action:@selector(paste:) keyEquivalent:@"v"];
    [edit addItemWithTitle:@"Select All" action:@selector(selectAll:) keyEquivalent:@"a"];
    [edit addItemWithTitle:@"Close" action:@selector(performClose:) keyEquivalent:@"w"];
    [main addItemWithTitle:@"" action:nil keyEquivalent:@""]; // app menu
    [main itemAtIndex:0].submenu = [NSMenu new];
    [main addItemWithTitle:@"Edit" action:nil keyEquivalent:@""].submenu = edit;
    NSApp.mainMenu = main;

    g_item = [NSStatusBar.systemStatusBar statusItemWithLength:NSSquareStatusItemLength];
    NSImage* img = [NSImage imageWithSystemSymbolName:@"rectangle.split.2x1" accessibilityDescription:@"Hyprcider"];
    [img setTemplate:YES];
    g_item.button.image   = img;
    g_item.button.toolTip = @"Hyprcider";
    NSMenu* m = [NSMenu new];
    [m addItem:entry(@"Settings…", ^(id) { openSettings(); })];
    [m addItem:entry(@"Welcome Guide…", ^(id) { showGuide(*w, *b); })];
    [m addItem:NSMenuItem.separatorItem];
    [m addItem:entry(@"Open Config File", ^(id) {
        NSURL* cfg = [NSURL fileURLWithPath:ns(w->config().path())];
        // fall back to textedit
        if (![NSWorkspace.sharedWorkspace URLForApplicationToOpenURL:cfg] || ![NSWorkspace.sharedWorkspace openURL:cfg])
            [NSWorkspace.sharedWorkspace openURLs:@[cfg] withApplicationAtURL:[NSURL fileURLWithPath:@"/System/Applications/TextEdit.app"] configuration:[NSWorkspaceOpenConfiguration configuration] completionHandler:nil];
    })];
    [m addItem:entry(@"Reload Config", ^(id) { w->reloadConfig(); })];
    [m addItem:NSMenuItem.separatorItem];
    if (*HM_COFFEE_URL) { [m addItem:entry(@"Buy Me a Coffee", ^(id) { openCoffee(); })]; [m addItem:NSMenuItem.separatorItem]; }
    [m addItem:entry(@"Quit Hyprcider", ^(id) { b->quit(); })];
    g_item.menu = m;
}

} // namespace hm
