#pragma once
// private skylight calls with the signatures from yabai
#import <ApplicationServices/ApplicationServices.h>
#import <CoreGraphics/CoreGraphics.h>

extern "C" {
AXError      _AXUIElementGetWindow(AXUIElementRef ref, uint32_t* wid);
int          SLSMainConnectionID(void);
CGError      SLSNewConnection(int zero, int* cid);
CGError      SLSReleaseConnection(int cid);
CGError      SLSGetWindowBounds(int cid, uint32_t wid, CGRect* frame);
CGError      SLSGetWindowLevel(int cid, uint32_t wid, int* level);
int          SLSGetWindowSubLevel(int cid, uint32_t wid);
CGError      SLSDisableUpdate(int cid);
CGError      SLSReenableUpdate(int cid);
CGError      SLSNewWindowWithOpaqueShapeAndContext(int cid, int type, CFTypeRef region, CFTypeRef opaque_shape, int options, uint64_t* tags, float x,
                                                   float y, int tag_size, uint32_t* wid, void* context);
CGError      SLSReleaseWindow(int cid, uint32_t wid);
CGError      SLSSetWindowOpacity(int cid, uint32_t wid, bool opaque);
CGError      SLSSetWindowResolution(int cid, uint32_t wid, double resolution);
CGError      SLSSetWindowAlpha(int cid, uint32_t wid, float alpha);
CGError      SLSSetWindowLevel(int cid, uint32_t wid, int level);
CGError      SLSSetWindowSubLevel(int cid, uint32_t wid, int sub_level);
CGContextRef SLWindowContextCreate(int cid, uint32_t wid, CFDictionaryRef options);
CGError      CGSNewRegionWithRect(CGRect* rect, CFTypeRef* region);
CFTypeRef    CGRegionCreateEmptyRegion(void);
CGError      SLSWindowSetShadowProperties(uint32_t wid, CFDictionaryRef options);
CFTypeRef    SLSTransactionCreate(int cid);
CGError      SLSTransactionCommit(CFTypeRef transaction, int synchronous);
CGError      SLSTransactionSetWindowTransform(CFTypeRef transaction, uint32_t wid, int unknown, int unknown2, CGAffineTransform t);
CFArrayRef   SLSCopyManagedDisplaySpaces(int cid);                               // these work with sip on
CFArrayRef   SLSCopySpacesForWindows(int cid, int selector, CFArrayRef windows);
CFArrayRef   SLSCopyWindowsWithOptionsAndTags(int cid, uint32_t owner, CFArrayRef spaces, uint32_t options, uint64_t* set_tags, uint64_t* clear_tags);
AXUIElementRef _AXUIElementCreateWithRemoteToken(CFDataRef token);
CGError      SLSGetEventPort(int cid, mach_port_t* port);
CGEventRef   SLEventCreateNextEvent(int cid);
CGError      SLSMoveWindow(int cid, uint32_t wid, CGPoint* origin);
CGError      SLSRegisterConnectionNotifyProc(int cid, void (*f)(uint32_t event, void* data, size_t size, void* context, int cid), uint32_t event, void* context);
CGError      SLSRequestNotificationsForWindows(int cid, uint32_t* windows, int count);
CFArrayRef   SLSHWCaptureWindowList(int cid, uint32_t* window_list, int window_count, uint32_t options);
}

// transform that draws the window inside r
inline CGAffineTransform hmPlaceIn(CGRect real, CGRect r) {
    return CGAffineTransformConcat(CGAffineTransformMakeTranslation(-r.origin.x, -r.origin.y),
                                   CGAffineTransformMakeScale(real.size.width / r.size.width, real.size.height / r.size.height));
}
