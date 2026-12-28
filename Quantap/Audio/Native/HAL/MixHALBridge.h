#pragma once

#include <stdint.h>

#include "QuantapTestHooks.h"
#include "USBPhysicalFormatBridge.h"
#include <CoreAudio/CoreAudioTypes.h>

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

#if defined(__cplusplus) || !defined(__OBJC__)
/// Sets `NominalSampleRate` on the mix-dump device (caller must check `MixDumpNominal.maySet`).
int32_t quantap_mix_dump_set_nominal_sample_rate(uint32_t device, double rate);
#endif

int32_t quantap_mix_hal_get_nominal_sample_rate(uint32_t device, double* out_rate);

/// Returns the larger sanitized rate of `have` and `want` for pre-hop buffer sizing.
double quantap_mix_hal_hop_buffer_rate(double have, double want);

#if defined(__cplusplus) || !defined(__OBJC__)
int32_t quantap_mix_hal_get_default_device(uint32_t selector, uint32_t* out_device);

int32_t quantap_mix_hal_set_default_device(uint32_t selector, uint32_t device);
#endif

int32_t quantap_mix_hal_get_transport_type(uint32_t device, uint32_t* out_transport);

#if defined(__cplusplus) || !defined(__OBJC__)
int32_t quantap_mix_hal_copy_device_name(uint32_t device, char* out, uint32_t out_cap);

int32_t quantap_mix_hal_get_stream_format(
    uint32_t device, uint32_t scope, QuantapPhysicalASBD* out);
#endif

int32_t quantap_mix_hal_copy_stream_ids(
    uint32_t device,
    uint32_t scope,
    uint32_t* _Nullable out,
    uint32_t cap,
    uint32_t* out_count);

#if defined(__cplusplus) || !defined(__OBJC__)
int32_t quantap_mix_hal_copy_available_nominal_rate_ranges(
    uint32_t device,
    AudioValueRange* _Nullable out,
    uint32_t cap,
    uint32_t* out_count);
#endif

int32_t quantap_mix_hal_copy_device_ids(
    uint32_t* _Nullable out, uint32_t cap, uint32_t* out_count);

#if defined(__cplusplus) || !defined(__OBJC__)
int32_t quantap_mix_hal_device_channel_count(uint32_t device, uint32_t scope, int32_t* out_count);
#endif

#if QUANTAP_TEST_HOOKS
#if defined(__cplusplus) || !defined(__OBJC__)
void quantap_mix_hal_test_enable(int on);
int quantap_mix_hal_test_is_on(void);
void quantap_mix_hal_test_set_default(uint32_t device);
void quantap_mix_hal_test_set_default_fails(int on);
void quantap_mix_hal_test_set_default_get_fails(int on);
void quantap_mix_hal_test_set_copy_device_ids_fails(int on);
void quantap_mix_hal_test_set_rate_range(double lo, double hi);
void quantap_mix_hal_test_set_transport_get_fails(int on);
void quantap_mix_hal_test_set_name_copy_fails(int on);
void quantap_mix_hal_test_set_channel_get_fails(int on);
void quantap_mix_hal_test_set_channel_get_fails_for(uint32_t device, int on);
void quantap_mix_hal_test_set_channels(uint32_t device, int32_t inChannels, int32_t outChannels);
int32_t quantap_mix_hal_test_set(uint32_t device, double rate);
void quantap_mix_hal_test_set_name(uint32_t device, const char* name);
int quantap_mix_hal_test_copy_sets(uint32_t* devs, double* rates, int cap);
#endif
#endif

QUANTAP_C_BRIDGE_END
