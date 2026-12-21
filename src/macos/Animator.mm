#include "Animator.hpp"
#include "SkyLight.h"
#include "core/Log.hpp"
#import <AppKit/AppKit.h>
#import <CoreVideo/CoreVideo.h>
#include <atomic>
#include <cmath>
#include <cstring>
#include <format>
#include <fstream>
#include <mach/mach_time.h>
#include <memory>

#pragma clang diagnostic ignored "-Wdeprecated-declarations" // CVDisplayLink: still what yabai uses

namespace hm {

static double msSince(uint64_t a, uint64_t b) {
    static mach_timebase_info_data_t tb;
    if (!tb.denom) mach_timebase_info(&tb);
    return (double)(b - a) * tb.numer / tb.denom / 1e6;
}
static CGRect toCG(const Box& b) { return CGRectMake(b.x, b.y, std::max(1.0, b.w), std::max(1.0, b.h)); }
static Box    fromCG(CGRect r) { return {r.origin.x, r.origin.y, r.size.width, r.size.height}; }
static double jump(const Box& a, const Box& b) {
    return std::max({std::abs(a.x - b.x), std::abs(a.y - b.y), std::abs(a.right() - b.right()), std::abs(a.bottom() - b.bottom())});
}
static std::string patchJson(std::string json, const std::string& key, double v) {
    auto k = "\"" + key + "\": ";
    auto p = json.find(k);
    if (p == std::string::npos) return json;
    auto e = json.find_first_of(",}", p);
    return json.substr(0, p + k.size()) + std::format("{:.1f}", v) + json.substr(e);
}

Animator::Animator(SAClient& sa, SetFrame setFrame) : m_sa(sa), m_setFrame(std::move(setFrame)) {
    NSString* dir = [NSHomeDirectory() stringByAppendingPathComponent:@"Library/Logs/hyprmac"];
    [[NSFileManager defaultManager] createDirectoryAtPath:dir withIntermediateDirectories:YES attributes:nil error:nil];
    m_logPath = std::string([dir UTF8String]) + "/animations.jsonl";
}

void Animator::snap(const std::vector<FrameChange>& c) {
    for (auto& ch : c) m_setFrame(ch.id, ch.to);
}

void Animator::animate(const std::vector<FrameChange>& changes, const AnimationSpec& spec, const Bezier& curve, const std::string& method) {
    std::vector<FrameChange> now;
    for (auto& c : changes) {
        if (m_busy.contains(c.id)) { m_pending[c.id] = c; m_pendingSpec = spec; m_pendingCurve = curve; m_pendingMethod = method; }
        else now.push_back(c);
    }
    if (now.empty()) return;
    if (!spec.enabled || spec.durationMs <= 0 || method == "none" || !m_sa.available()) { snap(now); return; }
    if (method == "snapshot") runSnapshot(now, spec, curve);
    else runLive(now, spec, curve);
}

void Animator::restoreAll(const std::vector<WindowID>& ids) {
    if (ids.empty() || !m_sa.available()) return;
    std::string cmd = std::format("show {}", ids.size());
    for (auto id : ids) cmd += std::format(" {}", id);
    m_sa.send(cmd, 500);
}

void Animator::record(const std::string& json) {
    m_history.push_back(json);
    while (m_history.size() > 200) m_history.pop_front();
    std::ofstream(m_logPath, std::ios::app) << json << "\n";
    log(LogLevel::Info, "animation: {}", json);
}

void Animator::finished(const std::vector<WindowID>& ids, const std::string& json) {
    for (auto id : ids) m_busy.erase(id);
    if (!json.empty()) record(json);
    // retargets that came in while these windows were moving start now, from where the windows are
    std::vector<FrameChange> next;
    for (auto it = m_pending.begin(); it != m_pending.end();) {
        if (m_busy.contains(it->first)) { ++it; continue; }
        CGRect cur;
        FrameChange c = it->second;
        if (SLSGetWindowBounds(SLSMainConnectionID(), c.id, &cur) == kCGErrorSuccess) c.from = fromCG(cur);
        next.push_back(c);
        it = m_pending.erase(it);
    }
    if (!next.empty()) animate(next, m_pendingSpec, m_pendingCurve, m_pendingMethod);
}

std::string Animator::summary() const {
    struct Acc { int runs = 0, smooth = 0, dropped = 0; };
    std::map<std::string, Acc> acc;
    for (auto& j : m_history) {
        auto get = [&](const char* k) -> std::string {
            auto p = j.find(std::string("\"") + k + "\": ");
            if (p == std::string::npos) return "";
            p += std::strlen(k) + 4;
            return j.substr(p, j.find_first_of(",}", p) - p);
        };
        auto m = get("method");
        if (m.size() > 2) m = m.substr(1, m.size() - 2);
        auto& a = acc[m];
        a.runs++;
        a.smooth += get("smooth") == "true";
        a.dropped += std::atoi(get("dropped").c_str());
    }
    std::string o = "{";
    bool first = true;
    for (auto& [m, a] : acc) {
        o += std::format("{}\"{}\": {{\"runs\": {}, \"smooth_runs\": {}, \"dropped_frames_total\": {}}}", first ? "" : ", ", m, a.runs, a.smooth, a.dropped);
        first = false;
    }
    return o + "}";
}

// ------------------------------------------------------------------ live method
void Animator::runLive(const std::vector<FrameChange>& c, const AnimationSpec& spec, const Bezier& curve) {
    const uint64_t t0 = mach_absolute_time();
    std::vector<WindowID> ids;
    std::string hide = std::format("hide {}", c.size());
    for (auto& ch : c) { ids.push_back(ch.id); hide += std::format(" {}", ch.id); m_busy.insert(ch.id); }
    if (m_sa.send(hide, 200) != "ok") { for (auto id : ids) m_busy.erase(id); snap(c); return; }

    for (auto& ch : c) m_setFrame(ch.id, ch.to);
    // Apps resize asynchronously. Wait (briefly) for WindowServer to report the new frames,
    // so the first transform is computed against the real final size.
    const int cid = SLSMainConnectionID();
    for (int i = 0; i < 40; ++i) {
        bool all = true;
        for (auto& ch : c) {
            CGRect r;
            if (SLSGetWindowBounds(cid, ch.id, &r) != kCGErrorSuccess || jump(fromCG(r), ch.to) > 2) { all = false; break; }
        }
        if (all) break;
        usleep(4000);
    }
    const double hiddenMs = msSince(t0, mach_absolute_time());

    std::string cmd = std::format("live {:.1f} {} {} {} {} {}", spec.durationMs, curve.x0(), curve.y0(), curve.x1(), curve.y1(), c.size());
    for (auto& ch : c) {
        Box f = ch.from.empty() ? ch.to : ch.from;
        cmd += std::format(" {} {:.1f} {:.1f} {:.1f} {:.1f}", ch.id, f.x, f.y, std::max(1.0, f.w), std::max(1.0, f.h));
    }
    auto targets = c;
    m_sa.sendAsync(cmd, (int)spec.durationMs + 3000, [this, ids, targets, hiddenMs](std::string reply) {
        std::string json = reply.starts_with("{") ? reply : "";
        if (json.empty()) {
            log(LogLevel::Warn, "live animation failed: {}", reply.empty() ? "no reply from Dock payload" : reply);
            restoreAll(ids);
        } else {
            double worst = 0;
            for (auto& t : targets) {
                CGRect r;
                if (SLSGetWindowBounds(SLSMainConnectionID(), t.id, &r) == kCGErrorSuccess) worst = std::max(worst, jump(fromCG(r), t.to));
            }
            json = patchJson(patchJson(json, "hiddenMs", hiddenMs), "endJumpPx", worst);
        }
        finished(ids, json);
    });
}

// ------------------------------------------------------------------ snapshot method
namespace {
struct Proxy {
    uint32_t     wid = 0, proxy = 0;
    CGImageRef   image = nullptr;
    CGContextRef ctx   = nullptr;
    CGRect       frame{};   // proxy window's own frame (= the captured window's frame)
    Box          from, to;  // animated on-screen rectangle
};
struct SnapAnim {
    int                cid = 0;
    std::vector<Proxy> list;
    Bezier             curve;
    double             durationMs = 0;
    uint64_t           requested = 0, start = 0, last = 0;
    FrameStats         stats;
    CVDisplayLinkRef   link = nullptr;
    std::atomic<bool>  done{false};
};

void destroyProxy(int cid, Proxy& p) {
    if (p.ctx) { CGContextRelease(p.ctx); p.ctx = nullptr; }
    if (p.image) { CGImageRelease(p.image); p.image = nullptr; }
    if (p.proxy) { SLSReleaseWindow(cid, p.proxy); p.proxy = 0; }
}

CVReturn snapTick(CVDisplayLinkRef link, const CVTimeStamp*, const CVTimeStamp*, CVOptionFlags, CVOptionFlags*, void* ctx) {
    auto* a = (SnapAnim*)ctx;
    if (a->done) return kCVReturnSuccess;
    const uint64_t t0 = mach_absolute_time();
    if (!a->start) { a->start = t0; a->stats.setupMs = msSince(a->requested, t0); }
    else a->stats.intervalsMs.push_back(msSince(a->last, t0));
    a->last = t0;
    double t = a->durationMs > 0 ? msSince(a->start, t0) / a->durationMs : 1;
    if (t > 1) t = 1;
    const double e = a->curve.value(t);
    CFTypeRef tx = SLSTransactionCreate(a->cid);
    for (auto& p : a->list) SLSTransactionSetWindowTransform(tx, p.proxy, 0, 0, hmPlaceIn(p.frame, toCG(lerp(p.from, p.to, e))));
    SLSTransactionCommit(tx, 0);
    CFRelease(tx);
    a->stats.commitMs.push_back(msSince(t0, mach_absolute_time()));
    if (t >= 1) {
        a->stats.actualMs = msSince(a->start, mach_absolute_time());
        a->done           = true;
        CVDisplayLinkStop(link);
    }
    return kCVReturnSuccess;
}
} // namespace

void Animator::runSnapshot(const std::vector<FrameChange>& c, const AnimationSpec& spec, const Bezier& curve) {
    auto a        = std::make_shared<SnapAnim>();
    a->requested  = mach_absolute_time();
    a->curve      = curve;
    a->durationMs = spec.durationMs;
    SLSNewConnection(0, &a->cid);
    const int main = SLSMainConnectionID();

    SLSDisableUpdate(a->cid);
    for (auto& ch : c) {
        Proxy p;
        p.wid = ch.id;
        p.to  = ch.to;
        if (SLSGetWindowBounds(main, ch.id, &p.frame) != kCGErrorSuccess || p.frame.size.width < 1) continue;
        p.from = ch.from.empty() ? fromCG(p.frame) : ch.from;
        uint32_t   wid = ch.id;
        CFArrayRef imgs = SLSHWCaptureWindowList(main, &wid, 1, (1 << 11) | (1 << 8)); // needs Screen Recording permission
        if (!imgs || CFArrayGetCount(imgs) == 0) { if (imgs) CFRelease(imgs); continue; }
        p.image = (CGImageRef)CFRetain(CFArrayGetValueAtIndex(imgs, 0));
        CFRelease(imgs);

        CFTypeRef region = nullptr;
        CGSNewRegionWithRect(&p.frame, &region);
        CFTypeRef empty = CGRegionCreateEmptyRegion();
        uint64_t  tags  = 1ULL << 46;
        SLSNewWindowWithOpaqueShapeAndContext(a->cid, 2, region, empty, 13 | (1 << 18), &tags, 0, 0, 64, &p.proxy, nullptr);
        if (region) CFRelease(region);
        if (empty) CFRelease(empty);
        if (!p.proxy) { CGImageRelease(p.image); continue; }
        NSDictionary* noShadow = @{@"com.apple.WindowShadowDensity" : @0};
        SLSWindowSetShadowProperties(p.proxy, (__bridge CFDictionaryRef)noShadow);
        SLSSetWindowOpacity(a->cid, p.proxy, false);
        SLSSetWindowResolution(a->cid, p.proxy, 2.0);
        int level = 0;
        SLSGetWindowLevel(main, ch.id, &level);
        SLSSetWindowLevel(a->cid, p.proxy, level);
        SLSSetWindowSubLevel(a->cid, p.proxy, SLSGetWindowSubLevel(main, ch.id));
        p.ctx = SLWindowContextCreate(a->cid, p.proxy, nullptr);
        CGRect local = CGRectMake(0, 0, p.frame.size.width, p.frame.size.height);
        CGContextClearRect(p.ctx, local);
        CGContextDrawImage(p.ctx, local, p.image);
        CGContextFlush(p.ctx);
        // start at `from` (differs from the captured frame for opening animations)
        CFTypeRef tx = SLSTransactionCreate(a->cid);
        SLSTransactionSetWindowTransform(tx, p.proxy, 0, 0, hmPlaceIn(p.frame, toCG(p.from)));
        SLSTransactionCommit(tx, 0);
        CFRelease(tx);
        a->list.push_back(p);
    }

    std::string swapIn = std::format("swap_in {}", a->list.size());
    for (auto& p : a->list) swapIn += std::format(" {} {}", p.proxy, p.wid);
    const bool swapped = !a->list.empty() && m_sa.send(swapIn, 200) == "ok";
    for (auto& ch : c) m_setFrame(ch.id, ch.to); // real windows take their final frame once, while hidden
    SLSReenableUpdate(a->cid);
    if (!swapped) {
        for (auto& p : a->list) destroyProxy(a->cid, p);
        SLSReleaseConnection(a->cid);
        if (!a->list.empty()) log(LogLevel::Warn, "snapshot animation: Dock payload did not swap proxies; snapped");
        return;
    }

    std::vector<WindowID> ids;
    for (auto& p : a->list) { ids.push_back(p.wid); m_busy.insert(p.wid); }
    a->stats.method      = "snapshot";
    a->stats.windows     = (int)a->list.size();
    a->stats.requestedMs = spec.durationMs;
    CVDisplayLinkCreateWithActiveCGDisplays(&a->link);
    CVTime per = CVDisplayLinkGetNominalOutputVideoRefreshPeriod(a->link);
    if (per.timeValue > 0) a->stats.refreshHz = (double)per.timeScale / per.timeValue;
    CVDisplayLinkSetOutputCallback(a->link, snapTick, a.get());
    CVDisplayLinkStart(a->link);

    // Poll for the end on the main queue; the tick thread never touches AppKit or our state.
    auto poll = std::make_shared<std::function<void()>>();
    *poll = [this, a, ids, poll]() {
        if (!a->done) {
            dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 4 * NSEC_PER_MSEC), dispatch_get_main_queue(), ^{ (*poll)(); });
            return;
        }
        CVDisplayLinkRelease(a->link);
        SLSDisableUpdate(a->cid);
        std::string out = std::format("swap_out {}", a->list.size());
        for (auto& p : a->list) out += std::format(" {} {}", p.proxy, p.wid);
        m_sa.send(out, 300);
        double worst = 0;
        for (auto& p : a->list) {
            CGRect r;
            if (SLSGetWindowBounds(SLSMainConnectionID(), p.wid, &r) == kCGErrorSuccess) worst = std::max(worst, jump(fromCG(r), p.to));
            destroyProxy(a->cid, p);
        }
        SLSReenableUpdate(a->cid);
        SLSReleaseConnection(a->cid);
        a->stats.endJumpPx = worst;
        finished(ids, a->stats.json());
        auto self = poll;
        dispatch_async(dispatch_get_main_queue(), ^{ *self = nullptr; }); // break the self-reference after we return
    };
    dispatch_async(dispatch_get_main_queue(), ^{ (*poll)(); });
}

} // namespace hm
