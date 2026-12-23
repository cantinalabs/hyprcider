#include "LoginItem.hpp"
#import <Foundation/Foundation.h>

namespace hm {

static NSString* const LABEL = @"local.hyprcider.login";
static NSString* fileIn(const std::string& dir) { return [NSString stringWithFormat:@"%s/%@.plist", dir.c_str(), LABEL]; }

std::string launchAgentsDir() { return [[NSHomeDirectory() stringByAppendingPathComponent:@"Library/LaunchAgents"] UTF8String]; }

bool opensAtLogin(const std::string& dir) {
    NSString* me = NSBundle.mainBundle.executablePath.stringByResolvingSymlinksInPath;
    NSArray* runs = [NSDictionary dictionaryWithContentsOfFile:fileIn(dir)][@"ProgramArguments"];
    return [runs isKindOfClass:NSArray.class] && [runs.firstObject isEqual:me]; // ignore other copies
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
        @"StandardErrorPath" : [NSHomeDirectory() stringByAppendingPathComponent:@"Library/Logs/hyprcider.log"],
    };
    return [agent writeToFile:fileIn(dir) atomically:YES];
}

void carryOverLogin(const std::string& dir) {
    NSString* old = [@(dir.c_str()) stringByAppendingPathComponent:@"local.hyprmac.login.plist"];
    if ([NSFileManager.defaultManager fileExistsAtPath:old] && setOpensAtLogin(true, dir)) [NSFileManager.defaultManager removeItemAtPath:old error:nil];
    // the installed app takes over from a build folder
    NSString* folder = NSBundle.mainBundle.bundlePath.stringByResolvingSymlinksInPath.stringByDeletingLastPathComponent;
    NSString* own = [NSHomeDirectory() stringByAppendingPathComponent:@"Applications"].stringByResolvingSymlinksInPath;
    const bool installed = [folder isEqual:@"/Applications"] || [folder isEqual:own];
    if (installed && [NSFileManager.defaultManager fileExistsAtPath:fileIn(dir)] && !opensAtLogin(dir)) setOpensAtLogin(true, dir);
}

} // namespace hm
