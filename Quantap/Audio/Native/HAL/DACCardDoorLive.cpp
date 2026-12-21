#include "DACCardDoor.h"
#include "AudioHALNominal.hpp"
#include "DACDeadline.h"
#include "FixedText.hpp"
#include "QuantapNow.h"
#include "IOKitUSBHelpers.hpp"
#include "SourceToSink.h"
#include "USBDeviceForUID.h"
#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/IOCFPlugIn.h>
#include <IOKit/IOKitLib.h>
#include <IOKit/usb/IOUSBLib.h>
#include <cmath>
#include <cstring>
#include <mutex>
#include <time.h>
#include <cstdio>

namespace {

io_registry_entry_t findUSBDevice(AudioObjectID device, const char* uid) {
    io_service_t engine = quantap::hal::findIOAudioEngineForUID(uid);
    if (!engine) {
        engine = quantap_usb_device_for_audio_device(device, uid);
    }
    if (!engine) {
        return 0;
    }
    io_registry_entry_t found = 0;
    io_registry_entry_t cursor = engine;
    for (int i = 0; i < 48; ++i) {
        if (IOObjectConformsTo(cursor, "IOUSBHostDevice") || IOObjectConformsTo(cursor, "IOUSBDevice")) {
            found = cursor;
            if (cursor != engine) {
                IOObjectRelease(engine);
            }
            return found;
        }
        io_registry_entry_t parent = 0;
        if (IORegistryEntryGetParentEntry(cursor, kIOServicePlane, &parent) != KERN_SUCCESS) {
            break;
        }
        if (cursor != engine) {
            IOObjectRelease(cursor);
        }
        cursor = parent;
    }
    if (cursor != engine) {
        IOObjectRelease(cursor);
    }
    IOObjectRelease(engine);
    return 0;
}

void readEndpoint(io_registry_entry_t entry, QuantapUSBAudioInterface* row) {
    if (!entry || !row || row->hasEndpoint) {
        return;
    }
    const int address = quantap::hal::ioFirstIntProp(entry, CFSTR("bEndpointAddress"), CFSTR("endpointAddress"));
    const int attributes = quantap::hal::ioFirstIntProp(entry, CFSTR("bmAttributes"), CFSTR("attributes"));
    if ((attributes & 0x03) != 0x01 || (address & 0x80) != 0) {
        return;
    }
    row->endpointAddress = address;
    row->bmAttributes = attributes;
    row->hasEndpoint = 1;
}

void collectEndpoints(io_registry_entry_t iface, QuantapUSBAudioInterface* row) {
    io_iterator_t iterator = 0;
    if (IORegistryEntryCreateIterator(
            iface, kIOServicePlane, kIORegistryIterateRecursively, &iterator) != KERN_SUCCESS) {
        return;
    }
    io_registry_entry_t child = 0;
    while ((child = IOIteratorNext(iterator))) {
        readEndpoint(child, row);
        IOObjectRelease(child);
        if (row->hasEndpoint) {
            break;
        }
    }
    IOObjectRelease(iterator);
}

int collectInterfaces(io_registry_entry_t usbDevice, QuantapUSBAudioInterface* rows, int cap) {
    if (!usbDevice || !rows || cap <= 0) {
        return 0;
    }
    io_iterator_t iterator = 0;
    if (IORegistryEntryCreateIterator(
            usbDevice, kIOServicePlane, kIORegistryIterateRecursively, &iterator) != KERN_SUCCESS) {
        return 0;
    }
    int count = 0;
    io_registry_entry_t child = 0;
    while ((child = IOIteratorNext(iterator))) {
        if (quantap::hal::isUSBInterface(child) && count < cap) {
            std::memset(&rows[count], 0, sizeof(rows[count]));
            rows[count].interfaceClass =
                quantap::hal::ioFirstIntProp(child, CFSTR("bInterfaceClass"), CFSTR("kUSBInterfaceClass"));
            rows[count].interfaceSubclass =
                quantap::hal::ioFirstIntProp(child, CFSTR("bInterfaceSubClass"), CFSTR("kUSBInterfaceSubClass"));
            rows[count].interfaceProtocol =
                quantap::hal::ioFirstIntProp(child, CFSTR("bInterfaceProtocol"), CFSTR("kUSBInterfaceProtocol"));
            collectEndpoints(child, &rows[count]);
            count++;
        }
        IOObjectRelease(child);
    }
    IOObjectRelease(iterator);
    return count;
}

/// Streaming alt-setting endpoints aren't in the registry until selected, so read the full config descriptor.
int collectFromConfigDescriptor(io_registry_entry_t usbDevice, QuantapUSBAudioInterface* rows, int cap) {
    IOCFPlugInInterface** plugin = nullptr;
    SInt32 score = 0;
    if (IOCreatePlugInInterfaceForService(
            usbDevice, kIOUSBDeviceUserClientTypeID, kIOCFPlugInInterfaceID, &plugin, &score) != kIOReturnSuccess ||
        plugin == nullptr) {
        return 0;
    }
    IOUSBDeviceInterface** device = nullptr;
    const HRESULT result = (*plugin)->QueryInterface(
        plugin, CFUUIDGetUUIDBytes(kIOUSBDeviceInterfaceID), reinterpret_cast<LPVOID*>(&device));
    IODestroyPlugInInterface(plugin);
    if (result != S_OK || device == nullptr) {
        return 0;
    }
    int count = 0;
    IOUSBConfigurationDescriptorPtr config = nullptr;
    if ((*device)->GetConfigurationDescriptorPtr(device, 0, &config) == kIOReturnSuccess && config != nullptr) {
        count = quantap_usb_config_parse(
            reinterpret_cast<const unsigned char*>(config), USBToHostWord(config->wTotalLength), rows, cap);
    }
    (*device)->Release(device);
    return count;
}

int anyEndpoint(const QuantapUSBAudioInterface* rows, int count) {
    for (int i = 0; i < count; ++i) {
        if (rows[i].hasEndpoint) {
            return 1;
        }
    }
    return 0;
}

void inspectUSB(AudioObjectID device, const char* uid, int* audioClass, int* syncMode) {
    *audioClass = quantapUSBAudioClassUnknown;
    *syncMode = quantapUSBAudioSyncUnknown;
    io_registry_entry_t usbDevice = findUSBDevice(device, uid);
    if (!usbDevice) {
        return;
    }
    QuantapUSBAudioInterface rows[16];
    int count = collectInterfaces(usbDevice, rows, 16);
    if (!anyEndpoint(rows, count)) {
        QuantapUSBAudioInterface fromConfig[16];
        const int configCount = collectFromConfigDescriptor(usbDevice, fromConfig, 16);
        if (configCount > 0) {
            std::memcpy(rows, fromConfig, sizeof(fromConfig[0]) * static_cast<size_t>(configCount));
            count = configCount;
        }
    }
    IOObjectRelease(usbDevice);
    if (count > 0) {
        quantap_usb_audio_inspect(rows, count, audioClass, syncMode);
    }
}

int readRates(AudioObjectID device, double* nominalHz, double* actualHz) {
    if (!nominalHz || !actualHz || device == 0) {
        return 0;
    }
    *nominalHz = 0;
    *actualHz = 0;
    if (quantap::hal::getNominalSampleRate(device, nominalHz) != noErr) {
        return 0;
    }
    Float64 value = 0;
    if (quantap::hal::getMainProperty(device, kAudioDevicePropertyActualSampleRate, &value) != noErr) {
        return 0;
    }
    *actualHz = value;
    return 1;
}

int readBuffer(double* availSeconds, double* leadSeconds) {
    if (!availSeconds || !leadSeconds) {
        return 0;
    }
    *availSeconds = 0;
    *leadSeconds = -1;
    QuantapDACDeadline* deadline = quantap_source_to_sink_copy_deadline();
    if (!deadline) {
        return 0;
    }
    QuantapDACStatus status{};
    const int ok = quantap_dac_deadline_status(deadline, &status);
    quantap_dac_deadline_release(deadline);
    if (ok == 0) {
        return 0;
    }
    if (status.availFrames < 0 || !(status.sampleRate > 0)) {
        return 0;
    }
    *availSeconds = static_cast<double>(status.availFrames) / status.sampleRate;
    if (status.leadFrames >= 0) {
        *leadSeconds = static_cast<double>(status.leadFrames) / status.sampleRate;
    }
    return 1;
}

} // namespace

