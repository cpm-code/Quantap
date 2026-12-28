#include "USBChainBridge.h"
#include <cstdio>
#include <cstring>
#include "SerialQueueSources.hpp"
#include "TextOps.hpp"
#include "UnfairLock.hpp"
#include <IOKit/IOKitLib.h>
#include <dispatch/dispatch.h>
#include <cstdint>
#include "FixedText.hpp"
#include "IOKitUSBHelpers.hpp"
#include "USBDeviceForUID.h"
#include <CoreFoundation/CoreFoundation.h>

namespace {

int containsInsensitive(const char* text, const char* token) {
    return (text != nullptr && token != nullptr && quantap::textOps::asciiIcontains(text, token)) ? 1 : 0;
}

} // namespace

int quantap_usb_chain_is_hub(const char* className, int deviceClass) {
    if (quantap_usb_chain_is_bus(className)) {
        return 0;
    }
    if (containsInsensitive(className, "Port")) {
        return 0;
    }
    if (deviceClass == 9) {
        return 1;
    }
    if (!className || !className[0]) {
        return 0;
    }
    return containsInsensitive(className, "Hub") ? 1 : 0;
}

int quantap_usb_chain_is_bus(const char* className) {
    if (!className || !className[0]) {
        return 0;
    }
    // Ports and hubs can contain "XHCI"; they are not the host controller.
    if (containsInsensitive(className, "Hub") || containsInsensitive(className, "Port")) {
        return 0;
    }
    if (containsInsensitive(className, "HostController")) {
        return 1;
    }
    if (containsInsensitive(className, "USBXHCI") || containsInsensitive(className, "XHCI")) {
        return 1;
    }
    if (containsInsensitive(className, "USBEHCI") || containsInsensitive(className, "EHCI")) {
        return containsInsensitive(className, "USB") ? 1 : 0;
    }
    if (containsInsensitive(className, "USBOHCI") || containsInsensitive(className, "UHCI") || containsInsensitive(className, "VHCI")) {
        return containsInsensitive(className, "USB") ? 1 : 0;
    }
    return 0;
}

int quantap_usb_chain_is_built_in(
    int hasBuiltInProperty, const char* className, const char* productName, uint32_t vendorID) {
    if (hasBuiltInProperty) {
        return 1;
    }
    if (containsInsensitive(className, "InternalHub") || containsInsensitive(className, "ARMHub") || containsInsensitive(className, "BuiltIn") || containsInsensitive(className, "Built-in")) {
        return 1;
    }
    if (quantap_usb_chain_is_bus(className) && (containsInsensitive(className, "AppleT") || containsInsensitive(className, "AppleUSB"))) {
        return 1;
    }
    if (containsInsensitive(productName, "Built-in") || containsInsensitive(productName, "Built in") || containsInsensitive(productName, "Internal")) {
        return 1;
    }
    if (vendorID == 0x05ac && (containsInsensitive(productName, "FaceTime") || containsInsensitive(productName, "iBridge") || containsInsensitive(productName, "Touch Bar") || containsInsensitive(productName, "Bluetooth") || containsInsensitive(productName, "Ambient Light") || containsInsensitive(productName, "HPM") || containsInsensitive(productName, "Apple T2"))) {
        return 1;
    }
    return 0;
}

int quantap_usb_chain_is_port(const char* className) {
    if (!className || !className[0] || !containsInsensitive(className, "Port")) {
        return 0;
    }
    if (containsInsensitive(className, "Thunderbolt") || containsInsensitive(className, "Hub")) {
        return 0;
    }
    return (containsInsensitive(className, "XHCI") || containsInsensitive(className, "USB")) ? 1 : 0;
}

int quantap_usb_chain_port_label(const char* className, const char* registryName, char* out, int cap) {
    if (!out || cap <= 0) {
        return 0;
    }
    out[0] = '\0';
    const char* name = (registryName && registryName[0]) ? registryName : "USB port";
    const char* speed = "";
    if (containsInsensitive(className, "USB20") || containsInsensitive(className, "EHCI")) {
        speed = " (USB 2.0)";
    } else if (containsInsensitive(className, "USB30") || containsInsensitive(className, "USB31")) {
        speed = " (USB 3)";
    }
    std::snprintf(out, static_cast<size_t>(cap), "%s%s", name, speed);
    return static_cast<int>(std::strlen(out));
}

