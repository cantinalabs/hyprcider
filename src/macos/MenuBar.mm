// menu bar icon with the workspace number
#include "Links.hpp"
#include "MacBackend.hpp"
#include "Panels.hpp"
#include "SettingsUI.hpp"
#include "System.hpp"
#include "UI.hpp"
#include "Welcome.hpp"
#include "core/WindowManager.hpp"
#include <algorithm>
#include <fstream>

using namespace hm;

static WindowManager* g_wm;
static MacBackend*    g_be;
static NSStatusItem*  g_item;

static NSMenuItem* entry(NSString* title, void (^block)(id)) {
    NSMenuItem* i = [[NSMenuItem alloc] initWithTitle:title action:nil keyEquivalent:@""];
    onAction(i, block);
    return i;
}
static NSString* shortName(int ws) {
    const std::string n = g_wm->workspaceName(ws);
    return n == "special" || n == "special:special" ? @"Scratchpad" : ns(n.starts_with("special:") ? n.substr(8) : n);
}
static void save(const std::function<void(Settings&)>& edit) {
    if (!changeSettings(*g_wm, edit)) g_be->notify("The change couldn't be saved.", 4000);
}

static void refresh() {
    const Monitor* m = g_wm->focusedMonitor();
    const bool number = m && g_wm->config().getInt("hyprcider:menu_bar_workspace");
    NSString* now  = number ? shortName(m->activeSpecial ? m->activeSpecial : m->activeWorkspace) : @"";
    NSString* icon = g_wm->paused() ? @"pause.rectangle" : @"rectangle.split.2x1";
    static NSString* had;
    NSString* all = [NSString stringWithFormat:@"%@ %@", icon, now];
    if ([all isEqual:had]) return;
    had = all;
    NSImage* img = [NSImage imageWithSystemSymbolName:icon accessibilityDescription:g_wm->paused() ? @"Hyprcider, paused" : @"Hyprcider"];
    [img setTemplate:YES];
    g_item.button.image         = img;
    g_item.button.title         = now;
    g_item.button.imagePosition = now.length ? NSImageLeading : NSImageOnly;
    g_item.button.toolTip       = number ? [@"Hyprcider, workspace " stringByAppendingString:now] : @"Hyprcider";
}

// rules for the app in front
static NSMenuItem* appMenu() {
    NSRunningApplication* app = NSWorkspace.sharedWorkspace.frontmostApplication;
    if (!app.bundleIdentifier || app.processIdentifier == getpid()) return nil;
    const std::string id = app.bundleIdentifier.UTF8String;
    const Monitor*    m  = g_wm->focusedMonitor();
    const int         ws = m ? m->activeWorkspace : 0;
    const auto rules = Settings(Settings::pathFor(g_wm->config().path())).appRules();
    NSMenu* sub = [NSMenu new];
    auto add = [&](NSString* title, const std::string& effect, std::function<void(bool)> then) {
        const AppRule r{id, "", effect};
        const bool    on = std::ranges::find(rules, r) != rules.end();
        NSMenuItem*   i  = entry(title, ^(NSMenuItem*) {
            save([&](Settings& s) {
                for (auto& o : s.appRules()) // these cant be true together
                    if (o.app == r.app && o.title.empty() && (o == r || (o.effects.starts_with("workspace ") == r.effects.starts_with("workspace ") && (o.effects == "float on" || o.effects == "unmanaged on" || o.effects.starts_with("workspace "))))) s.removeAppRule(o);
                if (!on) s.addAppRule(r);
            });
            then(!on);
            g_wm->flushPending();
        });
        i.state = on ? NSControlStateValueOn : NSControlStateValueOff;
        [sub addItem:i];
    };
    add(@"Always Float", "float on", [id](bool on) {
        g_be->pickUp(); // it may have been left alone before
        std::vector<WindowID> all;
        for (auto& [wid, w] : g_wm->windows()) if (w.bundleID == id) all.push_back(wid);
        for (WindowID w : all) g_wm->dispatch(on ? "setfloating" : "settiled", std::format("address:0x{:x}", w));
    });
    add(@"Never Tile (Leave It Alone)", "unmanaged on", [id](bool on) { if (on) g_wm->leaveAlone(id); else g_be->pickUp(); });
    if (ws > 0) add([NSString stringWithFormat:@"Always Open on Workspace %d", ws], std::format("workspace {}", ws), [](bool) {});
    NSMenuItem* i = [[NSMenuItem alloc] initWithTitle:[NSString stringWithFormat:@"For %@", app.localizedName ?: app.bundleIdentifier] action:nil keyEquivalent:@""];
    i.submenu = sub;
    return i;
}