int quantap_dac_card_copy(AudioObjectID device, const char* uid, QuantapDACCardLines* out) {
    if (!out) {
        return 0;
    }
    std::memset(out, 0, sizeof(*out));

    char resolved[256] = {};
    if (uid && uid[0]) {
        copyCStr(resolved, uid);
    } else {
        quantap::hal::copyDeviceUID(device, resolved, sizeof(resolved));
    }

    static std::mutex sCacheMu;
    static AudioObjectID cachedDevice = 0;
    static char cachedUID[256];
    static int cachedClass = quantapUSBAudioClassUnknown;
    static int cachedSync = quantapUSBAudioSyncUnknown;
    static QuantapDACCardHistory history;
    static int haveCache = 0;
    static uint64_t lastRateNs = 0;
    static AudioObjectID rateDevice = 0;
    static int cachedHaveRates = 0;
    static double cachedNominalHz = 0;
    static double cachedActualHz = 0;
    static uint64_t lastHistoryNs = 0;
    const uint64_t nowNs = quantap_now_ns();
    double availSeconds = 0;
    double leadSeconds = -1;
    const int haveBuffer = readBuffer(&availSeconds, &leadSeconds);

    std::lock_guard<std::mutex> lock(sCacheMu);
    double nominalHz = 0;
    double actualHz = 0;
    int haveRates = 0;
    if (quantap_dac_card_copy_may_refresh_rates(
            nowNs, lastRateNs, device, rateDevice) != 0) {
        haveRates = readRates(device, &nominalHz, &actualHz);
        lastRateNs = nowNs;
        rateDevice = device;
        cachedHaveRates = haveRates;
        cachedNominalHz = nominalHz;
        cachedActualHz = actualHz;
    } else {
        haveRates = cachedHaveRates;
        nominalHz = cachedNominalHz;
        actualHz = cachedActualHz;
    }
    if (!haveCache || cachedDevice != device || std::strcmp(cachedUID, resolved) != 0) {
        quantap_dac_card_history_clear(&history);
        cachedDevice = device;
        copyCStr(cachedUID, resolved);
        inspectUSB(device, resolved, &cachedClass, &cachedSync);
        haveCache = 1;
        lastHistoryNs = 0;
    }
    if (haveBuffer) {
        if (quantap_dac_card_history_may_push(nowNs, lastHistoryNs) != 0) {
            quantap_dac_card_history_push(&history, availSeconds);
            lastHistoryNs = nowNs;
        }
    } else if (history.count > 0) {
        quantap_dac_card_history_clear(&history);
        lastHistoryNs = 0;
    }
    quantap_dac_card_format(
        cachedClass,
        cachedSync,
        haveRates,
        nominalHz,
        actualHz,
        haveBuffer,
        availSeconds,
        leadSeconds,
        &history,
        out);
    return (out->mode[0] || out->drift[0] || out->buffer[0]) ? 1 : 0;
}