namespace {

constexpr int64_t kDebounceNs = 75 * 1000 * 1000;

struct Watch {
    quantap::support::UnfairLock lock;
    IONotificationPortRef port = nullptr;
    io_iterator_t appear = 0;
    io_iterator_t vanish = 0;
    io_iterator_t appearLegacy = 0;
    io_iterator_t vanishLegacy = 0;
    dispatch_queue_t queue = nullptr;
    QuantapUSBChainChangedFn callback = nullptr;
    void* ctx = nullptr;
    uint64_t debounceToken = 0;
    bool started = false;
};

Watch gWatch;

dispatch_queue_t watchQueue() {
    static quantap::support::OwnedSerialQueue queue("com.quantap.usb-chain-watch");
    return queue.get();
}

void drainIterator(io_iterator_t iterator) {
    if (!iterator) {
        return;
    }
    io_object_t object = 0;
    while ((object = IOIteratorNext(iterator))) {
        IOObjectRelease(object);
    }
}

void releaseIterator(io_iterator_t* iterator) {
    if (!iterator || !*iterator) {
        return;
    }
    IOObjectRelease(*iterator);
    *iterator = 0;
}

void releasePort(IONotificationPortRef port) {
    if (!port) {
        return;
    }
    IONotificationPortSetDispatchQueue(port, nullptr);
    IONotificationPortDestroy(port);
}

void tearDownIteratorsLocked() {
    releaseIterator(&gWatch.appear);
    releaseIterator(&gWatch.vanish);
    releaseIterator(&gWatch.appearLegacy);
    releaseIterator(&gWatch.vanishLegacy);
}

void fireDebouncedWork(void* ctx) {
    const uint64_t token = static_cast<uint64_t>(reinterpret_cast<uintptr_t>(ctx));
    QuantapUSBChainChangedFn callback = nullptr;
    void* user = nullptr;
    {
        quantap::support::UnfairLockGuard guard(gWatch.lock);
        if (!gWatch.started || token != gWatch.debounceToken || !gWatch.callback) {
            return;
        }
        callback = gWatch.callback;
        user = gWatch.ctx;
    }
    callback(user);
}

void fireDebouncedLocked() {
    const uint64_t token = ++gWatch.debounceToken;
    dispatch_after_f(
        dispatch_time(DISPATCH_TIME_NOW, kDebounceNs),
        watchQueue(),
        reinterpret_cast<void*>(static_cast<uintptr_t>(token)),
        fireDebouncedWork);
}

void onUSBChange(void* /*refcon*/, io_iterator_t iterator) {
    quantap::support::UnfairLockGuard guard(gWatch.lock);
    if (!gWatch.started) {
        return;
    }
    drainIterator(iterator);
    if (gWatch.callback) {
        fireDebouncedLocked();
    }
}

int addMatch(const char* className, const char* type, io_iterator_t* iterator) {
    if (!gWatch.port || !className || !type || !iterator) {
        return 0;
    }
    CFMutableDictionaryRef match = IOServiceMatching(className);
    if (!match) {
        return 0;
    }
    const kern_return_t err = IOServiceAddMatchingNotification(
        gWatch.port, type, match, onUSBChange, nullptr, iterator);
    if (err != KERN_SUCCESS) {
        return 0;
    }
    drainIterator(*iterator);
    return 1;
}

#if defined(QUANTAP_TEST_HOOKS)
int gWatchFailPort = 0;
#endif

int tryStartPortLocked() {
    if (gWatch.port) {
        return 1;
    }
#if defined(QUANTAP_TEST_HOOKS)
    if (gWatchFailPort != 0) {
        return 0;
    }
#endif
    gWatch.queue = watchQueue();
    gWatch.port = IONotificationPortCreate(kIOMainPortDefault);
    if (!gWatch.port) {
        return 0;
    }
    IONotificationPortSetDispatchQueue(gWatch.port, gWatch.queue);
    const int host = addMatch("IOUSBHostDevice", kIOFirstMatchNotification, &gWatch.appear) && addMatch("IOUSBHostDevice", kIOTerminatedNotification, &gWatch.vanish);
    (void)addMatch("IOUSBDevice", kIOFirstMatchNotification, &gWatch.appearLegacy);
    (void)addMatch("IOUSBDevice", kIOTerminatedNotification, &gWatch.vanishLegacy);
    if (!host) {
        releasePort(gWatch.port);
        gWatch.port = nullptr;
        tearDownIteratorsLocked();
        return 0;
    }
    return 1;
}

} // namespace

