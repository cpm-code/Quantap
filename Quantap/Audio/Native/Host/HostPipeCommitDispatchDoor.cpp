#include "HostPipeCommitDispatchDoor.h"
#include "HostPipeCommitCallbacks.h"
#include "HostPipeCommitPerformRoute.h"
#include "PaintTable.hpp"
#include "PipeModeExecApply.h"
#include <array>
#include "PackedPipeRebuildSession.h"
#include "PipeCommitSession.h"
#include "PipeModeHopSession.h"
#include "PipeMuteSwitchSession.h"
#include "PipeReadyHandoffSession.h"
#include "DSPPrepareCommitSession.h"
#include "DSPMultiplierSession.h"
#include "DSPTapClockAdoptSession.h"
#include "EgressRateDoor.h"
#include "ReadyOutputSession.h"
#include <span>
#include "AudioDeadlinePolicy.h"
#include "UnfairLock.hpp"
#include <atomic>
#include <pthread.h>

namespace {

constexpr auto kSampleVariantInFamily = std::to_array<PaintCodeIntRow>({
    {quantapHostSamplePrepareMay, quantapHostPipeSampleVariantPrepareMay},
    {quantapHostSamplePrepareAfter, quantapHostPipeSampleVariantPrepareAfter},
    {quantapHostSamplePrepareTail, quantapHostPipeSampleVariantPrepareTail},
    {quantapHostSamplePackedRebuild, quantapHostPipeSampleVariantPackedRebuild},
    {quantapHostSamplePackedRebuildMixLive, quantapHostPipeSampleVariantPackedRebuildMixLive},
    {quantapHostSamplePipeModeExec, quantapHostPipeSampleVariantPipeModeExec},
    {quantapHostSamplePipeModeExecPrepare, quantapHostPipeSampleVariantPipeModeExecPrepare},
    {quantapHostSamplePipelineHTTP, quantapHostPipeSampleVariantAuxPipelineHTTP},
    {quantapHostSampleDownstreamPipe, quantapHostPipeSampleVariantAuxDownstreamPipe},
    {quantapHostSampleRestore, quantapHostPipeSampleVariantAuxRestore},
});

constexpr auto kSampleKindForFamily = std::to_array<PaintCodeIntRow>({
    {quantapHostPipePerformFamilyPipeMuteSwitch, quantapHostSampleMuteSwitch},
    {quantapHostPipePerformFamilyDSPTapClockAdopt, quantapHostSampleDSPTapClockAdopt},
    {quantapHostPipePerformFamilyDSPMultiplier, quantapHostSampleDSPMultiplier},
    {quantapHostPipePerformFamilyPipeCommit, quantapHostSamplePipeCommit},
    {quantapHostPipePerformFamilyPipeReadyHandoff, quantapHostSamplePipeReadyHandoff},
    {quantapHostPipePerformFamilyEgress, quantapHostSampleEgress},
    {quantapHostPipePerformFamilyPipeModeHop, quantapHostSamplePipeModeHop},
});

constexpr auto kSampleSwiftDispatch = std::to_array<PaintCodeIntRow>({
    {quantapHostSamplePrepareMay, quantapHostPipeSampleDispatchPrepareMay},
    {quantapHostSamplePrepareAfter, quantapHostPipeSampleDispatchPrepareAfter},
    {quantapHostSampleMuteSwitch, quantapHostPipeSampleDispatchMuteSwitch},
    {quantapHostSamplePackedRebuild, quantapHostPipeSampleDispatchPackedRebuild},
    {quantapHostSamplePackedRebuildMixLive, quantapHostPipeSampleDispatchPackedRebuildMixLive},
    {quantapHostSampleDSPTapClockAdopt, quantapHostPipeSampleDispatchDSPTapClockAdopt},
    {quantapHostSampleDSPMultiplier, quantapHostPipeSampleDispatchDSPMultiplier},
    {quantapHostSamplePipeCommit, quantapHostPipeSampleDispatchPipeCommit},
    {quantapHostSamplePipeReadyHandoff, quantapHostPipeSampleDispatchPipeReadyHandoff},
    {quantapHostSampleEgress, quantapHostPipeSampleDispatchEgress},
    {quantapHostSamplePipeModeHop, quantapHostPipeSampleDispatchPipeModeHop},
    {quantapHostSamplePipelineHTTP, quantapHostPipeSampleDispatchPipelineHTTP},
    {quantapHostSampleDownstreamPipe, quantapHostPipeSampleDispatchDownstreamPipe},
    {quantapHostSampleRestore, quantapHostPipeSampleDispatchRestore},
});

constexpr auto kPerformSwiftDispatch = std::to_array<PaintCodeIntRow>({
    {quantapHostPipePerformFamilyDSPPrepareCommit, quantapHostPipePerformDispatchDSPPrepareCommit},
    {quantapHostPipePerformFamilyPackedPipeRebuild, quantapHostPipePerformDispatchPackedPipeRebuild},
    {quantapHostPipePerformFamilyDSPMultiplier, quantapHostPipePerformDispatchDSPMultiplier},
    {quantapHostPipePerformFamilyPipeCommit, quantapHostPipePerformDispatchPipeCommit},
    {quantapHostPipePerformFamilyPipeModeHop, quantapHostPipePerformDispatchPipeModeHop},
    {quantapHostPipePerformFamilyPipeModeExec, quantapHostPipePerformDispatchPipeModeExec},
});

} // namespace

