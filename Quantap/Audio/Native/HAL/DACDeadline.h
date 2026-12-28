#pragma once

#include "QuantapAtomic.h"
#include <AudioToolbox/AudioUnit.h>
#include <stdint.h>

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

/// Lock-free DAC render state: HAL callback is sole writer of fade progress; engine queue publishes commands.
typedef struct QuantapDACDeadline QuantapDACDeadline;

QuantapDACDeadline* _Nullable quantap_dac_deadline_create(void);
void quantap_dac_deadline_retain(QuantapDACDeadline* _Nullable deadline);
void quantap_dac_deadline_release(QuantapDACDeadline* _Nullable deadline);
void quantap_dac_deadline_destroy(QuantapDACDeadline* _Nullable deadline);
#if defined(__cplusplus) || !defined(__OBJC__)
void quantap_dac_deadline_bind_timing(
    QuantapDACDeadline* _Nullable deadline, uint32_t device, double dacHz);
void quantap_dac_deadline_unbind_timing(QuantapDACDeadline* _Nullable deadline);
#endif

enum {
    quantapDACTransportPassNone = 0,
    quantapDACTransportPassUSBFU = 1 << 0,
    quantapDACTransportPassDoP = 1 << 1,
};

/// `usbPassthrough` bitmask (`quantapDACTransportPass*`): `USBFU` skips TAP-gap fade PCM scaling; `DoP` clamps gain to binary 0/1. Callback never mallocs.
void quantap_dac_deadline_set_transport(
    QuantapDACDeadline* deadline,
    void* _Nullable ring,
    double sampleRate,
    int channels,
    int bytesPerFrame,
    int clientIsFloat,
    int containerBytes,
    int bits,
    int alignedHigh,
    int live,
    int egressAccepting,
    int usbPassthrough);

/// Unread lead (-1 = TAP-egress pre-roll, <=0 = 0); `playableBytes` must sit past lead before first read.
void quantap_dac_deadline_set_egress_lead(QuantapDACDeadline* deadline, int frames, int playableBytes);
#if defined(__cplusplus) || !defined(__OBJC__)
void quantap_dac_deadline_set_live(QuantapDACDeadline* deadline, int live);
#endif
void quantap_dac_deadline_set_egress_accepting(QuantapDACDeadline* deadline, int egressAccepting);
#if defined(__cplusplus) || !defined(__OBJC__)
int quantap_dac_deadline_egress_accepting(QuantapDACDeadline* _Nullable deadline);
double quantap_dac_deadline_transport_rate(QuantapDACDeadline* _Nullable deadline);
void quantap_dac_deadline_posted_output(
    QuantapDACDeadline* _Nullable deadline, int* _Nullable egressAccepting, float* _Nullable gain);
#endif
void quantap_dac_deadline_snap_gain(QuantapDACDeadline* deadline, float gain);
void quantap_dac_deadline_fade(QuantapDACDeadline* deadline, float target, int frames);
#if defined(__cplusplus) || !defined(__OBJC__)
void quantap_dac_deadline_set_safety_ceiling(QuantapDACDeadline* _Nullable deadline, float ceiling);
#endif
#if defined(__cplusplus) || !defined(__OBJC__)
float quantap_dac_deadline_safety_ceiling(const QuantapDACDeadline* _Nullable deadline);
#endif
void quantap_dac_deadline_reset_preroll(QuantapDACDeadline* deadline);
#if defined(__cplusplus) || !defined(__OBJC__)
void quantap_dac_deadline_rendered_seq(
    QuantapDACDeadline* _Nullable deadline, uint32_t* _Nullable posted, uint32_t* _Nullable rendered);
#endif

/// Retries a seqlock; never call from the HAL callback's waiter.
void quantap_dac_deadline_gain_snapshot(
    QuantapDACDeadline* deadline,
    float* _Nullable gain,
    float* _Nullable fadeTo,
    int* _Nullable egressAccepting,
    int* _Nullable silent,
    int* _Nullable fadeFramesLeft);

void quantap_dac_deadline_take_peaks(QuantapDACDeadline* _Nullable deadline, float* _Nullable l, float* _Nullable r);
void quantap_dac_deadline_peek_peaks(const QuantapDACDeadline* _Nullable deadline, float* _Nullable l, float* _Nullable r);
int quantap_dac_deadline_hal_live(const QuantapDACDeadline* deadline);

/// Apply on engine queue only (`quantapDACIOPhase*`).
void quantap_dac_deadline_io_phase_read(
    const QuantapDACDeadline* deadline, int* outPhase, double* outTargetHz);

#if defined(__cplusplus) || !defined(__OBJC__)
void quantap_dac_deadline_io_phase_apply_mute_stop(QuantapDACDeadline* deadline);

void quantap_dac_deadline_io_phase_apply_clock_program_began(
    QuantapDACDeadline* deadline, double wantHz);

