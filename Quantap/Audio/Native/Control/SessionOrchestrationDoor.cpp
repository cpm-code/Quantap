#include "SessionOrchestrationDoor.h"
#include "GridHuntListen.h"
#include "MixPlaybackDoor.h"
#include <cstring>
#include <string>
#include "FixedText.hpp"
#include "SessionExecutionControlState.h"
#include "MixClockWriteExecutionDoor.h"
#include "StartIngestExecutionDoor.h"
#include "AudioDeadlinePolicy.h"
#include "GridHuntJobSpawnExecutionDoor.h"
#include "HuntPackParkState.h"
#include "KeepLeaveDoor.h"
#include "PlayPathFacts.h"
#include "PolicyTablesSourceToSink.h"
#include "SessionExecutionHostRunDoor.h"
#include "SessionExecutionInternal.h"
#include "SessionExecutionRunContext.h"
#include "SessionOrchestrationState.h"
#include <atomic>
#include <cmath>
#include <pthread.h>

namespace {

using quantap::policy::liveRate;
using quantap::policy::ratesMatch;

bool liveRate(double hz, double minRate) noexcept { return std::isfinite(hz) && hz >= minRate; }

int32_t pickBits(int32_t live, int32_t music) {
    if (live == 16 || live == 24 || live == 32) return live;
    if (music == 16 || music == 24) return music;
    return 24;
}

} // namespace

extern "C" {

int32_t quantap_signal_path_is_hunting(int32_t streaming, int32_t phase) {
    if (streaming == 0) return 0;
    switch (int(phase)) {
    case quantapSignalPathPhaseHunting:
    case quantapSignalPathPhaseIdle:
    case quantapSignalPathPhaseHeld:
    case quantapSignalPathPhaseHandingOff:
        return 1;
    case quantapSignalPathPhasePlaying:
    default:
        return 0;
    }
}

int32_t quantap_signal_path_park_known(
    int32_t sinkArmed, double clockHz, double loopbackHz, double minRate,
    int32_t hadProvenLock) {
    // Parked greens are only for a path proved in this session (after Stop).
    // A remembered DAC plus the idle/cold-start clock is not a lock.
    if (hadProvenLock == 0) return 0;
    if (sinkArmed == 0) return 0;
    return (liveRate(clockHz, minRate) || liveRate(loopbackHz, minRate)) ? 1 : 0;
}

int32_t quantap_signal_path_source_proven(
    int32_t hunting, int32_t showsBitPerfect, int32_t streaming, int32_t parkKnown) {
    if (hunting != 0) return 0;
    if (showsBitPerfect != 0) return 1;
    if (streaming != 0) return 0;
    return parkKnown != 0 ? 1 : 0;
}

void quantap_signal_path_mix_detail(
    int32_t hunting, int32_t hasClock, const char* clockLabel,
    int32_t hasLoopback, const char* loopbackLabel, char* out, int cap) {
    if (hunting != 0) {
        copyCStrSigned(out, cap, "Cadence");
        return;
    }
    if (hasClock != 0 && clockLabel != nullptr && clockLabel[0] != '\0') {
        copyCStrSigned(out, cap, clockLabel);
        return;
    }
    if (hasLoopback != 0 && loopbackLabel != nullptr && loopbackLabel[0] != '\0') {
        copyCStrSigned(out, cap, loopbackLabel);
        return;
    }
    copyCStrSigned(out, cap, "\xE2\x80\x94"); // —
}

void quantap_signal_path_source_detail(
    int32_t hunting, int32_t showsBitPerfect, int32_t nativeBits,
    const char* hopWord, const char* quality, int32_t streaming, int32_t parkKnown,
    char* out, int cap) {
    if (hunting != 0) {
        copyCStrSigned(out, cap, "muted \xC2\xB7 hunting"); // middot
        return;
    }
    if (showsBitPerfect != 0) {
        if (nativeBits >= 24) {
            copyCStrSigned(out, cap, "24-bit lock");
            return;
        }
        if (hopWord != nullptr && hopWord[0] != '\0') {
            copyCStrSigned(out, cap, hopWord);
            return;
        }
        copyCStrSigned(out, cap, "\xE2\x80\x94");
        return;
    }
    if (quality != nullptr && quality[0] != '\0' && std::strcmp(quality, "\xE2\x80\x94") != 0 &&
        (streaming != 0 || parkKnown == 0 || std::strcmp(quality, "no data") != 0)) {
        copyCStrSigned(out, cap, quality);
        return;
    }
    if (streaming == 0 && parkKnown != 0) {
        copyCStrSigned(out, cap, "ready");
        return;
    }
    copyCStrSigned(out, cap, "\xE2\x80\x94");
}

int32_t quantap_dsp_off_pick_bits(int32_t liveBits, int32_t musicBits) {
    return pickBits(liveBits, musicBits);
}

QuantapDSPOffPipe quantap_dsp_off_mix_pipe(
    double mixHz, int32_t liveBits, int32_t channels, double minRate, double fallbackRate) {
    QuantapDSPOffPipe out{};
    const int32_t bits = (liveBits == 16 || liveBits == 24 || liveBits == 32) ? liveBits : 24;
    const int32_t ch = channels > 2 ? channels : 2;
    if (liveRate(mixHz, minRate)) {
        out.sampleRate = mixHz;
        out.bitDepth = bits;
        out.channels = ch;
        return out;
    }
    out.sampleRate = fallbackRate;
    out.bitDepth = bits;
    out.channels = ch;
    return out;
}

int32_t quantap_dsp_off_adopt_keeps_pipe(
    double pipeHz, int32_t pipeChannels, double mixHz, int32_t bits, QuantapDSPOffPipe* fallback) {
    if (quantap_grid_hunt_rate_mask_bit(pipeHz) >= 0 && quantap_hal_rate_matches(pipeHz, mixHz) != 0) return 1;
    if (fallback != nullptr) {
        fallback->sampleRate = mixHz;
        fallback->bitDepth = bits;
        fallback->channels = pipeChannels > 2 ? pipeChannels : 2;
    }
    return 0;
}

} // extern "C"

