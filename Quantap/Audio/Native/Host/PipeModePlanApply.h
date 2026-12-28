#pragma once

#include <stdint.h>

#include "Control.h"
#include "DACClockIntent.h"
#include "DACControl.h"
#include "DSPMultiplierSession.h"
#include "LivePipelineBridge.h"
#include "PipeModeBridge.h"
#include "PipeModeExecApply.h"
#include "PipeModeHopSession.h"
#include "SourceToSink.h"

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

enum {
    quantapPipeModePlanRateCap = 32,
    quantapPipeModePlanModeCap = 48,
    quantapPipeModePlanDepthCap = 8,
    quantapPipeModePlanAllowedCap = 8,
    quantapPipeModePlanSettingsCap = 4,
    quantapPipeModePlanLabelCap = 48,
    quantapPipeModePlanDACCap = 64
};

struct QuantapPipeModeHostWork;

typedef void (*QuantapPipeModePlanClampFn)(
    void* _Nullable ctx, struct QuantapPipeModeHostWork* _Nullable work);

typedef struct QuantapPipeModeHostWork {
    void* _Nullable clockIntent;
    void* _Nullable control;
    void* _Nullable fanout;
    QuantapPipeModePlanClampFn _Nullable clampFn;
    void* _Nullable clampCtx;
    int32_t hasSettings;
    QuantapControlSessionPayload settings;
    QuantapLivePipelineKernelSnap kernel;
    QuantapSourceToSinkLiveRun liveRun;
    QuantapSourceToSinkLiveRun liveRunOn;
    int32_t hasVolume;
    QuantapDACVolumeRequest volume;
    int32_t hasMultiplier;
    QuantapDSPMultiplierApplySampleIn multiplier;
    double rates[quantapPipeModePlanRateCap];
    int32_t rateCount;
    double modeRates[quantapPipeModePlanModeCap];
    int modeDepths[quantapPipeModePlanModeCap];
    int32_t modeCount;
    int bitDepths[quantapPipeModePlanDepthCap];
    int32_t depthCount;
    int allowed[quantapPipeModePlanAllowedCap];
    int32_t allowedCount;
    int32_t blocked;
    int32_t currentEnabled;
    int32_t currentMultiplier;
    uint64_t generation;
    int32_t modeWire;
    double musicHz;
    int32_t musicBits;
    int32_t musicChannels;
    double pipeHz;
    int32_t pipeBits;
    int32_t pipeChannels;
    char musicLabel[quantapPipeModePlanLabelCap];
    char pipeLabel[quantapPipeModePlanLabelCap];
    char dacSummary[quantapPipeModePlanDACCap];
    int32_t enginePlaying;
    int32_t tapIOStartArmed;
    double syncMs;
    double lanLeadSeconds;
    int32_t usesRemoteHTTP;
    int32_t needsFanout;
    double bufferTapRate;
    double leadRate;
    double mixHzOff;
} QuantapPipeModeHostWork;

typedef struct QuantapPipeModePlanResult {
    int32_t enabledValid;
    int32_t isUpsamplingEnabled;
    int32_t multiplierValid;
    int32_t upsampleMultiplier;
    int32_t generationValid;
    uint64_t dspPipeGeneration;
    int32_t pipeModeValid;
    int32_t pipeMode;
    int32_t holdMixHuntWait;
    int32_t refreshHoldChrome;
    int32_t clearAutoOff;
    /// 0 leaves the flag, 1 sets it, 2 clears it.
    int32_t userChoseOff;
    int32_t clearDSPAB;
    int32_t ditherValid;
    int32_t ditherCode;
    int32_t chainValid;
    double chainMusicHz;
    int32_t chainMusicBits;
    int32_t chainMusicChannels;
    double chainPipeHz;
    int32_t chainPipeBits;
    int32_t chainPipeChannels;
    int32_t chainWaiting;
    char chainLog[192];
    int32_t bufferValid;
    double liveSeconds;
    double packedCeiling;
    double dacCeiling;
    int32_t clockArmedOn;
    int32_t clockCleared;
    int32_t persistEnabledValid;
    int32_t persistEnabled;
    int32_t profileValid;
    int32_t profileOn;
    int32_t publishDelay;
    int32_t syncAB;
    /// 0 none, 1 spawn On, 2 spawn Off.
    int32_t spawn;
    uint64_t spawnJob;
    uint64_t spawnOffEpoch;
    int32_t spawnDeferShrink;
    int32_t spawnWillRebuild;
    QuantapDACVolumeRequest volume;
    int32_t volumePending;
    int32_t volumeNeedsUSBGate;
    int32_t volumePosted;
    int32_t settingsCount;
    QuantapControlSessionPayload settings[quantapPipeModePlanSettingsCap];
    char blockLog[160];
    char enabledLog[160];
} QuantapPipeModePlanResult;

void quantap_pipe_mode_host_work_copy_caps(
    QuantapPipeModeHostWork* _Nullable work,
    const double* _Nullable rates,
    int32_t rateCount,
    const double* _Nullable modeRates,
    const int32_t* _Nullable modeDepths,
    int32_t modeCount,
    const int32_t* _Nullable bitDepths,
    int32_t depthCount,
    const int32_t* _Nullable allowed,
    int32_t allowedCount);

void quantap_pipe_mode_plan_bind_hop(
    QuantapPipeModeHostWork* _Nullable work,
    QuantapPipeModePlanResult* _Nullable result);

void quantap_pipe_mode_plan_apply_exec(
    QuantapPipeModeExecStepSession* _Nullable session,
    const QuantapPipeModeActionPlan* _Nullable plan,
    QuantapPipeModeHostWork* _Nullable work,
    QuantapPipeModePlanResult* _Nullable result);

#if defined(__cplusplus) || !defined(__OBJC__)
void quantap_pipe_mode_plan_apply_hop(
    const QuantapPipeModeHopEffect* _Nullable effect,
    QuantapPipeModeHostWork* _Nullable work,
    QuantapPipeModePlanResult* _Nullable result);

int32_t quantap_pipe_mode_plan_apply_bound_hop(
    const QuantapPipeModeHopEffect* _Nullable effect);
#endif

void quantap_pipe_mode_plan_commit_posts(
    const QuantapPipeModeHostWork* _Nullable work,
    QuantapPipeModePlanResult* _Nullable result);

QUANTAP_C_BRIDGE_END