int quantap_usb_chain_watch_start(QuantapUSBChainChangedFn callback, void* ctx) {
    if (!callback) {
        return 0;
    }
    quantap::support::UnfairLockGuard guard(gWatch.lock);
    gWatch.callback = callback;
    gWatch.ctx = ctx;
    if (tryStartPortLocked() == 0) {
        gWatch.callback = nullptr;
        gWatch.ctx = nullptr;
        gWatch.started = false;
        return 0;
    }
    gWatch.started = true;
    return 1;
}

void quantap_usb_chain_watch_stop(void) {
    IONotificationPortRef port = nullptr;
    dispatch_queue_t queue = nullptr;
    io_iterator_t appear = 0;
    io_iterator_t vanish = 0;
    io_iterator_t appearLegacy = 0;
    io_iterator_t vanishLegacy = 0;
    {
        quantap::support::UnfairLockGuard guard(gWatch.lock);
        gWatch.debounceToken++;
        gWatch.callback = nullptr;
        gWatch.ctx = nullptr;
        gWatch.started = false;
        port = gWatch.port;
        queue = gWatch.queue;
        gWatch.port = nullptr;
        appear = gWatch.appear;
        vanish = gWatch.vanish;
        appearLegacy = gWatch.appearLegacy;
        vanishLegacy = gWatch.vanishLegacy;
        gWatch.appear = 0;
        gWatch.vanish = 0;
        gWatch.appearLegacy = 0;
        gWatch.vanishLegacy = 0;
    }

    releasePort(port);
    quantap::support::drainSerialQueue(queue);
    releaseIterator(&appear);
    releaseIterator(&vanish);
    releaseIterator(&appearLegacy);
    releaseIterator(&vanishLegacy);
}

#if defined(DEBUG) || defined(QUANTAP_TEST_HOOKS)
void quantap_usb_chain_watch_test_fire(void) {
    QuantapUSBChainChangedFn callback = nullptr;
    void* ctx = nullptr;
    {
        quantap::support::UnfairLockGuard guard(gWatch.lock);
        if (!gWatch.started || !gWatch.callback) {
            return;
        }
        callback = gWatch.callback;
        ctx = gWatch.ctx;
    }
    callback(ctx);
}
#endif

#if defined(QUANTAP_TEST_HOOKS)
void quantap_usb_chain_watch_test_fail_port(int on) {
    gWatchFailPort = on != 0 ? 1 : 0;
}
#endif

