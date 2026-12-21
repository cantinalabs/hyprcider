// hyprmac-sa: a tiny payload loaded into Dock (SIP partly off, see the plan's
// "Cost of SIP off" section). Dock's WindowServer connection may change any
// window, which is what Hyprland-style animations need:
//   - hide a real window while its animation copy (proxy) is shown  (snapshot method)
//   - scale/translate a live window with a transform, frame by frame (live method)
// The approach follows yabai's scripting addition (MIT): swap proxies with
// SLSTransactionOrderWindowGroup + SLSTransactionSetWindowSystemAlpha.
//
// Protocol: one text command per connection on /tmp/hyprmac-sa_$USER.socket,
// one reply line back.
//   ping                                        -> "pong hyprmac-sa 1"
//   hide N wid...                               -> "ok"   (system alpha 0)
//   show N wid...                               -> "ok"   (system alpha 1, transform reset)
//   swap_in N proxy wid proxy wid...            -> "ok"   (proxy above real, real hidden)
//   swap_out N proxy wid ...                    -> "ok"
//   live DURATION_MS NSAMPLES s0 s1 ... N wid fx fy fw fh ...
//        animates each live window from rect f to its real frame along the sampled curve,
//        on a display link inside Dock, and replies with FrameStats JSON when done.
#import <CoreGraphics/CoreGraphics.h>
#import <CoreVideo/CoreVideo.h>
#import <Foundation/Foundation.h>
#include "common/FrameStats.hpp"
#include "common/Curve.hpp"
#include <atomic>
#include <condition_variable>
#include <mach/mach_time.h>
#include <mutex>
#include <pthread.h>
#include <sstream>
#include <string>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>
#include <vector>

extern "C" {
int       SLSMainConnectionID(void);
CGError   SLSGetWindowBounds(int cid, uint32_t wid, CGRect* frame);
CFTypeRef SLSTransactionCreate(int cid);
CGError   SLSTransactionCommit(CFTypeRef transaction, int synchronous);
CGError   SLSTransactionOrderWindowGroup(CFTypeRef transaction, uint32_t wid, int order, uint32_t rel_wid);
CGError   SLSTransactionSetWindowSystemAlpha(CFTypeRef transaction, uint32_t wid, float alpha);
CGError   SLSTransactionSetWindowTransform(CFTypeRef transaction, uint32_t wid, int unknown, int unknown2, CGAffineTransform t);
}

static const int kVersion = 1;

static double msSince(uint64_t a, uint64_t b) {
    static mach_timebase_info_data_t tb;
    if (!tb.denom) mach_timebase_info(&tb);
    return (double)(b - a) * tb.numer / tb.denom / 1e6;
}

// WindowServer window transforms map screen space into window space. To draw a
// window whose real frame is `real` inside rectangle `r` on screen:
static CGAffineTransform placeIn(CGRect real, CGRect r) {
    return CGAffineTransformConcat(CGAffineTransformMakeTranslation(-r.origin.x, -r.origin.y),
                                   CGAffineTransformMakeScale(real.size.width / r.size.width, real.size.height / r.size.height));
}

// ------------------------------------------------------------------ live animation
struct LiveItem {
    uint32_t wid;
    CGRect   real, from;
};

struct LiveAnim {
    std::vector<LiveItem>   items;
    std::vector<double>     curve; // sampled easing curve
    double                  durationMs = 0;
    uint64_t                requested = 0, start = 0, last = 0;
    hm::FrameStats          stats;
    std::mutex              m;
    std::condition_variable cv;
    bool                    done = false;
};

