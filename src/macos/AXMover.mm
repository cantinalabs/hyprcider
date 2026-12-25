#include "AXMover.hpp"
#include "SkyLight.h"
#import <Foundation/Foundation.h>
#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <mach/mach_time.h>
#include <set>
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
// macos ignores resizes when a window hangs off the screen
// so shrink then move then grow unless there is room to do it in two
static void step(AXUIElementRef win, const Box& old, const Box& b, const Box& bounds) {
    const bool sameSize = old.w == b.w && old.h == b.h;
    if (!sameSize && !bounds.empty() && inside({b.x, b.y, old.w, old.h}, bounds) && inside(b, bounds)) {
        if (old.x != b.x || old.y != b.y) setPos(win, b);
        setSize(win, b);
    } else if (!sameSize && !bounds.empty() && inside(old, bounds) && inside({old.x, old.y, b.w, b.h}, bounds)) {
        setSize(win, b);
        if (old.x != b.x || old.y != b.y) setPos(win, b);
    } else if (!sameSize) {
        const Box small{old.x, old.y, std::min(old.w, b.w), std::min(old.h, b.h)};
        if (small.w != old.w || small.h != old.h) setSize(win, small);
        if (old.x != b.x || old.y != b.y) setPos(win, b);
        if (small.w != b.w || small.h != b.h) setSize(win, b);
    } else if (old.x != b.x || old.y != b.y) setPos(win, b);
}
// may be off screen so resize it in the corner first
static void stepSafely(AXUIElementRef win, const Box& b, const Box& bounds) {
    if (!bounds.empty()) setPos(win, bounds);
    setSize(win, b);
    setPos(win, b);
}
// hold the screen so the move and resize show together
// never for long in case the app hangs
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
// moves the windows of all apps one frame at a time
// apps show a move some ms after they answer and not all at once
// so the screen waits between the first and the last one
class Frames {
  public:
    // when a move that starts now should start so it continues the last frame
    static uint64_t start() { std::lock_guard l(s_m); return std::max(mach_absolute_time(), s_time); }
    static void join(const void* who) {
        std::lock_guard l(s_m);
        if (s_all.insert(who).second) s_from = std::max(s_from, mach_absolute_time() + ticks(1)); // let the others join
    }
    static void quit(const void* who) {
        std::lock_guard l(s_m);
        s_all.erase(who); s_wait.erase(who);
        if (s_open && s_wait.empty()) close();
    }
    // returns the frame and the time it is for
    static std::pair<uint64_t, uint64_t> enter(const void* who, double hz) {
        std::unique_lock l(s_m);
        while (!s_open && mach_absolute_time() < s_from) {
            const uint64_t t = s_from;
            l.unlock(); mach_wait_until(t); l.lock();
        }
        if (!s_open) {
            s_open   = true;
            s_opened = mach_absolute_time();
            s_from   = s_opened + ticks(1000 / hz);
            s_time   = s_opened + ticks(SHOWN_MS);
            s_wait   = s_all;
            ++s_round;
        }
        s_all.insert(who); s_wait.insert(who);
        return {s_round, s_time};
    }
    static void landed(uint64_t round) {
        std::lock_guard l(s_m);
        if (s_open && round == s_round && !s_hold) s_hold.emplace();
    }
    static void leave(const void* who, uint64_t round, double longestMs) {
        std::unique_lock l(s_m);
        if (round != s_round || !s_open) return; // the others went on without it
        s_wait.erase(who);
        if (s_wait.empty()) return close();
        const double left = longestMs - msBetween(s_opened, mach_absolute_time());
        if (!s_cv.wait_for(l, std::chrono::duration<double, std::milli>(std::max(0.0, left)), [&] { return round != s_round || !s_open; })) close();
    }

