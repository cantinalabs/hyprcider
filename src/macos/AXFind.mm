#include "AXFind.hpp"
#include "SkyLight.h"
#include <cstring>

namespace hm {

static bool isWindow(AXUIElementRef el) {
    CFTypeRef v = nullptr;
    if (AXUIElementCopyAttributeValue(el, kAXRoleAttribute, &v) != kAXErrorSuccess || !v) return false;
    const bool yes = CFEqual(v, kAXWindowRole);
    CFRelease(v);
    return yes;
}

std::map<WindowID, AXUIElementRef> axWindows(AXUIElementRef app, pid_t pid, const std::set<WindowID>& wanted, bool search) {
    std::map<WindowID, AXUIElementRef> out;
    CFTypeRef v = nullptr;
    AXUIElementCopyAttributeValue(app, kAXWindowsAttribute, &v);
    if (v) {
        for (CFIndex i = 0; i < CFArrayGetCount((CFArrayRef)v); ++i) {
            AXUIElementRef win = (AXUIElementRef)CFArrayGetValueAtIndex((CFArrayRef)v, i);
            uint32_t wid = 0;
            if (_AXUIElementGetWindow(win, &wid) == kAXErrorSuccess && wanted.contains(wid) && !out.contains(wid)) out[wid] = (AXUIElementRef)CFRetain(win);
        }
        CFRelease(v);
    }
    const auto began = CFAbsoluteTimeGetCurrent();
    for (uint64_t n = 0; search && n < 2000 && out.size() < wanted.size() && CFAbsoluteTimeGetCurrent() - began < 0.06; ++n) {
        uint8_t       token[20] = {};
        const int32_t magic = 0x636f636f; // coco
        memcpy(token, &pid, 4);
        memcpy(token + 8, &magic, 4);
        memcpy(token + 12, &n, 8);
        CFDataRef      data = CFDataCreate(nullptr, token, sizeof token);
        AXUIElementRef el   = _AXUIElementCreateWithRemoteToken(data);
        CFRelease(data);
        if (!el) break;
        uint32_t wid = 0;
        // buttons have window ids too
        if (_AXUIElementGetWindow(el, &wid) == kAXErrorSuccess && wanted.contains(wid) && !out.contains(wid) && isWindow(el)) out[wid] = el;
        else CFRelease(el);
    }
    return out;
}

} // namespace hm
