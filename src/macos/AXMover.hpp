#pragma once
#include "core/Backend.hpp"
#import <ApplicationServices/ApplicationServices.h>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>

namespace hm {

// Moves and animates windows with nothing but Accessibility, so it works with
// SIP fully on. Every app gets its own serial queue: each display refresh the
// queue sets the next frame of the app's moving windows. A slow app only drops
// its own frames, and the main thread (keys, mouse) never waits for an app.
class AXMover {
  public:
    // Runs on the main queue once a window has stopped: what we asked for and what the app did.
    using Settled = std::function<void(WindowID, const Box& asked, const Box& got)>;
    // Also on the main queue: a window that is about to shrink can't get below these (0 = it can).
    using Refused = std::function<void(WindowID, double minW, double minH)>;
    AXMover(Settled s, Refused r) : m_settled(std::move(s)), m_refused(std::move(r)) {}

    struct Target {
        WindowID           id  = 0;
        pid_t              pid = 0;
        AXUIElementRef     win = nullptr, app = nullptr;
        Box                from, to;       // an empty `from` starts at `to`
        Box                bounds;         // the usable part of the monitor `to` is on
        std::optional<Box> park;           // jump here (position only) when the move ends
        double             hz = 60;
        bool               report = true;  // check the final size and call Settled
    };
    // Starts, retargets (from wherever the window is now) or, with spec disabled, places at once.
    void        start(const Target& t, const AnimationSpec& spec);
    bool        busy(WindowID id);
    void        forget(WindowID id);
    void        finishAll(int timeoutMs);  // jump every move to its end and wait for it
    // Check a window somebody else placed.
    void        verify(WindowID id, pid_t pid, AXUIElementRef win, const Box& asked, const Box& bounds);
    std::string statsJson();

    static Box  read(AXUIElementRef win);
    static void place(AXUIElementRef win, AXUIElementRef app, const Box& b, const Box& bounds); // synchronous

  private:
    struct Item {
        AXUIElementRef     win = nullptr;
        Box                from, to, now, bounds;
        std::vector<double> samples;
        double             durationMs = 0;
        uint64_t           start = 0, gen = 0;
        std::optional<Box> park;
        bool               active = false, report = true;
        Box                sent; // last frame given to the app
        bool               hasSent = false;
        bool               probe = false;            // find out first whether the app allows `to`
        double             okW = 1e9, okH = 1e9;     // smallest size it is known to accept
    };
    struct Worker {
        dispatch_queue_t         queue = nil;
        AXUIElementRef           app   = nullptr;
        std::map<WindowID, Item> items;
        bool                     running = false;
        double                   hz = 60;
    };
    void run(std::shared_ptr<Worker> w);
    void probe(std::shared_ptr<Worker> w, WindowID id, AXUIElementRef win, const Box& to, const Box& bounds);
    void check(std::shared_ptr<Worker> w, WindowID id, uint64_t gen, AXUIElementRef win, Box asked, Box bounds, int attempt);
    std::shared_ptr<Worker> worker(pid_t pid);

    Settled                                 m_settled;
    Refused                                 m_refused;
    std::mutex                              m_mutex;
    std::map<pid_t, std::shared_ptr<Worker>> m_workers;
    std::map<WindowID, pid_t>               m_owner;
    uint64_t                                m_gen = 0;
    int                                     m_runs = 0, m_lastFrames = 0;
    double                                  m_lastMs = 0, m_lastWorstMs = 0;
};

} // namespace hm
