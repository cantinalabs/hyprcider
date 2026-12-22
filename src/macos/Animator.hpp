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

// the two animation methods that need the dock payload
// snapshot moves a picture of the window
// live scales the real one
class Animator {
  public:
    using SetFrame = std::function<void(WindowID, const Box&)>; // accessibility only

    Animator(SAClient& sa, SetFrame setFrame);
    void animate(const std::vector<FrameChange>& changes, const AnimationSpec& spec, const std::string& method);
    bool busy(WindowID id) const { return m_busy.contains(id); }
    void restoreAll(const std::vector<WindowID>& ids); // never leave a window hidden

    std::string              lastJson() const { return m_history.empty() ? "{}" : m_history.back(); }
    const std::deque<std::string>& history() const { return m_history; }
    std::string              summary() const;
    std::string              logPath() const { return m_logPath; }

  private:
    void snap(const std::vector<FrameChange>& c);
    void runSnapshot(const std::vector<FrameChange>& c, const AnimationSpec& spec);
    void runLive(const std::vector<FrameChange>& c, const AnimationSpec& spec);
    void finished(const std::vector<WindowID>& ids, const std::string& json);
    void record(const std::string& json);

    SAClient&                                 m_sa;
    SetFrame                                  m_setFrame;
    std::set<WindowID>                        m_busy;
    std::map<WindowID, FrameChange>           m_pending; // targets that changed mid animation
    AnimationSpec                             m_pendingSpec;
    std::string                               m_pendingMethod;
    std::deque<std::string>                   m_history;
    std::string                               m_logPath;
};

} // namespace hm