static NSArray<NSMenuItem*>* workspaceItems() {
    NSMutableArray* out = [NSMutableArray new];
    auto all = g_wm->workspaces();
    std::ranges::stable_sort(all, [](auto& a, auto& b) { return std::pair(a.special(), a.id < 0 ? INT_MAX : a.id) < std::pair(b.special(), b.id < 0 ? INT_MAX : b.id); });
    std::set<int> shown;
    for (auto& m : g_wm->monitors()) { shown.insert(m.activeWorkspace); if (m.activeSpecial) shown.insert(m.activeSpecial); }
    for (auto& w : all) {
        std::vector<std::string> apps;
        for (auto& [id, x] : g_wm->windows()) if (x.workspace == w.id && std::ranges::find(apps, x.appName) == apps.end()) apps.push_back(x.appName);
        std::string list;
        for (size_t i = 0; i < apps.size() && i < 4; ++i) list += (i ? ", " : "") + apps[i];
        if (apps.size() > 4) list += std::format(" and {} more", apps.size() - 4);
        const int  id = w.id;
        const bool special = w.special(), open = shown.contains(id);
        NSString*  name = special ? shortName(id) : [@"Workspace " stringByAppendingString:shortName(id)];
        NSMenuItem* i = entry(list.empty() ? name : [NSString stringWithFormat:@"%@: %@", name, ns(list)], ^(NSMenuItem*) {
            const std::string n = g_wm->workspaceName(id);
            if (special) g_wm->dispatch("togglespecialworkspace", n.size() > 8 ? n.substr(8) : "");
            else g_wm->dispatch("workspace", id > 0 ? std::to_string(id) : "name:" + n);
            g_wm->flushPending();
        });
        i.state = open ? NSControlStateValueOn : NSControlStateValueOff;
        [out addObject:i];
    }
    return out;
}

@interface HMMenu : NSObject <NSMenuDelegate>
@end
@implementation HMMenu
- (void)menuNeedsUpdate:(NSMenu*)m {
    [m removeAllItems];
    for (NSMenuItem* i in workspaceItems()) [m addItem:i];
    [m addItem:NSMenuItem.separatorItem];
    [m addItem:entry(@"Show All Workspaces", ^(id) { g_be->showPanel("overview"); })];
    [m addItem:entry(@"Search Windows…", ^(id) { g_be->showPanel("windowsearch"); })];
    [m addItem:entry(@"Show Shortcuts", ^(id) { g_be->showPanel("cheatsheet"); })];
    [m addItem:NSMenuItem.separatorItem];
    [m addItem:entry(g_wm->paused() ? @"Resume Tiling" : @"Pause Tiling", ^(id) { g_wm->pause(!g_wm->paused()); })];
    if (NSMenuItem* i = appMenu()) [m addItem:i];
    [m addItem:NSMenuItem.separatorItem];
    const auto all = problems(*g_wm, systemFacts());
    // the stock config has a swipe so that alone isnt worth a warning
    if (const auto n = std::ranges::count_if(all, [](auto& p) { return p.kind != Problem::Swipe; })) {
        NSMenuItem* i = entry(n == 1 ? @"1 Problem…" : [NSString stringWithFormat:@"%ld Problems…", n], ^(id) { openSettings("Problems"); });
        i.image = [NSImage imageWithSystemSymbolName:@"exclamationmark.triangle" accessibilityDescription:nil];
        [m addItem:i];
    }
    [m addItem:entry(@"Settings…", ^(id) { openSettings(); })];
    [m addItem:entry(@"Welcome Guide…", ^(id) { showGuide(*g_wm, *g_be); })];
    [m addItem:entry(@"Open Config File", ^(id) { openFile(g_wm->config().path()); })];
    [m addItem:entry(@"Reload Config", ^(id) { g_wm->reloadConfig(); })];
    [m addItem:entry(@"Save Diagnostics", ^(id) { saveDiagnostics(*g_wm); })];
    [m addItem:NSMenuItem.separatorItem];
    if (*HM_COFFEE_URL) { [m addItem:entry(@"Buy Me a Coffee", ^(id) { [NSWorkspace.sharedWorkspace openURL:[NSURL URLWithString:@HM_COFFEE_URL]]; })]; [m addItem:NSMenuItem.separatorItem]; }
    [m addItem:entry(@"Quit Hyprcider", ^(id) { g_be->quit(); })];
}
@end