namespace {

constexpr int kIsochronous = 0x01;
constexpr int kCtrlSubclass = 1;
constexpr int kStreamSubclass = 2;
constexpr int kSparkWidth = 16;

int classFromProtocol(int protocol) {
    if (protocol == 0x20) {
        return quantapUSBAudioClass2;
    }
    if (protocol == 0x30) {
        return quantapUSBAudioClass3;
    }
    if (protocol == 0) {
        return quantapUSBAudioClass1;
    }
    return quantapUSBAudioClassUnknown;
}

int syncFromAttributes(int bmAttributes) {
    if ((bmAttributes & 0x03) != kIsochronous) {
        return quantapUSBAudioSyncUnknown;
    }
    switch ((bmAttributes >> 2) & 0x03) {
    case 0:
        return quantapUSBAudioSyncNone;
    case 1:
        return quantapUSBAudioSyncAsynchronous;
    case 2:
        return quantapUSBAudioSyncAdaptive;
    case 3:
        return quantapUSBAudioSyncSynchronous;
    default:
        return quantapUSBAudioSyncUnknown;
    }
}

int isOutEndpoint(int address) { return (address & 0x80) == 0; }

const char* className(int audioClass) {
    switch (audioClass) {
    case quantapUSBAudioClass1:
        return "UAC1";
    case quantapUSBAudioClass2:
        return "UAC2";
    case quantapUSBAudioClass3:
        return "UAC3";
    default:
        return nullptr;
    }
}

const char* syncName(int syncMode) {
    switch (syncMode) {
    case quantapUSBAudioSyncNone:
        return "No sync";
    case quantapUSBAudioSyncAsynchronous:
        return "Async";
    case quantapUSBAudioSyncAdaptive:
        return "Adaptive";
    case quantapUSBAudioSyncSynchronous:
        return "Synchronous";
    default:
        return nullptr;
    }
}

int liveRate(double hz) { return std::isfinite(hz) && hz > 0; }

void writeRate(char* out, int cap, double hz) {
    const double khz = hz / 1000.0;
    if (std::fabs(khz - std::round(khz)) < 0.0005) {
        std::snprintf(out, static_cast<size_t>(cap), "%.0f kHz", std::round(khz));
    } else if (std::fabs(khz * 10.0 - std::round(khz * 10.0)) < 0.0005) {
        std::snprintf(out, static_cast<size_t>(cap), "%.1f kHz", std::round(khz * 10.0) / 10.0);
    } else {
        std::snprintf(out, static_cast<size_t>(cap), "%.3f kHz", khz);
    }
}

int msOf(double seconds) { return static_cast<int>(std::llround(seconds * 1000.0)); }

} // namespace

