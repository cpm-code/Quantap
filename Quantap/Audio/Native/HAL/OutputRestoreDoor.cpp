#include "ControlHALPort.hpp"
#include "OutputRestoreDoor.h"
#include <cstdio>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <unistd.h>
#include "SystemOutputRoute.hpp"
#include "FixedText.hpp"
#include "MixPlaybackDoor.h"
#include "PolicyTables.h"
#include "QuantapRTLog.h"
#include <CoreAudio/CoreAudio.h>
#include "USBDeviceForUID.h"
#include "AudioHALNominal.hpp"
#include "IOKitUSBHelpers.hpp"
#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/IOKitLib.h>
#include <strings.h>

namespace quantap::output_restore {

namespace {

constexpr uint32_t kUIDCap = 512;

std::string uidOf(control::HALPort& hal, uint32_t device) {
    if (device == 0) return {};
    char buf[kUIDCap];
    if (hal.deviceUID(device, buf, kUIDCap) != 0) return {};
    return buf;
}

bool cleanField(const std::string& s) {
    return !s.empty() && s.find('\t') == std::string::npos && s.find('\n') == std::string::npos;
}

} // namespace

std::vector<Entry> load(const char* path) {
    std::vector<Entry> out;
    if (path == nullptr) return out;
    FILE* f = std::fopen(path, "r");
    if (f == nullptr) return out;
    char line[2 * kUIDCap + 32];
    while (std::fgets(line, sizeof(line), f) != nullptr) {
        char* tab1 = std::strchr(line, '\t');
        char* tab2 = tab1 != nullptr ? std::strchr(tab1 + 1, '\t') : nullptr;
        if (tab2 == nullptr) continue;
        *tab1 = '\0';
        *tab2 = '\0';
        char* end = std::strchr(tab2 + 1, '\n');
        if (end != nullptr) *end = '\0';
        char* selEnd = nullptr;
        const unsigned long sel = std::strtoul(line, &selEnd, 10);
        if (selEnd == line || selEnd == nullptr || *selEnd != '\0' || sel == 0 ||
            sel > static_cast<unsigned long>(UINT32_MAX)) {
            continue;
        }
        Entry e;
        e.selector = static_cast<uint32_t>(sel);
        e.savedUID = tab1 + 1;
        e.routedUID = tab2 + 1;
        if (cleanField(e.savedUID) && cleanField(e.routedUID)) out.push_back(e);
    }
    std::fclose(f);
    return out;
}

bool store(const char* path, const std::vector<Entry>& entries) {
    if (path == nullptr) return false;
    // Write a sibling then rename, so a crash mid-write never leaves half a record.
    const std::string tmp = std::string(path) + ".tmp";
    FILE* f = std::fopen(tmp.c_str(), "w");
    if (f == nullptr) return false;
    bool ok = true;
    for (const Entry& e : entries) {
        if (std::fprintf(f, "%u\t%s\t%s\n", e.selector, e.savedUID.c_str(), e.routedUID.c_str()) < 0) ok = false;
    }
    if (std::fflush(f) != 0 || fsync(fileno(f)) != 0) ok = false;
    if (std::fclose(f) != 0) ok = false;
    if (!ok || std::rename(tmp.c_str(), path) != 0) {
        std::remove(tmp.c_str());
        return false;
    }
    return true;
}

int32_t note(control::HALPort& hal, const char* path, uint32_t selector, uint32_t saved, uint32_t routed) {
    const std::string savedUID = uidOf(hal, saved);
    const std::string routedUID = uidOf(hal, routed);
    if (!cleanField(savedUID) || !cleanField(routedUID) || savedUID == routedUID) return -1;
    std::vector<Entry> entries = load(path);
    bool found = false;
    for (Entry& e : entries) {
        if (e.selector != selector) continue;
        e.routedUID = routedUID;
        found = true;
    }
    if (!found) entries.push_back({selector, savedUID, routedUID});
    return store(path, entries) ? 0 : -1;
}

int32_t restoreAtLaunch(control::HALPort& hal, const char* path) {
    const std::vector<Entry> entries = load(path);
    std::vector<Entry> keep;
    int32_t restored = 0;
    for (const Entry& e : entries) {
        uint32_t current = 0;
        if (hal.defaultDevice(e.selector, &current) != 0) {
            keep.push_back(e);
            continue;
        }
        // The user picked something else since: that entry is abandoned.
        if (uidOf(hal, current) != e.routedUID) continue;
        uint32_t saved = 0;
        if (hal.deviceForUID(e.savedUID.c_str(), &saved) != 0 || saved == 0) {
            keep.push_back(e);
            continue;
        }
        if (hal.setDefaultDevice(e.selector, saved) != 0) {
            keep.push_back(e);
            continue;
        }
        ++restored;
    }
    if (keep.empty()) {
        if (path != nullptr) std::remove(path);
    } else {
        (void)store(path, keep);
    }
    return restored;
}

} // namespace quantap::output_restore

extern "C" int32_t quantap_output_restore_note(const char* path, uint32_t selector, uint32_t saved, uint32_t routed) {
    quantap::control::CoreAudioHALPort hal;
    return quantap::output_restore::note(hal, path, selector, saved, routed);
}

