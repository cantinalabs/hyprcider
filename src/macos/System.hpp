#pragma once
#include "core/Health.hpp"
#include <functional>
#include <string>

namespace hm {
class WindowManager;
SystemFacts systemFacts();
void        watchAttention(std::function<void(pid_t)> asks);
bool        macosTakesSwipe(int fingers, bool sideways); // macos uses this trackpad swipe itself
std::string loginKey();                                  // changes with every login
std::string supportDir();                                // where we keep our own files
void        fixProblem(const Problem& p);                // opens the place to fix it
std::string integrationsDir();                           // what we install into other apps, empty outside the app
void        openFile(const std::string& path);           // in an editor
void        saveDiagnostics(WindowManager& wm);          // and shows it in finder
} // namespace hm