// says something once when another program starts to interfere
static void checkConflicts() {
    if (g_be->sessionPath.empty()) return; // just trying things out
    const std::string file = supportDir() + "/notices";
    std::string known, line, now;
    { std::ifstream f(file); while (std::getline(f, line)) known += line + "\n"; }
    std::vector<Problem> fresh;
    for (auto& p : problems(*g_wm, systemFacts())) {
        if (p.kind == Problem::Config || p.kind == Problem::Swipe) continue; // errors have their own bar
        now += p.text + "\n";
        if (known.find(p.text + "\n") == std::string::npos) fresh.push_back(p);
    }
    if (now != known) std::ofstream(file) << now;
    if (!fresh.empty()) g_be->notify(fresh[0].text + (fresh.size() > 1 ? " There are more problems in the menu bar." : ""), 9000);
}

namespace hm {

void menuBarChanged() {
    static bool queued;
    if (!g_item || queued) return;
    queued = true;
    dispatch_async(dispatch_get_main_queue(), ^{
        queued = false;
        refresh();
        panelsChanged();
    });
}

void installMenuBarItem(WindowManager& wm, MacBackend& backend) {
    g_wm = &wm;
    g_be = &backend;
    installPanels(wm, backend);
    prepareSettings(wm, backend);
    backend.ownWindowHasKeys = [] { return panelHasKeys() || settingsHaveKeys() || welcomeHasKeys(); };

    // text fields need these shortcuts
    NSMenu* main = [NSMenu new];
    NSMenu* edit = [[NSMenu alloc] initWithTitle:@"Edit"];
    [edit addItemWithTitle:@"Undo" action:@selector(undo:) keyEquivalent:@"z"];
    [edit addItemWithTitle:@"Cut" action:@selector(cut:) keyEquivalent:@"x"];
    [edit addItemWithTitle:@"Copy" action:@selector(copy:) keyEquivalent:@"c"];
    [edit addItemWithTitle:@"Paste" action:@selector(paste:) keyEquivalent:@"v"];
    [edit addItemWithTitle:@"Select All" action:@selector(selectAll:) keyEquivalent:@"a"];
    [edit addItemWithTitle:@"Find" action:@selector(findSetting:) keyEquivalent:@"f"];
    [edit addItemWithTitle:@"Close" action:@selector(performClose:) keyEquivalent:@"w"];
    [main addItemWithTitle:@"" action:nil keyEquivalent:@""]; // app menu
    [main itemAtIndex:0].submenu = [NSMenu new];
    [main addItemWithTitle:@"Edit" action:nil keyEquivalent:@""].submenu = edit;
    NSApp.mainMenu = main;

    static HMMenu* filler = [HMMenu new];
    g_item = [NSStatusBar.systemStatusBar statusItemWithLength:NSVariableStatusItemLength];
    g_item.menu = [NSMenu new];
    g_item.menu.delegate = filler;
    refresh();
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 4 * NSEC_PER_SEC), dispatch_get_main_queue(), ^{ checkConflicts(); });
    [NSTimer scheduledTimerWithTimeInterval:300 repeats:YES block:^(NSTimer*) { checkConflicts(); }];
}

} // namespace hm
