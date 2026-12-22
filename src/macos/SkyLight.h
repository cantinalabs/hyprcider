#pragma once
// Private SkyLight / HIServices calls. Signatures match those yabai (MIT) uses.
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
CFArrayRef   SLSCopyManagedDisplaySpaces(int cid);                               // reading these works with SIP on
CFArrayRef   SLSCopySpacesForWindows(int cid, int selector, CFArrayRef windows);
CFArrayRef   SLSCopyWindowsWithOptionsAndTags(int cid, uint32_t owner, CFArrayRef spaces, uint32_t options, uint64_t* set_tags, uint64_t* clear_tags);
AXUIElementRef _AXUIElementCreateWithRemoteToken(CFDataRef token);
CFArrayRef   SLSHWCaptureWindowList(int cid, uint32_t* window_list, int window_count, uint32_t options);
}

// screen -> window space transform that draws a window whose real frame is `real` inside `r`
inline CGAffineTransform hmPlaceIn(CGRect real, CGRect r) {
    return CGAffineTransformConcat(CGAffineTransformMakeTranslation(-r.origin.x, -r.origin.y),
                                   CGAffineTransformMakeScale(real.size.width / r.size.width, real.size.height / r.size.height));
}
