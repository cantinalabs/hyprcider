#include "AXMover.hpp"
#include "SkyLight.h"
#include "common/Curve.hpp"
#import <Foundation/Foundation.h>
#include <algorithm>
#include <mach/mach_time.h>
#include <unistd.h>

namespace hm {

static double msBetween(uint64_t a, uint64_t b) {
    static const mach_timebase_info_data_t tb = [] { mach_timebase_info_data_t t; mach_timebase_info(&t); return t; }();
    return (double)(b - a) * tb.numer / tb.denom / 1e6;
}
static void setPos(AXUIElementRef win, const Box& b) {
    CGPoint    p = CGPointMake(b.x, b.y);
    AXValueRef v = AXValueCreate((AXValueType)kAXValueCGPointType, &p);
    AXUIElementSetAttributeValue(win, kAXPositionAttribute, v);
    CFRelease(v);
}
static void setSize(AXUIElementRef win, const Box& b) {
    CGSize     s = CGSizeMake(b.w, b.h);
    AXValueRef v = AXValueCreate((AXValueType)kAXValueCGSizeType, &s);
    AXUIElementSetAttributeValue(win, kAXSizeAttribute, v);
    CFRelease(v);
}
static bool inside(const Box& b, const Box& area) {
    return area.empty() || (b.x >= area.x - 1 && b.y >= area.y - 1 && b.right() <= area.right() + 1 && b.bottom() <= area.bottom() + 1);
}
// macOS quietly ignores (or cuts short) a resize when the window hangs over the edge of the
// screen before or after it, and still answers "success". Moving first and resizing second
// does exactly that whenever a big window becomes a small tile near the right or bottom edge.
// So shrink where the window is, move, then grow: every step stays inside the old or new frame.
static void step(AXUIElementRef win, const Box& old, const Box& b) {
    const bool sameSize = old.w == b.w && old.h == b.h;
    if (!sameSize) {
        const Box small{old.x, old.y, std::min(old.w, b.w), std::min(old.h, b.h)};
        if (small.w != old.w || small.h != old.h) setSize(win, small);
        if (old.x != b.x || old.y != b.y) setPos(win, b);
        if (small.w != b.w || small.h != b.h) setSize(win, b);
    } else if (old.x != b.x || old.y != b.y) setPos(win, b);
}
// For when the window may be hanging off the screen now: resize it in the corner, then place it.
static void stepSafely(AXUIElementRef win, const Box& b, const Box& bounds) {
    if (!bounds.empty()) setPos(win, bounds);
    setSize(win, b);
    setPos(win, b);
}
// A move and a resize are two requests, and a screen refresh in between shows a window at its new
// place with its old size: that is flicker. While one of these lives the screen keeps showing the
// last complete picture. A hung app must not freeze the screen, so it never lasts long.
class HoldScreen {
  public:
    HoldScreen() {
        std::lock_guard lock(s_m);
        if (s_holders++) return;
        SLSDisableUpdate(SLSMainConnectionID());
        s_held = true;
        const uint64_t mine = ++s_serial;
        dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 40 * NSEC_PER_MSEC), dispatch_get_global_queue(QOS_CLASS_USER_INTERACTIVE, 0), ^{
            std::lock_guard l(s_m);
            if (s_serial == mine) release();
        });
    }
    ~HoldScreen() {
        std::lock_guard lock(s_m);
        if (--s_holders == 0) release();
    }
    HoldScreen(const HoldScreen&) = delete;
    static bool ifNone(const std::function<void()>& f) {
        std::lock_guard lock(s_m);
        if (!s_holders) f();
        return !s_holders;
    }

  private:
    static void release() { if (s_held) SLSReenableUpdate(SLSMainConnectionID()); s_held = false; }
    static inline std::mutex s_m;
    static inline int        s_holders = 0;
    static inline bool       s_held = false;
    static inline uint64_t   s_serial = 0;
};
bool AXMover::whileSteady(const std::function<void()>& f) {
    for (int i = 0; i < 10; ++i, usleep(300)) if (HoldScreen::ifNone(f)) return true;
    return false;
}
static bool sameSize(const Box& a, const Box& b, double tol = 1) { return std::abs(a.w - b.w) <= tol && std::abs(a.h - b.h) <= tol; }
static Box fitted(Box b, const Box& area) { // moved, never resized, to lie inside
    if (area.empty()) return b;
    b.x = std::max(area.x, std::min(b.x, area.right() - b.w));
    b.y = std::max(area.y, std::min(b.y, area.bottom() - b.h));
    return b;
}
static void stepFrom(AXUIElementRef win, const Box& old, const Box& b, const Box& bounds, bool last) {
    const bool sameSize = old.w == b.w && old.h == b.h;
    if (sameSize || !last || (inside(old, bounds) && inside(b, bounds))) step(win, old, b);
    else stepSafely(win, b, bounds);
}
// A spring overshoots its target. Don't let that push a tile over the screen edge.
static Box keepInside(Box b, const Box& from, const Box& to, const Box& area) {
    if (area.empty() || !inside(from, area) || !inside(to, area)) return b;
    if (sameSize(from, to)) return fitted(b, area);
    const double r = std::min(b.right(), area.right()), d = std::min(b.bottom(), area.bottom());
    b.x = std::max(b.x, area.x); b.y = std::max(b.y, area.y);
    b.w = r - b.x; b.h = d - b.y;
    return b;
}

