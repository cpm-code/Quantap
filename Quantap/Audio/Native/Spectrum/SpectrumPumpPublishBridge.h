#pragma once

#include "SpectrumFFT.h"
#include "SpectrumParameterPresentationBridge.h"
#include "SpectrumSharedBufferBridge.h"

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

/// Assembles FFT hop lanes (snapshots, Δ, comb, underlay) and publishes into `QuantapSpectrumStore`; the utility queue gathers PCM/FFT pushes and calls production publish.

typedef struct QuantapSpectrumPumpContext QuantapSpectrumPumpContext;

typedef struct QuantapSpectrumPumpAnalyserIn {
    QuantapSpectrumHopState* _Nullable hop;
    int hasFFT;
    double sampleRate;
    int fftSize;
    /// 1 when `SpectrumSecondary.none` (no dbSecondary snapshot).
    int secondaryNone;
} QuantapSpectrumPumpAnalyserIn;

enum {
    quantapSpectrumDeltaEndSource = 0,
    quantapSpectrumDeltaEndDSP = 1,
    quantapSpectrumDeltaEndShaped = 2,
    quantapSpectrumDeltaEndHold = 3,
    quantapSpectrumDeltaEndCompare = 4
};

typedef struct QuantapSpectrumPumpPublishIn {
    QuantapSpectrumPumpAnalyserIn tap;
    QuantapSpectrumPumpAnalyserIn dsp;
    QuantapSpectrumPumpAnalyserIn dspB;
    QuantapSpectrumPumpAnalyserIn hold;
    QuantapSpectrumPumpAnalyserIn tone;
    QuantapSpectrumPumpAnalyserIn solo;
    QuantapSpectrumPumpAnalyserIn shaped;
    QuantapSpectrumPumpAnalyserIn shapedPipe;
    int dspOn;
    int dspLive;
    int abLive;
    int holdLive;
    int holdMode;
    int deltaA;
    int deltaB;
    int underlayOther;
    int toneLive;
    int soloLive;
    int shapedLive;
    int holdTraceLive;
    int didFFT;
    uint64_t hopSeq;
    double dspPipeSampleRate;
    int sourceOutBits;
    int lastStage;
    double recordingFloorDb;
    QuantapSpectrumMeters meters;
    char deltaTitle[256];
} QuantapSpectrumPumpPublishIn;

QuantapSpectrumPumpContext* _Nonnull quantap_spectrum_pump_context_create(void);
void quantap_spectrum_pump_context_destroy(QuantapSpectrumPumpContext* _Nullable ctx);

#if defined(__cplusplus) || !defined(__OBJC__)
void quantap_spectrum_delta_end_title(int deltaA, int deltaB, char* _Nullable dest, int cap);
#endif

/// Comb detector (SpectrumCombKind.detect). Returns 0 none, 1 comb.
int quantap_spectrum_comb_detect(
    const float* _Nullable bins,
    int count,
    double sampleRate,
    int fftSize);

#if defined(__cplusplus) || !defined(__OBJC__)
void quantap_spectrum_pump_context_production_publish(
    QuantapSpectrumPumpContext* _Nullable ctx,
    QuantapSpectrumStore* _Nullable store,
    QuantapSpectrumPumpPublishIn* _Nonnull inOut);
#endif

typedef enum QuantapSpectrumPumpLane : int32_t {
    quantapSpectrumPumpLaneTapVU __attribute__((swift_name("tapVU"))) = 0,
    quantapSpectrumPumpLaneFFT __attribute__((swift_name("fft"))) = 1
} __attribute__((enum_extensibility(open))) QuantapSpectrumPumpLane;

QUANTAP_C_BRIDGE_END
