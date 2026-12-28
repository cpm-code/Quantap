#include "SessionExecutionRunContext.h"
#include "SessionExecutionRunnerRunInternal.h"
#include "MixClockControl.h"
#include "FixedText.hpp"
#include "GridHuntApplyOutcomeExecutionBridge.h"
#include "HostPostLockCallbacks.h"
#include "SessionExecutionHostRunBridge.h"
#include "SessionExecutionRunHandle.h"
#include "SourceToSink.h"
#include "GridHuntMixExecutionBridge.h"
#include "MixClockWriteExecutionBridge.h"
#include "MixPlaybackBridge.h"
#include "PolicyTables.h"
#include "SessionExecutionRunnerRun.h"
#include "Control.h"
#include "StartIngestExecutionBridge.h"

#include <atomic>
#include "KeepLeaveBridge.h"
#include <cstring>

namespace {

void applyMixWriteSeedToContext(QuantapSessionExecutionRunShared* shared) {
    if (shared == nullptr) {
        return;
    }
    QuantapSessionExecutionRunContext& ctx = shared->context;
    ctx.mixWriteReason = shared->mixWriteReasonStorage;
    ctx.mixWriteMixClockReason = shared->mixWriteMixClockReasonStorage;
    ctx.packRebuildReason = shared->packRebuildReasonStorage;
}

} // namespace

extern "C" {

void quantap_session_execution_run_shared_bind_hard_leave_reason(
    QuantapSessionExecutionRunShared* shared,
    const char* reason) {
    if (shared == nullptr) {
        return;
    }
    copyCStr(shared->hardLeaveReason, reason);
}

void quantap_session_execution_run_shared_bind_grid_prove_facts(
    QuantapSessionExecutionRunShared* shared,
    int32_t tapGridSoftFeed,
    int32_t gridProveGaplessPreFence) {
    if (shared == nullptr) {
        return;
    }
    shared->gridProveTapSoftFeed = tapGridSoftFeed;
    shared->gridProveGaplessPreFence = gridProveGaplessPreFence;
}

void quantap_session_execution_run_shared_bind_mix_clock_run_seed(
    QuantapSessionExecutionRunShared* shared,
    const QuantapSessionExecutionMixClockRunSeed* seed) {
    if (shared == nullptr || seed == nullptr) {
        return;
    }
    shared->context.mixWriteRate = seed->mixWriteRate;
    shared->context.mixWriteAuthorityCode = seed->mixWriteAuthorityCode;
    shared->context.dedupedSameRateRepark = 0;
    copyCStr(shared->mixWriteReasonStorage, seed->mixWriteReason);
    shared->mixWriteMixClockReasonStorage[0] = '\0';
    shared->packRebuildReasonStorage[0] = '\0';
    shared->mixWriteContextOwned = 1;
    applyMixWriteSeedToContext(shared);
}

void quantap_session_execution_run_shared_bind_grid_hunt_mix_run_seed(
    QuantapSessionExecutionRunShared* shared,
    const QuantapSessionExecutionGridHuntMixRunSeed* seed) {
    if (shared == nullptr || seed == nullptr) {
        return;
    }
    shared->context.mixWriteRate = seed->mixWriteRate;
    shared->context.mixWriteAuthorityCode = seed->mixWriteAuthorityCode;
    shared->context.dedupedSameRateRepark = seed->dedupedSameRateRepark;
    copyCStr(shared->mixWriteReasonStorage, seed->mixWriteReason);
    copyCStr(shared->mixWriteMixClockReasonStorage, seed->mixWriteMixClockReason);
    copyCStr(shared->packRebuildReasonStorage, seed->packRebuildReason);
    shared->mixWriteContextOwned = 1;
    applyMixWriteSeedToContext(shared);
}

void quantap_session_execution_run_shared_rewire_mix_write_context(
    QuantapSessionExecutionRunShared* shared) {
    if (shared == nullptr || shared->mixWriteContextOwned == 0) {
        return;
    }
    applyMixWriteSeedToContext(shared);
}

void quantap_session_execution_run_shared_prepare_resume(
    QuantapSessionExecutionRunShared* shared,
    uint64_t parkEpoch,
    int32_t taskCancelled,
    const char* hostMixWriteReason,
    const char* hostMixWriteMixClockReason,
    const char* hostPackRebuildReason) {
    if (shared == nullptr) {
        return;
    }
    shared->context.parkEpoch = parkEpoch;
    shared->context.taskCancelled = taskCancelled;
    quantap_host_post_lock_cancel_set(taskCancelled);
    if (shared->mixWriteContextOwned != 0) {
        quantap_session_execution_run_shared_rewire_mix_write_context(shared);
        return;
    }
    shared->context.mixWriteReason = hostMixWriteReason;
    shared->context.mixWriteMixClockReason = hostMixWriteMixClockReason;
    shared->context.packRebuildReason = hostPackRebuildReason;
}

} // extern "C"

