#pragma once

#include <stdint.h>

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

enum {
    quantapSpectrumLaneTap = 0,
    quantapSpectrumLaneDSP = 1,
    quantapSpectrumLaneUnderlay = 2,
    quantapSpectrumLaneDelta = 3,
    quantapSpectrumLaneBypassHold = 4,
    quantapSpectrumLaneTone = 5,
    quantapSpectrumLaneSoloDelta = 6,
    quantapSpectrumLaneShaped = 7,
    quantapSpectrumLaneShapedPipe = 8,
    quantapSpectrumLaneCount = 9
};

/// FFT max 131072 → bins = N/2+1.
enum { quantapSpectrumMaxBins = 65537 };

typedef struct QuantapSpectrumMeters {
    double rmsDb;
    double truePeakDb;
    double lufsIntegrated;
    double crestDb;
    int clipCount;
    int truePeakClipCount;
} QuantapSpectrumMeters;

typedef struct QuantapSpectrumFrameScalars {
    int hold;
    int dspLive;
    double dspPipeSampleRate;
    int abLive;
    int holdLive;
    int deltaKind;
    char deltaTitle[256];
    int combKind;
    int lastStage;
    uint64_t hopSeq;
    int sourceOutBits;
    double recordingFloorDb;
    QuantapSpectrumMeters meters;
} QuantapSpectrumFrameScalars;

typedef struct QuantapSpectrumLaneIn {
    const float* _Nullable db;
    int dbCount;
    const float* _Nullable dbSecondary;
    int dbSecondaryCount;
    double sampleRate;
    int fftSize;
} QuantapSpectrumLaneIn;

typedef struct QuantapSpectrumChrome {
    uint64_t hopSeq;
    double tapSampleRate;
    double tapNyquist;
    double overlayNyquist;
    int dspLive;
    double dspPipeSampleRate;
    int abLive;
    int holdLive;
    int hold;
    int deltaKind;
    char deltaTitle[256];
    int combKind;
    int lastStage;
    int tapLive;
    int dspTraceLive;
    int bypassHoldLive;
    int toneLive;
    int soloLive;
    int shapedLive;
    QuantapSpectrumMeters meters;
    int sourceOutBits;
    double recordingFloorDb;
} QuantapSpectrumChrome;

typedef struct QuantapSpectrumStore QuantapSpectrumStore;

QuantapSpectrumStore* _Nonnull quantap_spectrum_store_create(void);
void quantap_spectrum_store_destroy(QuantapSpectrumStore* _Nullable store);
void quantap_spectrum_store_reset(QuantapSpectrumStore* _Nullable store);

#if defined(__cplusplus) || !defined(__OBJC__)
/// Copy 9 lanes + scalars under the store lock; never dropped, because a dropped hop is a visible stall.
/// Stamped by arrival on the host clock; the pump path stamps by audio content time instead (`SpectrumSharedBufferBridgeInternal`).
void quantap_spectrum_store_publish(
    QuantapSpectrumStore* _Nullable store,
    const QuantapSpectrumLaneIn* _Nonnull lanes,
    const QuantapSpectrumFrameScalars* _Nonnull scalars);
#endif

typedef struct QuantapSpectrumLaneOut {
    float* _Nullable db;
    int dbCap;
    int dbCount;
    float* _Nullable dbSecondary;
    int dbSecondaryCap;
    int dbSecondaryCount;
    double sampleRate;
    int fftSize;
    /// Source bin counts, always set, so one call shows whether the caps fit.
    int dbTotal;
    int dbSecondaryTotal;
} QuantapSpectrumLaneOut;

/// Copy newest published frame under store lock; null `db` queries counts, undersized caps truncate, `dbTotal` reports source size.
void quantap_spectrum_store_copy_frame(
    QuantapSpectrumStore* _Nullable store,
    QuantapSpectrumLaneOut* _Nonnull lanes,
    QuantapSpectrumFrameScalars* _Nonnull scalars);