// AXEnhancedUserInterface (set by some assistive apps) makes apps animate resizes themselves
// and lag behind; turn it off while we move their windows, as yabai does.
static bool enhancedOff(AXUIElementRef app) {
    CFTypeRef v = nullptr;
    if (!app || AXUIElementCopyAttributeValue(app, CFSTR("AXEnhancedUserInterface"), &v) != kAXErrorSuccess || !v) return false;
    const bool on = CFGetTypeID(v) == CFBooleanGetTypeID() && CFBooleanGetValue((CFBooleanRef)v);
    CFRelease(v);
    if (on) AXUIElementSetAttributeValue(app, CFSTR("AXEnhancedUserInterface"), kCFBooleanFalse);
    return on;
}
static void enhancedOn(AXUIElementRef app) { AXUIElementSetAttributeValue(app, CFSTR("AXEnhancedUserInterface"), kCFBooleanTrue); }

Box AXMover::read(AXUIElementRef win) {
    Box b;
    CFTypeRef p = nullptr, s = nullptr;
    if (AXUIElementCopyAttributeValue(win, kAXPositionAttribute, &p) == kAXErrorSuccess && p) {
        CGPoint pt{};
        AXValueGetValue((AXValueRef)p, (AXValueType)kAXValueCGPointType, &pt);
        b.x = pt.x; b.y = pt.y;
        CFRelease(p);
    }
    if (AXUIElementCopyAttributeValue(win, kAXSizeAttribute, &s) == kAXErrorSuccess && s) {
        CGSize sz{};
        AXValueGetValue((AXValueRef)s, (AXValueType)kAXValueCGSizeType, &sz);
        b.w = sz.width; b.h = sz.height;
        CFRelease(s);
    }
    return b;
}

void AXMover::place(AXUIElementRef win, AXUIElementRef app, const Box& b, const Box& bounds) {
    const bool enhanced = enhancedOff(app);
    HoldScreen hold;
    stepFrom(win, read(win), b, bounds, true);
    if (enhanced) enhancedOn(app);
}

std::shared_ptr<AXMover::Worker> AXMover::worker(pid_t pid) {
    auto& w = m_workers[pid];
    if (!w) {
        w        = std::make_shared<Worker>();
        w->queue = dispatch_queue_create("hyprmac.mover", dispatch_queue_attr_make_with_qos_class(DISPATCH_QUEUE_SERIAL, QOS_CLASS_USER_INTERACTIVE, 0));
        w->app   = AXUIElementCreateApplication(pid);
    }
    return w;
}

