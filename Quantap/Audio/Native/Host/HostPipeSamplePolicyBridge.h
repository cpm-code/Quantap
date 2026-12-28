#pragma once

#include "PolicyTables.h"

#include <stdint.h>

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

/// 1 when mix hunt should fade Local DAC before wiping (digitally non-silent).
int32_t quantap_host_pipe_fade_then_wipe_flag(int32_t digitallySilent);

#if defined(__cplusplus) || !defined(__OBJC__)
/// 1 when packed-pipe rebuild must defer while TAP lifecycle blocks DSP pipe change.
int32_t quantap_packed_pipe_rebuild_lifecycle_blocks(int32_t tapAction);
#endif

typedef struct QuantapPackedPipeRebuildSamplePolicyIn {
    QuantapTapLifeSnap life;
    int32_t usesLocalDAC;
    int32_t isExclusive;
    int32_t isLive;
    int32_t huntPhase;
    int32_t streaming;
    int32_t digitallySilent;
} QuantapPackedPipeRebuildSamplePolicyIn;

typedef struct QuantapPackedPipeRebuildSamplePolicyOut {
    int32_t lifecycleBlocks;
    int32_t idleShouldClaim;
    int32_t mayWriteClock;
    int32_t fadeThenWipe;
} QuantapPackedPipeRebuildSamplePolicyOut;

#if defined(__cplusplus) || !defined(__OBJC__)
/// Packed-pipe sample: lifecycle / idle claim / clock write / fade policy.
void quantap_packed_pipe_rebuild_sample_policy_fill(
    const QuantapPackedPipeRebuildSamplePolicyIn* _Nonnull in,
    QuantapPackedPipeRebuildSamplePolicyOut* _Nonnull out);

int32_t quantap_packed_pipe_rebuild_mix_live_usb_sets(int32_t mixLiveAtTarget, int32_t afterOffProgram);
#endif

typedef struct QuantapPipeReadyHandoffInitialPolicyIn {
    int32_t huntPhase;
    int32_t streaming;
    int32_t dacLive;
    int32_t dacExclusive;
    int32_t monitorLive;
} QuantapPipeReadyHandoffInitialPolicyIn;

typedef struct QuantapPipeReadyHandoffInitialPolicyOut {
    int32_t present;
    int32_t holdsReadyUnmute;
} QuantapPipeReadyHandoffInitialPolicyOut;

#if defined(__cplusplus) || !defined(__OBJC__)
void quantap_pipe_ready_handoff_initial_policy_fill(
    const QuantapPipeReadyHandoffInitialPolicyIn* _Nonnull in,
    QuantapPipeReadyHandoffInitialPolicyOut* _Nonnull out);
#endif

typedef struct QuantapPipeModeHopSamplePolicyIn {
    int32_t huntPhase;
    int32_t streaming;
} QuantapPipeModeHopSamplePolicyIn;

typedef struct QuantapPipeModeHopSamplePolicyOut {
    int32_t holdsReadyUSB;
} QuantapPipeModeHopSamplePolicyOut;

#if defined(__cplusplus) || !defined(__OBJC__)
void quantap_pipe_mode_hop_sample_policy_fill(
    const QuantapPipeModeHopSamplePolicyIn* _Nonnull in,
    QuantapPipeModeHopSamplePolicyOut* _Nonnull out);
#endif

typedef struct QuantapPipeCommitSamplePolicyIn {
    int32_t isStreaming;
    int32_t sessionDSPOn;
    int32_t upsampling;
    int32_t deferColdStartUSB;
    double pipeHz;
    double minRate;
    int32_t pipeMatchesOutput;
    int32_t dacEngaged;
    int32_t clockMatchesPlayRate;
    int32_t clientMatchesPlayRate;
} QuantapPipeCommitSamplePolicyIn;

typedef struct QuantapPipeCommitSamplePolicyOut {
    int32_t pipeHzOk;
    int32_t needsRebuild;
} QuantapPipeCommitSamplePolicyOut;

#if defined(__cplusplus) || !defined(__OBJC__)
void quantap_pipe_commit_sample_policy_fill(
    const QuantapPipeCommitSamplePolicyIn* _Nonnull in,
    QuantapPipeCommitSamplePolicyOut* _Nonnull out);

void quantap_pipe_ready_handoff_reenter_sample_fill(
    int32_t huntPhase,
    int32_t* _Nonnull outHoldsUntilLock);

void quantap_host_pipe_grid_hunt_session_fill(
    int32_t huntPhase,
    int32_t* _Nullable outHunting,
    int32_t* _Nullable outGridPlaying,
    int32_t* _Nullable outHandingOff);
#endif

int32_t quantap_host_pipe_dac_engaged_from_flags(
    int32_t dacLive,
    int32_t dacExclusive,
    int32_t monitorLive);

#if defined(__cplusplus) || !defined(__OBJC__)
int32_t quantap_host_pipe_target_rate_ok(double rateHz, double minRate);
#endif

enum {
    quantapDSPAlwaysBitPipeKind24 = 1,
    quantapDSPAlwaysBitPipeKind32 = 2
};

#if defined(__cplusplus) || !defined(__OBJC__)
/// Always-24 vs Always-32 rebuild flag for host sample (`kindIs24` ≠ 0 → Always-24).
int32_t quantap_dsp_always_bit_pipe_rebuilds(int32_t kindIs24, int32_t dspOn);
#endif