  private:
    static constexpr double SHOWN_MS = 16;
    static uint64_t ticks(double ms) { return (uint64_t)(ms / msBetween(0, 1)); }
    static void close() {
        s_open = false;
        s_hold.reset();
        s_cv.notify_all();
    }
    static inline std::mutex                s_m;
    static inline std::condition_variable   s_cv;
    static inline std::set<const void*>     s_all, s_wait;
    static inline std::optional<HoldScreen> s_hold;
    static inline bool                      s_open = false;
    static inline uint64_t                  s_round = 0, s_time = 0, s_opened = 0, s_from = 0;
};
bool AXMover::whileSteady(const std::function<void()>& f) {
    for (int i = 0; i < 10; ++i, usleep(300)) if (HoldScreen::ifNone(f)) return true;
    return false;
}
static bool sameSize(const Box& a, const Box& b, double tol = 1) { return std::abs(a.w - b.w) <= tol && std::abs(a.h - b.h) <= tol; }
static Box fitted(Box b, const Box& area) { // only moved never resized
    if (area.empty()) return b;
    b.x = std::max(area.x, std::min(b.x, area.right() - b.w));
    b.y = std::max(area.y, std::min(b.y, area.bottom() - b.h));
    return b;
}
static void stepFrom(AXUIElementRef win, const Box& old, const Box& b, const Box& bounds, bool last) {
    const bool sameSize = old.w == b.w && old.h == b.h;
    if (sameSize || !last || (inside(old, bounds) && inside(b, bounds))) step(win, old, b, bounds);
    else stepSafely(win, b, bounds);
}
// dont let the spring push it off screen
static Box keepInside(Box b, const Box& from, const Box& to, const Box& area) {
    if (area.empty() || !inside(from, area) || !inside(to, area)) return b;
    if (sameSize(from, to)) return fitted(b, area);
    const double r = std::min(b.right(), area.right()), d = std::min(b.bottom(), area.bottom());
    b.x = std::max(b.x, area.x); b.y = std::max(b.y, area.y);
    b.w = r - b.x; b.h = d - b.y;
    return b;
}

// pixels per frame where a gap between columns starts to show
// holding the screen for less than this or right from the start loses frames
static constexpr double SLOW = 6;

// this makes apps animate resizes so turn it off like yabai does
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

// what the screen shows without waiting for the app
static Box shown(WindowID id) {
    CGRect r{};
    if (SLSGetWindowBounds(SLSMainConnectionID(), (uint32_t)id, &r) != kCGErrorSuccess) return {};
    return {r.origin.x, r.origin.y, r.size.width, r.size.height};
}

std::shared_ptr<AXMover::Worker> AXMover::worker(pid_t pid) {
    auto& w = m_workers[pid];
    if (!w) {
        w        = std::make_shared<Worker>();
        w->queue = dispatch_queue_create("hyprcider.mover", dispatch_queue_attr_make_with_qos_class(DISPATCH_QUEUE_SERIAL, QOS_CLASS_USER_INTERACTIVE, 0));
        w->app   = AXUIElementCreateApplication(pid);
    }
    return w;
}

void AXMover::start(const std::vector<Target>& all, const AnimationSpec& spec) {
    std::lock_guard lock(m_mutex);
    const uint64_t at = Frames::start();
    for (auto& t : all) if (t.strip) Frames::join(worker(t.pid).get());
    for (auto& t : all) startOne(t, spec, at);
}

Box AXMover::Item::along(double ms) const {
    Box b = lerp(from, to, durationMs > 0 ? sampleCurve(samples, ms / durationMs) : 1);
    b.x += gx.at(ms); b.y += gy.at(ms);
    return b;
}