void AXMover::start(const Target& t, const AnimationSpec& spec) {
    std::lock_guard lock(m_mutex);
    auto  w  = worker(t.pid);
    auto& it = w->items[t.id];
    m_owner[t.id] = t.pid;
    if (!it.win) it.win = (AXUIElementRef)CFRetain(t.win);
    const bool animated = spec.enabled && spec.durationMs > 0;
    // Mid-flight, carry on from the current frame, as Hyprland does.
    const bool carryOn = it.active && (t.from.empty() || t.from.near(it.to, 2));
    it.ours       = it.gen && (t.from.empty() || t.from.near(it.to, 2) || carryOn);
    it.from       = carryOn ? it.now : t.from.empty() ? t.to : t.from;
    it.to         = t.to;
    it.now        = it.from;
    it.samples    = spec.samples;
    it.durationMs = animated ? spec.durationMs : 0;
    it.start      = mach_absolute_time();
    it.gen        = ++m_gen;
    it.park       = t.park;
    it.bounds     = t.bounds;
    it.report     = t.report;
    it.active     = true;
    it.plan       = animated && !t.park;
    it.once       = false;
    it.hasSent    = it.hasSent && carryOn;
    w->hz         = std::clamp(t.hz, 30.0, 240.0);
    if (w->running) return;
    w->running = true;
    dispatch_async(w->queue, ^{ run(w); });
}

