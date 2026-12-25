#include "SettingsUI.hpp"
#include "Links.hpp"
#include "LoginItem.hpp"
#include "MacBackend.hpp"
#include "Panels.hpp"
#include "System.hpp"
#include "UI.hpp"
#include "core/Quickzsh.hpp"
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
    {"Show all workspaces", "overview", "", nullptr},
    {"Search windows", "windowsearch", "", nullptr},
    {"Show all shortcuts", "cheatsheet", "", nullptr},
    {"Pause or resume tiling", "pausetiling", "", nullptr},
    {"Reload config", "reload", "", nullptr},
    {"Quit Hyprcider", "exit", "", nullptr},
};

static void openCoffee() { [NSWorkspace.sharedWorkspace openURL:[NSURL URLWithString:@HM_COFFEE_URL]]; }

// one line of the search results
struct SettingFound { NSString *name, *all, *tab; __weak NSView* view; NSInteger row = -1; };

@interface HMSettings : NSObject <NSWindowDelegate, NSTableViewDataSource, NSTableViewDelegate, NSSearchFieldDelegate>
- (instancetype)initWithManager:(WindowManager*)wm backend:(MacBackend*)backend;
- (void)show;
- (void)select:(NSString*)tab;
@property(strong) NSWindow* window;
@end

@implementation HMSettings {
    WindowManager* _wm;
    MacBackend*    _backend;
    NSMutableArray<void (^)(void)>* _refreshers;
    NSTableView *  _binds, *_rules, *_problems, *_results;
    NSButton *     _bindChange, *_bindRemove, *_ruleRemove, *_problemFix;
    NSTabView*     _tabs;
    NSScrollView*  _resultsBox;
    NSSearchField* _search;
    std::vector<Bind>         _shown;
    std::vector<AppRule>      _shownRules;
    std::vector<Problem>      _shownProblems;
    std::vector<SettingFound> _found;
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
    if (!changeSettings(*_wm, edit)) {
        NSAlert* a = [NSAlert new];
        a.messageText     = @"The change couldn’t be saved";
        a.informativeText = [NSString stringWithFormat:@"Hyprcider can’t write to %@.", ns(Settings::pathFor([self cfg].path()))];
        [a beginSheetModalForWindow:self.window completionHandler:nil];
        return;
    }
    [self refresh];
}