namespace {

using quantap::hal::ioClassOf;
using quantap::hal::ioPropBool;
using quantap::hal::ioPropString;
using quantap::hal::ioPropU32;

int isUSBNode(io_registry_entry_t entry) {
    if (!entry || quantap::hal::isUSBInterface(entry)) return 0;
    char cls[128];
    ioClassOf(entry, cls, sizeof(cls));
    // Hubs must be device objects; hub driver objects (AppleUSB20Hub) are not.
    return (quantap_usb_chain_is_bus(cls) || IOObjectConformsTo(entry, "IOUSBHostDevice") || IOObjectConformsTo(entry, "IOUSBDevice") || IOObjectConformsTo(entry, "IOUSBHostHub") || IOObjectConformsTo(entry, "IOUSBHubDevice") || IOObjectConformsTo(entry, "AppleUSBDevice")) ? 1 : 0;
}

int hasBuiltInProperty(io_registry_entry_t entry) {
    return (ioPropBool(entry, CFSTR("built-in")) || ioPropBool(entry, CFSTR("Built-In")) || ioPropBool(entry, CFSTR("BuiltIn"))) ? 1 : 0;
}

void fillProductName(io_registry_entry_t entry, const char* cls, char* out, int cap) {
    out[0] = '\0';
    ioPropString(entry, CFSTR("USB Product Name"), out, cap);
    if (!out[0]) ioPropString(entry, CFSTR("kUSBProductString"), out, cap);
    if (!out[0]) ioPropString(entry, CFSTR("Product Name"), out, cap);
    if (!out[0]) {
        io_name_t name{};
        if (IORegistryEntryGetName(entry, name) == KERN_SUCCESS) copyCStrSigned(out, cap, name);
    }
    if (quantap_usb_chain_is_bus(cls)) {
        copyCStrSigned(out, cap, cls);
    } else if (quantap_usb_chain_is_port(cls)) {
        char registryName[96];
        copyCStr(registryName, out);
        quantap_usb_chain_port_label(cls, registryName, out, cap);
    }
}

int appendAncestor(io_registry_entry_t* path, int* count, int cap, io_registry_entry_t entry) {
    if (!path || !count || !entry || *count >= cap) {
        if (entry) {
            IOObjectRelease(entry);
        }
        return 0;
    }
    path[(*count)++] = entry;
    return 1;
}

// Only the port on the DAC's own path; empty ports would crowd out devices.
int isAncestorPort(io_registry_entry_t entry, const io_registry_entry_t* ancestors, int count) {
    char cls[128];
    ioClassOf(entry, cls, sizeof(cls));
    if (!quantap_usb_chain_is_port(cls)) {
        return 0;
    }
    for (int a = 0; a < count; ++a) {
        if (IOObjectIsEqualTo(entry, ancestors[a])) {
            return 1;
        }
    }
    return 0;
}

int collectUSBChainAncestors(
    io_service_t engine,
    io_registry_entry_t* ancestors,
    int cap,
    io_registry_entry_t* outDACDev,
    io_registry_entry_t* outUSBRoot) {
    int ancestorCount = 0;
    ancestors[ancestorCount++] = engine;
    io_registry_entry_t cursor = engine;
    while (ancestorCount < cap) {
        io_registry_entry_t parent = 0;
        if (IORegistryEntryGetParentEntry(cursor, kIOServicePlane, &parent) != KERN_SUCCESS) {
            break;
        }
        if (!appendAncestor(ancestors, &ancestorCount, cap, parent)) {
            break;
        }
        cursor = parent;
    }

    io_registry_entry_t dacDev = 0;
    io_registry_entry_t usbRoot = 0;
    for (int i = 0; i < ancestorCount; ++i) {
        const io_registry_entry_t entry = ancestors[i];
        if (!isUSBNode(entry)) {
            continue;
        }
        char cls[128];
        ioClassOf(entry, cls, sizeof(cls));
        if (!dacDev && (IOObjectConformsTo(entry, "IOUSBHostDevice") || IOObjectConformsTo(entry, "IOUSBDevice"))) {
            dacDev = entry;
        }
        if (quantap_usb_chain_is_bus(cls)) {
            usbRoot = entry;
            break;
        }
        usbRoot = entry;
    }
    *outDACDev = dacDev;
    *outUSBRoot = usbRoot;
    return ancestorCount;
}

int collectUSBSubtree(
    io_registry_entry_t usbRoot,
    const io_registry_entry_t* ancestors,
    int ancestorCount,
    io_registry_entry_t* raw,
    int cap) {
    int rawCount = 0;
    raw[rawCount++] = usbRoot;
    io_iterator_t tree = 0;
    if (IORegistryEntryCreateIterator(usbRoot, kIOServicePlane, kIORegistryIterateRecursively, &tree) == KERN_SUCCESS) {
        io_registry_entry_t child = 0;
        while ((child = IOIteratorNext(tree))) {
            if ((!isUSBNode(child) && !isAncestorPort(child, ancestors, ancestorCount)) || rawCount >= cap) {
                IOObjectRelease(child);
                continue;
            }
            raw[rawCount++] = child;
        }
        IOObjectRelease(tree);
    }
    return rawCount;
}

int findUSBParentIndex(
    io_registry_entry_t entry,
    int selfIndex,
    const io_registry_entry_t* raw,
    int rawCount) {
    io_registry_entry_t walk = 0;
    if (IORegistryEntryGetParentEntry(entry, kIOServicePlane, &walk) != KERN_SUCCESS) {
        return 0;
    }
    int parentIndex = 0;
    int hops = 0;
    while (walk && hops < 48) {
        int found = -1;
        for (int p = 0; p < rawCount; ++p) {
            if (p != selfIndex && IOObjectIsEqualTo(walk, raw[p])) {
                found = p;
                break;
            }
        }
        if (found >= 0) {
            parentIndex = found;
            break;
        }
        io_registry_entry_t next = 0;
        if (IORegistryEntryGetParentEntry(walk, kIOServicePlane, &next) != KERN_SUCCESS) {
            IOObjectRelease(walk);
            walk = 0;
            break;
        }
        IOObjectRelease(walk);
        walk = next;
        ++hops;
    }
    if (walk) {
        IOObjectRelease(walk);
    }
    return parentIndex;
}

int populateUSBChainFakeNodes(
    const io_registry_entry_t* raw,
    int rawCount,
    io_registry_entry_t dacDev,
    QuantapUSBChainFakeNode* fake,
    char names[][quantapUSBChainNameCap]) {
    int dacIndex = -1;
    const uint32_t dacLocation = dacDev ? ioPropU32(dacDev, CFSTR("locationID")) : 0;
    for (int i = 0; i < rawCount; ++i) {
        char cls[128];
        ioClassOf(raw[i], cls, sizeof(cls));
        const int deviceClass = static_cast<int>(ioPropU32(raw[i], CFSTR("bDeviceClass")));
        const uint32_t vendor = ioPropU32(raw[i], CFSTR("idVendor"));
        const uint32_t location = ioPropU32(raw[i], CFSTR("locationID"));
        fillProductName(raw[i], cls, names[i], quantapUSBChainNameCap);
        const int isBus = quantap_usb_chain_is_bus(cls);
        const int isPort = isBus ? 0 : quantap_usb_chain_is_port(cls);
        const int isHub = (isBus || isPort) ? 0 : quantap_usb_chain_is_hub(cls, deviceClass);
        const int builtIn = quantap_usb_chain_is_built_in(hasBuiltInProperty(raw[i]), cls, names[i], vendor);
        fake[i].name = names[i];
        fake[i].parentIndex = (i == 0) ? -1 : findUSBParentIndex(raw[i], i, raw, rawCount);
        fake[i].isBus = isBus;
        fake[i].isHub = isHub;
        fake[i].builtIn = builtIn;
        fake[i].locationID = location;
        fake[i].isPort = isPort;
        if (dacIndex < 0 && dacLocation != 0 && quantap_usb_chain_same_device(location, dacLocation) && !isBus && !isHub && !isPort) {
            dacIndex = i;
        }
        if (dacDev && dacIndex < 0 && IOObjectIsEqualTo(raw[i], dacDev)) {
            dacIndex = i;
        }
    }
    if (dacIndex < 0) {
        for (int i = 0; i < rawCount; ++i) {
            if (!fake[i].isBus && !fake[i].isHub && !fake[i].isPort) {
                return i;
            }
        }
        return rawCount > 0 ? 0 : -1;
    }
    return dacIndex;
}

} // namespace