void AXMover::run(std::shared_ptr<Worker> w) {
    const bool     enhanced = enhancedOff(w->app);
    const uint64_t began = mach_absolute_time();
    uint64_t       last = 0;
    uint64_t       due = began;
    int            frames = 0;
    double         worst = 0;
    bool           animated = false;
    while (true) {
        struct Step { WindowID id; uint64_t gen; AXUIElementRef win; Box box, old, bounds, asked, gave; bool final, known, report; std::optional<Box> park; };
        std::vector<Step> steps;
        struct Ask { WindowID id; uint64_t gen; Item item; };
        std::vector<Ask> asks;
        {
            std::lock_guard lock(m_mutex);
            for (auto& [id, it] : w->items)
                if (it.active && it.plan) { it.plan = false; CFRetain(it.win); asks.push_back({id, it.gen, it}); }
        }
        if (!asks.empty()) {
            std::vector<Plan> plans;
            {
                HoldScreen hold; // all of the app's windows change size in one picture
                for (auto& a : asks) plans.push_back(plan(a.id, a.item.win, a.item));
            }
            if (stepped) stepped();
            std::lock_guard lock(m_mutex);
            const uint64_t  now = mach_absolute_time();
            for (size_t i = 0; i < asks.size(); ++i) {
                CFRelease(asks[i].item.win);
                auto found = w->items.find(asks[i].id);
                if (found == w->items.end()) continue;
                Item& it = found->second;
                it.fast = plans[i].fast;
                it.okW = std::min(it.okW, plans[i].okW); it.okH = std::min(it.okH, plans[i].okH);
                it.sent = plans[i].at; it.hasSent = true;
                if (it.gen != asks[i].gen) { it.now = it.sent; it.from = it.durationMs > 0 ? it.now : it.from; continue; } // it has a new target already
                it.once = plans[i].once;
                it.from = plans[i].from;
                it.start = now; // the time spent asking isn't taken out of the animation
            }
        }
        const uint64_t    now = mach_absolute_time();
        double            hz  = 60;
        {
            std::lock_guard lock(m_mutex);
            hz = w->hz;
            for (auto& [id, it] : w->items) {
                if (!it.active) continue;
                const double t = it.durationMs > 0 ? std::min(1.0, msBetween(it.start, now) / it.durationMs) : 1.0;
                Step s{.id = id, .gen = it.gen, .win = (AXUIElementRef)CFRetain(it.win), .old = it.sent, .bounds = it.bounds, .asked = it.asked, .gave = it.gave, .final = t >= 1, .known = it.hasSent, .report = it.report, .park = it.park};
                s.box = (s.final ? it.to : keepInside(lerp(it.from, it.to, sampleCurve(it.samples, t)), it.from, it.to, it.bounds)).round();
                s.box.w = std::max(1.0, s.box.w);
                s.box.h = std::max(1.0, s.box.h);
                animated |= it.durationMs > 0;
                it.now = it.sent = s.box;
                it.hasSent = true;
                steps.push_back(s);
            }
            if (steps.empty()) {
                if (animated) { ++m_runs; m_lastFrames = frames; m_lastMs = msBetween(began, now); m_lastWorstMs = worst; }
                w->running = false; // under the lock: a start() after this dispatches a new run
                break;
            }
        }
        if (last) worst = std::max(worst, msBetween(last, now));
        last = now;
        ++frames;
        for (auto& s : steps) {
            if (s.park || s.known) continue;
            s.old = read(s.win);
            // Asked for this very size before and this is what the app makes of it: don't ask again.
            if (sameSize(s.asked, s.box, 0.5) && sameSize(s.gave, s.old, 0.5)) { s.old.w = s.box.w; s.old.h = s.box.h; }
        }
        const bool resizing = std::ranges::any_of(steps, [](auto& s) { return !s.park && !sameSize(s.old, s.box, 0.5); });
        {
            std::optional<HoldScreen> hold;
            if (resizing) hold.emplace();
            for (auto& s : steps) {
                // Parking and slides out keep the size.
                if (s.park) { setPos(s.win, s.final ? *s.park : s.box); continue; }
                stepFrom(s.win, s.old, s.box, s.bounds, s.final);
                if (!s.final || sameSize(s.old, s.box, 0.5)) continue;
                // An app that stays bigger than asked must not hang off the screen.
                const Box got = read(s.win);
                { std::lock_guard lock(m_mutex); if (auto it = w->items.find(s.id); it != w->items.end()) { it->second.asked = s.box; it->second.gave = got; } }
                if (inside(s.box, s.bounds) && !inside(got, s.bounds)) { const Box in = fitted(got, s.bounds); if (in.x != got.x || in.y != got.y) setPos(s.win, in); }
            }
        }
        if (stepped) stepped();
        // Too much work for every frame after all: give these windows their final size now and glide.
        w->heavy = resizing && msBetween(now, mach_absolute_time()) > 1500.0 / hz ? w->heavy + 1 : 0;
        if (w->heavy >= 2) {
            w->heavy = 0;
            std::lock_guard lock(m_mutex);
            for (auto& [id, it] : w->items) {
                it.fast = false;
                if (!it.active || it.once || it.park || it.durationMs <= 0 || sameSize(it.now, it.to)) continue;
                it.durationMs = std::max(120.0, it.durationMs - msBetween(it.start, mach_absolute_time()));
                it.from = it.now; it.ours = it.plan = true;
            }
        }
        std::vector<Step> done;
        {
            std::lock_guard lock(m_mutex);
            for (auto& s : steps) {
                auto it = w->items.find(s.id);
                if (!s.final || it == w->items.end() || it->second.gen != s.gen) continue; // retargeted meanwhile
                it->second.active = false;
                it->second.hasSent = false;
                if (s.report && !s.park) done.push_back(s);
            }
        }
        for (auto& s : done) check(w, s.id, s.gen, s.win, s.box, s.bounds, 0);
        for (auto& s : steps) CFRelease(s.win);
        // Against a fixed beat, so late wake-ups don't add up; a frame that is over is skipped.
        static const double ticksPerMs = 1.0 / msBetween(0, 1);
        due += (uint64_t)(ticksPerMs * 1000.0 / hz);
        if (const uint64_t t = mach_absolute_time(); due > t) mach_wait_until(due); else due = t;
    }
    if (enhanced) enhancedOn(w->app);
}

// Is `got`, bigger than asked, as small as the window goes? Terminals round to whole characters
// and would grow a little too: ask for clearly less and see whether anything gives.
static std::pair<bool, bool> atMinimum(AXUIElementRef win, const Box& at, const Box& asked, const Box& got, bool settled) {
    constexpr double LESS = 80;
    const bool w = got.w > asked.w + 2, h = got.h > asked.h + 2;
    if (!w && !h) return {false, false};
    setSize(win, Box{at.x, at.y, w ? std::max(1.0, asked.w - LESS) : asked.w, h ? std::max(1.0, asked.h - LESS) : asked.h});
    const Box less = AXMover::read(win);
    const bool minW = w && less.w > got.w - 1, minH = h && less.h > got.h - 1;
    if (!settled) { setSize(win, Box{at.x, at.y, asked.w, asked.h}); return {minW, minH}; }
    // It rounds: ask for as much less as it was over, so it ends up inside its tile.
    setSize(win, Box{at.x, at.y, w && !minW ? asked.w - (got.w - asked.w) : asked.w, h && !minH ? asked.h - (got.h - asked.h) : asked.h});
    return {minW, minH};
}

