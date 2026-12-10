#include "PipeModeExecApply.h"
#include "DSPPrepareCommitSession.h"
#include "HostPipeCommitCallbacks.h"
#include "HostPostLockInternal.hpp"
#include "PipeMuteSwitchSession.h"
#include "SessionExecutionControlState.h"
#include "SessionExecutionPlayPath.h"
#include "SessionExecutionRunnerRun.h"
#include <atomic>
#include <cstring>
#include "PipeModeDoor.h"
#include "HostPipeCommitPerformRoute.h"
#include "HostPipeDSPChromeDoor.h"

namespace {

std::atomic<QuantapPipeModeExecStepSession*> gPipeModeExecSession{nullptr};
std::atomic<const QuantapPipeModeActionPlan*> gPipeModeExecPlan{nullptr};

struct BoundPlanScope {
    explicit BoundPlanScope(const QuantapPipeModeActionPlan* plan) {
        gPipeModeExecPlan.store(plan, std::memory_order_release);
    }
    ~BoundPlanScope() {
        gPipeModeExecPlan.store(nullptr, std::memory_order_release);
    }
    BoundPlanScope(const BoundPlanScope&) = delete;
    BoundPlanScope& operator=(const BoundPlanScope&) = delete;
};

constexpr uint32_t kCppOnlyPlanDuties =
    quantapPipeModeActionDutyHoldDownstream | quantapPipeModeActionDutyLogCommit;

void emitCommitLog(void* ctx, int32_t pipeMode, const char* reason) {
    if (ctx == nullptr) {
        return;
    }
    char buf[128] = {};
    const char* safeReason = reason != nullptr ? reason : "";
    if (quantap_pipe_mode_exec_commit_log_format(
            pipeMode, safeReason, buf, static_cast<int32_t>(sizeof(buf))) == 0) {
        return;
    }
    if (quantap_host_session_bound(ctx) != 0) {
        hostPostLockLog(ctx, buf);
    } else {
        quantap_host_set_text(ctx, quantapHostTextFormatLog, buf);
    }
}

} // namespace