static CVReturn liveTick(CVDisplayLinkRef link, const CVTimeStamp* now, const CVTimeStamp* out, CVOptionFlags, CVOptionFlags*, void* ctx) {
    auto*          a  = (LiveAnim*)ctx;
    const uint64_t t0 = mach_absolute_time();
    if (!a->start) {
        a->start          = t0;
        a->stats.setupMs  = msSince(a->requested, t0);
    } else
        a->stats.intervalsMs.push_back(msSince(a->last, t0));
    a->last = t0;

    double t = a->durationMs > 0 ? msSince(a->start, t0) / a->durationMs : 1.0;
    if (t > 1) t = 1;
    const double e = hm::sampleCurve(a->curve, t);

    CFTypeRef tx = SLSTransactionCreate(SLSMainConnectionID());
    for (auto& it : a->items) {
        CGRect r = CGRectMake(it.from.origin.x + (it.real.origin.x - it.from.origin.x) * e, it.from.origin.y + (it.real.origin.y - it.from.origin.y) * e,
                              it.from.size.width + (it.real.size.width - it.from.size.width) * e,
                              it.from.size.height + (it.real.size.height - it.from.size.height) * e);
        if (r.size.width < 1) r.size.width = 1;
        if (r.size.height < 1) r.size.height = 1;
        SLSTransactionSetWindowTransform(tx, it.wid, 0, 0, t >= 1 ? placeIn(it.real, it.real) : placeIn(it.real, r));
    }
    SLSTransactionCommit(tx, 0);
    CFRelease(tx);
    a->stats.commitMs.push_back(msSince(t0, mach_absolute_time()));

    if (t >= 1) {
        a->stats.actualMs = msSince(a->start, mach_absolute_time());
        CVDisplayLinkStop(link);
        std::lock_guard lk(a->m);
        a->done = true;
        a->cv.notify_all();
    }
    return kCVReturnSuccess;
}

static std::string runLive(std::istringstream& in) {
    auto a = std::make_unique<LiveAnim>();
    a->requested = mach_absolute_time();
    int ns = 0, n = 0;
    in >> a->durationMs >> ns;
    for (int i = 0; i < ns && i < 1024; ++i) { double v = 0; in >> v; a->curve.push_back(v); }
    in >> n;
    const int cid = SLSMainConnectionID();
    for (int i = 0; i < n && i < 256; ++i) {
        LiveItem it{};
        in >> it.wid >> it.from.origin.x >> it.from.origin.y >> it.from.size.width >> it.from.size.height;
        if (SLSGetWindowBounds(cid, it.wid, &it.real) != kCGErrorSuccess || it.real.size.width < 1) continue;
        a->items.push_back(it);
    }
    if (a->items.empty()) return "error no windows";

    // First frame: put every window at its start rectangle and make it visible again, atomically.
    CFTypeRef tx = SLSTransactionCreate(cid);
    for (auto& it : a->items) {
        SLSTransactionSetWindowTransform(tx, it.wid, 0, 0, placeIn(it.real, it.from));
        SLSTransactionSetWindowSystemAlpha(tx, it.wid, 1.0f);
    }
    SLSTransactionCommit(tx, 0);
    CFRelease(tx);

    a->stats.method      = "live";
    a->stats.windows     = (int)a->items.size();
    a->stats.requestedMs = a->durationMs;
    CVDisplayLinkRef link = nullptr;
    CVDisplayLinkCreateWithActiveCGDisplays(&link);
    CVTime p = CVDisplayLinkGetNominalOutputVideoRefreshPeriod(link);
    if (p.timeValue > 0) a->stats.refreshHz = (double)p.timeScale / p.timeValue;
    CVDisplayLinkSetOutputCallback(link, liveTick, a.get());
    CVDisplayLinkStart(link);
    {
        std::unique_lock lk(a->m);
        a->cv.wait_for(lk, std::chrono::milliseconds((int)a->durationMs + 2000), [&] { return a->done; });
    }
    CVDisplayLinkStop(link);
    CVDisplayLinkRelease(link);
    if (!a->done) {
        // never leave a window scaled or hidden
        CFTypeRef fix = SLSTransactionCreate(cid);
        for (auto& it : a->items) {
            SLSTransactionSetWindowTransform(fix, it.wid, 0, 0, placeIn(it.real, it.real));
            SLSTransactionSetWindowSystemAlpha(fix, it.wid, 1.0f);
        }
        SLSTransactionCommit(fix, 0);
        CFRelease(fix);
        return "error display link timed out";
    }
    return a->stats.json();
}

