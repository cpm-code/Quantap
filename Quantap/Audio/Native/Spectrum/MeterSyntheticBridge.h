#pragma once

#include <AudioToolbox/AudioToolbox.h>
#include <stdint.h>

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

typedef struct QuantapMeterPeaks {
    float l;
    float r;
} QuantapMeterPeaks;

typedef struct QuantapDACIntegerLayout {
    int planar;
    int containerBytes;
    int bits;
    int payloadBits;
    int alignedHigh;
    int channels;
} QuantapDACIntegerLayout;

int quantap_dac_integer_layout(
    const AudioStreamBasicDescription* _Nullable asbd,
    QuantapDACIntegerLayout* _Nonnull out);

#if defined(__cplusplus) || !defined(__OBJC__)
/// Low 24 bits of `v` as a signed 24-bit word.
int32_t quantap_dac_integer_sign_extend_24(int32_t v);
#endif

/// Client sample → TAP-domain integer (same path as sparse `quantap_meter_peaks`).
int32_t quantap_dac_integer_read_client(
    const uint8_t* _Nullable src,
    int index,
    int containerBytes,
    int bits,
    int alignedHigh);

int quantap_spectrum_pump_may_start_fft(int busy);

int quantap_spectrum_pump_shares_tap_vu(int laneIsTapVU);

#if defined(__cplusplus) || !defined(__OBJC__)
double quantap_spectrum_pump_cadence_hz(void);
#endif

int quantap_spectrum_enable_runs_fft(int enableOn);

int quantap_spectrum_hop_should(uint64_t last, uint64_t seq, int hopFrames);

int quantap_spectrum_hop_cursor(
    uint64_t last, uint64_t seq, int hopFrames, uint64_t* _Nonnull out);

#if defined(__cplusplus) || !defined(__OBJC__)
/// Meters take only the fresh tail.
int quantap_spectrum_meter_span_frames(uint64_t last, uint64_t seq, int copied);

/// SpectrumPump appendSoloHop gate (before vDSP subtract). needFFT = firFFT.rawValue.
int quantap_spectrum_solo_may_append(
    int dspOn,
    int firFrames,
    int zohFrames,
    double firRate,
    double zohRate,
    uint64_t lastDSPSeq,
    uint64_t lastSoloSeq,
    int needFFT);

/// Clear solo analyser when DSP drops while solo was live.
int quantap_spectrum_solo_should_clear(int dspOn, uint64_t lastSoloSeq);
#endif

/// Sparse RT TAP VU probe (≤32 samples). Never fakes 1.0.
QuantapMeterPeaks quantap_meter_peaks(
    const uint8_t* _Nullable leftOrInterleaved,
    const uint8_t* _Nullable rightOrNull,
    int frames,
    int planar,
    int channels,
    int containerBytes,
    int bits,
    int alignedHigh);

#if defined(__cplusplus) || !defined(__OBJC__)
/// Float32 peaks (`vDSP_maxmgv`); mono interleaved leaves `r` at 0, mono planar sets `r = l`.
QuantapMeterPeaks quantap_meter_float_peaks(
    const float* _Nullable leftOrInterleaved,
    const float* _Nullable rightOrNull,
    int frames,
    int planar,
    int channels);

/// Strided float copy (`vDSP_vsmul` × 1). Used when interleaving planar TAP float.
void quantap_meter_copy_float(
    const float* _Nullable src,
    int srcStride,
    float* _Nullable dst,
    int dstStride,
    int count);

/// Solo hop: interleaved stereo `dest[i] = hold[i] - fir[i]` (`need * 2` samples).
void quantap_spectrum_solo_subtract_interleaved(
    const float* _Nullable hold,
    const float* _Nullable fir,
    float* _Nullable dest,
    int sampleCount);

/// Ingest callback: Music IOProc passes synthetic=0; diagnostic generator =1.
/// Reject when diagnosticActive disagrees with the callback flag.
int quantap_synthetic_ingest_accept(int diagnosticActive, int synthetic);

/// Write Analyser Source from this ingest path (synthetic or unbound Music).
int quantap_synthetic_ingest_feed_spectrum(int synthetic, int tapSpectrumBound);

/// DSP VU lane: finite positive peak, else 0. dspOn=0 → silent.
float quantap_dsp_meter_magnitude(float x);
QuantapMeterPeaks quantap_dsp_meter_lane(int dspOn, float inputL, float inputR);
#endif
enum {
    quantapDACHALClientIdle = 0,
    quantapDACHALClientFloat32 = 1,
    quantapDACHALClientFloat32Declined = 2,
    quantapDACHALClientInteger = 3
};

typedef struct QuantapDACHALClientKind {
    int32_t kindCode;
    QuantapDACIntegerLayout layout;
} QuantapDACHALClientKind;

typedef struct QuantapHPTPDFDither {
    uint32_t state;
    double prevL;
    double prevR;
} QuantapHPTPDFDither;

QUANTAP_C_BRIDGE_END
