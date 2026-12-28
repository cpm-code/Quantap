#pragma once

#include <stdint.h>

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

/// CoreAudio `kAudioFormatLinearPCM` ('lpcm') — no CoreAudio.h needed on Linux.
enum { quantapAudioFormatLinearPCM = 0x6C70636D };

enum { quantapAudioFormatFlagIsFloat = 1u << 0 };
enum {
    quantapAudioFormatFlagIsAlignedHigh = 1u << 4,
    quantapAudioFormatFlagIsNonInterleaved = 1u << 5
};

typedef struct QuantapPhysicalASBD {
    double sampleRate;
    uint32_t formatID;
    uint32_t formatFlags;
    uint32_t bytesPerPacket;
    uint32_t framesPerPacket;
    uint32_t bytesPerFrame;
    uint32_t channelsPerFrame;
    uint32_t bitsPerChannel;
    uint32_t reserved;
} QuantapPhysicalASBD;

typedef struct QuantapRangedPhysicalFormat {
    QuantapPhysicalASBD format;
    double rateMin;
    double rateMax;
} QuantapRangedPhysicalFormat;

int quantap_usb_integer_pcm_width(int bits);

int quantap_usb_physical_format_score(int bits, int isFloat, int wantBits);

/// Packed integer PCM only (mixable float32 is not a USB alt-setting); returns width or 0.
int quantap_usb_integer_pcm_bit_depth(const QuantapPhysicalASBD* format);

#if defined(__cplusplus) || !defined(__OBJC__)
int quantap_usb_covers_rate(const QuantapRangedPhysicalFormat* desc, double rate);

int quantap_usb_rank_format(
    const QuantapRangedPhysicalFormat* desc, double rate, int wantWidth);
#endif

int quantap_usb_choose_physical_format(
    const QuantapRangedPhysicalFormat* _Nullable available,
    int count,
    double rate,
    int wantBits,
    QuantapPhysicalASBD* out);

double quantap_usb_resolved_nominal_rate(
    double want, const double* _Nullable available, int count);

/// USB DACs click if NominalSampleRate is written unchanged. hasCurrent=0 → false.
int quantap_usb_nominal_clock_matches(int hasCurrent, double current, double target);

/// After `waitForDeviceRate`, skip Nominal when Physical rate already matches want to avoid a second USB click.
int quantap_usb_may_set_nominal_after_device_rate_wait(
    int hasCurrentNominal,
    double currentNominal,
    double target,
    int hasPhysicalRate,
    double physicalRate);

/// A Physical write in this call owns the clock; Nominal waits for device-rate settle.
int quantap_usb_defers_nominal_set_after_physical_write(int wrotePhysical);

int quantap_usb_may_set_nominal(int hasCurrent, double current, double target);

int quantap_usb_may_set_nominal_in_same_call_as_physical_write(
    int wrotePhysical, int hasCurrent, double current, double target);

int quantap_usb_physical_clock_matches(
    const QuantapPhysicalASBD* current, const QuantapPhysicalASBD* want);

#if defined(__cplusplus) || !defined(__OBJC__)
int quantap_usb_physical_read_back_matches(
    const QuantapPhysicalASBD* want, const QuantapPhysicalASBD* got);
#endif

typedef struct QuantapPhysicalFacts {
    int32_t hop;
    int32_t bits;
    int32_t containerBytes;
    int32_t alignedHigh;
    int32_t isFloat;
} QuantapPhysicalFacts;

#if defined(__cplusplus) || !defined(__OBJC__)
void quantap_usb_physical_facts(const QuantapPhysicalASBD* _Nullable format, QuantapPhysicalFacts* out);
#endif

int quantap_usb_device_width(
    int pipe, const int* _Nullable advertised, int advertisedCount);

int quantap_usb_physical_bit_depth(
    int pipe,
    int maxDepth,
    int matchPipe,
    const int* _Nullable advertised,
    int advertisedCount,
    int hasWantDevice,
    int wantDevice);

#if defined(__cplusplus) || !defined(__OBJC__)
int quantap_usb_physical_integer_bit_depths(
    const QuantapRangedPhysicalFormat* _Nullable available,
    int count,
    double rate,
    int* _Nullable outDepths,
    int outCap);
#endif

/// Mix dump only: stamp rate on current layout without scoring.
void quantap_usb_rate_only_physical_format(
    const QuantapPhysicalASBD* current, double rate, QuantapPhysicalASBD* out);

#if defined(__cplusplus) || !defined(__OBJC__)
int32_t quantap_usb_set_nominal_sample_rate(uint32_t device, double rate);
#endif

int32_t quantap_usb_get_stream_physical_format(
    uint32_t stream, QuantapPhysicalASBD* out);

#if defined(__cplusplus) || !defined(__OBJC__)
int32_t quantap_usb_get_stream_virtual_format(
    uint32_t stream, QuantapPhysicalASBD* out);

int32_t quantap_usb_set_stream_physical_format(
    uint32_t stream, const QuantapPhysicalASBD* format);

int32_t quantap_usb_hog_get(uint32_t device, int32_t* out_pid);

int32_t quantap_usb_hog_set(uint32_t device, int32_t pid);

int quantap_output_clock_skip_matches_cheap(
    int hasEntry,
    uint32_t entryDevice,
    double entryRate,
    int entryBitDepth,
    int entryMatchPipe,
    int entryHasWantDeviceBits,
    int entryWantDeviceBits,
    double entryTarget,
    int entryDepth,
    uint32_t wantDevice,
    double wantRate,
    int wantBitDepth,
    int wantMatchPipe,
    int wantHasWantDeviceBits,
    int wantWantDeviceBits,
    int hasCurrentNominal,
    double currentNominal,
    int hasPhysicalBits,
    int physicalBits);

int quantap_output_clock_skip_keep_after_device_change(
    int hasEntry, uint32_t entryDevice, uint32_t device);
#endif

int32_t quantap_usb_pcm_rates(double* _Nullable out, int32_t cap);

#if defined(__cplusplus) || !defined(__OBJC__)
int quantap_usb_rates_in_range(double lo, double hi, double* _Nullable out, int cap);
#endif

QUANTAP_C_BRIDGE_END