void quantap_dac_deadline_io_phase_apply_physical_settle(
    QuantapDACDeadline* deadline,
    double wantHz,
    double physicalHz,
    int hasPhysical);

void quantap_dac_deadline_io_phase_apply_downstream_lost(QuantapDACDeadline* deadline);
#endif

enum {
    quantapDACStatusPlayed = 0,
    quantapDACStatusShort = 1,
    quantapDACStatusPreroll = 2,
    quantapDACStatusHuntGated = 3,
    quantapDACStatusNotLive = 4,
    quantapDACStatusEgressClosed = 5,
    quantapDACStatusNoRing = 6,
    quantapDACStatusOversize = 7
};

/// Published lock-free (seqlock) by the HAL callback.
typedef struct QuantapDACStatus {
    int halLive;
    int live;
    int egressAccepting;
    int huntGated;
    int preRollMet;
    int reason;
    int availFrames;
    int leadFrames;
    int wantFrames;
    int gotFrames;
    int underrunStreak;
    float outputGain;
    double sampleRate;
    long long callbacks;
    long long silentCallbacks;
    int bytesPerFrame;
    int channels;
    long long readFrames;
    long long halFrames;
} QuantapDACStatus;

int quantap_dac_deadline_status(const QuantapDACDeadline* deadline, QuantapDACStatus* out);
#if defined(__cplusplus) || !defined(__OBJC__)
int quantap_dac_render_busy(int statusReason, int preRollMet, int fadeFramesLeft);
int quantap_dac_underrun_streak_counts(int streak);
#endif

OSStatus quantapLocalDACAURender(
    void* _Nullable inRefCon,
    AudioUnitRenderActionFlags* _Nullable ioActionFlags,
    const AudioTimeStamp* _Nullable inTimeStamp,
    UInt32 inBusNumber,
    UInt32 inNumberFrames,
    AudioBufferList* _Nullable ioData) QUANTAP_RT;

#if defined(__cplusplus) || !defined(__OBJC__)
AURenderCallback quantapLocalDACRenderCallback(void);
#endif

double quantap_dither_hptpdf(
    uint32_t* _Nonnull state,
    double* _Nonnull prevL,
    double* _Nonnull prevR,
    int channel);

void quantap_dac_device_grid(
    int containerBytes,
    int bits,
    int alignedHigh,
    int* _Nullable outBits,
    int* _Nullable outShift);
typedef struct QuantapDACDeviceGrid {
    int32_t bitsCode;
    int32_t placementShiftCode;
} QuantapDACDeviceGrid;

double quantap_dac_device_grid_max_value(int32_t bits);
double quantap_dac_device_grid_min_value(int32_t bits);

double quantap_software_volume_scale(double gain, int pipeBPS, int gridBits);

int32_t quantap_software_volume_word(
    int32_t sample,
    double scale,
    int gridBits,
    int placementShift,
    double dither);

int quantap_unity_copies_packed_bytes(int pipeBPS, int containerBytes, int bits);

int32_t quantap_narrowed_to_int16(int32_t sample, int pipeBPS);
int32_t quantap_narrowed_to_int24(int32_t sample);

typedef struct QuantapDACFillPeaks {
    float peakL;
    float peakR;
} QuantapDACFillPeaks;

QuantapDACFillPeaks quantap_dac_fill_integer(
    AudioBufferList* abl,
    const uint8_t* _Nullable packed,
    int frames,
    int gotFrames,
    int pipeBPS,
    int containerBytes,
    int bits,
    int alignedHigh,
    float gain,
    float gainEnd,
    uint32_t* _Nullable ditherState,
    double* _Nullable prevL,
    double* _Nullable prevR);

#if defined(__cplusplus) || !defined(__OBJC__)
/// 1 when a unity integer callback can read the ring straight into the device buffer (no scratch).
int quantap_dac_ring_places_in_device(
    int clientIsFloat,
    int channels,
    int bytesPerFrame,
    int containerBytes,
    float gainStart,
    float gainEnd,
    int deviceBuffers,
    int deviceChannels);

int quantap_dac_render_bound_frames(
    int requested,
    AudioBufferList* _Nullable abl,
    int bytesPerSample);
#endif

#if QUANTAP_TEST_HOOKS
#if defined(__cplusplus) || !defined(__OBJC__)
uint8_t* _Nullable quantap_dac_deadline_test_scratch(
    QuantapDACDeadline* _Nullable deadline, int* _Nullable outBytes);
#endif
#endif

double quantap_dac_gain_at(double from, double to, int frames, int index);
QuantapDACFillPeaks quantap_dac_fill_float(
    AudioBufferList* abl,
    const uint8_t* _Nullable packed,
    int frames,
    int gotFrames,
    int pipeBPS,
    int pipeChannels,
    float gain,
    float gainEnd);

QUANTAP_C_BRIDGE_END
