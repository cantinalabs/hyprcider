#pragma once
// shared ui helpers
#include <string>
#import <AppKit/AppKit.h>

NSString* ns(const std::string& s);
void      onAction(id control, void (^block)(id)); // target action with a block