extern "C" void quantap_output_restore_clear(const char* path) {
    if (path != nullptr) std::remove(path);
}

extern "C" int32_t quantap_output_restore_at_launch(const char* path) {
    quantap::control::CoreAudioHALPort hal;
    return quantap::output_restore::restoreAtLaunch(hal, path);
}

namespace quantap {
namespace control {

SystemOutputRoute::SystemOutputRoute(HALPort& hal) : mHAL(hal) {}

void SystemOutputRoute::setRecordPath(const char* path) {
    copyCStr(mRecordPath, path);
}

void SystemOutputRoute::noteRestore(uint32_t selector, uint32_t saved, uint32_t routed) {
    if (saved == 0 || routed == 0 || mRecordPath[0] == '\0') {
        return;
    }
    (void)output_restore::note(mHAL, mRecordPath, selector, saved, routed);
}

int32_t SystemOutputRoute::moveDefault(
    uint32_t selector, uint32_t device, uint32_t* saved, int32_t* didSteal) {
    if (saved == nullptr || didSteal == nullptr || device == 0) {
        return static_cast<int32_t>(kAudioHardwareIllegalOperationError);
    }
    if (*didSteal == 0) {
        uint32_t read = 0;
        const int32_t readStatus = mHAL.defaultDevice(selector, &read);
        if (readStatus != 0 || read == 0) {
            return readStatus != 0 ? readStatus : static_cast<int32_t>(kAudioHardwareBadDeviceError);
        }
        if (read == device) {
            return 0;
        }
        const int32_t setStatus = mHAL.setDefaultDevice(selector, device);
        if (setStatus != 0) {
            return setStatus;
        }
        *saved = read;
        *didSteal = 1;
        noteRestore(selector, read, device);
        return 0;
    }
    uint32_t current = 0;
    const int32_t readStatus = mHAL.defaultDevice(selector, &current);
    if (readStatus != 0) {
        return readStatus;
    }
    if (current == device) {
        return 0;
    }
    const int32_t setStatus = mHAL.setDefaultDevice(selector, device);
    if (setStatus != 0) {
        return setStatus;
    }
    noteRestore(selector, *saved, device);
    return 0;
}

uint32_t SystemOutputRoute::pickAlertDevice(uint32_t captureDevice, uint32_t localDAC) const {
    uint32_t builtin = 0;
    uint32_t first = 0;
    for (int32_t i = 0; i < mRoute.deviceCount && i < quantapMixClockMaxDevices; ++i) {
        const auto& d = mRoute.devices[i];
        if (d.id == 0 || d.outputChannels <= 0 || d.isLoopback != 0 || d.isWireless != 0 ||
            d.looksLikeExternalDAC != 0) {
            continue;
        }
        if (d.id == captureDevice || d.id == localDAC) {
            continue;
        }
        if (first == 0) {
            first = d.id;
        }
        if (d.isBuiltin != 0) {
            builtin = d.id;
        }
    }
    return quantap_hal_alert_output_id(builtin, first);
}

int32_t SystemOutputRoute::parkAlertSounds(uint32_t captureDevice) {
    const uint32_t localDAC = mRoute.localDAC;
    const uint32_t alert = pickAlertDevice(captureDevice, localDAC);
    if (alert == 0) {
        return 0;
    }
    return moveDefault(
        kAudioHardwarePropertyDefaultSystemOutputDevice,
        alert,
        &mSavedDefaultSystemOutput,
        &mDidStealSystemOutput);
}

int32_t SystemOutputRoute::route(uint32_t device) {
    if (device == 0) {
        return 0;
    }
    if (mRoute.mayMoveDefault == 0) {
        quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentMixClock, "mix-clock skip System Default after Allow");
        return 0;
    }
    const int32_t moved = moveDefault(
        kAudioHardwarePropertyDefaultOutputDevice, device, &mSavedDefaultOutput, &mDidStealDefaultOutput);
    if (moved != 0) {
        return moved;
    }
    return parkAlertSounds(device);
}

int32_t SystemOutputRoute::restore() {
    int32_t status = 0;
    if (mDidStealDefaultOutput != 0 && mSavedDefaultOutput != 0) {
        const int32_t set =
            mHAL.setDefaultDevice(kAudioHardwarePropertyDefaultOutputDevice, mSavedDefaultOutput);
        if (set != 0) {
            status = set;
        } else {
            mDidStealDefaultOutput = 0;
            mSavedDefaultOutput = 0;
        }
    }
    if (mDidStealSystemOutput != 0 && mSavedDefaultSystemOutput != 0) {
        const int32_t set = mHAL.setDefaultDevice(
            kAudioHardwarePropertyDefaultSystemOutputDevice, mSavedDefaultSystemOutput);
        if (set != 0) {
            if (status == 0) {
                status = set;
            }
        } else {
            mDidStealSystemOutput = 0;
            mSavedDefaultSystemOutput = 0;
        }
    }
    if (status == 0 && mRecordPath[0] != '\0') {
        quantap_output_restore_clear(mRecordPath);
    }
    return status;
}

} // namespace control
} // namespace quantap