namespace {
std::atomic<int32_t> gParkJobPeelOverlayPending{0};
} // namespace

extern "C" {

void quantap_session_execution_job_spawn_note_park_in_flight(
    QuantapSessionExecutionRunContext* run_ctx) {
    if (run_ctx != nullptr) {
        run_ctx->gridHuntParkJobInFlight = 1;
    }
    quantap_hunt_pack_park_live_set_in_flight(1);
    if (run_ctx != nullptr) {
        gParkJobPeelOverlayPending.store(1, std::memory_order_relaxed);
    }
}

void quantap_session_execution_park_job_peel_overlay_ack(void) {
    gParkJobPeelOverlayPending.store(0, std::memory_order_relaxed);
}

void quantap_session_execution_apply_outcome_spawn_job(
    const QuantapGridHuntJobPlan* job,
    uint64_t step_epoch,
    QuantapSessionExecutionRunContext* run_ctx) {
    if (job == nullptr || job->hasJob == 0 || run_ctx == nullptr) {
        return;
    }
    QuantapGridHuntJobSpawnExecutionPlan spawn{};
    quantap_grid_hunt_job_spawn_execution_plan(
        job->kind,
        job->invalidateGeneration,
        job->disarmOnInvalidate,
        job->mintGeneration,
        job->forceColdStart,
        job->playBits,
        job->hz,
        step_epoch,
        &spawn);
    quantap_session_execution_run_job_spawn(
        &spawn, run_ctx);
}

} // extern "C"

extern "C" {

int quantap_scrub_fresh_window_is_fresh_clean(int confirmWindows, int baselineConfirm) {
    return ((confirmWindows > baselineConfirm) ? 1 : 0);
}

int quantap_scrub_fresh_window_may_release_scrub(int awaitFresh, int freshCleanWindow) {
    if (awaitFresh == 0) {
        return 1;
    }
    return ((freshCleanWindow != 0) ? 1 : 0);
}

int quantap_tap_sliding_feed_skip_off_vote(int huntArmed, int cadenceGood) {
    return ((huntArmed != 0 && cadenceGood == 0) ? 1 : 0);
}

} // extern "C"

extern "C" {

int quantap_keep_leave_should_arm_step_requeue_hard_leave(
    int ownsLockRate,
    int whyGridOff,
    double candidateHz,
    double lockedHz,
    int huntTaskInFlight) {
    if (huntTaskInFlight == 0) {
        return 1;
    }
    if (ownsLockRate == 0) {
        return 1;
    }
    if (whyGridOff == 0) {
        return 1;
    }
    if (ratesMatch(candidateHz, lockedHz) == 0) {
        return 1;
    }
    return 0;
}

} // extern "C"

