#pragma once
#include <set>
#include <sys/types.h>

namespace hm {
// a second process that waits for this one to end
// if that was a crash it brings hidden windows back on screen
void startRescue(const std::set<pid_t>& onlyPids);
void endRescue();                          // we quit properly so nothing to do
int  rescueMain(int argc, char** argv);    // the second process
} // namespace hm
