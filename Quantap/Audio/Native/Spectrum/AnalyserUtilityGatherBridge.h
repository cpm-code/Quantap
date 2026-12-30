#pragma once

#include "PCMRingMeterBridge.h"
#include "SharedMeterBufferBridge.h"
#include "SpectrumFFTRing.h"
#include "SpectrumPolicyBridge.h"
#include "SpectrumPumpPublishBridge.h"
#include <dispatch/dispatch.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#ifdef __clang__
#pragma clang assume_nonnull begin
#endif

enum {
    quantapSpectrumGatherMaxHops = 7,
    /// One FFT window plus one source frame of ZOH copies (peak % L carry).
    quantapSpectrumGatherMaxScratchFloats = (131072 + 16) * 2
};

enum {
    quantapSpectrumGatherScratchTap = 0,
    quantapSpectrumGatherScratchTapNow = 1,
    quantapSpectrumGatherScratchDSP = 2,
    quantapSpectrumGatherScratchDSPB = 3,
    quantapSpectrumGatherScratchHold = 4,
    quantapSpectrumGatherScratchHoldZOH = 5,
    quantapSpectrumGatherScratchTone = 6,
    quantapSpectrumGatherScratchSolo = 7,
    quantapSpectrumGatherScratchShaped = 8,
    quantapSpectrumGatherScratchSamePCMMix = 9,
    quantapSpectrumGatherScratchDSPNative = 10,
    /// Post-PEQ Hold-shaped ZOH: Solo Δ's reference while PEQ shapes.
    quantapSpectrumGatherScratchToneZOH = 11,
    quantapSpectrumGatherScratchCount = 12
};

enum {
    quantapSpectrumGatherJobTap = 0,
    quantapSpectrumGatherJobDSP = 1,
    quantapSpectrumGatherJobShaped = 2,
    quantapSpectrumGatherJobCompare = 3,
    quantapSpectrumGatherJobHold = 4,
    quantapSpectrumGatherJobTone = 5,
    quantapSpectrumGatherJobSolo = 6
};

enum {
    quantapSpectrumGatherPushMetersAndFFT = 0,
    quantapSpectrumGatherPushFFTOnly = 1
};

typedef struct QuantapSpectrumGatherHop {
    int job;
    int frames;
    double sampleRate;
    int fftSize;
    int work;
    int meterFrames;
    int gridBits;
    double passbandRate;
    int passbandFFT;
    int passbandStride;
    int scratchID;
} QuantapSpectrumGatherHop;

typedef struct QuantapSpectrumPumpUtilityTickIn {
    int runsFFT;
    int sourceOutBits;
    int dspOn;
    int toneWanted;
    int sessionMultiplier;
    int peakIndex;
    int limiterTapFrames;
    int pipeCompare;
    int compareReady;
    int holdOutputAligned;
    QuantapSpectrumRing* _Nullable ringTap;
    QuantapSpectrumRing* _Nullable ringHold;
    QuantapSpectrumRing* _Nullable ringDSP;
    QuantapSpectrumRing* _Nullable ringDSPB;
    /// Post-PEQ delayed source (written only while PEQ runs), same stamps as Hold.
    QuantapSpectrumRing* _Nullable ringTone;
    QuantapSpectrumRing* _Nullable ringShaped;
} QuantapSpectrumPumpUtilityTickIn;

typedef struct QuantapSpectrumPumpUtilityTickOut {
    int idle;
    int hopCount;
    int dspLive;
    int abLive;
    int dspCopyFrames;
    double dspCopyRate;
    double dspPipeRate;
    int samePCMMixFrames;
    double samePCMMixRate;
    int samePCMMixFFT;
    int shapedPipeFrames;
    int tapFrames;
    double tapRate;
    uint64_t tapSeq;
    int sourceOutBits;
    /// Source stamp at newest window end (drives frame clock); 0 if nothing published.
    uint64_t contentSourceFrames;
    double contentSourceRate;
    uint64_t lastTapSeq;
    uint64_t lastDSPSeq;
    uint64_t lastShapedSeq;
    uint64_t lastDSPBSeq;
    uint64_t lastHoldSeq;
    uint64_t lastToneSeq;
    uint64_t lastSoloSeq;
    int lastZOHFrames;
    double lastZOHRate;
    int lastDSPNativeFrames;
    double lastDSPNativeRate;
    QuantapSpectrumHopGatesOut gates;
    QuantapSpectrumGatherHop hops[quantapSpectrumGatherMaxHops];
} QuantapSpectrumPumpUtilityTickOut;