typedef struct QuantapDSPAlwaysBitPipeSamplePolicyIn {
    int32_t kind;
    int32_t wantOn;
    int32_t always24;
    int32_t always32;
    int32_t dspOn;
    int32_t bitExactDiagnostic;
    int32_t isPreview;
} QuantapDSPAlwaysBitPipeSamplePolicyIn;

typedef struct QuantapDSPAlwaysBitPipeSamplePolicyOut {
    int32_t blocked;
    int32_t isPreview;
    int32_t otherOn;
    int32_t unchanged;
    int32_t rebuilds;
} QuantapDSPAlwaysBitPipeSamplePolicyOut;

#if defined(__cplusplus) || !defined(__OBJC__)
/// Always-24 / Always-32 sample: block, other, unchanged, and rebuild flags.
void quantap_dsp_always_bit_pipe_sample_policy_fill(
    const QuantapDSPAlwaysBitPipeSamplePolicyIn* _Nonnull in,
    QuantapDSPAlwaysBitPipeSamplePolicyOut* _Nonnull out);
#endif

typedef struct QuantapDSPAlwaysBitPipePlanOut {
    int32_t blocked;
    int32_t clearAlways24;
    int32_t clearAlways32;
    int32_t writeClearPrefs;
    char clearLog[280];
    int32_t applyMain;
    int32_t is24;
    int32_t wantOn;
    int32_t writeMainPrefs;
    char mainLog[280];
    int32_t rebuilds;
    char rebuildReason[48];
} QuantapDSPAlwaysBitPipePlanOut;

void quantap_dsp_always_bit_pipe_decide(
    const QuantapDSPAlwaysBitPipeSamplePolicyIn* _Nonnull in,
    QuantapDSPAlwaysBitPipePlanOut* _Nonnull out);

enum {
    quantapDSPOutputBitsKindSet = 1,
    quantapDSPOutputBitsKindFollow = 2,
    quantapDSPOutputBitsKindHandoff = 3
};

typedef struct QuantapDSPOutputBitsSamplePolicyIn {
    int32_t kind;
    int32_t isPreview;
    int32_t followsSink;
    int32_t liveBits;
    int32_t advertisedHas32;
    int32_t wireFollowsInput;
    int32_t physicalIs32;
    int32_t dspOn;
    int32_t rendererMax;
    int32_t pickBits;
    int32_t currentBits;
} QuantapDSPOutputBitsSamplePolicyIn;

typedef struct QuantapDSPOutputBitsPlanOut {
    int32_t noop;
    int32_t handoffOnly;
    int32_t nextBits;
    int32_t afterLiveBits;
    int32_t writePrefs;
    int32_t widenWire;
    int32_t rebuilds;
    char logLine[160];
    char rebuildReason[96];
} QuantapDSPOutputBitsPlanOut;

void quantap_dsp_output_bits_decide(
    const QuantapDSPOutputBitsSamplePolicyIn* _Nonnull in,
    QuantapDSPOutputBitsPlanOut* _Nonnull out);

typedef struct QuantapDSPMultiplierModeSamplePolicyIn {
    int32_t requestedMode;
    int32_t currentMode;
    int32_t isPreview;
} QuantapDSPMultiplierModeSamplePolicyIn;

typedef struct QuantapDSPMultiplierModeSamplePolicyOut {
    int32_t clamped;
    int32_t changed;
    int32_t isPreview;
} QuantapDSPMultiplierModeSamplePolicyOut;

#if defined(__cplusplus) || !defined(__OBJC__)
void quantap_dsp_multiplier_mode_sample_policy_fill(
    const QuantapDSPMultiplierModeSamplePolicyIn* _Nonnull in,
    QuantapDSPMultiplierModeSamplePolicyOut* _Nonnull out);
#endif

typedef struct QuantapLocalDACEndpointPrefsSamplePolicyIn {
    int32_t usesLocalDAC;
    int32_t isPreview;
    int32_t uidEmpty;
    int32_t hasRow;
    int32_t rowHasWire;
    int32_t rowWireBits;
    int32_t rowHasMode;
    int32_t rowMode;
    int32_t rowHasBits;
    int32_t rowBits;
    int32_t rowHasVolume;
    double rowVolume;
    int32_t hasGlobalDSP;
    int32_t globalDSP;
    int32_t sessionDSP;
    int32_t currentWire;
    int32_t packedPipeBits;
    int32_t advertisedBits[8];
    int32_t advertisedCount;
    int32_t currentMode;
    int32_t currentBits;
    double currentVolume;
    int32_t allowVolumeAboveSafety;
    int32_t safetyPercent;
} QuantapLocalDACEndpointPrefsSamplePolicyIn;

typedef struct QuantapLocalDACEndpointPrefsPlanOut {
    int32_t noop;
    int32_t writeWire;
    int32_t nextWire;
    int32_t wireWidthBits;
    int32_t writeMode;
    int32_t nextMode;
    int32_t writeBits;
    int32_t nextBits;
    int32_t writeVolume;
    double clampedVolume;
    int32_t seedRow;
    int32_t seedDSPEnabled;
} QuantapLocalDACEndpointPrefsPlanOut;

void quantap_local_dac_endpoint_prefs_decide(
    const QuantapLocalDACEndpointPrefsSamplePolicyIn* _Nonnull in,
    QuantapLocalDACEndpointPrefsPlanOut* _Nonnull out);

QUANTAP_C_BRIDGE_END
