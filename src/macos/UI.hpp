#pragma once
// Small helpers the settings window and the welcome guide share.
#include <string>
#import <AppKit/AppKit.h>

NSString* ns(const std::string& s);
void      onAction(id control, void (^block)(id)); // target/action with a block