// How a window gets to its new size. Tries the final size where the window is now; if the app takes
// it exactly and quickly it can be resized every frame, so put it back and animate. Otherwise it keeps
// the new size and only glides. The caller holds the screen, so nothing of the trying is seen.
AXMover::Plan AXMover::plan(WindowID id, AXUIElementRef win, const Item& it) {
    Plan      p{.fast = it.fast, .from = it.from};
    const Box now  = read(win);
    const Box to   = it.to;
    p.at = now;
    if (now.empty()) return p;
    const bool glide = sameSize(it.from, to);                                                      // e.g. arriving with its workspace
    const bool real  = it.ours || (std::abs(now.x - it.from.x) <= 2 && std::abs(now.y - it.from.y) <= 2); // else `from` is made up (popin)
    if (sameSize(now, to)) {
        p.once = true;
        p.from = glide ? it.from : real ? now : to;
        return p;
    }
    if (it.fast && !glide && to.w >= it.okW - 1 && to.h >= it.okH - 1) { if (real) p.from = now; return p; }

    Box at = glide ? it.from : real ? now : to;
    const bool inPlace = it.fast && !glide && real; // only its minimum is in question: no need to move it for that
    at.w = inPlace ? std::min(now.w, to.w) : to.w;
    at.h = inPlace ? std::min(now.h, to.h) : to.h;
    if (!inPlace) at = fitted(at, it.bounds);
    const uint64_t t0 = mach_absolute_time();
    stepFrom(win, now, at, it.bounds, true);
    Box          got = read(win);
    const double ms  = msBetween(t0, mach_absolute_time());
    p.fast = sameSize(got, at) && ms < 4;
    if (sameSize(got, at)) { p.okW = at.w; p.okH = at.h; }
    if (p.fast && !glide) {
        stepFrom(win, at, now, it.bounds, true);
        if (real) p.from = now;
        return p;
    }
    p.once = true;
    if (inPlace && !sameSize(at, to, 0)) { // turned slow or refused: the rest of the size too, then
        const Box all = fitted(Box{now.x, now.y, to.w, to.h}, it.bounds);
        stepFrom(win, at, all, it.bounds, true);
        at  = all;
        got = read(win);
    }
    p.at   = at;
    p.from = glide ? it.from : real ? at : to;
    // Refused outright? Only if the app has answered at all: a late one shows its old size for a while.
    if (!sameSize(got, at) && !sameSize(got, now)) {
        const auto [w, h] = atMinimum(win, at, at, got, false);
        const double minW = w ? got.w : 0, minH = h ? got.h : 0;
        if (w || h) dispatch_async(dispatch_get_main_queue(), ^{ if (m_refused) m_refused(id, minW, minH); });
    }
    return p;
}

