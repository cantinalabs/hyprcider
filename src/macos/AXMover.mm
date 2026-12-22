#include "AXMover.hpp"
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
static void stepFrom(AXUIElementRef win, const Box& old, const Box& b, const Box& bounds, bool last) {
    const bool sameSize = old.w == b.w && old.h == b.h;
    if (sameSize || !last || (inside(old, bounds) && inside(b, bounds))) step(win, old, b);
    else stepSafely(win, b, bounds);
}
// A spring overshoots its target. Don't let that push a tile over the screen edge.
static Box keepInside(Box b, const Box& from, const Box& to, const Box& area) {
    if (area.empty() || !inside(from, area) || !inside(to, area)) return b;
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
    it.probe      = animated && !t.park && (t.to.w < it.okW - 1 || t.to.h < it.okH - 1);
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
    int            frames = 0;
    double         worst = 0;
    bool           animated = false;
    while (true) {
        struct Step { WindowID id; uint64_t gen; AXUIElementRef win; Box box, old, bounds; bool final, known, report; std::optional<Box> park; };
        std::vector<Step> steps;
        struct Ask { WindowID id; AXUIElementRef win; Box to, bounds; };
        std::vector<Ask> asks;
        {
            std::lock_guard lock(m_mutex);
            for (auto& [id, it] : w->items)
                if (it.active && it.probe) { it.probe = false; asks.push_back({id, (AXUIElementRef)CFRetain(it.win), it.to, it.bounds}); }
        }
        for (auto& a : asks) { probe(w, a.id, a.win, a.to, a.bounds); CFRelease(a.win); }
        const uint64_t    now = mach_absolute_time();
        double            hz  = 60;
        {
            std::lock_guard lock(m_mutex);
            hz = w->hz;
            for (auto& [id, it] : w->items) {
                if (!it.active) continue;
                const double t = it.durationMs > 0 ? std::min(1.0, msBetween(it.start, now) / it.durationMs) : 1.0;
                Step s{.id = id, .gen = it.gen, .win = (AXUIElementRef)CFRetain(it.win), .old = it.sent, .bounds = it.bounds, .final = t >= 1, .known = it.hasSent, .report = it.report, .park = it.park};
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
            // Parking and slides out keep the size.
            if (s.park) setPos(s.win, s.final ? *s.park : s.box);
            else stepFrom(s.win, s.known ? s.old : read(s.win), s.box, s.bounds, s.final);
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
        const double left = 1000.0 / hz - msBetween(now, mach_absolute_time());
        if (left > 0.1) usleep((useconds_t)(left * 1000));
    }
    if (enhanced) enhancedOn(w->app);
}

// Before a window shrinks further than it ever has, ask for the final size in place, see what the
// app allows, and put the size back. It is over within a frame, and the layout can plan around
// the app's minimum right away instead of after a whole animation into a tile that is too small.
void AXMover::probe(std::shared_ptr<Worker> w, WindowID id, AXUIElementRef win, const Box& to, const Box& bounds) {
    Box old = read(win);
    if (old.empty() || (to.w >= old.w - 1 && to.h >= old.h - 1)) return;
    const Box home = old;
    if (!inside(old, bounds)) { // resizes aren't honoured out there
        old.x = bounds.x; old.y = bounds.y;
        setPos(win, old);
    }
    // The other side is asked to shrink a little too, as a sign of life.
    const Box want{old.x, old.y, std::max(1.0, to.w < old.w - 1 ? to.w : old.w - 8), std::max(1.0, to.h < old.h - 1 ? to.h : old.h - 8)};
    setSize(win, want);
    const Box got = read(win);
    bool answers = got.w < old.w - 1 || got.h < old.h - 1;
    if (!answers) { // at its minimum already, or just slow to answer? Then it wouldn't grow at once either.
        setSize(win, Box{old.x, old.y, old.w + 8, old.h + 8});
        const Box grown = read(win);
        answers = grown.w > old.w + 1 || grown.h > old.h + 1;
    }
    setSize(win, old);
    if (home.x != old.x || home.y != old.y) setPos(win, home);
    if (got.empty() || !answers) return; // no telling: the check after the move deals with it
    const double minW = to.w < old.w - 1 && got.w > to.w + 2 ? got.w : 0, minH = to.h < old.h - 1 && got.h > to.h + 2 ? got.h : 0;
    {
        std::lock_guard lock(m_mutex);
        if (auto it = w->items.find(id); it != w->items.end()) {
            it->second.okW = std::min(it->second.okW, got.w);
            it->second.okH = std::min(it->second.okH, got.h);
        }
    }
    if (minW > 0 || minH > 0) dispatch_async(dispatch_get_main_queue(), ^{ if (m_refused) m_refused(id, minW, minH); });
}

// Apps may resize a moment after we ask, so a size that is still wrong gets two more looks
// before we believe the app refuses it.
void AXMover::check(std::shared_ptr<Worker> w, WindowID id, uint64_t gen, AXUIElementRef win, Box asked, Box bounds, int attempt) {
    static constexpr int WAIT_MS[] = {30, 60};
    Box got = read(win);
    if (got.empty()) return; // closed
    if (attempt == 1 && !got.near(asked, 2)) { // it may have hung over the edge on the way: ask once more from a safe spot
        stepSafely(win, asked, bounds);
        got = read(win);
    }
    if (!got.near(asked, 2) && attempt < 2) {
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
    dispatch_async(dispatch_get_main_queue(), ^{
        bool current;
        {
            std::lock_guard lock(m_mutex);
            auto it = w->items.find(id);
            current = it != w->items.end() && it->second.gen == gen;
        }
        if (current && m_settled) m_settled(id, asked, got);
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
