#pragma once
// Frame timing for one animated retile. Shared by the daemon (snapshot method)
// and the Dock payload (live method) so both are measured the same way.
#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>

namespace hm {

struct FrameStats {
    std::string         method;          // "live" or "snapshot"
    int                 windows      = 0;
    double              requestedMs  = 0; // from the animation= line
    double              actualMs     = 0; // first frame to last frame
    double              setupMs      = 0; // request to first animated frame
    double              hiddenMs     = 0; // live: time the real window was invisible while resizing
    double              refreshHz    = 60;
    double              endJumpPx    = 0; // largest gap between the last animated rect and the real frame
    std::vector<double> intervalsMs;     // time between consecutive frame callbacks
    std::vector<double> commitMs;        // time each frame's WindowServer transaction took

    double periodMs() const { return 1000.0 / (refreshHz > 0 ? refreshHz : 60); }
    // A frame counts as dropped when its callback came 1.5 periods or more after the last
    // one, or when committing it took longer than a whole period.
    int dropped() const {
        int d = 0;
        for (double i : intervalsMs) if (i >= 1.5 * periodMs()) d += (int)(i / periodMs() + 0.5) - 1;
        for (double c : commitMs) if (c > periodMs()) ++d;
        return d;
    }
    static double pct(std::vector<double> v, double p) {
        if (v.empty()) return 0;
        std::sort(v.begin(), v.end());
        size_t i = (size_t)std::min<double>(v.size() - 1, p / 100.0 * (v.size() - 1) + 0.5);
        return v[i];
    }
    bool smooth() const { return dropped() == 0 && endJumpPx <= 2.0; }

    std::string json() const {
        char b[768];
        std::snprintf(b, sizeof(b),
                      "{\"method\": \"%s\", \"windows\": %d, \"refreshHz\": %.1f, \"frames\": %zu, \"dropped\": %d, \"smooth\": %s, "
                      "\"intervalP50Ms\": %.2f, \"intervalP95Ms\": %.2f, \"intervalMaxMs\": %.2f, \"commitP95Ms\": %.2f, "
                      "\"requestedMs\": %.0f, \"actualMs\": %.1f, \"setupMs\": %.1f, \"hiddenMs\": %.1f, \"endJumpPx\": %.1f}",
                      method.c_str(), windows, refreshHz, intervalsMs.size() + (intervalsMs.empty() ? 0 : 1), dropped(), smooth() ? "true" : "false",
                      pct(intervalsMs, 50), pct(intervalsMs, 95), pct(intervalsMs, 100), pct(commitMs, 95), requestedMs, actualMs, setupMs,
                      hiddenMs, endJumpPx);
        return b;
    }
    static const char* csvHeader() {
        return "method,windows,refresh_hz,frames,dropped,interval_p50_ms,interval_p95_ms,interval_max_ms,commit_p95_ms,requested_ms,actual_ms,setup_ms,hidden_ms,end_jump_px\n";
    }
    std::string csvRow() const {
        char b[512];
        std::snprintf(b, sizeof(b), "%s,%d,%.1f,%zu,%d,%.2f,%.2f,%.2f,%.2f,%.0f,%.1f,%.1f,%.1f,%.1f\n", method.c_str(), windows, refreshHz,
                      intervalsMs.size() + 1, dropped(), pct(intervalsMs, 50), pct(intervalsMs, 95), pct(intervalsMs, 100), pct(commitMs, 95),
                      requestedMs, actualMs, setupMs, hiddenMs, endJumpPx);
        return b;
    }
};

} // namespace hm