void AXMover::startOne(const Target& t, const AnimationSpec& spec, uint64_t start) {
    auto  w  = worker(t.pid);
    auto& it = w->items[t.id];
    m_owner[t.id] = t.pid;
    if (!it.win) it.win = (AXUIElementRef)CFRetain(t.win);
    const bool animated = spec.enabled && spec.durationMs > 0;
    if (t.strip) {
        // a place on the strip that carries on from where it is now
        const Box& from = t.strip->from.empty() ? t.strip->to : t.strip->from;
        const bool carryOn = it.active && from.near(it.to, 2);
        constexpr double SOON = 4; // ms to measure speed over
        const double at = start > it.start ? msBetween(it.start, start) : 0;
        double vx = 0, vy = 0;
        if (carryOn && it.strip) {
            const Box now = it.along(at), before = it.along(std::max(0.0, at - SOON));
            if (at >= SOON && it.durationMs > 0) { vx = (now.x - before.x) / SOON; vy = (now.y - before.y) / SOON; }
            it.from = now;
        } else it.from = carryOn ? it.now : from;
        const double begins = animated ? sampleCurve(spec.samples, SOON / spec.durationMs) / SOON : 0;
        const double dx = t.strip->to.x - it.from.x, dy = t.strip->to.y - it.from.y;
        it.gx = animated ? Glide::from(vx, dx * begins, dx, spec.durationMs) : Glide{};
        it.gy = animated ? Glide::from(vy, dy * begins, dy, spec.durationMs) : Glide{};
        it.hasSent = it.hasSent && it.active;
        it.to = t.strip->to; it.now = it.from; it.rest = t.to;
        it.strip = t.strip; it.start = start;
        it.ours = true; it.once = false;
        it.plan = animated && !sameSize(it.from, it.to);
    } else {
        // continue from the current frame
        const bool carryOn = it.active && (t.from.empty() || t.from.near(it.to, 2));
        it.ours       = it.gen && (t.from.empty() || t.from.near(it.to, 2) || carryOn);
        it.from       = carryOn ? it.now : t.from.empty() ? t.to : t.from;
        it.to         = t.to;
        it.now        = it.from;
        it.start      = carryOn ? start : mach_absolute_time();
        it.plan       = animated && !t.park;
        it.once       = false;
        it.hasSent    = it.hasSent && carryOn;
        it.strip.reset();
    }
    it.samples    = spec.samples;
    it.durationMs = animated ? spec.durationMs : 0;
    it.gen        = ++m_gen;
    it.park       = t.park;
    it.bounds     = t.bounds;
    it.report     = t.report;
    it.active     = true;
    w->hz         = std::clamp(t.hz, 30.0, 240.0);
    if (w->running) return;
    w->running = true;
    dispatch_async(w->queue, ^{ run(w); });
}

