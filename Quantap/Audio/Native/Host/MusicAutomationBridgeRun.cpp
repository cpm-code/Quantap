#import "MusicAutomationBridge.h"

#import <AppKit/AppKit.h>
#import <Foundation/Foundation.h>

#include <cstring>
#include <mutex>
#include <signal.h>

namespace {

bool isAppleMusicRunning() {
    NSArray<NSRunningApplication*>* apps =
        [NSRunningApplication runningApplicationsWithBundleIdentifier:@"com.apple.Music"];
    for (NSRunningApplication* app in apps) {
        if (!app.isTerminated &&
            app.activationPolicy == NSApplicationActivationPolicyRegular &&
            app.processIdentifier > 0 &&
            kill(app.processIdentifier, 0) == 0) {
            return true;
        }
    }
    return false;
}

} // namespace

QuantapMusicAutomationScriptRun quantap_music_automation_run(
    const char* source,
    char* value_out,
    size_t value_cap) {
    QuantapMusicAutomationScriptRun ran{};
    ran.ok = 0;
    ran.errorNumber = 0;
    if (value_out != nullptr && value_cap > 0) {
        value_out[0] = '\0';
    }
    if (source == nullptr) {
        ran.errorNumber = -1;
        return ran;
    }
    // Apple's default OSA component is not thread-safe across concurrent NSAppleScript instances.
    static std::mutex sOSAMu;
    std::lock_guard<std::mutex> osaLock(sOSAMu);
    @autoreleasepool {
        NSString* src = [NSString stringWithUTF8String:source];
        if (src == nil) {
            ran.errorNumber = -1;
            return ran;
        }
        // Prevent NSAppleScript from relaunching Apple Music after quit.
        if ([src rangeOfString:@"\"Music\""].location != NSNotFound && !isAppleMusicRunning()) {
            ran.errorNumber = -600;
            return ran;
        }
        if ([src rangeOfString:@"with timeout" options:NSCaseInsensitiveSearch].location == NSNotFound) {
            src = [NSString stringWithFormat:@"with timeout of 5 seconds\n%@\nend timeout", src];
        }
        static NSMutableDictionary<NSString*, NSAppleScript*>* sCache = nil;
        static dispatch_once_t once;
        dispatch_once(&once, ^{
          sCache = [[NSMutableDictionary alloc] init];
        });
        NSAppleScript* script = sCache[src];
        if (script == nil) {
            script = [[NSAppleScript alloc] initWithSource:src];
            if (script != nil && sCache.count < 32) {
                sCache[src] = script;
            }
        }
        if (script == nil) {
            ran.errorNumber = -1;
            return ran;
        }
        NSDictionary* error = nil;
        NSAppleEventDescriptor* result = [script executeAndReturnError:&error];
        if (error != nil) {
            NSNumber* number = error[NSAppleScriptErrorNumber];
            ran.errorNumber = number != nil ? number.intValue : -1;
            ran.ok = 0;
            return ran;
        }
        ran.ok = 1;
        if (value_out != nullptr && value_cap > 0 && result != nil) {
            NSString* value = result.stringValue;
            if (value != nil) {
                NSString* trimmed = [value
                    stringByTrimmingCharactersInSet:
                        [NSCharacterSet whitespaceAndNewlineCharacterSet]];
                const char* utf8 = trimmed.UTF8String;
                if (utf8 != nullptr) {
                    std::strncpy(value_out, utf8, value_cap - 1);
                    value_out[value_cap - 1] = '\0';
                }
            }
        }
        return ran;
    }
}