extern "C" {

void quantap_pipe_mode_action_apply_flow(
    void* ctx,
    const QuantapPipeModeActionPlan* plan,
    const char* reason) {
    if (plan == nullptr) {
        return;
    }
    quantap_host_flow_push(ctx);
    if (reason != nullptr) {
        quantap_host_set_text(ctx, quantapHostTextRebuildReason, reason);
    }
    QuantapPipeModeActionPlan samplePlan = *plan;
    if (quantap_host_session_bound(ctx) == 0) {
        quantap_host_sample(ctx, quantapHostSamplePipeModeExec, &samplePlan);
    }
    const uint32_t duties = samplePlan.duties;
    if (duties == quantapPipeModeActionDutyNone) {
        quantap_host_flow_pop(ctx);
        return;
    }
    if ((duties & quantapPipeModeActionDutyHoldDownstream) != 0) {
        (void)quantap_play_path_hold_downstream();
    }
    if ((duties & ~kCppOnlyPlanDuties) != 0) {
        const BoundPlanScope bound(&samplePlan);
        quantap_host_perform(ctx, quantapPipeModeExecHostApplyPlan);
    }
    if ((duties & quantapPipeModeActionDutyLogCommit) != 0) {
        emitCommitLog(ctx, samplePlan.pipeMode, reason);
    }
    quantap_host_flow_pop(ctx);
}

void quantap_pipe_mode_exec_bind_session(QuantapPipeModeExecStepSession* session) {
    gPipeModeExecSession.store(session, std::memory_order_release);
}

static int32_t applyPipeModeExecStep(
    void* ctx, QuantapPipeModeExecStepSession* session, int32_t step, int32_t point) {
    switch (step) {
    case quantapPipeModeExecStepMute:
        quantap_pipe_mute_switch_flow(ctx);
        if (quantap_host_session_bound(ctx) != 0) {
            session->isStreaming = quantap_pipe_mute_switch_is_streaming();
        } else {
            quantap_pipe_mode_exec_perform_step(ctx, quantapPipeModeExecHostStepMuteDone);
        }
        return 1;
    case quantapPipeModeExecStepWaitSourceRate:
        quantap_pipe_mode_exec_perform_step(ctx, quantapPipeModeExecHostStepWaitSource);
        return 1;
    case quantapPipeModeExecStepDecide: {
        QuantapPipeModeActionPlan plan{};
        const int32_t action = quantap_pipe_mode_exec_decide_plan(
            point,
            session->wantsOn,
            session->jobGeneration,
            session->dspPipeGeneration,
            session->sourceConfirmed,
            session->isUpsamplingEnabled,
            session->deferShrink,
            &plan);
        quantap_pipe_mode_action_apply_flow(ctx, &plan, session->reason);
        session->pipeModeLastAction = action;
        return 1;
    }
    case quantapPipeModeExecStepPrepareOn:
    case quantapPipeModeExecStepPrepareOff:
        quantap_pipe_mode_exec_prepare_host_flow(ctx, session);
        return 1;
    case quantapPipeModeExecStepRestoreReady:
        quantap_pipe_mode_exec_perform_step(ctx, quantapPipeModeExecHostStepRestoreReady);
        return 1;
    default:
        return 0;
    }
}

int32_t quantap_pipe_mode_exec_run_steps(QuantapPipeModeExecStepSession* session, int32_t* cursor) {
    if (session == nullptr || cursor == nullptr) {
        return 0;
    }
    void* ctx = quantap_host_pipe_bound_ctx();
    if (ctx == nullptr) {
        return 0;
    }
    quantap_pipe_mode_exec_bind_session(session);
    int32_t finished = 1;
    for (int32_t guard = 0; guard < 8; ++guard) {
        int32_t step = quantapPipeModeExecStepNone;
        int32_t point = 0;
        const int32_t next = quantap_pipe_mode_exec_next(
            session->wantsOn,
            *cursor,
            session->isStreaming,
            session->pipeModeLastAction,
            &step,
            &point);
        if (step == quantapPipeModeExecStepNone) {
            break;
        }
        session->step = step;
        session->point = point;
        if (applyPipeModeExecStep(ctx, session, step, point) == 0) {
            finished = 0;
            break;
        }
        *cursor = next;
    }
    quantap_pipe_mode_exec_bind_session(nullptr);
    return finished;
}

int32_t quantap_pipe_mode_exec_run_segment(
    QuantapPipeModeExecStepSession* session,
    int32_t* stepIndex,
    QuantapSessionExecutionPipeModeStepEffect* effect) {
    if (session == nullptr || stepIndex == nullptr) {
        return quantapSessionExecRunStopped;
    }
    void* ctx = quantap_host_pipe_bound_ctx();
    if (ctx == nullptr) {
        return quantapSessionExecRunStopped;
    }
    quantap_pipe_mode_exec_bind_session(session);
    int32_t status = quantapSessionExecRunFinished;
    for (int32_t guard = 0; guard < 8; ++guard) {
        int32_t step = quantapPipeModeExecStepNone;
        int32_t point = 0;
        const int32_t next = quantap_pipe_mode_exec_next(
            session->wantsOn,
            *stepIndex,
            session->isStreaming,
            session->pipeModeLastAction,
            &step,
            &point);
        if (step == quantapPipeModeExecStepNone) {
            break;
        }
        session->step = step;
        session->point = point;
        if (effect != nullptr && session->deferPlanApply != 0 && step == quantapPipeModeExecStepDecide) {
            QuantapPipeModeActionPlan plan{};
            const int32_t action = quantap_pipe_mode_exec_decide_plan(
                point,
                session->wantsOn,
                session->jobGeneration,
                session->dspPipeGeneration,
                session->sourceConfirmed,
                session->isUpsamplingEnabled,
                session->deferShrink,
                &plan);
            session->stagedPlan = plan;
            session->stagedPlanValid = 1;
            session->pipeModeLastAction = action;
            effect->pendingStep = quantapPipeModeExecStepApplyPlan;
            effect->pendingPoint = point;
            *stepIndex = next;
            status = quantapSessionExecRunNeedsEffect;
            break;
        }
        if (effect != nullptr &&
            (step == quantapPipeModeExecStepWaitSourceRate ||
             step == quantapPipeModeExecStepRestoreReady)) {
            effect->pendingStep = step;
            effect->pendingPoint = point;
            *stepIndex = next;
            status = quantapSessionExecRunNeedsEffect;
            break;
        }
        // Production defers Decide. Mute and Prepare take the same yield so the
        // control thread does not DispatchQueue.main.sync inside the segment.
        if (effect != nullptr && session->deferPlanApply != 0 &&
            (step == quantapPipeModeExecStepMute || step == quantapPipeModeExecStepPrepareOn ||
             step == quantapPipeModeExecStepPrepareOff)) {
            effect->pendingStep = step;
            effect->pendingPoint = point;
            *stepIndex = next;
            status = quantapSessionExecRunNeedsEffect;
            break;
        }
        if (applyPipeModeExecStep(ctx, session, step, point) == 0) {
            status = quantapSessionExecRunStopped;
            break;
        }
        *stepIndex = next;
    }
    quantap_pipe_mode_exec_bind_session(nullptr);
    return status;
}

int32_t quantap_pipe_mode_exec_host_step_needs_host_await(int32_t action) {
    switch (action) {
    case quantapPipeModeExecHostStepWaitSource:
    case quantapPipeModeExecHostStepRestoreReady:
        return 1;
    default:
        return 0;
    }
}

void quantap_pipe_mode_exec_prepare_host_flow(void* ctx, QuantapPipeModeExecStepSession* session) {
    if (ctx == nullptr || session == nullptr) {
        return;
    }
    if (quantap_host_session_bound(ctx) != 0) {
        QuantapPipeModeExecPrepareSampleBindOut bind{};
        quantap_pipe_mode_exec_prepare_sample_bind(session, &bind);
        quantap_host_set_text(ctx, quantapHostTextRebuildReason, bind.rebuildReason);
        quantap_dsp_prepare_commit_arm(
            bind.jobGeneration, bind.offEpoch, bind.hasMixHz, bind.mixHz);
        quantap_dsp_prepare_commit_flow(ctx, bind.kind, bind.deferShrink, bind.willRebuild);
        return;
    }
    quantap_host_sample(ctx, quantapHostSamplePipeModeExecPrepare, session);
    const int32_t kind =
        session->step == quantapPipeModeExecStepPrepareOff ? quantapDSPPrepareCommitKindOff
                                                           : quantapDSPPrepareCommitKindOn;
    const int32_t willRebuild =
        kind == quantapDSPPrepareCommitKindOff && session->willRebuild != 0 ? 1 : 0;
    quantap_dsp_prepare_commit_flow(ctx, kind, session->deferShrink, willRebuild);
}

void quantap_pipe_mode_exec_apply_yielded_step(
    void* ctx, QuantapPipeModeExecStepSession* session, int32_t step) {
    if (ctx == nullptr || session == nullptr) {
        return;
    }
    if (step != quantapPipeModeExecStepMute && step != quantapPipeModeExecStepPrepareOn &&
        step != quantapPipeModeExecStepPrepareOff) {
        return;
    }
    quantap_pipe_mode_exec_bind_session(session);
    (void)applyPipeModeExecStep(ctx, session, step, session->point);
    quantap_pipe_mode_exec_bind_session(nullptr);
}

} // extern "C"

