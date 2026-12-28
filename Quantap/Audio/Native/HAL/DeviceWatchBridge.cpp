#include "DeviceWatchBridge.h"
#include "PolicyTablesSourceToSink.h"
#include "HALScopedPropertyListener.hpp"
#include "PresentationTable.hpp"
#include "SerialQueueSources.hpp"
#include "UnfairLock.hpp"

#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/hid/IOHIDDevice.h>
#include <IOKit/hid/IOHIDKeys.h>
#include <IOKit/hid/IOHIDManager.h>

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <new>
#include <strings.h>
#include <vector>

namespace {

struct DeviceWatchState {
    std::atomic<bool> alive{true};
    quantap::support::UnfairLock lock;
    QuantapDeviceWatchCallback callback = nullptr;
    void* context = nullptr;
};

AudioObjectPropertyAddress devicesAddress() {
    return AudioObjectPropertyAddress{
        kAudioHardwarePropertyDevices,
        kAudioObjectPropertyScopeGlobal,
        kAudioObjectPropertyElementMain,
    };
}

void detachDeviceWatch(DeviceWatchState& state) {
    state.alive.store(false, std::memory_order_release);
    quantap::support::UnfairLockGuard guard(state.lock);
    state.callback = nullptr;
    state.context = nullptr;
}

void fireDeviceWatch(const std::shared_ptr<DeviceWatchState>& state) {
    if (!state || !state->alive.load(std::memory_order_acquire)) {
        return;
    }
    QuantapDeviceWatchCallback callback = nullptr;
    void* context = nullptr;
    {
        quantap::support::UnfairLockGuard guard(state->lock);
        callback = state->alive.load(std::memory_order_relaxed) ? state->callback : nullptr;
        context = state->context;
    }
    if (callback != nullptr) {
        quantap_sourcesink_silence_bound_output_if_missing();
        callback(context);
    }
}

} // namespace

struct QuantapDeviceWatch {
    quantap::support::OwnedSerialQueue queue;
    quantap::hal::HALScopedPropertyListener listener;
};

OSStatus quantap_device_watch_start(
    QuantapDeviceWatchCallback callback,
    void* context,
    QuantapDeviceWatch** out_watch) {
    const OSStatus illegal =
        static_cast<OSStatus>(kAudioHardwareIllegalOperationError);
    if (callback == nullptr || out_watch == nullptr) {
        return illegal;
    }
    *out_watch = nullptr;

    auto watchOwned = std::unique_ptr<QuantapDeviceWatch>(new (std::nothrow) QuantapDeviceWatch{});
    if (watchOwned == nullptr) {
        return illegal;
    }
    QuantapDeviceWatch* watch = watchOwned.get();
    if (!watch->queue.create("com.quantap.device-watch")) {
        return illegal;
    }

    auto state = std::make_shared<DeviceWatchState>();
    state->callback = callback;
    state->context = context;
    const OSStatus status = watch->listener.install(
        AudioObjectID(kAudioObjectSystemObject),
        devicesAddress(),
        watch->queue,
        state,
        fireDeviceWatch,
        detachDeviceWatch);
    if (status != noErr) {
        return status;
    }
    *out_watch = watchOwned.release();
    return noErr;
}

OSStatus quantap_device_watch_stop(QuantapDeviceWatch* watch) {
    if (watch == nullptr) {
        return noErr;
    }
    auto owned = std::unique_ptr<QuantapDeviceWatch>(watch);
    return noErr;
}