int quantap_usb_chain_walk_registry(
    AudioObjectID device,
    const char* uid,
    QuantapUSBChainNode* out,
    int cap,
    int* outCount) {
    if (outCount) {
        *outCount = 0;
    }
    if (!out || cap <= 0) {
        return 0;
    }
    char resolved[256] = {};
    if (uid && uid[0]) {
        copyCStr(resolved, uid);
    } else if (!quantap::hal::copyDeviceUID(device, resolved, sizeof(resolved))) {
        return 0;
    }
    io_service_t engine = quantap::hal::findUSBEngineOrDevice(device, resolved);
    if (!engine) {
        return 0;
    }

    io_registry_entry_t ancestors[48];
    io_registry_entry_t dacDev = 0;
    io_registry_entry_t usbRoot = 0;
    const int ancestorCount = collectUSBChainAncestors(engine, ancestors, 48, &dacDev, &usbRoot);
    if (!usbRoot) {
        for (int i = 1; i < ancestorCount; ++i) {
            IOObjectRelease(ancestors[i]);
        }
        IOObjectRelease(engine);
        return 0;
    }

    QuantapUSBChainFakeNode fake[quantapUSBChainNodeCap];
    io_registry_entry_t raw[quantapUSBChainNodeCap];
    const int rawCount = collectUSBSubtree(usbRoot, ancestors, ancestorCount, raw, quantapUSBChainNodeCap);

    char names[quantapUSBChainNodeCap][quantapUSBChainNameCap];
    std::memset(names, 0, sizeof(names));
    const int dacIndex = populateUSBChainFakeNodes(raw, rawCount, dacDev, fake, names);

    int written = 0;
    const int ok = (dacIndex >= 0)
                       ? quantap_usb_chain_collect_from_fake(fake, rawCount, dacIndex, out, cap, &written)
                       : 0;
    if (outCount) {
        *outCount = written;
    }

    // Release iterator-retained nodes (not usbRoot; it lives in ancestors).
    for (int i = 1; i < rawCount; ++i) {
        IOObjectRelease(raw[i]);
    }
    for (int i = 1; i < ancestorCount; ++i) {
        IOObjectRelease(ancestors[i]);
    }
    IOObjectRelease(engine);
    return ok;
}