#if defined(__cplusplus) || !defined(__OBJC__)
void quantap_spectrum_pump_context_utility_tick(
    QuantapSpectrumPumpContext* _Nullable ctx,
    const QuantapSpectrumPumpUtilityTickIn* _Nullable in,
    QuantapSpectrumPumpUtilityTickOut* _Nullable out);
#endif

void quantap_spectrum_pump_context_utility_reset(QuantapSpectrumPumpContext* _Nullable ctx);

#if defined(__cplusplus) || !defined(__OBJC__)
float* _Nullable quantap_spectrum_pump_context_utility_scratch(
    QuantapSpectrumPumpContext* _Nullable ctx,
    int scratchID);
#endif

struct QuantapDACDeadline;

typedef struct QuantapVUMeterGatherTickIn {
    QuantapVUMeterStore* _Nullable store;
    QuantapPCMRingMeter* _Nullable captureRingMeter;
    QuantapPCMRingMeter* _Nullable playRingMeter;
    QuantapPCMRingMeter* _Nullable httpRingMeter;
    /// DAC lane when the Source→Sink HAL is not live: the ring the DAC would read in this output mode, or null.
    QuantapPCMRingMeter* _Nullable dacFallbackMeter;
    float rawTapL;
    float rawTapR;
    /// Source→Sink DSP block peak since the last tick. The DSP lane shows this output only, delayed to the DAC play head.
    float dspPeakL;
    float dspPeakR;
    int dspOn;
    float dspOutGainL;
    float dspOutGainR;
    int dspOutGainActive;
    /// Source→Sink deadline. While its HAL is live the DAC lane is its render peaks.
    struct QuantapDACDeadline* _Nullable dacDeadline;
    double fill;
    double seconds;
    int holding;
    int delayDSPOn;
    int delayTapFrames;
    int delayCompareFrames;
    int delayMultiplier;
} QuantapVUMeterGatherTickIn;

/// Drain ring meters and publish to `inOut->store` (no-op if null).
void quantap_vu_meter_gather_tick(QuantapVUMeterGatherTickIn* _Nullable inOut);

typedef struct QuantapAnalyserUtilityPump QuantapAnalyserUtilityPump;

typedef void (*QuantapAnalyserUtilityTickFn)(void* _Nullable context);

QuantapAnalyserUtilityPump* _Nonnull quantap_analyser_utility_pump_create(void);
void quantap_analyser_utility_pump_destroy(QuantapAnalyserUtilityPump* _Nullable pump);

void quantap_analyser_utility_pump_set_tap_vu_tick(
    QuantapAnalyserUtilityPump* _Nullable pump,
    QuantapAnalyserUtilityTickFn _Nullable fn,
    void* _Nullable context);
void quantap_analyser_utility_pump_set_spectrum_tick(
    QuantapAnalyserUtilityPump* _Nullable pump,
    QuantapAnalyserUtilityTickFn _Nullable fn,
    void* _Nullable context);

void quantap_analyser_utility_pump_start_tap_vu(
    QuantapAnalyserUtilityPump* _Nullable pump, dispatch_queue_t _Nonnull queue);
void quantap_analyser_utility_pump_stop_tap_vu(QuantapAnalyserUtilityPump* _Nullable pump);

void quantap_analyser_utility_pump_start_spectrum(
    QuantapAnalyserUtilityPump* _Nullable pump, dispatch_queue_t _Nonnull queue);
void quantap_analyser_utility_pump_stop_spectrum(QuantapAnalyserUtilityPump* _Nullable pump);

double quantap_analyser_utility_pump_cadence_hz(void);
const char* _Nonnull quantap_analyser_utility_pump_vu_queue_label(void);
const char* _Nonnull quantap_analyser_utility_pump_spectrum_queue_label(void);

#ifdef __clang__
#pragma clang assume_nonnull end
#endif

#ifdef __cplusplus
}
#endif