// ------------------------------------------------------------------ commands
static std::string handle(const std::string& line) {
    std::istringstream in(line);
    std::string        cmd;
    in >> cmd;
    const int cid = SLSMainConnectionID();
    if (cmd == "ping") return "pong hyprmac-sa " + std::to_string(kVersion);
    if (cmd == "hide" || cmd == "show") {
        int n = 0;
        in >> n;
        CFTypeRef tx = SLSTransactionCreate(cid);
        for (int i = 0; i < n && i < 256; ++i) {
            uint32_t wid = 0;
            in >> wid;
            if (cmd == "show") {
                CGRect real;
                if (SLSGetWindowBounds(cid, wid, &real) == kCGErrorSuccess) SLSTransactionSetWindowTransform(tx, wid, 0, 0, placeIn(real, real));
            }
            SLSTransactionSetWindowSystemAlpha(tx, wid, cmd == "hide" ? 0.0f : 1.0f);
        }
        SLSTransactionCommit(tx, 0);
        CFRelease(tx);
        return "ok";
    }
    if (cmd == "swap_in" || cmd == "swap_out") {
        int n = 0;
        in >> n;
        CFTypeRef tx = SLSTransactionCreate(cid);
        for (int i = 0; i < n && i < 256; ++i) {
            uint32_t proxy = 0, wid = 0;
            in >> proxy >> wid;
            if (cmd == "swap_in") {
                SLSTransactionOrderWindowGroup(tx, proxy, 1, wid); // proxy directly above the real window
                SLSTransactionSetWindowSystemAlpha(tx, wid, 0);
            } else {
                SLSTransactionSetWindowSystemAlpha(tx, wid, 1.0f);
                SLSTransactionOrderWindowGroup(tx, proxy, 0, wid); // take the proxy out
            }
        }
        SLSTransactionCommit(tx, 0);
        CFRelease(tx);
        return "ok";
    }
    if (cmd == "live") return runLive(in);
    return "error unknown command";
}

static void* serve(void* arg) {
    int fd = (int)(intptr_t)arg;
    while (true) {
        int c = accept(fd, nullptr, nullptr);
        if (c < 0) continue;
        std::string line;
        char        buf[16384];
        ssize_t     n;
        while ((n = read(c, buf, sizeof(buf))) > 0) {
            line.append(buf, n);
            if (line.find('\n') != std::string::npos) break;
        }
        // each connection gets its own thread so a long "live" animation never blocks hide/show
        std::string* req = new std::string(line);
        pthread_t    t;
        struct Job { int c; std::string* req; };
        auto* job = new Job{c, req};
        pthread_create(&t, nullptr, [](void* p) -> void* {
            auto*       j     = (Job*)p;
            std::string reply = handle(*j->req) + "\n";
            (void)!write(j->c, reply.data(), reply.size());
            close(j->c);
            delete j->req;
            delete j;
            return nullptr;
        }, job);
        pthread_detach(t);
    }
    return nullptr;
}

__attribute__((constructor)) static void hyprmacSaLoad() {
    const char* user = getenv("USER");
    if (!user) return;
    std::string path = std::string("/tmp/hyprmac-sa_") + user + ".socket";
    int         fd   = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) return;
    sockaddr_un a{};
    a.sun_family = AF_UNIX;
    snprintf(a.sun_path, sizeof(a.sun_path), "%s", path.c_str());
    unlink(path.c_str());
    if (bind(fd, (sockaddr*)&a, sizeof(a)) != 0 || chmod(path.c_str(), 0600) != 0 || listen(fd, 16) != 0) {
        close(fd);
        return;
    }
    pthread_t t;
    pthread_create(&t, nullptr, serve, (void*)(intptr_t)fd);
    pthread_detach(t);
    NSLog(@"[hyprmac-sa] listening on %s", path.c_str());
}