int quantap_usb_config_parse(
    const unsigned char* bytes, int length, QuantapUSBAudioInterface* rows, int cap) {
    if (bytes == nullptr || rows == nullptr || length <= 0 || cap <= 0) {
        return 0;
    }
    int count = 0;
    int offset = 0;
    while (offset + 2 <= length) {
        const int size = bytes[offset];
        const int type = bytes[offset + 1];
        if (size < 2 || offset + size > length) {
            break;
        }
        if (type == 4 && size >= 9 && count < cap) {
            QuantapUSBAudioInterface& row = rows[count++];
            std::memset(&row, 0, sizeof(row));
            row.interfaceClass = bytes[offset + 5];
            row.interfaceSubclass = bytes[offset + 6];
            row.interfaceProtocol = bytes[offset + 7];
        } else if (type == 5 && size >= 7 && count > 0) {
            QuantapUSBAudioInterface& row = rows[count - 1];
            const int address = bytes[offset + 2];
            const int attributes = bytes[offset + 3];
            if (!row.hasEndpoint && (attributes & 0x03) == 0x01 && (address & 0x80) == 0) {
                row.endpointAddress = address;
                row.bmAttributes = attributes;
                row.hasEndpoint = 1;
            }
        }
        offset += size;
    }
    return count;
}

void quantap_usb_audio_inspect(
    const QuantapUSBAudioInterface* rows, int count, int* outClass, int* outSync) {
    int audioClass = quantapUSBAudioClassUnknown;
    int sync = quantapUSBAudioSyncUnknown;
    if (rows != nullptr && count > 0) {
        for (int i = 0; i < count; ++i) {
            if (rows[i].interfaceClass != 1 || rows[i].interfaceSubclass != kCtrlSubclass) {
                continue;
            }
            const int fromCtrl = classFromProtocol(rows[i].interfaceProtocol);
            if (fromCtrl != quantapUSBAudioClassUnknown) {
                audioClass = fromCtrl;
                break;
            }
        }
        if (audioClass == quantapUSBAudioClassUnknown) {
            for (int i = 0; i < count; ++i) {
                if (rows[i].interfaceClass != 1) {
                    continue;
                }
                const int fromAny = classFromProtocol(rows[i].interfaceProtocol);
                if (fromAny != quantapUSBAudioClassUnknown) {
                    audioClass = fromAny;
                    break;
                }
            }
        }
        for (int i = 0; i < count; ++i) {
            if (rows[i].interfaceClass != 1 || rows[i].interfaceSubclass != kStreamSubclass) {
                continue;
            }
            if (!rows[i].hasEndpoint || !isOutEndpoint(rows[i].endpointAddress)) {
                continue;
            }
            const int fromEp = syncFromAttributes(rows[i].bmAttributes);
            if (fromEp != quantapUSBAudioSyncUnknown) {
                sync = fromEp;
                break;
            }
        }
    }
    if (outClass) {
        *outClass = audioClass;
    }
    if (outSync) {
        *outSync = sync;
    }
}

double quantap_dac_card_drift_ppm(double nominalHz, double actualHz) {
    if (!liveRate(nominalHz) || !liveRate(actualHz)) {
        return 0;
    }
    return (actualHz - nominalHz) / nominalHz * 1e6;
}

void quantap_dac_card_history_clear(QuantapDACCardHistory* history) {
    if (!history) {
        return;
    }
    std::memset(history, 0, sizeof(*history));
}

void quantap_dac_card_history_push(QuantapDACCardHistory* history, double seconds) {
    if (!history || !std::isfinite(seconds) || seconds < 0) {
        return;
    }
    history->samples[history->next] = static_cast<float>(seconds);
    history->next = (history->next + 1) % quantapDACCardHistoryCap;
    if (history->count < quantapDACCardHistoryCap) {
        history->count++;
    }
}

