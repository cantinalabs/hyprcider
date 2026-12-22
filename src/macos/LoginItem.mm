#include "LoginItem.hpp"
#import <Foundation/Foundation.h>

namespace hm {

static NSString* const LABEL = @"local.hyprmac.login";
static NSString* fileIn(const std::string& dir) { return [NSString stringWithFormat:@"%s/%@.plist", dir.c_str(), LABEL]; }

std::string launchAgentsDir() { return [[NSHomeDirectory() stringByAppendingPathComponent:@"Library/LaunchAgents"] UTF8String]; }

bool opensAtLogin(const std::string& dir) {
    NSString* me = NSBundle.mainBundle.executablePath.stringByResolvingSymlinksInPath;
    NSArray* runs = [NSDictionary dictionaryWithContentsOfFile:fileIn(dir)][@"ProgramArguments"];
    return [runs isKindOfClass:NSArray.class] && [runs.firstObject isEqual:me]; // another copy's doesn't count
}

bool setOpensAtLogin(bool on, const std::string& dir) {
    NSFileManager* fm = NSFileManager.defaultManager;
    if (!on) return ![fm fileExistsAtPath:fileIn(dir)] || [fm removeItemAtPath:fileIn(dir) error:nil];
    [fm createDirectoryAtPath:@(dir.c_str()) withIntermediateDirectories:YES attributes:nil error:nil];
    NSDictionary* agent = @{
        @"Label" : LABEL,
        @"ProgramArguments" : @[NSBundle.mainBundle.executablePath.stringByResolvingSymlinksInPath],
        @"RunAtLoad" : @YES,
        @"LimitLoadToSessionType" : @"Aqua",
        @"ProcessType" : @"Interactive",
        @"StandardErrorPath" : [NSHomeDirectory() stringByAppendingPathComponent:@"Library/Logs/hyprmac.log"],
    };
    return [agent writeToFile:fileIn(dir) atomically:YES];
}

} // namespace hm