- (void)refresh {
    _reloading = YES;
    for (void (^r)(void) in _refreshers) r();
    _shown.clear();
    for (auto& b : [self cfg].binds()) if (b.submap.empty()) _shown.push_back(b);
    _shownRules = Settings(Settings::pathFor([self cfg].path())).appRules();
    _shownProblems = problems(*_wm, systemFacts());
    const size_t bad = (size_t)std::ranges::count_if(_shownProblems, [](auto& p) { return p.kind != Problem::Swipe; });
    for (auto& w : [self cfg].warnings()) _shownProblems.push_back({Problem::Config, w, [self cfg].path()});
    [_tabs tabViewItemAtIndex:[_tabs indexOfTabViewItemWithIdentifier:@"Problems"]].label = bad ? [NSString stringWithFormat:@"Problems (%zu)", bad] : @"Problems";
    [_problems reloadData];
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

// only what was set here
- (NSPopUpButton*)workspacePopup:(int)ws {
    NSPopUpButton* p = [NSPopUpButton new];
    p.accessibilityLabel = [NSString stringWithFormat:@"Layout of workspace %d", ws];
    __weak HMSettings* me = self;
    onAction(p, ^(NSPopUpButton* x) { [me change:[&](Settings& s) { s.setWorkspaceLayout(ws, [x.selectedItem.representedObject UTF8String]); }]; });
    [_refreshers addObject:^{
        HMSettings* s = me;
        const std::string own = Settings(Settings::pathFor([s cfg].path())).workspaceLayout(ws);
        [p removeAllItems];
        [p addItemWithTitle:own.empty() ? [NSString stringWithFormat:@"As usual (%@)", ns(s->_wm->layoutNameOf(ws)).capitalizedString] : @"As usual"];
        p.lastItem.representedObject = @"";
        [p.menu addItem:NSMenuItem.separatorItem];
        for (NSString* l in @[@"dwindle", @"master", @"scrolling", @"monocle"]) { [p.menu addItemWithTitle:l.capitalizedString action:nil keyEquivalent:@""]; p.lastItem.representedObject = l; }
        [p selectItemAtIndex:MAX([p indexOfItemWithRepresentedObject:ns(own)], 0)];
    }];
    return p;
}
- (BOOL)swipes:(int)fingers {
    return std::ranges::any_of([self cfg].gestures(), [&](auto& g) { return g.fingers == fingers && !g.mods && g.action == "workspace" && g.direction == "horizontal"; });
}
- (NSView*)workspacesTab {
    __weak HMSettings* me = self;
    NSView* none = NSGridCell.emptyContentView;
    NSPopUpButton* swipe = [NSPopUpButton new];
    swipe.accessibilityLabel = @"Swipe between workspaces";
    [swipe addItemsWithTitles:@[@"Off", @"With three fingers", @"With four fingers"]];
    NSTextField* taken = [self hint:@""];
    onAction(swipe, ^(NSPopUpButton* x) {
        const NSInteger pick = x.indexOfSelectedItem;
        [me change:[&](Settings& s) { for (int n : {3, 4}) s.setSwipe(n, pick == n - 2 ? "workspace" : ""); }];
        for (int n : {3, 4}) if (pick != n - 2 && [me swipes:n]) [me change:[&](Settings& s) { s.setSwipe(n, "unset"); }]; // the config file has one
    });
    [_refreshers addObject:^{
        const int n = [me swipes:3] ? 3 : [me swipes:4] ? 4 : 0;
        [swipe selectItemAtIndex:n ? n - 2 : 0];
        taken.stringValue = n && macosTakesSwipe(n, true) ? [NSString stringWithFormat:@"Doesn’t work yet: macOS uses that swipe itself. In System Settings, under Trackpad, More Gestures, set “Swipe between full-screen applications” to something other than %@ fingers.", n == 3 ? @"three" : @"four"] : @"Swipe left for the next workspace and right for the one before.";
    }];
    NSMutableArray* rows = [NSMutableArray arrayWithArray:@[
        @[[self label:@"Menu bar:"], [self check:@"Show the current workspace" option:"hyprcider:menu_bar_workspace"]],
        @[[self label:@"After a restart:"], [self check:@"Put windows back where they were" option:"hyprcider:remember_arrangement"]],
        @[[self label:@"Swipe sideways:"], swipe],
        @[none, taken],
    ]];
    for (int i = 1; i <= 5; ++i) {
        NSStackView* pair = [NSStackView stackViewWithViews:@[[self workspacePopup:i], [self label:[NSString stringWithFormat:@"%d:", i + 5]], [self workspacePopup:i + 5]]];
        for (NSUInteger k : {0, 2}) [pair.views[k].widthAnchor constraintEqualToConstant:165].active = YES;
        [pair.views[1].widthAnchor constraintEqualToConstant:24].active = YES;
        ((NSTextField*)pair.views[1]).alignment = NSTextAlignmentRight;
        [rows addObject:@[[self label:i == 1 ? @"Layout of workspace 1:" : [NSString stringWithFormat:@"%d:", i]], pair]];
    }
    [rows addObject:@[none, [self hint:@"As usual follows the layout chosen under General, or what the config file says for that workspace."]]];
    return [self form:rows];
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
        @[[self label:@"While dragging:"], [self check:@"Show where the window will land" option:"hyprcider:drop_preview"]],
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
    _rules      = [self table:@[@[@"App", @200], @[@"Title contains", @140], @[@"When it opens a window", @330]]];
    _ruleRemove = [self button:@"Remove" action:^(id) { [me removeRule]; }];
    return [self tableTab:_rules buttons:@[[self button:@"Add Rule…" action:^(id) { [me addRule]; }], _ruleRemove]
                     hint:@"Applies to windows opened from now on. Rules written in the config file also apply, but aren’t listed."];
}

- (void)useTheme {
    NSString* cli = nil;
    for (NSString* p in @[@"/Applications/QuickZsh.app/Contents/MacOS/quickzsh", @"~/Applications/QuickZsh.app/Contents/MacOS/quickzsh", @"~/.local/bin/quickzsh"])
        if (!cli && [NSFileManager.defaultManager isExecutableFileAtPath:p.stringByExpandingTildeInPath]) cli = p.stringByExpandingTildeInPath;
    __weak HMSettings* me = self;
    void (^failed)(void) = ^{ [me say:@"The theme couldn’t be switched" text:@"Open quickzsh and try again."]; };
    if (!cli) return failed();
    NSTask* t = [NSTask new];
    t.executableURL  = [NSURL fileURLWithPath:cli];
    t.arguments      = @[@"theme", @"imposter"];
    t.standardOutput = t.standardError = NSFileHandle.fileHandleWithNullDevice;
    t.terminationHandler = ^(NSTask* done) { if (done.terminationStatus) dispatch_async(dispatch_get_main_queue(), failed); };
    if (![t launchAndReturnError:nil]) failed();
}

- (NSView*)barsTab {
    __weak HMSettings* me = self;
    const std::string from = integrationsDir();
    auto quick = std::make_shared<Quickzsh>(Quickzsh::configDir(), from.empty() ? "" : from + "/quickzsh");
    NSTextField* status = [self label:@""];
    NSButton* connect = [self button:@"Connect" action:^(id) {
        const std::string wrong = quick->connected() && !quick->outdated() ? quick->disconnect() : quick->connected() ? quick->update() : quick->connect();
        if (!wrong.empty()) [me say:@"quickzsh wasn’t changed" text:ns(wrong)];
        [me refresh];
    }];
    NSButton* get   = [self button:@"Get quickzsh" action:^(id) { [NSWorkspace.sharedWorkspace openURL:[NSURL URLWithString:@"https://github.com/1knth/quickzsh"]]; }];
    NSButton* theme = [self button:@"Use the Imposter Theme" action:^(id) { [me useTheme]; }];
    NSButton* files = [self button:@"Show Its Files" action:^(id) { [NSWorkspace.sharedWorkspace activateFileViewerSelectingURLs:@[[NSURL fileURLWithPath:ns(quick->shellFile())]]]; }];
    [_refreshers addObject:^{
        const bool setUp = quick->setUp(), on = quick->connected(), old = quick->outdated();
        status.stringValue = !quick->available() ? @"Only works in the Hyprcider app" : !setUp ? @"Not installed, or not opened yet" : !on ? @"Not connected" : old ? @"Connected, but from another version" : @"Connected";
        connect.title   = !on ? @"Connect" : old ? @"Update" : @"Disconnect";
        connect.enabled = setUp && quick->available();
        get.hidden      = setUp;
        theme.enabled   = on;
        files.enabled   = setUp;
    }];
    NSView* none = NSGridCell.emptyContentView;
    return [self form:@[
        @[[self label:@"quickzsh:"], status],
        @[none, [NSStackView stackViewWithViews:@[connect, get]]],
        @[none, [self hint:@"quickzsh is a separate, free app that draws bars, docks and widgets. Once connected, its bars show your workspaces, and your windows stay clear of them."]],
        @[none, [self hint:@"Connecting adds files to quickzsh’s config folder and shows its Workspace dock theme. Disconnecting takes them out again and keeps the ones you changed."]],
        @[[self label:@"Theme:"], theme],
        @[none, [self hint:@"A dynamic island and bar on the menu bar of every display, with panels and desktop widgets. Based on Impasto by andreumassanet."]],
        @[[self label:@"Waybar:"], [self hint:@"With a config in ~/.config/waybar, quickzsh also lists a Waybar theme made from it. Custom scripts are left out."]],
        @[[self label:@"Your changes:"], files],
        @[none, [self hint:@"The themes are yours to change, in imposter.json, themes/imposter.tsx and themes/waybar.tsx. The hyprcider and imposter folders are replaced when Hyprcider updates."]],
    ]];
}

- (NSView*)problemsTab {
    __weak HMSettings* me = self;
    _problems   = [self table:@[@[@"Problem", @670]]];
    _problems.rowHeight = 36;
    _problemFix = [self button:@"Open Config File" action:^(id) {
        HMSettings* s = me;
        const NSInteger r = s->_problems.selectedRow;
        if (r >= 0 && r < (NSInteger)s->_shownProblems.size()) fixProblem(s->_shownProblems[(size_t)r]);
    }];
    NSButton* again = [self button:@"Check Again" action:^(id) { HMSettings* s = me; s->_wm->reloadConfig(); [s refresh]; }];
    NSButton* save  = [self button:@"Save Diagnostics" action:^(id) { saveDiagnostics(*((HMSettings*)me)->_wm); }];
    return [self tableTab:_problems buttons:@[_problemFix, again, save]
                     hint:@"Errors in the config and other things on this Mac that get in the way. Diagnostics are saved to one text file for a bug report. Window titles and commands are left out."];
}

- (void)build {
    NSWindow* w = [[NSWindow alloc] initWithContentRect:NSMakeRect(0, 0, 780, 740) styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskClosable | NSWindowStyleMaskMiniaturizable backing:NSBackingStoreBuffered defer:YES];
    w.title              = @"Hyprcider Settings";
    NSColorPanel.sharedColorPanel.showsAlpha = YES;
    w.releasedWhenClosed = NO;
    w.delegate           = self;
    w.level              = NSFloatingWindowLevel; // stay above the tiles
    w.collectionBehavior = NSWindowCollectionBehaviorMoveToActiveSpace;
    NSTabView* tabs = _tabs = [NSTabView new];
    for (NSArray* t in @[@[@"General", [self generalTab]], @[@"Displays", [self displaysTab]], @[@"Workspaces", [self workspacesTab]], @[@"Borders", [self bordersTab]], @[@"Stacking", [self stackingTab]], @[@"Animations", [self animationsTab]], @[@"Keybindings", [self bindsTab]], @[@"Apps", [self rulesTab]], @[@"Bars", [self barsTab]], @[@"Problems", [self problemsTab]]]) {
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
    _search = [NSSearchField new];
    _search.placeholderString = @"Search settings and shortcuts";
    _search.delegate          = self;
    _results = [self table:@[@[@"Setting", @500], @[@"Found under", @200]]];
    _results.target = self;
    _results.action = @selector(openFound);
    _resultsBox = [NSScrollView new];
    _resultsBox.documentView        = _results;
    _resultsBox.hasVerticalScroller = YES;
    _resultsBox.borderType          = NSBezelBorder;
    _resultsBox.hidden              = YES;
    NSPopUpButton* backup = [self backupMenu];
    for (NSView* x in @[tabs, info, right, _search, backup, _resultsBox]) { x.translatesAutoresizingMaskIntoConstraints = NO; [w.contentView addSubview:x]; }
    NSView* c = w.contentView;
    [NSLayoutConstraint activateConstraints:@[
        [_search.topAnchor constraintEqualToAnchor:c.topAnchor constant:12], [_search.trailingAnchor constraintEqualToAnchor:c.trailingAnchor constant:-20], [_search.widthAnchor constraintEqualToConstant:260],
        [backup.centerYAnchor constraintEqualToAnchor:_search.centerYAnchor], [backup.leadingAnchor constraintEqualToAnchor:c.leadingAnchor constant:20],
        [_resultsBox.topAnchor constraintEqualToAnchor:tabs.topAnchor], [_resultsBox.bottomAnchor constraintEqualToAnchor:tabs.bottomAnchor],
        [_resultsBox.leadingAnchor constraintEqualToAnchor:tabs.leadingAnchor constant:6], [_resultsBox.trailingAnchor constraintEqualToAnchor:tabs.trailingAnchor constant:-6],
        [tabs.topAnchor constraintEqualToAnchor:_search.bottomAnchor constant:10], [tabs.leadingAnchor constraintEqualToAnchor:c.leadingAnchor constant:14],
        [tabs.trailingAnchor constraintEqualToAnchor:c.trailingAnchor constant:-14], [info.topAnchor constraintEqualToAnchor:tabs.bottomAnchor constant:10],
        [right.trailingAnchor constraintEqualToAnchor:c.trailingAnchor constant:-20], [info.bottomAnchor constraintEqualToAnchor:c.bottomAnchor constant:-12],
        [info.leadingAnchor constraintEqualToAnchor:c.leadingAnchor constant:20], [right.centerYAnchor constraintEqualToAnchor:info.centerYAnchor],
        [info.trailingAnchor constraintLessThanOrEqualToAnchor:right.leadingAnchor constant:-12]]];
    self.window = w;
    [w center];
}

// searching
- (void)select:(NSString*)tab {
    [self endSearch];
    [_tabs selectTabViewItemWithIdentifier:tab];
}
- (void)endSearch {
    _search.stringValue = @"";
    _resultsBox.hidden  = YES;
    _tabs.hidden        = NO;
}
// every row of every tab
- (std::vector<SettingFound>)everything {
    std::vector<SettingFound> out;
    auto gather = [](auto& self, NSView* v, NSMutableArray<NSString*>* into) -> void {
        if ([v isKindOfClass:NSPopUpButton.class]) { for (NSString* t in ((NSPopUpButton*)v).itemTitles) [into addObject:t]; if (v.accessibilityLabel) [into addObject:v.accessibilityLabel]; }
        else if ([v isKindOfClass:NSButton.class]) [into addObject:((NSButton*)v).title];
        else if ([v isKindOfClass:NSTextField.class] && !((NSTextField*)v).editable) [into addObject:((NSTextField*)v).stringValue];
        else if (v.accessibilityLabel) [into addObject:v.accessibilityLabel];
        for (NSView* s in v.subviews) self(self, s, into);
    };
    for (NSTabViewItem* tab in _tabs.tabViewItems) {
        NSGridView* g = (NSGridView*)tab.view.subviews.firstObject;
        if (![g isKindOfClass:NSGridView.class]) continue;
        for (NSInteger r = 0; r < g.numberOfRows; ++r) {
            NSMutableArray<NSString*>* words = [NSMutableArray new];
            NSView* control = nil;
            NSString* name  = @"";
            for (NSInteger c = 0; c < [g rowAtIndex:r].numberOfCells; ++c) {
                NSView* v = [[g rowAtIndex:r] cellAtIndex:c].contentView;
                if (!v) continue;
                gather(gather, v, words);
                NSString* own = [v isKindOfClass:NSPopUpButton.class] ? @"" : [v isKindOfClass:NSButton.class] ? ((NSButton*)v).title : c == 0 && [v isKindOfClass:NSTextField.class] ? ((NSTextField*)v).stringValue : @"";
                if (own.length) name = name.length ? [NSString stringWithFormat:@"%@ %@", name, own] : own;
                if (!control && (c > 0 || [v isKindOfClass:NSButton.class])) control = v;
            }
            if (!name.length || !control) continue; // only a hint
            if ([name hasSuffix:@":"]) name = [name substringToIndex:name.length - 1];
            if ([tab.identifier isEqual:@"Workspaces"] && name.length <= 2) name = [NSString stringWithFormat:@"Layout of workspaces %@ and %ld", name, (long)name.integerValue + 5];
            out.push_back({name, [words componentsJoinedByString:@" "], tab.identifier, control});
        }
    }
    for (size_t i = 0; i < _shown.size(); ++i) {
        NSString* s = [NSString stringWithFormat:@"%@  %@", ns(shortcutText(_shown[i].mods, _shown[i].key)), ns(bindText(_shown[i]))];
        out.push_back({s, s, @"Keybindings", _binds, (NSInteger)i});
    }
    for (size_t i = 0; i < _shownRules.size(); ++i) {
        NSString* s = [NSString stringWithFormat:@"%@: %@", [self appName:_shownRules[i].app], ns(describeRule(_shownRules[i].effects))];
        out.push_back({s, s, @"Apps", _rules, (NSInteger)i});
    }
    return out;
}
- (void)controlTextDidChange:(NSNotification*)n {
    if (n.object != _search) return;
    NSArray<NSString*>* words = [_search.stringValue componentsSeparatedByCharactersInSet:NSCharacterSet.whitespaceCharacterSet];
    if (![_search.stringValue stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceCharacterSet].length) { [self endSearch]; return; }
    std::vector<SettingFound> named, rest;
    for (auto& f : [self everything]) {
        bool inName = true, any = true;
        for (NSString* w in words) {
            if (!w.length) continue;
            inName &= [f.name localizedStandardContainsString:w];
            any &= [f.all localizedStandardContainsString:w] || [f.name localizedStandardContainsString:w] || [f.tab localizedStandardContainsString:w];
        }
        if (inName) named.push_back(f); else if (any) rest.push_back(f);
    }
    _found = std::move(named);
    _found.insert(_found.end(), rest.begin(), rest.end());
    _tabs.hidden = YES;
    _resultsBox.hidden = NO;
    [_results reloadData];
    if (!_found.empty()) [_results selectRowIndexes:[NSIndexSet indexSetWithIndex:0] byExtendingSelection:NO];
}
- (BOOL)control:(NSControl*)c textView:(NSTextView*)t doCommandBySelector:(SEL)s {
    if (c != _search || _resultsBox.hidden) return NO;
    if (s == @selector(insertNewline:)) { [self openFound]; return YES; }
    const NSInteger by = s == @selector(moveDown:) ? 1 : s == @selector(moveUp:) ? -1 : 0;
    if (!by) return NO;
    const NSInteger r = std::clamp<NSInteger>(_results.selectedRow + by, 0, MAX((NSInteger)_found.size() - 1, 0));
    if (!_found.empty()) { [_results selectRowIndexes:[NSIndexSet indexSetWithIndex:(NSUInteger)r] byExtendingSelection:NO]; [_results scrollRowToVisible:r]; }
    return YES;
}
- (void)openFound {
    const NSInteger r = _results.clickedRow >= 0 ? _results.clickedRow : _results.selectedRow;
    if (r < 0 || r >= (NSInteger)_found.size()) return;
    const SettingFound f = _found[(size_t)r];
    NSView* v = f.view;
    [self select:f.tab];
    if (!v) return;
    if (f.row >= 0) {
        NSTableView* t = (NSTableView*)v;
        [t selectRowIndexes:[NSIndexSet indexSetWithIndex:(NSUInteger)f.row] byExtendingSelection:NO];
        [t scrollRowToVisible:f.row];
        [self.window makeFirstResponder:t];
        return;
    }
    [self.window.contentView layoutSubtreeIfNeeded];
    NSBox* mark = [[NSBox alloc] initWithFrame:NSInsetRect([v.superview convertRect:v.frame toView:self.window.contentView], -6, -4)];
    mark.boxType      = NSBoxCustom;
    mark.borderColor  = NSColor.controlAccentColor;
    mark.borderWidth  = 2;
    mark.cornerRadius = 6;
    mark.fillColor    = NSColor.clearColor;
    [self.window.contentView addSubview:mark];
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 1200 * NSEC_PER_MSEC), dispatch_get_main_queue(), ^{
        [NSAnimationContext runAnimationGroup:^(NSAnimationContext* c) { c.duration = 0.3; mark.animator.alphaValue = 0; } completionHandler:^{ [mark removeFromSuperview]; }];
    });
}
- (void)findSetting:(id)sender { [self.window makeFirstResponder:_search]; }

