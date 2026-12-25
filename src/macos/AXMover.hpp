#pragma once
#include "common/Curve.hpp"
#include "core/Backend.hpp"
#import <ApplicationServices/ApplicationServices.h>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace hm {

// moves windows with just accessibility so it works with sip on
// one queue per app so a slow app only slows itself
class AXMover {
  public:
    // called when a window stops
    // refused means it hit its minimum size
    using Settled = std::function<void(WindowID, const Box& asked, const Box& got, bool refused)>;
    // smallest size it can shrink to or 0
    using Refused = std::function<void(WindowID, double minW, double minH)>;
    // it stays smaller than asked even after a few tries
    // fixed means nobody can resize it
    using Limited = std::function<void(WindowID, const Box& asked, const Box& got, bool fixed)>;
    AXMover(Settled s, Refused r, Limited l) : m_settled(std::move(s)), m_refused(std::move(r)), m_limited(std::move(l)) {}

    struct Target {
        WindowID           id  = 0;
        pid_t              pid = 0;
        AXUIElementRef     win = nullptr, app = nullptr;
        Box                from, to;       // empty from means start at to
        Box                bounds;         // usable area of the target monitor
        std::optional<Box> park;           // jump here at the end
        double             hz = 60;
        bool               report = true;  // check the size when done
        std::optional<Strip> strip;        // scrolls along with the others
    };
    // start or retarget a move
    void        start(const std::vector<Target>& all, const AnimationSpec& spec);
    void        start(const Target& t, const AnimationSpec& spec) { start(std::vector{t}, spec); }
    bool        busy(WindowID id);
    void        forget(WindowID id);
    void        finishAll(int timeoutMs);  // finish everything now
    // check a window something else placed
    void        verify(WindowID id, pid_t pid, AXUIElementRef win, const Box& asked, const Box& bounds);
    // run f between resizes
    static bool whileSteady(const std::function<void()>& f);
    std::function<void()> stepped; // can be called from any thread
    std::function<void(WindowID)> landed; // same but while the screen is held so its border shows with it
    std::string statsJson();

    static Box  read(AXUIElementRef win);
    static void place(AXUIElementRef win, AXUIElementRef app, const Box& b, const Box& bounds); // blocks

  private:
    struct Item {
        AXUIElementRef     win = nullptr;
        Box                from, to, now, bounds;
        std::vector<double> samples;
        double             durationMs = 0;
        uint64_t           start = 0, gen = 0;
        std::optional<Box> park;
        std::optional<Strip> strip;              // from and to are places on it
        Glide              gx, gy;               // what is left of the last move
        Box                rest;                 // where it ends up on screen
        Box                along(double ms) const; // place on the strip after that long
        Box                tried, took;          // last size we checked and what we got
        bool               refused = false;
        bool               active = false, report = true;
        Box                sent; // last frame we sent
        bool               hasSent = false;
        bool               plan = false;             // still picking how to move it
        bool               once = false;             // only the position is left
        bool               ours = false;             // from is a real position
        bool               fast = false, late = false; // app keeps up with every frame
        Box                asked, gave;              // last size asked and what we got
        double             okW = 1e9, okH = 1e9;     // smallest size it took
    };
    struct Worker {
        dispatch_queue_t         queue = nil;
        AXUIElementRef           app   = nullptr;
        std::map<WindowID, Item> items;
        bool                     running = false;
        double                   hz = 60;
        int                      heavy = 0; // slow frames in a row
    };
    void startOne(const Target& t, const AnimationSpec& spec, uint64_t beat);
    void run(std::shared_ptr<Worker> w);
    struct Plan { bool once = false, fast = false; Box from, at; double okW = 1e9, okH = 1e9; };
    Plan plan(WindowID id, AXUIElementRef win, const Item& it);
    void check(std::shared_ptr<Worker> w, WindowID id, uint64_t gen, AXUIElementRef win, Box asked, Box bounds, int attempt);
    std::shared_ptr<Worker> worker(pid_t pid);

    Settled                                 m_settled;
    Refused                                 m_refused;
    Limited                                 m_limited;
    std::mutex                              m_mutex;
    std::map<pid_t, std::shared_ptr<Worker>> m_workers;
    std::map<WindowID, pid_t>               m_owner;
    uint64_t                                m_gen = 0;
    int                                     m_runs = 0, m_lastFrames = 0;
    double                                  m_lastMs = 0, m_lastWorstMs = 0;
};

} // namespace hm