// Apps may resize a moment after we ask, so look a few times, without touching the window, before
// believing that the app wants another size.
void AXMover::check(std::shared_ptr<Worker> w, WindowID id, uint64_t gen, AXUIElementRef win, Box asked, Box bounds, int attempt) {
    static constexpr int WAIT_MS[] = {40, 100, 200};
    Box got = read(win);
    if (got.empty()) return; // closed
    const bool there = got.near(asked, 2);
    bool refused = false, late = false;
    if (!there) {
        std::lock_guard lock(m_mutex);
        if (auto it = w->items.find(id); it != w->items.end()) late = it->second.late;
    } else if (attempt > 0) {
        std::lock_guard lock(m_mutex);
        if (auto it = w->items.find(id); it != w->items.end()) it->second.late = true;
    }
    if (!there && attempt < 3) {
        CFRetain(win);
        dispatch_after(dispatch_time(DISPATCH_TIME_NOW, WAIT_MS[attempt] * NSEC_PER_MSEC), w->queue, ^{
            bool current;
            {
                std::lock_guard lock(m_mutex);
                auto it = w->items.find(id);
                current = it != w->items.end() && it->second.gen == gen;
            }
            if (current) check(w, id, gen, win, asked, bounds, attempt + 1);
            CFRelease(win);
        });
        return;
    }
    if (!there) {
        HoldScreen hold;
        // macOS ignores a resize of a window hanging over the edge: once more from a safe spot
        if (!inside(got, bounds) || std::abs(got.w - asked.w) > 80 || std::abs(got.h - asked.h) > 80) { stepSafely(win, asked, bounds); got = read(win); }
        else if (!sameSize(got, asked, 2)) { setSize(win, asked); got = read(win); }
        if (got.w > asked.w + 2 || got.h > asked.h + 2) {
            if (late) refused = got.w > asked.w + 80 || got.h > asked.h + 80;
            else { const auto [mw, mh] = atMinimum(win, got, asked, got, true); refused = mw || mh; got = read(win); }
        }
        if (inside(asked, bounds) && !inside(got, bounds)) { got = fitted(got, bounds); setPos(win, got); }
    }
    dispatch_async(dispatch_get_main_queue(), ^{
        bool current;
        {
            std::lock_guard lock(m_mutex);
            auto it = w->items.find(id);
            current = it != w->items.end() && it->second.gen == gen;
        }
        { std::lock_guard lock(m_mutex); if (auto it = w->items.find(id); it != w->items.end()) { it->second.asked = asked; it->second.gave = got; } }
        if (current && m_settled) m_settled(id, asked, got, refused);
    });
}

void AXMover::verify(WindowID id, pid_t pid, AXUIElementRef win, const Box& asked, const Box& bounds) {
    std::lock_guard lock(m_mutex);
    auto  w  = worker(pid);
    auto& it = w->items[id];
    m_owner[id] = pid;
    if (!it.win) it.win = (AXUIElementRef)CFRetain(win);
    const uint64_t gen = it.gen = ++m_gen;
    CFRetain(win);
    dispatch_async(w->queue, ^{ check(w, id, gen, win, asked, bounds, 0); CFRelease(win); });
}

bool AXMover::busy(WindowID id) {
    std::lock_guard lock(m_mutex);
    auto o = m_owner.find(id);
    if (o == m_owner.end()) return false;
    auto& items = m_workers[o->second]->items;
    auto  it    = items.find(id);
    return it != items.end() && it->second.active;
}

void AXMover::forget(WindowID id) {
    std::lock_guard lock(m_mutex);
    auto o = m_owner.find(id);
    if (o == m_owner.end()) return;
    auto w = m_workers[o->second];
    if (auto it = w->items.find(id); it != w->items.end()) {
        CFRelease(it->second.win); // a running step holds its own reference
        w->items.erase(it);
    }
    const pid_t pid = o->second;
    m_owner.erase(o);
    if (w->items.empty() && !w->running) { CFRelease(w->app); m_workers.erase(pid); }
}

void AXMover::finishAll(int timeoutMs) {
    {
        std::lock_guard lock(m_mutex);
        for (auto& [pid, w] : m_workers) for (auto& [id, it] : w->items) it.durationMs = 0;
    }
    for (int waited = 0; waited < timeoutMs; waited += 5) {
        bool any = false;
        {
            std::lock_guard lock(m_mutex);
            for (auto& [pid, w] : m_workers) any |= w->running;
        }
        if (!any) return;
        usleep(5000);
    }
}

std::string AXMover::statsJson() {
    std::lock_guard lock(m_mutex);
    return std::format("{{\"runs\": {}, \"lastFrames\": {}, \"lastMs\": {:.1f}, \"lastFps\": {:.1f}, \"lastWorstFrameMs\": {:.1f}}}", m_runs, m_lastFrames,
                       m_lastMs, m_lastMs > 0 ? m_lastFrames * 1000.0 / m_lastMs : 0.0, m_lastWorstMs);
}

} // namespace hm