// backup and presets
- (NSPopUpButton*)backupMenu {
    __weak HMSettings* me = self;
    NSPopUpButton* p = [[NSPopUpButton alloc] initWithFrame:NSZeroRect pullsDown:YES];
    [p addItemWithTitle:@"Backup and Presets"];
    auto add = [&](NSString* title, void (^block)(id)) { [p.menu addItemWithTitle:title action:nil keyEquivalent:@""]; onAction(p.lastItem, block); };
    add(@"Export Settings…", ^(id) { [me exportAll]; });
    add(@"Import Settings…", ^(id) { [me importAll]; });
    [p.menu addItem:NSMenuItem.separatorItem];
    for (auto& preset : Settings::presets()) { const auto* one = &preset; add([@"Preset: " stringByAppendingString:@(preset.name)], ^(id) { [me change:[&](Settings& s) { s.apply(*one); }]; }); }
    [_refreshers addObject:^{ [p itemAtIndex:1].enabled = !Settings(Settings::pathFor([me cfg].path())).empty(); }];
    p.autoenablesItems = NO;
    return p;
}
- (void)say:(NSString*)title text:(NSString*)text {
    NSAlert* a = [NSAlert new];
    a.messageText     = title;
    a.informativeText = text;
    [a beginSheetModalForWindow:self.window completionHandler:nil];
}
- (void)exportAll {
    NSSavePanel* p = [NSSavePanel savePanel];
    p.nameFieldStringValue = @"Hyprcider Settings.conf";
    p.message = @"Saves what was changed in this window, including the commands of your shortcuts.";
    __weak HMSettings* me = self;
    [p beginSheetModalForWindow:self.window completionHandler:^(NSModalResponse r) {
        if (r != NSModalResponseOK) return;
        NSData* d = [NSData dataWithContentsOfFile:ns(Settings::pathFor([me cfg].path()))];
        if (![d writeToURL:p.URL atomically:YES]) dispatch_async(dispatch_get_main_queue(), ^{ [me say:@"The settings couldn’t be exported" text:@"Choose another folder and try again."]; });
    }];
}
- (void)importAll {
    NSOpenPanel* p = [NSOpenPanel openPanel];
    p.prompt = @"Import";
    __weak HMSettings* me = self;
    [p beginSheetModalForWindow:self.window completionHandler:^(NSModalResponse r) {
        if (r == NSModalResponseOK) dispatch_async(dispatch_get_main_queue(), ^{ [me importFrom:p.URL.path]; });
    }];
}
- (void)importFrom:(NSString*)path {
    const Import in = Settings::read(path.fileSystemRepresentation);
    if (in.lines.empty()) { [self say:@"There are no settings in that file" text:@"Choose a file that was exported from this window."]; return; }
    NSMutableString* info = [NSMutableString stringWithFormat:@"They replace what was changed in this window before. The old settings are kept in %@.bak.", ns(Settings::pathFor([self cfg].path())).lastPathComponent];
    if (!in.skipped.empty()) [info appendFormat:@"\n\nLeft out, because this window can’t make them: %zu %@.", in.skipped.size(), in.skipped.size() == 1 ? @"line" : @"lines"];
    if (!in.commands.empty()) {
        [info appendString:@"\n\nThe shortcuts in this file run these commands, so only go on if you trust them:"];
        for (size_t i = 0; i < in.commands.size() && i < 12; ++i) [info appendFormat:@"\n%@", ns(in.commands[i].substr(0, 200))];
        if (in.commands.size() > 12) [info appendFormat:@"\nand %zu more. Open the file in a text editor to see them all.", in.commands.size() - 12];
    }
    NSAlert* a = [self alert:[NSString stringWithFormat:@"Import %zu settings?", in.lines.size()] text:info ok:@"Import"];
    __weak HMSettings* me = self;
    [a beginSheetModalForWindow:self.window completionHandler:^(NSModalResponse resp) {
        if (resp != NSAlertFirstButtonReturn) return;
        NSString* now = ns(Settings::pathFor([me cfg].path()));
        NSString* bak = [now stringByAppendingString:@".bak"];
        if ([NSFileManager.defaultManager fileExistsAtPath:now] && ![[NSData dataWithContentsOfFile:now] writeToFile:bak atomically:YES]) {
            dispatch_async(dispatch_get_main_queue(), ^{ [me say:@"Nothing was imported" text:@"The old settings couldn’t be backed up first."]; });
            return;
        }
        [me change:[&](Settings& s) { s.replace(in.lines); }];
    }];
}