namespace {

constexpr const char* kUIDPrefix = "AppleUSBAudioEngine:";

void copyField(const char* begin, const char* end, char* out, int cap) {
    const size_t length = static_cast<size_t>(end - begin);
    const size_t limit = static_cast<size_t>(cap - 1);
    const size_t count = length < limit ? length : limit;
    std::memcpy(out, begin, count);
    out[count] = '\0';
}

int isUSBTransport(AudioObjectID device) {
    UInt32 transport = 0;
    if (quantap::hal::getMainProperty(device, kAudioDevicePropertyTransportType, &transport) != noErr) {
        return 0;
    }
    return transport == kAudioDeviceTransportTypeUSB ? 1 : 0;
}

int serialMatches(io_registry_entry_t entry, const char* serial) {
    char value[256];
    quantap::hal::ioPropString(entry, CFSTR("USB Serial Number"), value, sizeof(value));
    if (value[0] && std::strcmp(value, serial) == 0) {
        return 1;
    }
    char location[16];
    std::snprintf(location, sizeof(location), "%x", quantap::hal::ioPropU32(entry, CFSTR("locationID")));
    return strcasecmp(location, serial) == 0 ? 1 : 0;
}

} // namespace

int quantap_usb_uid_parse(const char* uid, char* product, int productCap, char* serial, int serialCap) {
    if (!uid || !product || !serial || productCap <= 0 || serialCap <= 0) {
        return 0;
    }
    product[0] = '\0';
    serial[0] = '\0';
    const size_t prefixLength = std::strlen(kUIDPrefix);
    if (std::strncmp(uid, kUIDPrefix, prefixLength) != 0) {
        return 0;
    }
    const char* vendorEnd = std::strchr(uid + prefixLength, ':');
    if (!vendorEnd) {
        return 0;
    }
    const char* productEnd = std::strchr(vendorEnd + 1, ':');
    if (!productEnd) {
        return 0;
    }
    const char* serialEnd = std::strchr(productEnd + 1, ':');
    if (!serialEnd) {
        return 0;
    }
    copyField(vendorEnd + 1, productEnd, product, productCap);
    copyField(productEnd + 1, serialEnd, serial, serialCap);
    return product[0] ? 1 : 0;
}

int quantap_usb_model_parse(const char* modelUID, int* vendorID, int* productID) {
    if (!modelUID || !vendorID || !productID) {
        return 0;
    }
    *vendorID = 0;
    *productID = 0;
    const char* productField = std::strrchr(modelUID, ':');
    if (!productField || productField == modelUID) {
        return 0;
    }
    const char* vendorField = productField - 1;
    while (vendorField > modelUID && *vendorField != ':') {
        --vendorField;
    }
    if (*vendorField != ':') {
        return 0;
    }
    char* end = nullptr;
    const long vendor = std::strtol(vendorField + 1, &end, 16);
    if (end != productField) {
        return 0;
    }
    const long product = std::strtol(productField + 1, &end, 16);
    if (*end != '\0' || end == productField + 1) {
        return 0;
    }
    if (vendor <= 0 || vendor > 0xFFFF || product <= 0 || product > 0xFFFF) {
        return 0;
    }
    *vendorID = static_cast<int>(vendor);
    *productID = static_cast<int>(product);
    return 1;
}

uint32_t quantap_usb_device_for_audio_device(uint32_t audioDevice, const char* uid) {
    char product[256];
    char serial[256];
    if (audioDevice == 0 || !isUSBTransport(audioDevice) ||
        !quantap_usb_uid_parse(uid, product, sizeof(product), serial, sizeof(serial)) || !serial[0]) {
        return 0;
    }
    char model[256];
    int vendorID = 0;
    int productID = 0;
    if (!quantap::hal::copyDeviceCFStringProp(audioDevice, kAudioDevicePropertyModelUID, model, sizeof(model)) ||
        !quantap_usb_model_parse(model, &vendorID, &productID)) {
        return 0;
    }
    io_iterator_t iterator = 0;
    if (IOServiceGetMatchingServices(kIOMainPortDefault, IOServiceMatching("IOUSBHostDevice"), &iterator) !=
        KERN_SUCCESS) {
        return 0;
    }
    io_service_t match = 0;
    int matches = 0;
    io_service_t service = 0;
    while ((service = IOIteratorNext(iterator))) {
        char name[256];
        quantap::hal::ioPropString(service, CFSTR("USB Product Name"), name, sizeof(name));
        const bool same = quantap::hal::ioPropU32(service, CFSTR("idVendor")) == static_cast<uint32_t>(vendorID) &&
                          quantap::hal::ioPropU32(service, CFSTR("idProduct")) == static_cast<uint32_t>(productID) &&
                          std::strcmp(name, product) == 0 && serialMatches(service, serial);
        if (same && ++matches == 1) {
            match = service;
        } else {
            IOObjectRelease(service);
        }
    }
    IOObjectRelease(iterator);
    if (matches == 1) {
        return match;
    }
    if (match) {
        IOObjectRelease(match);
    }
    return 0;
}