extern "C" {

int32_t quantap_fiio_hid_vendor_id(void) { return 0x2972; }
int32_t quantap_fiio_hid_ka3_product_id(void) { return 0x53; }

int32_t quantap_fiio_hid_looks_vendor(const uint8_t* desc, int length) {
    return (desc != nullptr && length >= 8 && desc[0] == 0x06 && desc[2] == 0xFF) ? 1 : 0;
}

int32_t quantap_fiio_hid_classify(int32_t usagePage, int32_t usage, const uint8_t* desc, int length) {
    if (usagePage == 0x0C && usage == 1) return 1;
    if (quantap_fiio_hid_looks_vendor(desc, length) != 0) return 2;
    if (usagePage >= 0xFF00) return 2;
    return 0;
}

void quantap_fiio_hid_summary(
    int32_t kind, const char* statusHex, int32_t statusEmpty, char* out, int cap) {
    if (!out || cap <= 0) {
        return;
    }
    switch (kind) {
    case 1: {
        const char* status = statusEmpty != 0 ? "no GET" : (statusHex != nullptr ? statusHex : "");
        std::snprintf(out, static_cast<size_t>(cap),
                      "HID IF2 Consumer Control \u00B7 %s \u00B7 SET ignored \u00B7 filters/gain not on this HID",
                      status);
        break;
    }
    case 2:
        presentationCopy(out, std::size_t(cap), "HID vendor control \u00B7 JA11-style reports");
        break;
    default:
        presentationCopy(out, std::size_t(cap), "FiiO HID not enumerated");
        break;
    }
}

} // extern "C"

namespace {

int hidInt(IOHIDDeviceRef device, CFStringRef key, int fallback, bool* found) {
    if (found) *found = false;
    if (device == nullptr) return fallback;
    CFTypeRef value = IOHIDDeviceGetProperty(device, key);
    if (value == nullptr || CFGetTypeID(value) != CFNumberGetTypeID()) return fallback;
    int n = 0;
    if (!CFNumberGetValue(static_cast<CFNumberRef>(value), kCFNumberIntType, &n)) {
        return fallback;
    }
    if (found) *found = true;
    return n;
}

void hidString(IOHIDDeviceRef device, CFStringRef key, char* buf, int cap) {
    if (!buf || cap <= 0) return;
    buf[0] = '\0';
    if (device == nullptr) return;
    CFTypeRef value = IOHIDDeviceGetProperty(device, key);
    if (value == nullptr || CFGetTypeID(value) != CFStringGetTypeID()) return;
    CFStringGetCString(static_cast<CFStringRef>(value), buf, static_cast<CFIndex>(cap), kCFStringEncodingUTF8);
}

bool productMatches(const char* product, const char* wanted) {
    if (wanted == nullptr || wanted[0] == '\0') {
        return true;
    }
    if (product == nullptr || product[0] == '\0') return false;
    return strcasestr(product, wanted) != nullptr || strcasestr(wanted, product) != nullptr;
}

void fillSnapshot(IOHIDDeviceRef device, QuantapFiiOHIDSnapshot* out) {
    std::memset(out, 0, sizeof(*out));
    out->vendorID = hidInt(device, CFSTR(kIOHIDVendorIDKey), 0, nullptr);
    out->productID = hidInt(device, CFSTR(kIOHIDProductIDKey), 0, nullptr);
    hidString(device, CFSTR(kIOHIDProductKey), out->product, sizeof(out->product));
    out->usagePage = hidInt(device, CFSTR(kIOHIDPrimaryUsagePageKey), 0, nullptr);
    out->usage = hidInt(device, CFSTR(kIOHIDPrimaryUsageKey), 0, nullptr);
    out->maxInput = hidInt(device, CFSTR(kIOHIDMaxInputReportSizeKey), 0, nullptr);
    out->maxOutput = hidInt(device, CFSTR(kIOHIDMaxOutputReportSizeKey), 0, nullptr);
    out->maxFeature = hidInt(device, CFSTR(kIOHIDMaxFeatureReportSizeKey), 0, nullptr);
    CFTypeRef desc = IOHIDDeviceGetProperty(device, CFSTR(kIOHIDReportDescriptorKey));
    if (desc != nullptr && CFGetTypeID(desc) == CFDataGetTypeID()) {
        CFDataRef data = static_cast<CFDataRef>(desc);
        const int n = static_cast<int>(CFDataGetLength(data));
        const int cap = static_cast<int>(sizeof(out->descriptor));
        out->descriptorLen = n < cap ? n : cap;
        if (out->descriptorLen > 0) {
            std::memcpy(out->descriptor, CFDataGetBytePtr(data), static_cast<size_t>(out->descriptorLen));
        }
    }
    out->kind = quantap_fiio_hid_classify(
        out->usagePage, out->usage, out->descriptor, out->descriptorLen);
    if (out->maxOutput > 0 && IOHIDDeviceOpen(device, kIOHIDOptionsTypeNone) == kIOReturnSuccess) {
        const int cap = static_cast<int>(sizeof(out->outputStatus));
        const int want = out->maxOutput < cap ? out->maxOutput : cap;
        CFIndex length = want;
        const IOReturn err = IOHIDDeviceGetReport(
            device, kIOHIDReportTypeOutput, 0, out->outputStatus, &length);
        IOHIDDeviceClose(device, kIOHIDOptionsTypeNone);
        if (err == kIOReturnSuccess && length > 0) {
            out->outputStatusLen = static_cast<int>(std::min<CFIndex>(length, cap));
        }
    }
}

} // namespace