void AXMover::run(std::shared_ptr<Worker> w) {
    const bool     enhanced = enhancedOff(w->app);
    const uint64_t began = mach_absolute_time();
    uint64_t       last = 0;
    int            frames = 0;
    double         worst = 0;
    bool           animated = false;
    while (true) {
        struct Step { WindowID id; uint64_t gen; AXUIElementRef win; Box box, old, bounds, asked, gave; bool final, known, report; std::optional<Box> park; bool strip = false; };
        std::vector<Step> steps;
        struct Ask { WindowID id; uint64_t gen; Item item; };
        std::vector<Ask> asks;
        {
            std::lock_guard lock(m_mutex);
            for (auto& [id, it] : w->items)
                if (it.active && it.plan) { it.plan = false; CFRetain(it.win); asks.push_back({id, it.gen, it});
                    if (it.strip) { asks.back().item.from = it.strip->at(it.from); asks.back().item.to = it.rest; } }
        }
        if (!asks.empty()) {
            Frames::quit(w.get()); // dont hold up the others
            std::vector<Plan> plans;
            {
                HoldScreen hold; // resize all windows of the app together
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
                if (it.strip) {
                    if (it.gen == asks[i].gen && (it.once = plans[i].once)) it.from = {it.from.x, plans[i].from.y, it.to.w, it.to.h};
                    continue;
                }
                if (it.gen != asks[i].gen) { it.now = it.sent; it.from = it.durationMs > 0 ? it.now : it.from; continue; } // already has a new target
                it.once = plans[i].once;
                it.from = plans[i].from;
                it.start = now; // dont count the time spent asking
            }
        }
        double hz = 60;
        bool   moving = false, strip = false;
        {
            std::lock_guard lock(m_mutex);
            hz = w->hz;
            for (auto& [id, it] : w->items) { moving |= it.active; strip |= it.active && it.strip; }
            if (!moving) Frames::quit(w.get());
        }
        const auto [round, next] = moving ? Frames::enter(w.get(), hz) : std::pair<uint64_t, uint64_t>{};
        const uint64_t now = mach_absolute_time();
        {
            std::lock_guard lock(m_mutex);
            for (auto& [id, it] : w->items) {
                if (!it.active) continue;
                const double t = it.durationMs > 0 ? std::min(1.0, next > it.start ? msBetween(it.start, next) / it.durationMs : 0) : 1.0;
                Step s{.id = id, .gen = it.gen, .win = (AXUIElementRef)CFRetain(it.win), .old = it.sent, .bounds = it.bounds, .asked = it.asked, .gave = it.gave, .final = t >= 1, .known = it.hasSent, .report = it.report, .park = it.park};
                if (it.strip) {
                    s.strip = true;
                    it.now = it.along(next > it.start ? msBetween(it.start, next) : 0);
                    s.box  = (s.final ? it.rest : it.strip->at(it.now)).round();
                } else s.box = (s.final ? it.to : keepInside(lerp(it.from, it.to, sampleCurve(it.samples, t)), it.from, it.to, it.bounds)).round();
                s.box.w = std::max(1.0, s.box.w);
                s.box.h = std::max(1.0, s.box.h);
                animated |= it.durationMs > 0;
                it.sent = s.box;
                if (!it.strip) it.now = s.box;
                it.hasSent = true;
                steps.push_back(s);
            }
            if (steps.empty()) {
                if (moving) Frames::quit(w.get());
                if (animated) { ++m_runs; m_lastFrames = frames; m_lastMs = msBetween(began, now); m_lastWorstMs = worst; }
                w->running = false; // under the lock so a new start works
                break;
            }
        }
        if (last) worst = std::max(worst, msBetween(last, now));
        last = now;
        ++frames;
        for (auto& s : steps) {
            if (s.park || s.known) continue;
            s.old = shown(s.id);
            if (s.old.empty()) s.old = read(s.win);
            // we already know what the app does with this size
            if (sameSize(s.asked, s.box, 0.5) && sameSize(s.gave, s.old, 0.5)) { s.old.w = s.box.w; s.old.h = s.box.h; }
        }
        // columns never cross and take their borders along
        // so the screen waits from the first one that lands to the last
        std::vector<const Step*> flying; // slow ones may land whenever
        auto catchLanded = [&] {
            std::vector<WindowID> in;
            std::erase_if(flying, [&](auto* s) {
                const bool there = std::abs(shown(s->id).x - s->box.x) <= 1;
                if (there) in.push_back(s->id);
                return there;
            });
            if (!in.empty()) Frames::landed(round);
            if (landed) for (WindowID id : in) landed(id);
        };
        const bool resizing = std::ranges::any_of(steps, [](auto& s) { return !s.park && !sameSize(s.old, s.box, 0.5); });
        {
            // apps show a move and a resize together anyway and holding here loses most frames
            std::optional<HoldScreen> hold;
            if (resizing && std::ranges::any_of(steps, [](auto& s) { return s.final; })) hold.emplace();
            for (auto& s : steps) {
                // keep the size when parking or sliding out
                if (s.park) { setPos(s.win, s.final ? *s.park : s.box); continue; }
                stepFrom(s.win, s.old, s.box, s.bounds, s.final);
                if (s.strip && std::abs(s.old.x - s.box.x) > SLOW) flying.push_back(&s);
                if (!flying.empty()) catchLanded(); // some do while we ask the next one
                if (!s.final || sameSize(s.old, s.box, 0.5)) continue;
                // too big so keep it on screen
                const Box got = read(s.win);
                { std::lock_guard lock(m_mutex); if (auto it = w->items.find(s.id); it != w->items.end()) { it->second.asked = s.box; it->second.gave = got; } }
                if (inside(s.box, s.bounds) && !inside(got, s.bounds)) { const Box in = fitted(got, s.bounds); if (in.x != got.x || in.y != got.y) setPos(s.win, in); }
            }
        }
        const uint64_t since = mach_absolute_time();
        if (!strip) Frames::leave(w.get(), round, 1000 / hz);
        else {
            while (!flying.empty() && msBetween(since, mach_absolute_time()) < 24) {
                catchLanded();
                if (!flying.empty()) usleep(200);
            }
            Frames::leave(w.get(), round, 32);
        }
        if (stepped) stepped();
        // too slow so set the size now and only move
        w->heavy = resizing && msBetween(now, since) > 1500.0 / hz ? w->heavy + 1 : 0;
        if (w->heavy >= 2) {
            w->heavy = 0;
            std::lock_guard lock(m_mutex);
            for (auto& [id, it] : w->items) {
                it.fast = false;
                if (!it.active || it.once || it.park || it.durationMs <= 0 || sameSize(it.now, it.to)) continue;
                if (it.strip) { it.once = true; it.from.y = it.now.y; it.from.w = it.to.w; it.from.h = it.to.h; continue; } // keep up with the others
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
        if (!done.empty()) Frames::quit(w.get());
        for (auto& s : done) check(w, s.id, s.gen, s.win, s.box, s.bounds, 0);
        for (auto& s : steps) CFRelease(s.win);
    }
    if (enhanced) enhancedOn(w->app);
}

// ask for less to see if its really the minimum
static std::pair<bool, bool> atMinimum(AXUIElementRef win, const Box& at, const Box& asked, const Box& got, bool settled) {
    constexpr double LESS = 80;
    const bool w = got.w > asked.w + 2, h = got.h > asked.h + 2;
    if (!w && !h) return {false, false};
    setSize(win, Box{at.x, at.y, w ? std::max(1.0, asked.w - LESS) : asked.w, h ? std::max(1.0, asked.h - LESS) : asked.h});
    const Box less = AXMover::read(win);
    const bool minW = w && less.w > got.w - 1, minH = h && less.h > got.h - 1;
    if (!settled) { setSize(win, Box{at.x, at.y, asked.w, asked.h}); return {minW, minH}; }
    // it rounds so ask for a bit less
    setSize(win, Box{at.x, at.y, w && !minW ? asked.w - (got.w - asked.w) : asked.w, h && !minH ? asked.h - (got.h - asked.h) : asked.h});
    return {minW, minH};
}

// most apps need about 4 ms and a slow one is caught on the way
static constexpr double QUICK_MS = 9;
// a bit smaller than before is not worth a test
static constexpr double UNTESTED = 100;

// try the final size first
// if its fast animate the resize otherwise just move
AXMover::Plan AXMover::plan(WindowID id, AXUIElementRef win, const Item& it) {
    Plan      p{.fast = it.fast, .from = it.from};
    Box       now  = shown(id);
    if (now.empty()) now = read(win);
    const Box to   = it.to;
    p.at = now;
    if (now.empty()) return p;
    const bool glide = sameSize(it.from, to);                                                      // like when its workspace slides in
    const bool real  = it.ours || (std::abs(now.x - it.from.x) <= 2 && std::abs(now.y - it.from.y) <= 2); // otherwise from is made up
    if (sameSize(now, to)) {
        p.once = true;
        p.from = glide ? it.from : real ? now : to;
        return p;
    }
    if (it.fast && !glide && to.w >= it.okW - UNTESTED && to.h >= it.okH - UNTESTED) { if (real) p.from = now; return p; }

    Box at = glide ? it.from : real ? now : to;
    const bool inPlace = it.fast && !glide && real; // only checking the minimum
    at.w = inPlace ? std::min(now.w, to.w) : to.w;
    at.h = inPlace ? std::min(now.h, to.h) : to.h;
    // one that is already off screen carries on from there
    if (!inPlace && (glide || !real || inside(now, it.bounds))) at = fitted(at, it.bounds);
    const uint64_t t0 = mach_absolute_time();
    stepFrom(win, now, at, it.bounds, true);
    Box          got = read(win);
    const double ms  = msBetween(t0, mach_absolute_time());
    p.fast = sameSize(got, at) && ms < QUICK_MS;
    if (sameSize(got, at)) { p.okW = at.w; p.okH = at.h; }
    if (p.fast && !glide) {
        stepFrom(win, at, now, it.bounds, true);
        if (real) p.from = now;
        return p;
    }
    p.once = true;
    if (inPlace && !sameSize(at, to, 0)) { // got slow so set the rest now
        const Box all = fitted(Box{now.x, now.y, to.w, to.h}, it.bounds);
        stepFrom(win, at, all, it.bounds, true);
        at  = all;
        got = read(win);
    }
    p.at   = at;
    p.from = glide ? it.from : real ? at : to;
    // a slow app shows its old size for a bit
    if (!sameSize(got, at) && !sameSize(got, now)) {
        const auto [w, h] = atMinimum(win, at, at, got, false);
        const double minW = w ? got.w : 0, minH = h ? got.h : 0;
        if (w || h) dispatch_async(dispatch_get_main_queue(), ^{ if (m_refused) m_refused(id, minW, minH); });
    }
    return p;
}

static bool fixedSize(AXUIElementRef win) {
    Boolean can = true;
    return AXUIElementIsAttributeSettable(win, kAXSizeAttribute, &can) == kAXErrorSuccess && !can;
}

// some apps resize late so check a few times
void AXMover::check(std::shared_ptr<Worker> w, WindowID id, uint64_t gen, AXUIElementRef win, Box asked, Box bounds, int attempt) {
    static constexpr int WAIT_MS[] = {40, 100, 200};
    Box got = read(win);
    if (got.empty()) return; // closed
    auto small = [&] { return got.w < asked.w - STAYS_SMALL || got.h < asked.h - STAYS_SMALL; };
    bool there = got.near(asked, 2), refused = false, late = false;
    if (!there && std::abs(got.x - asked.x) <= 2 && std::abs(got.y - asked.y) <= 2) { // the same answer as last time
        std::lock_guard lock(m_mutex);
        if (auto it = w->items.find(id); it != w->items.end() && sameSize(it->second.tried, asked, 0.5) && sameSize(it->second.took, got)) { there = true; refused = it->second.refused; }
    }
    if (!there) {
        std::lock_guard lock(m_mutex);
        if (auto it = w->items.find(id); it != w->items.end()) late = it->second.late;
    } else if (attempt > 0) {
        std::lock_guard lock(m_mutex);
        if (auto it = w->items.find(id); it != w->items.end()) it->second.late = true;
    }
    auto again = [=, this](int ms) { // copies since it runs later
        CFRetain(win);
        dispatch_after(dispatch_time(DISPATCH_TIME_NOW, ms * NSEC_PER_MSEC), w->queue, ^{
            bool current;
            {
                std::lock_guard lock(m_mutex);
                auto it = w->items.find(id);
                current = it != w->items.end() && it->second.gen == gen;
            }
            if (current) check(w, id, gen, win, asked, bounds, attempt + 1);
            CFRelease(win);
        });
    };
    const bool fixed = !sameSize(got, asked, 2) && fixedSize(win);
    if (fixed) refused = got.w > asked.w + 2 || got.h > asked.h + 2; // asking again changes nothing
    else if (!there && attempt < 3) return again(WAIT_MS[attempt]);
    else if (!there && attempt > 3) { // it can be too big one way and too small the other
        std::lock_guard lock(m_mutex);
        if (auto it = w->items.find(id); it != w->items.end()) refused = it->second.refused;
    }
    if (!fixed && !there && attempt == 3) {
        std::optional<HoldScreen> hold(std::in_place);
        // try again from a safe spot but leave it alone if it belongs past the edge
        if ((inside(asked, bounds) && !inside(got, bounds)) || std::abs(got.w - asked.w) > 80 || std::abs(got.h - asked.h) > 80) { stepSafely(win, asked, bounds); got = read(win); }
        else if (!sameSize(got, asked, 2)) { setSize(win, asked); got = read(win); }
        if (got.w > asked.w + 2 || got.h > asked.h + 2) {
            if (late) refused = got.w > asked.w + 80 || got.h > asked.h + 80;
            else { const auto [mw, mh] = atMinimum(win, got, asked, got, true); refused = mw || mh; got = read(win); }
        }
        if (inside(asked, bounds) && !inside(got, bounds)) { got = fitted(got, bounds); setPos(win, got); }
        hold.reset();
        if (small()) { // it may just be slow so look once more
            { std::lock_guard lock(m_mutex); if (auto it = w->items.find(id); it != w->items.end()) it->second.refused = refused; }
            return again(150);
        }
    }
    const bool limited = small() || (fixed && (got.w < asked.w - 2 || got.h < asked.h - 2)), sure = !small() || inside(asked, bounds);
    dispatch_async(dispatch_get_main_queue(), ^{
        bool current;
        {
            std::lock_guard lock(m_mutex);
            auto it = w->items.find(id);
            current = it != w->items.end() && it->second.gen == gen;
        }
        { std::lock_guard lock(m_mutex); if (auto it = w->items.find(id); it != w->items.end()) { it->second.asked = asked; it->second.gave = got; it->second.tried = sure ? asked : Box{}; it->second.took = got; it->second.refused = refused; } }
        if (current && m_settled) m_settled(id, asked, got, refused);
        if (current && limited && m_limited) m_limited(id, asked, got, fixed);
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
        CFRelease(it->second.win); // a running step keeps its own reference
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