extern "C" {

int32_t quantap_host_pipe_sample_variant_in_family(int32_t kind) {
    const int32_t v = paintIntByCode(std::span{kSampleVariantInFamily}, kind, -1);
    return v >= 0 ? v : quantapHostPipeSampleVariantUnknown;
}

int32_t quantap_host_pipe_sample_expected_kind_for_family(int32_t family) {
    return paintIntByCode(std::span{kSampleKindForFamily}, family, 0);
}

int32_t quantap_host_pipe_perform_pipe_mode_exec_lane(int32_t action) {
    if (quantap_host_pipe_perform_is_pipe_mode_exec_step(action) != 0) {
        return 1;
    }
    if (quantap_host_pipe_perform_is_pipe_mode_exec_duty(action) != 0) {
        return 0;
    }
    return -1;
}

int32_t quantap_host_pipe_sample_swift_dispatch_index(int32_t kind) {
    if (quantap_host_pipe_sample_routed(kind) == 0) {
        return -1;
    }
    return paintIntByCode(std::span{kSampleSwiftDispatch}, kind, -1);
}

int32_t quantap_host_pipe_perform_swift_dispatch_index(int32_t action) {
    if (quantap_host_pipe_perform_action_is_swift_no_op(action) != 0) {
        return -1;
    }
    if (quantap_host_pipe_session_perform_routed(action) == 0) {
        return -1;
    }
    const int32_t family = quantap_host_pipe_perform_family(action);
    if (family == quantapHostPipePerformFamilyPipeModeExec &&
        quantap_host_pipe_perform_pipe_mode_exec_lane(action) != 0) {
        return -1;
    }
    return paintIntByCode(std::span{kPerformSwiftDispatch}, family, -1);
}

} // extern "C"

