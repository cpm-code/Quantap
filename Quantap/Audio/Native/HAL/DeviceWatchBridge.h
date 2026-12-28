#pragma once

#include <CoreAudio/AudioHardware.h>
#include <stdint.h>

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

typedef void (*QuantapDeviceWatchCallback)(void* _Nullable context);

typedef struct QuantapDeviceWatch QuantapDeviceWatch;

OSStatus quantap_device_watch_start(
    QuantapDeviceWatchCallback _Nonnull callback,
    void* _Nullable context,
    QuantapDeviceWatch* _Nullable* _Nonnull out_watch);

OSStatus quantap_device_watch_stop(
    QuantapDeviceWatch* _Nullable watch);

typedef enum QuantapFiiOHIDKind : int32_t {
    quantapFiiOHIDKindNone __attribute__((swift_name("none"))) = 0,
    quantapFiiOHIDKindConsumerRemote __attribute__((swift_name("consumerRemote"))) = 1,
    quantapFiiOHIDKindVendorControl __attribute__((swift_name("vendorControl"))) = 2
} __attribute__((enum_extensibility(open))) QuantapFiiOHIDKind;

#if defined(__cplusplus) || !defined(__OBJC__)
int32_t quantap_fiio_hid_vendor_id(void);
int32_t quantap_fiio_hid_ka3_product_id(void);
#endif
int32_t quantap_fiio_hid_classify(int32_t usagePage, int32_t usage, const uint8_t* _Nullable desc, int length);
int32_t quantap_fiio_hid_looks_vendor(const uint8_t* _Nullable desc, int length);
void quantap_fiio_hid_summary(
    int32_t kind, const char* _Nullable statusHex, int32_t statusEmpty, char* _Nullable out, int cap);

typedef struct QuantapFiiOHIDSnapshot {
    int vendorID;
    int productID;
    char product[128];
    int usagePage;
    int usage;
    int maxInput;
    int maxOutput;
    int maxFeature;
    uint8_t descriptor[4096];
    int descriptorLen;
    uint8_t outputStatus[256];
    int outputStatusLen;
    int kind;
} QuantapFiiOHIDSnapshot;

int quantap_fiio_hid_probe(
    const char* _Nullable matching_product,
    QuantapFiiOHIDSnapshot* _Nonnull out);

QUANTAP_C_BRIDGE_END