extern "C" {

int quantap_grid_hunt_pack_match_early_go_applies(int sessionPhase) {
    return sessionPhase == quantapKeepLeavePhaseHunting ? 1 : 0;
}

int quantap_grid_hunt_may_open_keep_egress(int silent, int musicIO) {
    return quantap_grid_hunt_is_pause_or_silent(silent, musicIO) == 0 ? 1 : 0;
}

int quantap_grid_hunt_should_log_skip_play(
    int sessionPhase, double candidateHz, int mayPlay) {
    if (mayPlay != 0) return 0;
    switch (sessionPhase) {
    case quantapKeepLeavePhaseHunting:
    case quantapKeepLeavePhaseHeld:
        return quantap_grid_hunt_rate_mask_bit(candidateHz) >= 0 ? 1 : 0;
    case quantapKeepLeavePhaseIdle:
    case quantapKeepLeavePhaseHandingOff:
    case quantapKeepLeavePhasePlaying:
    default:
        return 0;
    }
}

int quantap_mix_clock_hunt_grid_verdict(
    int silent, int lost, int gridPerfect16, int gridPerfect24, int modified24) {
    if (silent != 0) return quantapMixClockHuntGridVerdictSilent;
    if (lost != 0) return quantapMixClockHuntGridVerdictDark;
    if (modified24 != 0) return quantapMixClockHuntGridVerdictModified;
    if (gridPerfect16 != 0) return quantapMixClockHuntGridVerdictPerfect16;
    if (gridPerfect24 != 0) return quantapMixClockHuntGridVerdictPerfect24;
    return quantapMixClockHuntGridVerdictUnresolved;
}

} // extern "C"

namespace {

std::atomic<int> gPendingOpen{0};
std::atomic<int> gDSPGateFlushed{0};
std::atomic<int> gPreserveLockPending{0};

} // namespace

extern "C" {

int quantap_hunt_egress_pending_open(void) {
    return gPendingOpen.load(std::memory_order_acquire);
}

void quantap_hunt_egress_set_pending_open(int on) {
    gPendingOpen.store(on != 0 ? 1 : 0, std::memory_order_release);
}

int quantap_hunt_egress_dsp_gate_flushed(void) {
    return gDSPGateFlushed.load(std::memory_order_acquire);
}

void quantap_hunt_egress_set_dsp_gate_flushed(int on) {
    gDSPGateFlushed.store(on != 0 ? 1 : 0, std::memory_order_release);
}

int quantap_hunt_egress_preserve_lock_pending(void) {
    return gPreserveLockPending.load(std::memory_order_acquire);
}

void quantap_hunt_egress_set_preserve_lock_pending(int on) {
    gPreserveLockPending.store(on != 0 ? 1 : 0, std::memory_order_release);
}

} // extern "C"

extern "C" {

void quantap_keep_prove_plan_leave_tick(
    int32_t verdict,
    int softRide,
    int modified24,
    int leaveWasWall,
    double lockedHz,
    double preferredHz,
    int hasPreferred,
    QuantapKeepProveLeaveTickPlan* outPlan) {
    QuantapKeepProveLeaveTickPlan plan{};
    plan.action = quantapKeepProveLeaveTickArmHardLeave;
    plan.logWhy = quantapKeepProveLeaveLogKeepUnproven;
    if (outPlan == nullptr) {
        return;
    }
    if (verdict == quantapKeepProveVerdictDrop) {
        plan.logWhy = quantapKeepProveLeaveLogWrongRate;
        *outPlan = plan;
        return;
    }
    if (verdict != quantapKeepProveVerdictLeave) {
        plan.action = quantapKeepProveLeaveTickHold;
        *outPlan = plan;
        return;
    }
    plan.logWhy =
        leaveWasWall != 0 ? quantapKeepProveLeaveLogKeepWall
                          : quantapKeepProveLeaveLogKeepUnproven;
    if (softRide == 0) {
        *outPlan = plan;
        return;
    }
    if (hasPreferred != 0 && liveRate(lockedHz) && !ratesMatch(preferredHz, lockedHz)) {
        plan.hasPreselectedHz = 1;
        plan.preselectedHz = preferredHz;
        *outPlan = plan;
        return;
    }
    if (leaveWasWall != 0) {
        plan.action = quantapKeepProveLeaveTickHold;
        *outPlan = plan;
        return;
    }
    if (modified24 != 0) {
        plan.dirtyCold = 1;
        *outPlan = plan;
        return;
    }
    plan.action = quantapKeepProveLeaveTickHold;
    *outPlan = plan;
}

} // extern "C"