int quantap_fiio_hid_probe(const char* matching_product, QuantapFiiOHIDSnapshot* out) {
    if (out == nullptr) return 0;
    std::memset(out, 0, sizeof(*out));
    IOHIDManagerRef manager = IOHIDManagerCreate(kCFAllocatorDefault, kIOHIDOptionsTypeNone);
    if (manager == nullptr) return 0;
    const int vendor = quantap_fiio_hid_vendor_id();
    CFNumberRef vid = CFNumberCreate(kCFAllocatorDefault, kCFNumberIntType, &vendor);
    CFStringRef keys[] = {CFSTR(kIOHIDVendorIDKey)};
    CFTypeRef values[] = {vid};
    CFDictionaryRef matching = CFDictionaryCreate(
        kCFAllocatorDefault,
        (const void**)keys,
        (const void**)values,
        1,
        &kCFTypeDictionaryKeyCallBacks,
        &kCFTypeDictionaryValueCallBacks);
    IOHIDManagerSetDeviceMatching(manager, matching);
    if (matching) CFRelease(matching);
    if (vid) CFRelease(vid);
    if (IOHIDManagerOpen(manager, kIOHIDOptionsTypeNone) != kIOReturnSuccess) {
        CFRelease(manager);
        return 0;
    }
    CFSetRef set = IOHIDManagerCopyDevices(manager);
    if (set == nullptr || CFSetGetCount(set) == 0) {
        if (set) CFRelease(set);
        IOHIDManagerClose(manager, kIOHIDOptionsTypeNone);
        CFRelease(manager);
        return 0;
    }
    const CFIndex count = CFSetGetCount(set);
    std::vector<const void*> rawDevices(static_cast<size_t>(count), nullptr);
    CFSetGetValues(set, rawDevices.data());

    const char* wanted = matching_product ? matching_product : "";
    while (*wanted == ' ' || *wanted == '\t' || *wanted == '\n') ++wanted;
    IOHIDDeviceRef picked = nullptr;
    IOHIDDeviceRef first = count > 0 ? static_cast<IOHIDDeviceRef>(const_cast<void*>(rawDevices[0])) : nullptr;
    const int ka3 = quantap_fiio_hid_ka3_product_id();
    for (CFIndex i = 0; i < count; ++i) {
        IOHIDDeviceRef device = static_cast<IOHIDDeviceRef>(const_cast<void*>(rawDevices[static_cast<size_t>(i)]));
        char product[128];
        hidString(device, CFSTR(kIOHIDProductKey), product, sizeof(product));
        if (wanted[0] != '\0') {
            if (productMatches(product, wanted)) {
                picked = device;
                break;
            }
            continue;
        }
        const int pid = hidInt(device, CFSTR(kIOHIDProductIDKey), 0, nullptr);
        if (pid == ka3 || strcasestr(product, "KA3") != nullptr) {
            picked = device;
            break;
        }
    }
    if (picked == nullptr) picked = first;
    int ok = 0;
    if (picked != nullptr) {
        fillSnapshot(picked, out);
        ok = 1;
    }
    CFRelease(set);
    IOHIDManagerClose(manager, kIOHIDOptionsTypeNone);
    CFRelease(manager);
    return ok;
}
