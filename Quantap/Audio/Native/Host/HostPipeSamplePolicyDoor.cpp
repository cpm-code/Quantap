#include "HostPipeSamplePolicyDoor.h"

#include "RendererCapabilitiesDoor.h"

#include "AudioDeadlinePolicy.h"
#include "FixedText.hpp"
#include "GridSessionDoor.h"
#include "HostPipeDSPChromeDoor.h"
#include "MixPlaybackDoor.h"
#include "PipeModeDoor.h"
#include "MusicPostLockDoor.h"
#include "HuntPackEngineLive.h"
#include "TrackRateNotify.h"

#include <cmath>

extern "C" {

int32_t quantap_host_pipe_fade_then_wipe_flag(int32_t digitallySilent) {
    return quantap_mix_hunt_hold_should_drain(digitallySilent) != 0 ? 1 : 0;
}

int32_t quantap_packed_pipe_rebuild_lifecycle_blocks(int32_t tapAction) {
    switch (tapAction) {
    case quantapTapActionWaitSheet:
    case quantapTapActionCreate:
    case quantapTapActionRecoverIO:
    case quantapTapActionDestroy:
        return 1;
    default:
        return 0;
    }
}

void quantap_packed_pipe_rebuild_sample_policy_fill(
    const QuantapPackedPipeRebuildSamplePolicyIn* in,
    QuantapPackedPipeRebuildSamplePolicyOut* out) {
    if (in == nullptr || out == nullptr) {
        return;
    }
    const int tapAction = quantap_tap_lifecycle_action(quantapTapEventDSPPipeChange, in->life);
    out->lifecycleBlocks = quantap_packed_pipe_rebuild_lifecycle_blocks(tapAction);
    out->idleShouldClaim =
        quantap_idle_local_dac_arm_should_claim(in->usesLocalDAC, in->isExclusive, in->isLive);
    const int holdsUnproven =
        quantap_grid_session_holds_pipe_ready_usb(in->huntPhase, in->streaming) != 0;
    out->mayWriteClock = quantap_idle_local_dac_arm_may_write_clock(holdsUnproven ? 1 : 0);
    out->fadeThenWipe = quantap_host_pipe_fade_then_wipe_flag(in->digitallySilent);
}

int32_t quantap_packed_pipe_rebuild_mix_live_usb_sets(int32_t mixLiveAtTarget, int32_t afterOffProgram) {
    return quantap_dsp_off_restamp_rebuild_usb_sets(mixLiveAtTarget, afterOffProgram);
}

void quantap_pipe_ready_handoff_initial_policy_fill(
    const QuantapPipeReadyHandoffInitialPolicyIn* in,
    QuantapPipeReadyHandoffInitialPolicyOut* out) {
    if (in == nullptr || out == nullptr) {
        return;
    }
    const int present = (in->dacLive != 0) || (in->dacExclusive != 0) || (in->monitorLive != 0);
    out->present = present ? 1 : 0;
    out->holdsReadyUnmute = quantap_grid_session_holds_pipe_ready_usb(in->huntPhase, in->streaming);
}

void quantap_pipe_mode_hop_sample_policy_fill(
    const QuantapPipeModeHopSamplePolicyIn* in,
    QuantapPipeModeHopSamplePolicyOut* out) {
    if (in == nullptr || out == nullptr) {
        return;
    }
    out->holdsReadyUSB = quantap_grid_session_holds_pipe_ready_usb(in->huntPhase, in->streaming);
}

void quantap_pipe_commit_sample_policy_fill(
    const QuantapPipeCommitSamplePolicyIn* in,
    QuantapPipeCommitSamplePolicyOut* out) {
    if (in == nullptr || out == nullptr) {
        return;
    }
    const double minRate = in->minRate > 0.0 ? in->minRate : quantap_pcm_min_rate();
    out->pipeHzOk = in->pipeHz >= minRate ? 1 : 0;
    out->needsRebuild = 0;
    if (in->pipeMatchesOutput == 0) {
        out->needsRebuild = 1;
        return;
    }
    if (in->dacEngaged != 0 && (in->clockMatchesPlayRate == 0 || in->clientMatchesPlayRate == 0)) {
        out->needsRebuild = 1;
    }
}

void quantap_pipe_ready_handoff_reenter_sample_fill(
    int32_t huntPhase,
    int32_t* outHoldsUntilLock) {
    if (outHoldsUntilLock != nullptr) {
        outHoldsUntilLock[0] = quantap_grid_session_holds_until_lock(huntPhase);
    }
}

void quantap_host_pipe_grid_hunt_session_fill(
    int32_t huntPhase,
    int32_t* outHunting,
    int32_t* outGridPlaying,
    int32_t* outHandingOff) {
    if (outHunting != nullptr) {
        outHunting[0] = quantap_grid_session_holds_until_lock(huntPhase);
    }
    if (outGridPlaying != nullptr) {
        outGridPlaying[0] = huntPhase == quantapTrackRatePhasePlaying ? 1 : 0;
    }
    if (outHandingOff != nullptr) {
        outHandingOff[0] = huntPhase == quantapTrackRatePhaseHandingOff ? 1 : 0;
    }
}

int32_t quantap_host_pipe_dac_engaged_from_flags(
    int32_t dacLive,
    int32_t dacExclusive,
    int32_t monitorLive) {
    return (dacLive != 0 || dacExclusive != 0 || monitorLive != 0) ? 1 : 0;
}

int32_t quantap_host_pipe_target_rate_ok(double rateHz, double minRate) {
    const double floor = minRate > 0.0 ? minRate : quantap_pcm_min_rate();
    return rateHz >= floor ? 1 : 0;
}

int32_t quantap_dsp_always_bit_pipe_rebuilds(int32_t kindIs24, int32_t dspOn) {
    return kindIs24 != 0 ? quantap_packed_always24_rebuilds(dspOn)
                         : quantap_packed_always32_rebuilds(dspOn);
}

void quantap_dsp_always_bit_pipe_sample_policy_fill(
    const QuantapDSPAlwaysBitPipeSamplePolicyIn* in,
    QuantapDSPAlwaysBitPipeSamplePolicyOut* out) {
    if (out == nullptr) {
        return;
    }
    if (in == nullptr) {
        *out = {};
        return;
    }
    out->blocked = in->bitExactDiagnostic != 0 ? 1 : 0;
    out->isPreview = in->isPreview != 0 ? 1 : 0;
    const int is24 = in->kind == quantapDSPAlwaysBitPipeKind24;
    out->otherOn = is24 ? (in->always32 != 0 ? 1 : 0) : (in->always24 != 0 ? 1 : 0);
    const int current = is24 ? (in->always24 != 0 ? 1 : 0) : (in->always32 != 0 ? 1 : 0);
    const int want = in->wantOn != 0 ? 1 : 0;
    out->unchanged = current == want ? 1 : 0;
    out->rebuilds = quantap_dsp_always_bit_pipe_rebuilds(is24 ? 1 : 0, in->dspOn);
}

void quantap_dsp_always_bit_pipe_decide(
    const QuantapDSPAlwaysBitPipeSamplePolicyIn* in,
    QuantapDSPAlwaysBitPipePlanOut* out) {
    if (out == nullptr) {
        return;
    }
    *out = {};
    if (in == nullptr) {
        out->blocked = 1;
        return;
    }
    QuantapDSPAlwaysBitPipeSamplePolicyOut policy = {};
    quantap_dsp_always_bit_pipe_sample_policy_fill(in, &policy);
    if (policy.blocked != 0) {
        out->blocked = 1;
        return;
    }
    const int32_t is24 = in->kind == quantapDSPAlwaysBitPipeKind24 ? 1 : 0;
    const int32_t wantOn = in->wantOn != 0 ? 1 : 0;
    out->is24 = is24;
    out->wantOn = wantOn;
    if (wantOn != 0 && policy.otherOn != 0) {
        if (is24 != 0) {
            out->clearAlways32 = 1;
            (void)quantap_always32_log_format(
                0, in->dspOn, out->clearLog, static_cast<int32_t>(sizeof(out->clearLog)));
        } else {
            out->clearAlways24 = 1;
            (void)quantap_always24_log_format(
                0, in->dspOn, out->clearLog, static_cast<int32_t>(sizeof(out->clearLog)));
        }
        out->writeClearPrefs = policy.isPreview == 0 ? 1 : 0;
    }
    if (policy.unchanged != 0) {
        return;
    }
    out->applyMain = 1;
    out->writeMainPrefs = policy.isPreview == 0 ? 1 : 0;
    if (is24 != 0) {
        (void)quantap_always24_log_format(
            wantOn, in->dspOn, out->mainLog, static_cast<int32_t>(sizeof(out->mainLog)));
    } else {
        (void)quantap_always32_log_format(
            wantOn, in->dspOn, out->mainLog, static_cast<int32_t>(sizeof(out->mainLog)));
    }
    if (policy.isPreview == 0 && policy.rebuilds != 0) {
        out->rebuilds = 1;
        const char* reason = is24 != 0
                                 ? (wantOn != 0 ? "lock pipe depth" : "follow native depth")
                                 : (wantOn != 0 ? "lock sink 32" : "follow native sink depth");
        copyCStr(out->rebuildReason, reason);
    }
}

void quantap_dsp_output_bits_decide(
    const QuantapDSPOutputBitsSamplePolicyIn* in,
    QuantapDSPOutputBitsPlanOut* out) {
    if (out == nullptr) {
        return;
    }
    *out = {};
    if (in == nullptr) {
        out->noop = 1;
        return;
    }
    const int32_t preview = in->isPreview != 0 ? 1 : 0;
    const int32_t followsSink = in->followsSink != 0 ? 1 : 0;
    const int32_t dspOn = in->dspOn != 0 ? 1 : 0;
    const char* hop = quantap_dsp_output_bits_card_hop_label();
    if (in->kind == quantapDSPOutputBitsKindFollow && followsSink != 0) {
        out->noop = 1;
        return;
    }
    if (in->kind == quantapDSPOutputBitsKindHandoff) {
        out->handoffOnly = 1;
        out->rebuilds = (preview == 0 && dspOn != 0 && followsSink != 0) ? 1 : 0;
        (void)quantap_dsp_output_bits_rebuild_reason(
            hop, 1, in->liveBits, out->rebuildReason, static_cast<int32_t>(sizeof(out->rebuildReason)));
        return;
    }
    const int32_t enabled = quantap_dsp_is_enabled(in->pickBits, in->rendererMax) != 0 ? 1 : 0;
    const int32_t nextBits = quantap_dsp_is_follow(in->pickBits) != 0
                                 ? 0
                                 : quantap_dsp_output_clamp(in->pickBits, in->rendererMax);
    const int32_t isFollow = quantap_dsp_is_follow(nextBits);
    const int32_t unchanged = isFollow != 0 ? followsSink : (in->currentBits == nextBits ? 1 : 0);
    if (enabled == 0 || unchanged != 0) {
        out->noop = 1;
        return;
    }
    const int32_t afterLiveBits =
        isFollow != 0 ? quantap_dsp_output_following(in->rendererMax) : nextBits;
    out->nextBits = nextBits;
    out->afterLiveBits = afterLiveBits;
    out->writePrefs = preview == 0 ? 1 : 0;
    out->widenWire = (afterLiveBits >= 32 && in->advertisedHas32 != 0 &&
                      in->wireFollowsInput == 0 && in->physicalIs32 == 0)
                         ? 1
                         : 0;
    out->rebuilds = (preview == 0 && dspOn != 0) ? 1 : 0;
    char label[48] = {};
    if (quantap_dsp_output_bits_pick_label(
            isFollow, afterLiveBits, label, static_cast<int32_t>(sizeof(label))) != 0) {
        (void)quantap_dsp_output_bits_log_format(
            hop, label, out->logLine, static_cast<int32_t>(sizeof(out->logLine)));
    }
    (void)quantap_dsp_output_bits_rebuild_reason(
        hop, isFollow, afterLiveBits, out->rebuildReason, static_cast<int32_t>(sizeof(out->rebuildReason)));
}

namespace {

int32_t clampMultiplierMode(int32_t mode) {
    switch (mode) {
    case 0:
    case 2:
    case 4:
    case 8:
    case 16:
        return mode;
    default:
        return 0;
    }
}

} // namespace

void quantap_dsp_multiplier_mode_sample_policy_fill(
    const QuantapDSPMultiplierModeSamplePolicyIn* in,
    QuantapDSPMultiplierModeSamplePolicyOut* out) {
    if (out == nullptr) {
        return;
    }
    if (in == nullptr) {
        *out = {};
        return;
    }
    const int32_t clamped = clampMultiplierMode(in->requestedMode);
    out->clamped = clamped;
    out->changed = clamped != in->currentMode ? 1 : 0;
    out->isPreview = in->isPreview != 0 ? 1 : 0;
}

void quantap_local_dac_endpoint_prefs_decide(
    const QuantapLocalDACEndpointPrefsSamplePolicyIn* in,
    QuantapLocalDACEndpointPrefsPlanOut* out) {
    if (out == nullptr) {
        return;
    }
    *out = {};
    if (in == nullptr || in->usesLocalDAC == 0 || in->isPreview != 0 || in->uidEmpty != 0) {
        out->noop = 1;
        return;
    }
    const int32_t followedBits = quantap_dac_following(
        in->packedPipeBits, in->advertisedBits, in->advertisedCount);
    if (in->hasRow != 0) {
        if (in->rowHasWire != 0) {
            const int32_t next = quantap_dac_is_follow(in->rowWireBits) != 0
                                     ? 0
                                     : quantap_dac_clamp(
                                           in->rowWireBits,
                                           in->advertisedBits,
                                           in->advertisedCount,
                                           in->packedPipeBits);
            if (next != in->currentWire) {
                out->writeWire = 1;
                out->nextWire = next;
                out->wireWidthBits = next == 0 ? followedBits : next;
            }
        }
        if (in->rowHasMode != 0) {
            const int32_t next = clampMultiplierMode(in->rowMode);
            if (next != in->currentMode) {
                out->writeMode = 1;
                out->nextMode = next;
            }
        }
        if (in->rowHasBits != 0) {
            const int32_t next = quantap_dsp_is_follow(in->rowBits) != 0
                                     ? 0
                                     : quantap_dsp_output_clamp(in->rowBits, 32);
            if (next != in->currentBits) {
                out->writeBits = 1;
                out->nextBits = next;
            }
        }
        if (in->rowHasVolume != 0) {
            const double clamped = quantap_volume_clamp_scalar_at(
                in->rowVolume, in->allowVolumeAboveSafety, in->safetyPercent);
            if (std::fabs(clamped - in->currentVolume) > 0.0005) {
                out->writeVolume = 1;
                out->clampedVolume = clamped;
            }
        }
        return;
    }
    out->seedRow = 1;
    out->seedDSPEnabled = (in->hasGlobalDSP != 0 ? in->globalDSP : in->sessionDSP) != 0 ? 1 : 0;
}

} // extern "C"