namespace {

struct HostPerformRange {
    int32_t min;
    int32_t max;
    int32_t family;
};

constexpr HostPerformRange kHostPerformRanges[] = {
    {quantapDSPPrepareCommitHostStopDSP, quantapDSPPrepareCommitHostApplyEffect,
     quantapHostPipePerformFamilyDSPPrepareCommit},
    {quantapPipeMuteSwitchHostSample, quantapPipeMuteSwitchHostFadeOutThenHold,
     quantapHostPipePerformFamilyPipeMuteSwitch},
    {quantapPackedPipeRebuildHostSample, quantapPackedPipeRebuildHostApplyEffect,
     quantapHostPipePerformFamilyPackedPipeRebuild},
    {quantapDSPTapClockAdoptHostSample, quantapDSPTapClockAdoptHostClearInFlight,
     quantapHostPipePerformFamilyDSPTapClockAdopt},
    {quantapDSPMultiplierHostSampleEnable, quantapDSPMultiplierHostApplyEffect,
     quantapHostPipePerformFamilyDSPMultiplier},
    {quantapPipeCommitHostCommitPacked, quantapPipeCommitHostApplyEffect,
     quantapHostPipePerformFamilyPipeCommit},
    {quantapPipeReadyHandoffHostLog, quantapPipeReadyHandoffHostRestore,
     quantapHostPipePerformFamilyPipeReadyHandoff},
    {quantapReadyOutputHostDisableIngest, quantapReadyOutputHostLogFormat,
     quantapHostPipePerformFamilyReadyOutput},
    {quantapPipeModeHopHostSample, quantapPipeModeHopHostApplyEffect,
     quantapHostPipePerformFamilyPipeModeHop},
    {quantapPipeModeExecHostDutyHoldDownstream, quantapPipeModeExecHostApplyPlan,
     quantapHostPipePerformFamilyPipeModeExec},
    {quantapEgressHostLog, quantapEgressHostGate, quantapHostPipePerformFamilyEgress},
};

constexpr auto kSwiftNoOpFamilies = std::to_array<PaintCodeIntRow>({
    {quantapHostPipePerformFamilyPipeMuteSwitch, 1},
    {quantapHostPipePerformFamilyDSPTapClockAdopt, 1},
    {quantapHostPipePerformFamilyPipeReadyHandoff, 1},
    {quantapHostPipePerformFamilyReadyOutput, 1},
    {quantapHostPipePerformFamilyEgress, 1},
});

constexpr auto kSwiftEffectActions = std::to_array<PaintCodeIntRow>({
    {quantapDSPPrepareCommitHostApplyEffect, 1},
    {quantapPackedPipeRebuildHostApplyEffect, 1},
    {quantapDSPMultiplierHostApplyEffect, 1},
    {quantapPipeCommitHostApplyEffect, 1},
});

constexpr auto kSampleFamilyForKind = std::to_array<PaintCodeIntRow>({
    {quantapHostSamplePrepareMay, quantapHostPipePerformFamilyDSPPrepareCommit},
    {quantapHostSamplePrepareAfter, quantapHostPipePerformFamilyDSPPrepareCommit},
    {quantapHostSamplePrepareTail, quantapHostPipePerformFamilyDSPPrepareCommit},
    {quantapHostSampleMuteSwitch, quantapHostPipePerformFamilyPipeMuteSwitch},
    {quantapHostSamplePackedRebuild, quantapHostPipePerformFamilyPackedPipeRebuild},
    {quantapHostSamplePackedRebuildMixLive, quantapHostPipePerformFamilyPackedPipeRebuild},
    {quantapHostSampleDSPTapClockAdopt, quantapHostPipePerformFamilyDSPTapClockAdopt},
    {quantapHostSampleDSPMultiplier, quantapHostPipePerformFamilyDSPMultiplier},
    {quantapHostSamplePipeCommit, quantapHostPipePerformFamilyPipeCommit},
    {quantapHostSamplePipeReadyHandoff, quantapHostPipePerformFamilyPipeReadyHandoff},
    {quantapHostSampleEgress, quantapHostPipePerformFamilyEgress},
    {quantapHostSamplePipeModeHop, quantapHostPipePerformFamilyPipeModeHop},
    {quantapHostSamplePipeModeExec, quantapHostPipePerformFamilyPipeModeExec},
    {quantapHostSamplePipeModeExecPrepare, quantapHostPipePerformFamilyPipeModeExec},
    {quantapHostSamplePipelineHTTP, quantapHostPipePerformFamilySessionSampleAux},
    {quantapHostSampleDownstreamPipe, quantapHostPipePerformFamilySessionSampleAux},
    {quantapHostSampleRestore, quantapHostPipePerformFamilySessionSampleAux},
});

} // namespace