void quantap_dac_card_history_range(
    const QuantapDACCardHistory* history, double* outMin, double* outMax) {
    if (!history || history->count <= 0) {
        if (outMin) {
            *outMin = 0;
        }
        if (outMax) {
            *outMax = 0;
        }
        return;
    }
    const int start = history->count == quantapDACCardHistoryCap ? history->next : 0;
    double lo = history->samples[start];
    double hi = lo;
    for (int i = 1; i < history->count; ++i) {
        const double v = history->samples[(start + i) % quantapDACCardHistoryCap];
        if (v < lo) {
            lo = v;
        }
        if (v > hi) {
            hi = v;
        }
    }
    if (outMin) {
        *outMin = lo;
    }
    if (outMax) {
        *outMax = hi;
    }
}

void quantap_dac_card_history_spark(
    const QuantapDACCardHistory* history, char* out, int cap) {
    if (!out || cap <= 0) {
        return;
    }
    out[0] = 0;
    if (!history || history->count < 2 || cap < 4) {
        return;
    }
    double lo = 0;
    double hi = 0;
    quantap_dac_card_history_range(history, &lo, &hi);
    const int start = history->count == quantapDACCardHistoryCap ? history->next : 0;
    const int width = history->count < kSparkWidth ? history->count : kSparkWidth;
    const int first = history->count - width;
    static const char* kBlocks[] = {"▁", "▂", "▃", "▄", "▅", "▆", "▇", "█"};
    int used = 0;
    for (int i = 0; i < width; ++i) {
        const double v = history->samples[(start + first + i) % quantapDACCardHistoryCap];
        int bin = 3;
        if (hi > lo) {
            bin = static_cast<int>(std::floor((v - lo) / (hi - lo) * 7.0));
            if (bin < 0) {
                bin = 0;
            }
            if (bin > 7) {
                bin = 7;
            }
        }
        const int n = std::snprintf(out + used, static_cast<size_t>(cap - used), "%s", kBlocks[bin]);
        if (n < 0 || n >= cap - used) {
            out[used] = 0;
            return;
        }
        used += n;
    }
}

void quantap_dac_card_format(
    int audioClass,
    int syncMode,
    int haveRates,
    double nominalHz,
    double actualHz,
    int haveBuffer,
    double availSeconds,
    double leadSeconds,
    const QuantapDACCardHistory* history,
    QuantapDACCardLines* out) {
    (void)leadSeconds; // The play cushion is explained in the row's help, not printed.
    if (!out) {
        return;
    }
    std::memset(out, 0, sizeof(*out));
    const char* uac = className(audioClass);
    const char* sync = syncName(syncMode);
    if (uac && sync) {
        std::snprintf(out->mode, sizeof(out->mode), "%s · %s", uac, sync);
    } else if (uac) {
        std::snprintf(out->mode, sizeof(out->mode), "%s", uac);
    } else if (sync) {
        std::snprintf(out->mode, sizeof(out->mode), "%s", sync);
    }
    out->warnSync = (syncMode == quantapUSBAudioSyncAdaptive ||
                     syncMode == quantapUSBAudioSyncSynchronous)
                        ? 1
                        : 0;

    if (haveRates && liveRate(nominalHz) && liveRate(actualHz)) {
        char actual[32];
        char nominal[32];
        writeRate(actual, 32, actualHz);
        writeRate(nominal, 32, nominalHz);
        const double ppm = quantap_dac_card_drift_ppm(nominalHz, actualHz);
        const double displayPpm = std::fabs(ppm) < 0.05 ? 0.0 : ppm;
        if (std::strcmp(actual, nominal) == 0) {
            std::snprintf(out->drift, sizeof(out->drift), "%+5.1f ppm · %s", displayPpm, nominal);
        } else {
            std::snprintf(
                out->drift, sizeof(out->drift), "%+5.1f ppm · %s / %s", displayPpm, actual, nominal);
        }
    }

    if (haveBuffer && std::isfinite(availSeconds) && availSeconds >= 0) {
        char spark[64];
        spark[0] = 0;
        if (history && history->count >= 2) {
            quantap_dac_card_history_spark(history, spark, 64);
        }
        double lo = availSeconds;
        double hi = availSeconds;
        if (history && history->count > 0) {
            quantap_dac_card_history_range(history, &lo, &hi);
        }
        // Fixed-width numbers keep the spark from shifting as values change digits.
        if (spark[0]) {
            std::snprintf(
                out->buffer,
                sizeof(out->buffer),
                "%3d ms · %3d–%3d ms  %s",
                msOf(availSeconds),
                msOf(lo),
                msOf(hi),
                spark);
        } else {
            std::snprintf(out->buffer, sizeof(out->buffer), "%3d ms", msOf(availSeconds));
        }
    }
}
