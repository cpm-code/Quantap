#pragma once

#include "AnalyserUtilityGatherBridge.h"
#include "SpectrumPumpPublishBridge.h"
#include "SpectrumSharedBufferBridge.h"

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

/// Spectrum FFT execute, recording-floor chrome, and `QuantapSpectrumPumpPublishIn` assembly.
/// Production ticks use `quantap_spectrum_pump_context_tick_source_to_sink`, which gathers PCM then calls `quantap_spectrum_pump_context_execute_and_publish`.

typedef struct QuantapSpectrumPumpPushMode {
    int fftSize;
    int window;
    int hold;
    int channel;
    int otherChannel;
    int underlayOther;
    int average;
    int averageInfinite;
    double averageAlpha;
    double smooth;
    double slopeDbPerOctave;
    double floorDb;
    int secondary;
    double peakHoldSeconds;
    double rmsTauSeconds;
    int usesLUFS;
    int meteringIsLUFSSL;
    double rmsBiasDb;
    double lufsOffsetDb;
} QuantapSpectrumPumpPushMode;

typedef struct QuantapSpectrumPumpPublishChrome {
    int holdMode;
    int deltaA;
    int deltaB;
    int underlayOther;
    int secondaryNone;
} QuantapSpectrumPumpPublishChrome;

typedef struct QuantapSpectrumPumpExecuteIn {
    double now;
    int dspOn;
    int holdLive;
    int sessionMultiplier;
    QuantapSpectrumRing* _Nullable ringTap;
} QuantapSpectrumPumpExecuteIn;

void quantap_spectrum_pump_context_set_push_mode(
    QuantapSpectrumPumpContext* _Nullable ctx,
    const QuantapSpectrumPumpPushMode* _Nullable tapMode,
    const QuantapSpectrumPumpPushMode* _Nullable overlayMode);

void quantap_spectrum_pump_context_set_publish_chrome(
    QuantapSpectrumPumpContext* _Nullable ctx,
    const QuantapSpectrumPumpPublishChrome* _Nullable chrome);

void quantap_spectrum_pump_context_execute_reset(QuantapSpectrumPumpContext* _Nullable ctx);

#if defined(__cplusplus) || !defined(__OBJC__)
void quantap_spectrum_pump_context_execute_and_publish(
    QuantapSpectrumPumpContext* _Nullable ctx,
    QuantapSpectrumStore* _Nullable store,
    const QuantapSpectrumPumpExecuteIn* _Nullable execIn,
    const QuantapSpectrumPumpUtilityTickOut* _Nullable tickOut);
#endif

typedef struct QuantapSpectrumPumpSourceToSinkTickIn {
    int runsFFT;
    double now;
    QuantapSpectrumRing* _Nullable ringTap;
    QuantapSpectrumRing* _Nullable ringHold;
    QuantapSpectrumRing* _Nullable ringDSP;
    QuantapSpectrumRing* _Nullable ringDSPB;
    QuantapSpectrumRing* _Nullable ringTone;
    QuantapSpectrumRing* _Nullable ringShaped;
} QuantapSpectrumPumpSourceToSinkTickIn;

/// Drains Source→Sink DSP & Source spectrum rings, decides hop gates, gathers windows,
/// executes FFTs + meters, and publishes into `store` in one C++ call.
/// Returns the number of executed hops (0 when idle).
int quantap_spectrum_pump_context_tick_source_to_sink(
    QuantapSpectrumPumpContext* _Nullable ctx,
    QuantapSpectrumStore* _Nullable store,
    const QuantapSpectrumPumpSourceToSinkTickIn* _Nullable tickIn);

QUANTAP_C_BRIDGE_END
