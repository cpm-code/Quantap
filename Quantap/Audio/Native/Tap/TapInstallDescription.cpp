#include "TapInstallDescription.h"

#include "PolicyTables.h"

#include <CoreAudio/AudioHardware.h>

#import <CoreAudio/CATapDescription.h>
#import <Foundation/Foundation.h>

#include <cstring>

const char* const quantap_tap_install_tap_uuid_defaults_key = "quantap.processTap.uuid";
const char* const quantap_tap_install_aggregate_uid_defaults_key = "quantap.processTap.aggregateUID";

namespace {

void copyNSString(NSString* value, char* out, size_t cap) {
    if (out == nullptr || cap == 0) {
        return;
    }
    out[0] = '\0';
    if (value == nil || value.length == 0) {
        return;
    }
    const char* utf8 = value.UTF8String;
    if (utf8 == nullptr) {
        return;
    }
    std::strncpy(out, utf8, cap - 1);
    out[cap - 1] = '\0';
}

} // namespace

extern "C" {

void quantap_tap_install_store_tap_uuid(char* out, size_t cap, int rotate) {
    if (out == nullptr || cap == 0) {
        return;
    }
    NSString* key = [NSString stringWithUTF8String:quantap_tap_install_tap_uuid_defaults_key];
    NSString* value = nil;
    if (rotate == 0) {
        NSString* found = [[NSUserDefaults standardUserDefaults] stringForKey:key];
        if (found.length > 0 && [[NSUUID alloc] initWithUUIDString:found] != nil) {
            value = found;
        }
    }
    if (value == nil) {
        value = [[NSUUID UUID] UUIDString];
        [[NSUserDefaults standardUserDefaults] setObject:value forKey:key];
    }
    copyNSString(value, out, cap);
}

void quantap_tap_install_store_aggregate_uid(char* out, size_t cap, int rotate) {
    if (out == nullptr || cap == 0) {
        return;
    }
    NSString* key = [NSString stringWithUTF8String:quantap_tap_install_aggregate_uid_defaults_key];
    NSString* value = nil;
    if (rotate == 0) {
        NSString* found = [[NSUserDefaults standardUserDefaults] stringForKey:key];
        if (found.length > 0) {
            value = found;
        }
    }
    if (value == nil) {
        value = [[NSUUID UUID] UUIDString];
        [[NSUserDefaults standardUserDefaults] setObject:value forKey:key];
    }
    copyNSString(value, out, cap);
}

void* quantap_tap_install_create_description(const QuantapTapInstallDescriptionInput* input) {
    if (input == nullptr || input->tapUUIDUtf8 == nullptr || input->tapUUIDUtf8[0] == '\0') {
        return nullptr;
    }
    QuantapTapInstallDescriptionFacts facts{};
    if (quantap_tap_install_description_facts(input, &facts) == 0) {
        return nullptr;
    }
    NSString* uuid = [NSString stringWithUTF8String:input->tapUUIDUtf8];
    if (uuid == nil || [[NSUUID alloc] initWithUUIDString:uuid] == nil) {
        return nullptr;
    }
    if (facts.stream0 == 0) {
        return nullptr;
    }
    NSString* mixUID = [NSString stringWithUTF8String:input->mixDumpDeviceUID];
    CATapDescription* description =
        [[CATapDescription alloc] initWithProcesses:@[ @(input->process) ]
                                       andDeviceUID:mixUID
                                         withStream:0];
    if (description == nil) {
        return nullptr;
    }
    [description setUUID:[[NSUUID alloc] initWithUUIDString:uuid]];
    const char* name = input->displayName != nullptr && input->displayName[0] != '\0'
                           ? input->displayName
                           : "Quantap Music";
    [description setName:[NSString stringWithUTF8String:name]];
    [description setPrivate:YES];
    [description setExclusive:NO];
    [description setMuteBehavior:facts.muteBehavior == quantapTapInstallMuteUnmuted ? CATapUnmuted
                                                                                    : CATapMuted];
    return (__bridge_retained void*)description;
}

void quantap_tap_install_release_description(void* description) {
    if (description == nullptr) {
        return;
    }
    (void)(__bridge_transfer CATapDescription*)description;
}

CFDictionaryRef quantap_tap_install_create_aggregate_dict(
    const char* tapUUIDUtf8,
    const char* aggregateUIDUtf8) {
    if (tapUUIDUtf8 == nullptr || tapUUIDUtf8[0] == '\0' || aggregateUIDUtf8 == nullptr ||
        aggregateUIDUtf8[0] == '\0') {
        return nullptr;
    }
    NSString* tapUID = [NSString stringWithUTF8String:tapUUIDUtf8];
    NSString* aggregateUID = [NSString stringWithUTF8String:aggregateUIDUtf8];
    if (tapUID == nil || aggregateUID == nil) {
        return nullptr;
    }
    CFStringRef keys[6] = {
        CFSTR(kAudioAggregateDeviceNameKey),
        CFSTR(kAudioAggregateDeviceUIDKey),
        CFSTR(kAudioAggregateDeviceIsPrivateKey),
        CFSTR(kAudioAggregateDeviceIsStackedKey),
        CFSTR(kAudioAggregateDeviceTapAutoStartKey),
        CFSTR(kAudioAggregateDeviceTapListKey)};
    CFStringRef subKeys[2] = {
        CFSTR(kAudioSubTapUIDKey),
        CFSTR(kAudioSubTapDriftCompensationKey)};
    CFTypeRef subVals[2] = {(__bridge CFStringRef)tapUID, kCFBooleanFalse};
    CFDictionaryRef sub = CFDictionaryCreate(
        kCFAllocatorDefault,
        (const void**)subKeys,
        (const void**)subVals,
        2,
        &kCFTypeDictionaryKeyCallBacks,
        &kCFTypeDictionaryValueCallBacks);
    CFArrayRef list = CFArrayCreate(kCFAllocatorDefault, (const void**)&sub, 1, &kCFTypeArrayCallBacks);
    CFRelease(sub);
    CFTypeRef vals[6] = {
        CFSTR("Quantap Source"),
        (__bridge CFStringRef)aggregateUID,
        kCFBooleanTrue,
        kCFBooleanFalse,
        kCFBooleanFalse,
        list};
    CFDictionaryRef dict = CFDictionaryCreate(
        kCFAllocatorDefault,
        (const void**)keys,
        (const void**)vals,
        6,
        &kCFTypeDictionaryKeyCallBacks,
        &kCFTypeDictionaryValueCallBacks);
    CFRelease(list);
    return dict;
}

int quantap_tap_install_bind_kind(int hasLoopbackUID, int permitBindStream0) {
    if (hasLoopbackUID != 0 && permitBindStream0 != 0) {
        return quantapTapInstallBindDeviceStream;
    }
    return quantapTapInstallBindNone;
}

int quantap_tap_install_mute_behavior(int muteMixdownWhenNoStream0) {
    return muteMixdownWhenNoStream0 != 0 ? quantapTapInstallMuteMuted : quantapTapInstallMuteUnmuted;
}

int quantap_tap_install_description_facts(
    const QuantapTapInstallDescriptionInput* input,
    QuantapTapInstallDescriptionFacts* out) {
    if (input == nullptr || out == nullptr) {
        return 0;
    }
    *out = {};
    const int bind = quantap_tap_install_bind_kind(input->hasLoopbackUID, input->permitBindStream0);
    const int hasUID = input->mixDumpDeviceUID != nullptr && input->mixDumpDeviceUID[0] != '\0';
    const int stream0 = bind == quantapTapInstallBindDeviceStream && hasUID ? 1 : 0;
    out->stream0 = stream0;
    out->isMixdown = 0;
    out->muteBehavior =
        quantap_tap_install_mute_behavior(input->muteMixdownWhenNoStream0);
    return stream0 != 0 ? 1 : 0;
}

} // extern "C"