extern "C" {

int32_t quantap_host_pipe_perform_family(int32_t action) {
    if (action <= 0) {
        return quantapHostPipePerformFamilyUnknown;
    }
    for (const auto& row : kHostPerformRanges) {
        if (action >= row.min && action <= row.max) {
            return row.family;
        }
    }
    return quantapHostPipePerformFamilyUnknown;
}

int32_t quantap_host_pipe_session_perform_routed(int32_t action) {
    return quantap_host_pipe_perform_family(action) != quantapHostPipePerformFamilyUnknown ? 1 : 0;
}

int32_t quantap_host_pipe_sample_routed(int32_t kind) {
    return quantap_host_pipe_sample_family(kind) != quantapHostPipePerformFamilyUnknown ? 1 : 0;
}

int32_t quantap_host_pipe_perform_is_pipe_mode_exec_step(int32_t action) {
    return action >= quantapPipeModeExecHostStepMuteDone && action <= quantapPipeModeExecHostStepRestoreReady
               ? 1
               : 0;
}

int32_t quantap_host_pipe_perform_is_pipe_mode_exec_duty(int32_t action) {
    if (action == quantapPipeModeExecHostApplyPlan) {
        return 1;
    }
    return action >= quantapPipeModeExecHostDutyHoldDownstream && action <= quantapPipeModeExecHostDutyLogCommit
               ? 1
               : 0;
}

int32_t quantap_host_pipe_perform_family_is_swift_no_op(int32_t family) {
    return paintFindByCode(std::span{kSwiftNoOpFamilies}, family) != nullptr ? 1 : 0;
}

int32_t quantap_host_pipe_perform_action_is_swift_no_op(int32_t action) {
    const int32_t family = quantap_host_pipe_perform_family(action);
    if (family == quantapHostPipePerformFamilyUnknown) {
        return 0;
    }
    if (quantap_host_pipe_perform_family_is_swift_no_op(family) != 0) {
        return 1;
    }
    return paintFindByCode(std::span{kSwiftEffectActions}, action) == nullptr ? 1 : 0;
}

int32_t quantap_host_pipe_sample_family(int32_t kind) {
    return paintIntByCode(
        std::span{kSampleFamilyForKind},
        kind,
        quantapHostPipePerformFamilyUnknown);
}

} // extern "C"

namespace {

quantap::support::UnfairLock gCallbacksMu;
QuantapHostPipeCommitCallbacks gCallbacks = {};
std::atomic<void*> gHostPipeCtx{nullptr};
std::atomic<QuantapHostEffect*> gBoundHostEffect{nullptr};

struct BoundHostEffectScope {
    QuantapHostEffect* prev;
    explicit BoundHostEffectScope(QuantapHostEffect* next)
        : prev(gBoundHostEffect.exchange(next, std::memory_order_acq_rel)) {}
    ~BoundHostEffectScope() {
        gBoundHostEffect.store(prev, std::memory_order_release);
    }
    BoundHostEffectScope(const BoundHostEffectScope&) = delete;
    BoundHostEffectScope& operator=(const BoundHostEffectScope&) = delete;
};

QuantapHostPipeCommitCallbacks loadCallbacks() {
    quantap::support::UnfairLockGuard lock(gCallbacksMu);
    return gCallbacks;
}

} // namespace

void quantap_host_pipe_bind_ctx(void* ctx) {
    gHostPipeCtx.store(ctx, std::memory_order_release);
}

void* quantap_host_pipe_bound_ctx(void) {
    return gHostPipeCtx.load(std::memory_order_acquire);
}

void quantap_host_pipe_commit_callbacks_register(
    const QuantapHostPipeCommitCallbacks* callbacks) {
    if (callbacks == nullptr) {
        quantap::support::UnfairLockGuard lock(gCallbacksMu);
        gCallbacks = QuantapHostPipeCommitCallbacks{};
        return;
    }
    const QuantapHostPipeCommitCallbacks copy = *callbacks;
    {
        quantap::support::UnfairLockGuard lock(gCallbacksMu);
        gCallbacks = copy;
    }
    if (copy.huntPack.logMixClock != nullptr) {
        quantap_host_hunt_pack_register(&copy.huntPack);
    }
    if (copy.postLock.dacSense != nullptr) {
        quantap_host_post_lock_register(&copy.postLock);
    }
}

