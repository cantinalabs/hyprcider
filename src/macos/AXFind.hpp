#pragma once
#include "core/Types.hpp"
#import <ApplicationServices/ApplicationServices.h>
#include <map>
#include <set>

namespace hm {
// accessibility elements for these windows and the caller releases them
// apps only list windows on the current desktop but search finds the rest by trying ids
std::map<WindowID, AXUIElementRef> axWindows(AXUIElementRef app, pid_t pid, const std::set<WindowID>& wanted, bool search);
} // namespace hm