- (void)show {
    if (!self.window) [self build];
    [self refresh];
    [NSApp activateIgnoringOtherApps:YES];
    [self.window makeKeyAndOrderFront:nil];
}
- (void)windowDidBecomeKey:(NSNotification*)n { if (_resultsBox.hidden) [self refresh]; } // the config may have changed
- (BOOL)windowShouldClose:(NSWindow*)w {
    [w makeFirstResponder:nil]; // save a number still being typed
    return !w.attachedSheet;    // it couldnt be saved
}
- (void)windowWillClose:(NSNotification*)n {
    _backend->keyCapture = nullptr;
    _wm->reloadAndRetile();
}

// tables
- (NSInteger)numberOfRowsInTableView:(NSTableView*)t { return (NSInteger)(t == _binds ? _shown.size() : t == _rules ? _shownRules.size() : t == _problems ? _shownProblems.size() : _found.size()); }
- (NSString*)appName:(const std::string&)bundle {
    if (bundle.empty()) return @"Any app";
    NSURL* u = [NSWorkspace.sharedWorkspace URLForApplicationWithBundleIdentifier:ns(bundle)];
    return u ? [NSFileManager.defaultManager displayNameAtPath:u.path] : ns(bundle);
}
- (NSView*)tableView:(NSTableView*)t viewForTableColumn:(NSTableColumn*)col row:(NSInteger)row {
    NSTextField* f = [t makeViewWithIdentifier:col.identifier owner:self];
    if (!f) { f = [NSTextField labelWithString:@""]; f.identifier = col.identifier; f.lineBreakMode = NSLineBreakByTruncatingTail; }
    if (t == _binds) {
        const Bind& b = _shown[(size_t)row];
        if ([col.identifier isEqual:@"Shortcut"]) f.stringValue = ns(shortcutText(b.mods, b.key));
        else f.stringValue = ns(bindText(b));
    } else if (t == _rules) {
        const AppRule& r = _shownRules[(size_t)row];
        f.stringValue = [col.identifier isEqual:@"App"] ? [self appName:r.app] : [col.identifier isEqual:@"Title contains"] ? ns(r.title) : ns(describeRule(r.effects));
    } else if (t == _problems) {
        const Problem& p = _shownProblems[(size_t)row];
        f.maximumNumberOfLines = 2;
        f.lineBreakMode        = NSLineBreakByWordWrapping;
        f.cell.truncatesLastVisibleLine = YES;
        f.stringValue = ns(p.text);
    } else f.stringValue = [col.identifier isEqual:@"Setting"] ? _found[(size_t)row].name : _found[(size_t)row].tab;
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
    const NSInteger p = _problems.selectedRow;
    const bool one = p >= 0 && p < (NSInteger)_shownProblems.size();
    const auto kind = one ? _shownProblems[(size_t)p].kind : Problem::Config;
    _problemFix.enabled = one;
    _problemFix.title   = kind == Problem::Config ? @"Open Config File" : kind == Problem::Clash ? @"Open shell.tsx" : kind == Problem::OtherManager ? @"Quit It" : @"Open System Settings";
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
    struct Choice { NSString* title; std::string effect; };
    auto choices = std::make_shared<std::vector<Choice>>(std::vector<Choice>{{@"Float it", "float on"}, {@"Tile it", "tile on"}, {@"Leave it alone, never tile it", "unmanaged on"}, {@"Open it as a stack", "group set"}, {@"Never stack it", "group deny"}});
    for (int i = 1; i <= 10; ++i) choices->push_back({[NSString stringWithFormat:@"Put it on workspace %d", i], std::format("workspace {}", i)});
    NSAlert*       a     = [self alert:@"Add a rule" text:@"Choose an app, some words from the window’s title, or both." ok:@"Add"];
    NSPopUpButton* what  = [NSPopUpButton new];
    for (auto& c : *choices) [what addItemWithTitle:c.title];
    auto bundle = std::make_shared<std::string>();
    auto field = [](NSString* hint, double width) {
        NSTextField* f = [NSTextField textFieldWithString:@""];
        f.placeholderString  = hint;
        f.accessibilityLabel = hint;
        [f.widthAnchor constraintEqualToConstant:width].active = YES;
        return f;
    };
    NSTextField* title = field(@"Title contains (optional)", 300);
    NSTextField *w = field(@"Width", 70), *h = field(@"Height", 70), *x = field(@"Left", 70), *y = field(@"Top", 70);
    for (NSTextField* f in @[w, h, x, y]) { NSNumberFormatter* nf = [NSNumberFormatter new]; nf.minimum = @0; nf.maximum = @20000; nf.allowsFloats = NO; nf.usesGroupingSeparator = NO; f.formatter = nf; }
    NSStackView* size  = [NSStackView stackViewWithViews:@[[self label:@"Size"], w, [self label:@"×"], h]];
    NSStackView* place = [NSStackView stackViewWithViews:@[[self label:@"Position"], x, y]];
    NSButton*  center  = [NSButton checkboxWithTitle:@"In the centre" target:nil action:nil];
    NSTextField* note  = [self hint:@"Leave size and position empty to keep the app’s own."];
    __weak NSButton*   ok = a.buttons[0];
    __weak HMSettings* me = self;
    void (^update)(void) = ^{
        const bool floats = what.indexOfSelectedItem == 0;
        for (NSControl* c in @[w, h, x, y, center]) c.enabled = floats;
        if (center.state == NSControlStateValueOn) x.enabled = y.enabled = NO;
        const bool pairs = !floats || ((w.stringValue.length > 0) == (h.stringValue.length > 0) && (!x.enabled || (x.stringValue.length > 0) == (y.stringValue.length > 0)));
        ok.enabled = pairs && (!bundle->empty() || trim([title.stringValue UTF8String]).size() > 0);
    };
    NSButton* pick = [self button:@"Any App" action:^(NSButton* b) {
        NSURL* u = [me chooseApp];
        if (NSString* id = u ? [NSBundle bundleWithURL:u].bundleIdentifier : nil) { *bundle = id.UTF8String; b.title = [NSFileManager.defaultManager displayNameAtPath:u.path]; }
        update();
    }];
    pick.toolTip = @"Choose an app";
    onAction(what, ^(id) { update(); });
    onAction(center, ^(id) { update(); });
    id typed = [NSNotificationCenter.defaultCenter addObserverForName:NSControlTextDidChangeNotification object:nil queue:nil usingBlock:^(NSNotification*) { update(); }];
    NSStackView* v = [NSStackView stackViewWithViews:@[[NSStackView stackViewWithViews:@[[self label:@"App"], pick]], title, what, size, place, center, note]];
    v.orientation = NSUserInterfaceLayoutOrientationVertical;
    v.alignment   = NSLayoutAttributeLeading;
    update();
    [self place:v in:a];
    [a beginSheetModalForWindow:self.window completionHandler:^(NSModalResponse resp) {
        [NSNotificationCenter.defaultCenter removeObserver:typed];
        if (resp != NSAlertFirstButtonReturn) return;
        std::string effect = (*choices)[(size_t)what.indexOfSelectedItem].effect;
        if (what.indexOfSelectedItem == 0) {
            if (w.stringValue.length) effect += std::format(", size {} {}", w.intValue, h.intValue);
            if (center.state == NSControlStateValueOn) effect += ", center on";
            else if (x.stringValue.length) effect += std::format(", move {} {}", x.intValue, y.intValue);
        }
        [me change:[&](Settings& s) { s.addAppRule({*bundle, trim([title.stringValue UTF8String]), effect}); }];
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

namespace hm {

static HMSettings* g_settings;

void prepareSettings(WindowManager& wm, MacBackend& backend) { g_settings = [[HMSettings alloc] initWithManager:&wm backend:&backend]; }
void openSettings(const std::string& tab) { [g_settings show]; if (!tab.empty()) [g_settings select:ns(tab)]; }
bool settingsHaveKeys() { return NSApp.active && g_settings.window.visible && NSApp.keyWindow; } // dialogs too

} // namespace hm