void quantap_host_sample(void* ctx, int32_t kind, void* facts) {
    const QuantapHostPipeCommitCallbacks cb = loadCallbacks();
    if (cb.sample == nullptr || facts == nullptr) {
        return;
    }
    if (quantap_host_pipe_sample_routed(kind) == 0) {
        return;
    }
    if (cb.sessionHostBound != 0 && pthread_main_np() == 0 &&
        quantap_host_pipe_sample_from_published(ctx, kind, facts) != 0) {
        return;
    }
    cb.sample(ctx, kind, facts);
}

void quantap_host_perform(void* ctx, int32_t action) {
    const QuantapHostPipeCommitCallbacks cb = loadCallbacks();
    if (cb.perform == nullptr) {
        return;
    }
    if (quantap_host_pipe_session_perform_routed(action) == 0) {
        return;
    }
    if (cb.sessionHostBound != 0 && quantap_host_pipe_enqueue_perform_if_off_main(ctx, action) != 0) {
        return;
    }
    cb.perform(ctx, action);
}

void quantap_host_perform_effect(void* ctx, int32_t action, QuantapHostEffect* effect) {
    effect->action = action;
    const BoundHostEffectScope bound(effect);
    quantap_host_perform(ctx, action);
}

const QuantapHostEffect* quantap_host_pipe_bound_effect(void) {
    return gBoundHostEffect.load(std::memory_order_acquire);
}

void quantap_host_pipe_note_effect_clamped(int32_t didClamp) {
    if (QuantapHostEffect* effect = gBoundHostEffect.load(std::memory_order_acquire)) {
        effect->didClamp = didClamp;
    }
}

void quantap_host_prefs_write_int(void* ctx, const char* key, int32_t value) {
    const QuantapHostPipeCommitCallbacks cb = loadCallbacks();
    if (cb.prefsWrite == nullptr || key == nullptr) {
        return;
    }
    QuantapPrefsValue slot = {};
    slot.intValue = value;
    cb.prefsWrite(ctx, key, quantapPrefsTypeInt, &slot);
}

void quantap_host_set_text(void* ctx, int32_t slot, const char* text) {
    const QuantapHostPipeCommitCallbacks cb = loadCallbacks();
    if (cb.setText != nullptr && text != nullptr) {
        cb.setText(ctx, slot, text);
    }
}

void quantap_host_flow_push(void* ctx) {
    quantap_host_pipe_note_flow_push();
    const QuantapHostPipeCommitCallbacks cb = loadCallbacks();
    if (cb.flowPush != nullptr && ctx != nullptr) {
        cb.flowPush(ctx);
    }
}

void quantap_host_flow_pop(void* ctx) {
    const QuantapHostPipeCommitCallbacks cb = loadCallbacks();
    if (cb.flowPop != nullptr && ctx != nullptr) {
        cb.flowPop(ctx);
    }
    quantap_host_pipe_note_flow_pop();
    quantap_host_pipe_drain_pending_performs();
}

int32_t quantap_host_session_bound(const void* ctx) {
    const QuantapHostPipeCommitCallbacks cb = loadCallbacks();
    return (ctx != nullptr && cb.sessionHostBound != 0) ? 1 : 0;
}

int32_t quantap_host_reconfigure_capture(void* ctx) {
    const QuantapHostPipeCommitCallbacks cb = loadCallbacks();
    if (ctx == nullptr || cb.sessionHostBound == 0) {
        return 0;
    }
    if (cb.runReconfigure != nullptr) {
        cb.runReconfigure(ctx);
        return 1;
    }
    double forced = 0;
    (void)quantap_dsp_tap_clock_take_ingress(&forced);
    return 1;
}

void quantap_host_reconfigure_or_perform(void* ctx, int32_t action) {
    if (quantap_host_reconfigure_capture(ctx) == 0) {
        quantap_host_perform(ctx, action);
    }
}
