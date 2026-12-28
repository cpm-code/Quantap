#pragma once

#include <CoreAudio/AudioHardware.h>
#include <dispatch/dispatch.h>
#include <stdint.h>

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

int32_t quantap_hal_has_property(
    uint32_t object, uint32_t selector, uint32_t scope, uint32_t element);

int32_t quantap_hal_is_property_settable(
    uint32_t object,
    uint32_t selector,
    uint32_t scope,
    uint32_t element,
    int32_t* out_settable);

int32_t quantap_hal_get_property_data_size(
    uint32_t object,
    uint32_t selector,
    uint32_t scope,
    uint32_t element,
    uint32_t* out_byte_size);

int32_t quantap_hal_get_property_data(
    uint32_t object,
    uint32_t selector,
    uint32_t scope,
    uint32_t element,
    void* out,
    uint32_t* in_out_byte_size);

int32_t quantap_hal_set_property_data(
    uint32_t object,
    uint32_t selector,
    uint32_t scope,
    uint32_t element,
    const void* data,
    uint32_t byte_size);

#if defined(__cplusplus) || !defined(__OBJC__)
int32_t quantap_hal_device_stream_channel_count(
    uint32_t device, uint32_t scope, int32_t* out_count);

int32_t quantap_hal_device_merge_nominal_rates(
    const double* _Nullable rates,
    int32_t rate_count,
    int32_t expand_usb,
    double* _Nullable out,
    int32_t cap);
#endif

typedef struct QuantapHALFormatSample {
    double sampleRate;
    double rangeMin;
    double rangeMax;
    uint32_t formatID;
    uint32_t formatFlags;
    uint32_t bitsPerChannel;
} QuantapHALFormatSample;

typedef struct QuantapHALOutputMode {
    double sampleRate;
    int32_t bitDepth;
} QuantapHALOutputMode;

#if defined(__cplusplus) || !defined(__OBJC__)
int32_t quantap_hal_pcm_depth(uint32_t formatID, uint32_t formatFlags, uint32_t bitsPerChannel);

int32_t quantap_hal_output_modes_from_formats(
    int32_t expandUSB,
    const QuantapHALFormatSample* _Nullable formats,
    int32_t formatCount,
    QuantapHALOutputMode* _Nullable out,
    int32_t cap);
#endif

int32_t quantap_hal_device_output_modes(
    uint32_t device,
    QuantapHALOutputMode* _Nullable out,
    int32_t cap,
    int32_t* _Nullable out_count,
    int32_t* _Nullable out_channels);

int32_t quantap_hal_device_nominal_rates(
    uint32_t device,
    double* _Nullable out,
    int32_t cap,
    int32_t* _Nullable out_count);

int32_t quantap_hal_audio_device_probe(
    uint32_t object_id,
    char* _Nullable name,
    uint32_t name_cap,
    char* _Nullable uid,
    uint32_t uid_cap,
    int32_t* _Nullable out_input_channels,
    int32_t* _Nullable out_output_channels,
    double* _Nullable out_rates,
    int32_t rates_cap,
    int32_t* _Nullable out_rate_count);

#if defined(__cplusplus) || !defined(__OBJC__)
OSStatus quantap_hal_add_property_listener_block(
    AudioObjectID object,
    const AudioObjectPropertyAddress* address,
    dispatch_queue_t queue,
    AudioObjectPropertyListenerBlock block);

OSStatus quantap_hal_remove_property_listener_block(
    AudioObjectID object,
    const AudioObjectPropertyAddress* address,
    dispatch_queue_t queue,
    AudioObjectPropertyListenerBlock block);
#endif

enum { quantapHALHealthListenerCap = 16 };

typedef struct QuantapHALHealthListenerEntry {
    uint32_t id;
    uint32_t selector;
    int32_t tap;
    int32_t occupied;
} QuantapHALHealthListenerEntry;

typedef struct QuantapHALHealthListenerStore {
    QuantapHALHealthListenerEntry entries[quantapHALHealthListenerCap];
    int32_t count;
} QuantapHALHealthListenerStore;

#if defined(__cplusplus) || !defined(__OBJC__)
void quantap_hal_health_listener_store_clear(QuantapHALHealthListenerStore* _Nullable store);

OSStatus quantap_hal_health_listener_listen(
    QuantapHALHealthListenerStore* _Nullable store,
    AudioObjectID id,
    AudioObjectPropertySelector selector,
    int32_t tap,
    dispatch_queue_t _Nullable queue,
    AudioObjectPropertyListenerBlock _Nullable block);

void quantap_hal_health_listener_detach(
    QuantapHALHealthListenerStore* _Nullable store,
    AudioObjectID id,
    dispatch_queue_t _Nullable queue,
    AudioObjectPropertyListenerBlock _Nullable tapBlock,
    AudioObjectPropertyListenerBlock _Nullable outputBlock);

void quantap_hal_health_listener_detach_all(
    QuantapHALHealthListenerStore* _Nullable store,
    dispatch_queue_t _Nullable queue,
    AudioObjectPropertyListenerBlock _Nullable tapBlock,
    AudioObjectPropertyListenerBlock _Nullable outputBlock);

int32_t quantap_hal_health_listener_count(const QuantapHALHealthListenerStore* _Nullable store);
#endif

#if defined(QUANTAP_TEST_HOOKS)
#if defined(__cplusplus) || !defined(__OBJC__)
int32_t quantap_test_hal_health_listener_record(
    QuantapHALHealthListenerStore* _Nullable store,
    uint32_t id,
    uint32_t selector,
    int32_t tap,
    int32_t addStatus);
void quantap_test_hal_health_listener_drop(
    QuantapHALHealthListenerStore* _Nullable store,
    uint32_t id);
void quantap_test_hal_health_listener_drop_all(
    QuantapHALHealthListenerStore* _Nullable store);
#endif
#endif

QUANTAP_C_BRIDGE_END