extern "C" {

void quantap_session_execution_log_drop_wrong_hz(void) {
    pushMixClockNote("grid-hunt step drop — prove holds lock");
}
void quantap_session_execution_log_requeue_skip_hard_leave(void) {
    pushMixClockNote("grid-hunt step requeue skip hard-leave — post-lock same rate");
}
void quantap_session_execution_log_walk_held(void) {
    pushMixClockNote("grid-hunt order exhausted → Held");
}
void quantap_session_execution_log_rehunt(void) {
    pushMixClockNote("grid-hunt drop → re-hunt");
}
void quantap_session_execution_log_prove_arm_keep_grace(void) {
    pushMixClockNote("keep arm — playing grace, DAC stays open");
}
void quantap_session_execution_log_prove_arm_scrub(void) {
    pushMixClockNote("scrub arm — seek-hold until settle, then playing grace");
}
void quantap_session_execution_log_prove_wipe_drop(void) {
    pushMixClockNote("grid-prove wipe — drop→hunt");
}
void quantap_session_execution_log_prove_keep_release(void) {
    pushMixClockNote("keep release — playing (same rate)");
}
void quantap_session_execution_log_prove_scrub_settle(void) {
    pushMixClockNote("scrub settle — playing");
}
void quantap_session_execution_log_keep_release_reenter_held(void) {
    pushMixClockNote("keep release accepting held after await — rate unproven");
}

void quantap_session_execution_log_requeue(int park_job_in_flight) {
    pushMixClockNote(
        park_job_in_flight != 0 ? "grid-hunt apply requeue — park in flight"
                                : "grid-hunt step requeue — hunt mix in flight");
}

void quantap_session_execution_log_step_hz(double job_hz) {
    char buf[64];
    (void)formatInto(buf, "grid-hunt step → {:.0f} Hz", job_hz);
    pushMixClockNote(buf);
}

void quantap_session_execution_log_job_abort(int exec) {
    pushMixClockNote(
        exec == quantapGridHuntApplyExecStep ? "grid-hunt step abort — newer park"
                                             : "grid-hunt play abort — newer park");
}

} // extern "C"

