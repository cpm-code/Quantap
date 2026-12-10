#pragma once

#include "FixedText.hpp"

#include <CoreAudio/AudioHardware.h>
#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/IOKitLib.h>

#include <cstdint>
#include <cstring>

namespace quantap::hal {

inline int ioClassOf(io_object_t object, char* out, int cap) {
    if (!out || cap <= 0) return 0;
    out[0] = '\0';
    io_name_t cls{};
    if (!object || IOObjectGetClass(object, cls) != KERN_SUCCESS) return 0;
    copyCStrSigned(out, cap, cls);
    return out[0] ? 1 : 0;
}

inline void ioPropString(io_registry_entry_t entry, CFStringRef key, char* out, int cap) {
    if (!out || cap <= 0) return;
    out[0] = '\0';
    if (!entry || !key) return;
    CFTypeRef value = IORegistryEntryCreateCFProperty(entry, key, kCFAllocatorDefault, 0);
    if (!value) return;
    if (CFGetTypeID(value) == CFStringGetTypeID()) {
        CFStringGetCString(static_cast<CFStringRef>(value), out, cap, kCFStringEncodingUTF8);
    }
    CFRelease(value);
}

inline uint32_t ioPropU32(io_registry_entry_t entry, CFStringRef key) {
    if (!entry || !key) return 0;
    CFTypeRef value = IORegistryEntryCreateCFProperty(entry, key, kCFAllocatorDefault, 0);
    uint32_t number = 0;
    if (value) {
        if (CFGetTypeID(value) == CFNumberGetTypeID()) {
            CFNumberGetValue(static_cast<CFNumberRef>(value), kCFNumberSInt32Type, &number);
        }
        CFRelease(value);
    }
    return number;
}

inline int ioPropInt(io_registry_entry_t entry, CFStringRef key, int* out) {
    if (!entry || !key || !out) return 0;
    CFTypeRef value = IORegistryEntryCreateCFProperty(entry, key, kCFAllocatorDefault, 0);
    if (!value) return 0;
    int number = 0;
    int ok = 0;
    if (CFGetTypeID(value) == CFNumberGetTypeID()) {
        ok = CFNumberGetValue(static_cast<CFNumberRef>(value), kCFNumberSInt32Type, &number) ? 1 : 0;
    } else if (CFGetTypeID(value) == CFDataGetTypeID()) {
        const CFDataRef data = static_cast<CFDataRef>(value);
        if (CFDataGetLength(data) >= 1) {
            number = CFDataGetBytePtr(data)[0];
            ok = 1;
        }
    }
    CFRelease(value);
    if (ok) *out = number;
    return ok;
}

inline int ioFirstIntProp(io_registry_entry_t entry, CFStringRef a, CFStringRef b) {
    int number = 0;
    if (ioPropInt(entry, a, &number) || ioPropInt(entry, b, &number)) return number;
    return 0;
}

inline int ioPropBool(io_registry_entry_t entry, CFStringRef key) {
    if (!entry || !key) return 0;
    CFTypeRef value = IORegistryEntryCreateCFProperty(entry, key, kCFAllocatorDefault, 0);
    int yes = 0;
    if (value) {
        if (CFGetTypeID(value) == CFBooleanGetTypeID()) {
            yes = CFBooleanGetValue(static_cast<CFBooleanRef>(value)) ? 1 : 0;
        }
        CFRelease(value);
    }
    return yes;
}

inline int isUSBInterface(io_registry_entry_t entry) {
    return (IOObjectConformsTo(entry, "IOUSBHostInterface") || IOObjectConformsTo(entry, "IOUSBInterface"))
               ? 1
               : 0;
}

inline int copyDeviceCFStringProp(
    AudioObjectID device, AudioObjectPropertySelector selector, char* out, int cap) {
    if (!out || cap <= 0 || device == 0) return 0;
    out[0] = '\0';
    AudioObjectPropertyAddress address = {
        selector, kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain};
    CFStringRef value = nullptr;
    UInt32 size = static_cast<UInt32>(sizeof(CFStringRef));
    if (AudioObjectGetPropertyData(device, &address, 0, nullptr, &size, &value) != noErr || !value) {
        return 0;
    }
    CFStringGetCString(value, out, cap, kCFStringEncodingUTF8);
    CFRelease(value);
    return out[0] ? 1 : 0;
}

inline int copyDeviceUID(AudioObjectID device, char* out, int cap) {
    return copyDeviceCFStringProp(device, kAudioDevicePropertyDeviceUID, out, cap);
}

inline io_service_t findIOAudioEngineForUID(const char* uid) {
    if (!uid || !uid[0]) return 0;
    io_iterator_t iterator = 0;
    if (IOServiceGetMatchingServices(kIOMainPortDefault, IOServiceMatching("IOAudioEngine"), &iterator) !=
        KERN_SUCCESS) {
        return 0;
    }
    io_service_t found = 0;
    io_service_t service = 0;
    while ((service = IOIteratorNext(iterator))) {
        char value[256];
        ioPropString(service, CFSTR("IOAudioEngineGlobalUniqueID"), value, sizeof(value));
        if (!value[0]) ioPropString(service, CFSTR("uniqueID"), value, sizeof(value));
        if (value[0] && std::strcmp(value, uid) == 0) {
            found = service;
            break;
        }
        IOObjectRelease(service);
    }
    IOObjectRelease(iterator);
    return found;
}

} // namespace quantap::hal