extern "C" void quantap_pipe_mode_exec_prepare_sample_bind(
    const QuantapPipeModeExecStepSession* session,
    QuantapPipeModeExecPrepareSampleBindOut* bindOut) {
    if (bindOut == nullptr) {
        return;
    }
    *bindOut = QuantapPipeModeExecPrepareSampleBindOut{};
    if (session == nullptr) {
        return;
    }
    const int32_t kind = session->step == quantapPipeModeExecStepPrepareOff
                             ? quantapDSPPrepareCommitKindOff
                             : quantapDSPPrepareCommitKindOn;
    bindOut->kind = kind;
    bindOut->jobGeneration = session->jobGeneration;
    bindOut->offEpoch = session->offEpoch;
    bindOut->deferShrink = session->deferShrink;
    bindOut->willRebuild =
        kind == quantapDSPPrepareCommitKindOff && session->willRebuild != 0 ? 1 : 0;
    bindOut->gateOpen = 0;
    bindOut->tail = 0;
    bindOut->aborting = 0;
    std::strncpy(bindOut->rebuildReason, session->reason, sizeof(bindOut->rebuildReason) - 1U);
    bindOut->rebuildReason[sizeof(bindOut->rebuildReason) - 1U] = '\0';
    if (kind == quantapDSPPrepareCommitKindOff) {
        bindOut->hasMixHz = 1;
        bindOut->mixHz = session->mixHzOff;
    }
}

namespace {

void stageCommitLog(
    void* ctx,
    const QuantapPipeModeExecPerformFacts* facts) {
    if (ctx == nullptr || facts == nullptr) {
        return;
    }
    char buf[128] = {};
    const char* reason = facts->reason != nullptr ? facts->reason : "";
    const int32_t wrote = quantap_pipe_mode_exec_commit_log_format(
        facts->pipeMode, reason, buf, static_cast<int32_t>(sizeof(buf)));
    if (wrote == 0) {
        return;
    }
    quantap_host_set_text(ctx, quantapHostTextFormatLog, buf);
}

} // namespace

extern "C" {

int32_t quantap_pipe_mode_exec_perform_is_duty(int32_t op) {
    return quantap_host_pipe_perform_is_pipe_mode_exec_duty(op);
}

int32_t quantap_pipe_mode_exec_perform_step_yields_swift(int32_t op) {
    if (op == quantapPipeModeExecHostStepMuteDone) {
        return 1;
    }
    return quantap_pipe_mode_exec_host_step_needs_host_await(op);
}

void quantap_pipe_mode_exec_perform(
    void* ctx, int32_t op, const QuantapPipeModeExecPerformFacts* facts) {
    if (ctx == nullptr) {
        return;
    }
    if (quantap_pipe_mode_exec_perform_is_duty(op) == 0) {
        return;
    }
    if (op == quantapPipeModeExecHostDutyLogCommit) {
        stageCommitLog(ctx, facts);
    }
    quantap_host_perform(ctx, op);
}

void quantap_pipe_mode_exec_perform_step(void* ctx, int32_t op) {
    if (ctx == nullptr) {
        return;
    }
    if (quantap_pipe_mode_exec_perform_step_yields_swift(op) == 0) {
        return;
    }
    quantap_host_perform(ctx, op);
}

} // extern "C"