extern "C" {

void quantap_session_execution_grid_hunt_mix_run_seed(
    double planHz,
    int32_t dedupedSameRateRepark,
    const char* requestMixClockReason,
    const char* packReason,
    QuantapSessionExecutionGridHuntMixRunSeed* outSeed) {
    if (outSeed == nullptr) {
        return;
    }
    *outSeed = QuantapSessionExecutionGridHuntMixRunSeed{};
    outSeed->mixWriteRate = planHz;
    outSeed->dedupedSameRateRepark = dedupedSameRateRepark;
    outSeed->mixWriteAuthorityCode = quantapMixAuthorityGridHunt;
    copyCStr(outSeed->mixWriteReason, requestMixClockReason);
    copyCStr(outSeed->mixWriteMixClockReason, requestMixClockReason);
    copyCStr(outSeed->packRebuildReason, packReason);
}

void quantap_session_execution_refresh_hunt_pack_run_context(
    QuantapSessionExecutionRunContext* ctx,
    const QuantapSessionExecutionHuntPackSensorInputs* inputs) {
    if (ctx == nullptr || inputs == nullptr) {
        return;
    }
    const int mixPackOk = quantap_hal_rate_matches(inputs->huntPackHz, inputs->mixNativeHz);
    const int bufferMatches = quantap_local_dac_format_matches(
        inputs->targetRate,
        inputs->targetDepth,
        inputs->targetChannels,
        inputs->targetFloat,
        inputs->bufferRate,
        inputs->bufferDepth,
        inputs->bufferChannels,
        inputs->bufferFloat);
    ctx->huntPackMixOk = mixPackOk;
    ctx->huntPackBufferMatches = bufferMatches;
    ctx->dspLoopLive = inputs->dspLoopLive;
    ctx->lockOwnsEgress = inputs->lockOwnsEgress;
    ctx->dspUpsampling = inputs->dspUpsampling;
}

void quantap_session_execution_run_context_wire_host_mix_strings(
    QuantapSessionExecutionRunContext* ctx,
    const char* mixWriteReason,
    const char* mixWriteMixClockReason,
    const char* packRebuildReason) {
    if (ctx == nullptr) {
        return;
    }
    ctx->mixWriteReason = mixWriteReason;
    ctx->mixWriteMixClockReason = mixWriteMixClockReason;
    ctx->packRebuildReason = packRebuildReason;
}

void quantap_session_execution_run_context_bind_host_session(
    QuantapSessionExecutionRunContext* ctx,
    const QuantapSessionExecutionRunContextSessionScalars* scalars,
    const char* mixWriteReason,
    const char* mixWriteMixClockReason,
    const char* packRebuildReason) {
    quantap_session_execution_run_context_bind_session_scalars(ctx, scalars);
    quantap_session_execution_run_context_wire_host_mix_strings(
        ctx, mixWriteReason, mixWriteMixClockReason, packRebuildReason);
}

void quantap_session_execution_run_context_bind_session_scalars(
    QuantapSessionExecutionRunContext* ctx,
    const QuantapSessionExecutionRunContextSessionScalars* scalars) {
    if (ctx == nullptr || scalars == nullptr) {
        return;
    }
    ctx->parkEpoch = scalars->parkEpoch;
    ctx->jobEpoch = scalars->jobEpoch;
    ctx->taskCancelled = scalars->taskCancelled;
    ctx->isStreaming = scalars->isStreaming;
    ctx->tapIOArmed = scalars->tapIOArmed;
    ctx->mixDumpDevice = scalars->mixDumpDevice;
    ctx->mixWriteRate = scalars->mixWriteRate;
    ctx->mixWriteAuthorityCode = scalars->mixWriteAuthorityCode;
    ctx->mixWriteHasPath = scalars->mixWriteHasPath;
    ctx->mixWritePath = scalars->mixWritePath;
    ctx->dedupedSameRateRepark = scalars->dedupedSameRateRepark;
    ctx->playCandidateBits = scalars->playCandidateBits;
    ctx->playLockedHz = scalars->playLockedHz;
    ctx->loopbackRate = scalars->loopbackRate;
    ctx->dspUpsampling = scalars->dspUpsampling;
    ctx->lockOwnsEgress = scalars->lockOwnsEgress;
    ctx->dspLoopLive = scalars->dspLoopLive;
    ctx->gridHuntParkJobInFlight = scalars->gridHuntParkJobInFlight;
}

void quantap_session_execution_run_context_bind_mix_clock_open_sensors(
    QuantapSessionExecutionRunContext* ctx,
    const QuantapSessionExecutionMixClockOpenSensorScalars* sensors) {
    if (ctx == nullptr || sensors == nullptr) {
        return;
    }
    ctx->mixClockOpenCadenceHz = sensors->cadenceHz;
    ctx->mixClockOpenCadenceLost = sensors->cadenceLost;
    ctx->mixClockOpenAbnormalStops = sensors->abnormalStops;
    ctx->mixClockOpenTapOverloads = sensors->tapOverloads;
}

} // extern "C"

std::atomic<QuantapControl*> g_session_execution_control{nullptr};

extern "C" {

void quantap_control_bind_session_execution(QuantapControl* control) {
    g_session_execution_control.store(control, std::memory_order_release);
}

} // extern "C"

extern "C" {

void quantap_start_ingest_execution_plan_write(
    int tapAction,
    int parkSkip,
    double parkHz,
    QuantapStartIngestExecutionPlan* outPlan) {
    if (outPlan == nullptr) {
        return;
    }
    std::memset(outPlan, 0, sizeof(*outPlan));
    outPlan->tapAction = tapAction;
    outPlan->parkSkip = parkSkip;
    outPlan->parkHz = parkHz;
    if (quantap_tap_start_ingest_blocks_for_wait_sheet(tapAction) != 0) {
        outPlan->blockedWaitSheet = 1;
        return;
    }
    if (tapAction == quantapTapActionCreate) {
        outPlan->ops[outPlan->count++] = kStartIngestOpInstallTap;
        outPlan->ops[outPlan->count++] = kStartIngestOpArmTapIO;
    } else if (tapAction == quantapTapActionRecoverIO) {
        outPlan->ops[outPlan->count++] = kStartIngestOpArmTapIO;
    }
    outPlan->ops[outPlan->count++] = kStartIngestOpPrepareFormats;
    outPlan->ops[outPlan->count++] = kStartIngestOpMusicVolumeForce;
    if (parkSkip == quantapStartParkSkipNone) {
        outPlan->ops[outPlan->count++] = kStartIngestOpParkHunt;
    } else {
        outPlan->ops[outPlan->count++] = kStartIngestOpWriteMixClock;
    }
    outPlan->ops[outPlan->count++] = kStartIngestOpStartRenderer;
    outPlan->ops[outPlan->count++] = kStartIngestOpWaitTapDSP;
    outPlan->ops[outPlan->count++] = kStartIngestOpFinishBringUp;
    outPlan->ops[outPlan->count++] = kStartIngestOpListenStart;
}

} // extern "C"