typedef struct QuantapSpectrumPresentTick {
    /// Bumps whenever painted bins change (presentation moved or publish landed).
    uint64_t presentSeq;
    double presentSeconds;
    double latencySeconds;
    double newestSeconds;
    /// 0 until first frame (reads return newest frame exactly).
    int running;
} QuantapSpectrumPresentTick;

/// Advance presentation clock to `targetHostSeconds` (`CADisplayLink.targetTimestamp`) once per refresh before pane reads; `<= 0` queries state.
uint64_t quantap_spectrum_store_present_tick(
    QuantapSpectrumStore* _Nullable store,
    double targetHostSeconds,
    QuantapSpectrumPresentTick* _Nullable out);

/// Copy interpolated bins at `presentSeq` (0/stale = current) with scalars from the shown frame; same lane contract as `copy_frame`.
void quantap_spectrum_store_copy_present(
    QuantapSpectrumStore* _Nullable store,
    uint64_t presentSeq,
    QuantapSpectrumLaneOut* _Nonnull lanes,
    QuantapSpectrumFrameScalars* _Nonnull scalars);

#if defined(__cplusplus) || !defined(__OBJC__)
void quantap_spectrum_store_copy_present_masked(
    QuantapSpectrumStore* _Nullable store,
    uint64_t presentSeq,
    uint32_t laneMask,
    uint32_t secMask,
    QuantapSpectrumLaneOut* _Nonnull lanes,
    QuantapSpectrumFrameScalars* _Nonnull scalars);
#endif

void quantap_spectrum_store_snapshot_chrome(
    QuantapSpectrumStore* _Nullable store,
    QuantapSpectrumChrome* _Nonnull out);

uint64_t quantap_spectrum_store_hop_seq(QuantapSpectrumStore* _Nullable store);

typedef struct QuantapSpectrumMeterKernel QuantapSpectrumMeterKernel;
typedef struct QuantapSpectrumHopState QuantapSpectrumHopState;

typedef struct {
    QuantapSpectrumMeterKernel* _Nullable meters;
    QuantapSpectrumHopState* _Nullable hop;
    double sampleRate;
    int fftSize;
    int usesLUFS;
    int meteringIsLUFSSL;
    double rmsBiasDb;
    double lufsOffsetDb;
} QuantapSpectrumMeterSnapshotIn;

#if defined(__cplusplus) || !defined(__OBJC__)
/// Meter accum + primary hop bins → chrome meters (crest, LUFS/RMS bias, peak Hz).
void quantap_spectrum_meter_snapshot(
    const QuantapSpectrumMeterSnapshotIn* _Nullable in,
    QuantapSpectrumMeters* _Nullable out);
#endif

/// Loudest finite bin above DC. Empty or below the PCM floor → 0 Hz.
double quantap_spectrum_peak_hz(
    const float* _Nullable bins,
    int count,
    double sampleRate,
    int fftSize);

#if defined(__cplusplus) || !defined(__OBJC__)
/// ITU loudness from mean-square block energy. Tiny or non-finite → −∞.
double quantap_spectrum_lufs_from_ms(double ms, double lufsOffsetDb);

QuantapSpectrumMeters quantap_spectrum_meters_silent(void);
#endif
QuantapSpectrumFrameScalars quantap_spectrum_frame_scalars_silent(void);
QuantapSpectrumChrome quantap_spectrum_chrome_silent(void);

/// Same layout as `QuantapSpectrumFrameScalars` (store frame); publish uses the alias.
typedef QuantapSpectrumFrameScalars QuantapSpectrumPublishScalarsIn;

void quantap_spectrum_store_display_publish(
    QuantapSpectrumStore* _Nullable store,
    const QuantapSpectrumLaneIn* _Nonnull lanes,
    const QuantapSpectrumPublishScalarsIn* _Nonnull scalarsIn);

QUANTAP_C_BRIDGE_END
