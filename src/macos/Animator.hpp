#pragma once
#include "SAClient.hpp"
#include "common/FrameStats.hpp"
#include "core/Backend.hpp"
#include <deque>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace hm {

// Animates a retile the two ways the plan calls for, and measures each:
//   snapshot  yabai's method: capture each window, show the picture in a proxy
//             window, hide the real one through Dock, move every proxy together
//             on each display refresh, set the real frame once, swap back.
//   live      Hyprland's look: set the real frame first, then have Dock draw the
//             live window scaled from its old rectangle to the new one, so the
//             content stays live during the move.
// Without the Dock payload both fall back to placing windows directly.
class Animator {
  public:
    using SetFrame = std::function<void(WindowID, const Box&)>; // Accessibility move+resize

    Animator(SAClient& sa, SetFrame setFrame);
    void animate(const std::vector<FrameChange>& changes, const AnimationSpec& spec, const Bezier& curve, const std::string& method);
    bool busy(WindowID id) const { return m_busy.contains(id); }
    void restoreAll(const std::vector<WindowID>& ids); // never leave a window hidden or scaled

    std::string              lastJson() const { return m_history.empty() ? "{}" : m_history.back(); }
    const std::deque<std::string>& history() const { return m_history; }
    std::string              summary() const;
    std::string              logPath() const { return m_logPath; }

  private:
    void snap(const std::vector<FrameChange>& c);
    void runSnapshot(const std::vector<FrameChange>& c, const AnimationSpec& spec, const Bezier& curve);
    void runLive(const std::vector<FrameChange>& c, const AnimationSpec& spec, const Bezier& curve);
    void finished(const std::vector<WindowID>& ids, const std::string& json);
    void record(const std::string& json);

    SAClient&                                 m_sa;
    SetFrame                                  m_setFrame;
    std::set<WindowID>                        m_busy;
    std::map<WindowID, FrameChange>           m_pending; // retargets that arrived mid-animation
    AnimationSpec                             m_pendingSpec;
    Bezier                                    m_pendingCurve;
    std::string                               m_pendingMethod;
    std::deque<std::string>                   m_history;
    std::string                               m_logPath;
};

} // namespace hm
