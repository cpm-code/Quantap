#include "DSPPrepareCommitSession.h"
#include "PackedPipeRebuildSession.h"
#include "HostPipeCommitCallbacks.h"
#include "HostPipeCommitPerformRoute.h"
#include "PipeCommitSession.h"

#include "UnfairLock.hpp"

namespace {

struct PrepareCommitArmPending {
    quantap::support::UnfairLock mu;
    uint64_t jobGeneration = 0;
    uint64_t offEpoch = 0;
    double mixHz = 0.0;
    int32_t hasMixHz = 0;
    int32_t armed = 0;
};

PrepareCommitArmPending gPrepareArm;
thread_local uint32_t gPendingPrepareTailDuties = 0;

void takePrepareArm(QuantapDSPPrepareCommitSession* facts) {
    quantap::support::UnfairLockGuard lock(gPrepareArm.mu);
    if (gPrepareArm.armed == 0) {
        return;
    }
    gPrepareArm.armed = 0;
    facts->jobGeneration = gPrepareArm.jobGeneration;
    facts->offEpoch = gPrepareArm.offEpoch;
    if (gPrepareArm.hasMixHz != 0) {
        facts->mixHz = gPrepareArm.mixHz;
    }
}

void pushPackedTail(
    void* hostCtx,
    int32_t op,
    const QuantapPackedPipeRebuildSession* rebuild) {
    if (hostCtx == nullptr) {
        return;
    }
    quantap_packed_pipe_rebuild_perform(hostCtx, op, rebuild);
}

void applyPrepareCommitEffect(
    void* hostCtx,
    QuantapDSPPrepareCommitSession* facts,
    uint32_t duties) {
    if (hostCtx == nullptr || facts == nullptr || duties == quantapDSPPrepareCommitDutyNone) {
        return;
    }
    QuantapHostEffect effect{};
    effect.duties = duties;
    quantap_host_perform_effect(hostCtx, quantapDSPPrepareCommitHostApplyEffect, &effect);
}

void pushTail(
    void* hostCtx,
    int32_t op,
    QuantapDSPPrepareCommitSession* facts) {
    if (hostCtx == nullptr) {
        return;
    }
    if (quantap_dsp_prepare_commit_perform_is_prepare_op(op) != 0) {
        quantap_dsp_prepare_commit_perform(hostCtx, op, facts);
    } else if (quantap_host_pipe_perform_family(op) ==
               quantapHostPipePerformFamilyPackedPipeRebuild) {
        quantap_packed_pipe_rebuild_perform(hostCtx, op, nullptr);
    } else {
        quantap_host_perform(hostCtx, op);
    }
}

void publishPrepareTailBatch(void* ctx, QuantapDSPPrepareCommitSession* facts) {
    int guardLimit = 0;
    while (facts->phase != quantapDSPPrepareCommitPhaseDone && guardLimit < 16) {
        guardLimit += 1;
        QuantapPackedPipeRebuildSession rebuild = {};
        const QuantapPackedPipeRebuildSession* rebuildPtr = nullptr;
        if (facts->needsFacts != 0) {
            quantap_host_sample(ctx, quantapHostSamplePackedRebuild, &rebuild);
            rebuildPtr = &rebuild;
        }
        quantap_dsp_prepare_commit_publish(ctx, facts, rebuildPtr);
    }
}

void bindTail(void* ctx, QuantapDSPPrepareCommitSession* facts, int32_t tail, int32_t aborting) {
    const int isOff = facts->kind == quantapDSPPrepareCommitKindOff;
    facts->tail = tail;
    facts->aborting = aborting;
    facts->rebuildKernel = (aborting != 0 || isOff != 0) ? 1 : 0;
    facts->afterOffProgram = (aborting == 0 && isOff != 0) ? 1 : 0;
    quantap_host_sample(ctx, quantapHostSamplePrepareTail, facts);
    if (facts->tail != 0) {
        publishPrepareTailBatch(ctx, facts);
    }
}

QuantapPackedPipeRebuildSession kernelFlags(
    const QuantapPackedPipeRebuildSession* rebuild, int aborting, int isOff) {
    QuantapPackedPipeRebuildSession local = {};
    if (rebuild != nullptr) {
        local = *rebuild;
    }
    local.rebuildKernel = (aborting != 0 || isOff != 0) ? 1 : 0;
    local.afterOffProgram = (aborting == 0 && isOff != 0) ? 1 : 0;
    return local;
}

void pushSuffix(
    void* hostCtx,
    const QuantapPackedPipeRebuildSession& rebuild) {
    if (quantap_host_session_bound(hostCtx) != 0) {
        if (rebuild.targetRateOK == 0) {
            quantap_packed_pipe_rebuild_apply_effect(
                hostCtx, quantapPackedPipeRebuildDutySyncUI);
            return;
        }
        if (rebuild.isStreaming != 0 && rebuild.pipeMatches == 0) {
            pushPackedTail(hostCtx, quantapPackedPipeRebuildHostRebuildDownstream, &rebuild);
            return;
        }
        if (rebuild.isStreaming != 0 && rebuild.sessionOn == 0 && rebuild.dacEngaged != 0) {
            if (rebuild.usbSets == 0) {
                quantap_packed_pipe_rebuild_perform(
                    hostCtx, quantapPackedPipeRebuildHostAdoptNoRestamp, &rebuild);
            } else {
                pushPackedTail(hostCtx, quantapPackedPipeRebuildHostRebuildDownstream, &rebuild);
            }
            return;
        }
        if (rebuild.isStreaming != 0 && rebuild.sessionOn == 0) {
            pushPackedTail(hostCtx, quantapPackedPipeRebuildHostDiscontinuity, &rebuild);
        }
        uint32_t duties =
            quantapPackedPipeRebuildDutyAssignFormat | quantapPackedPipeRebuildDutySyncUI;
        if (rebuild.isStreaming == 0 && rebuild.idleShouldClaim != 0) {
            if (rebuild.usesLocalDAC != 0) {
                duties |= quantapPackedPipeRebuildDutyClaimLocal;
            } else if (rebuild.mayWriteClock != 0) {
                duties |= quantapPackedPipeRebuildDutyHogClock;
            } else {
                duties |= quantapPackedPipeRebuildDutyOpenNominalOrHold;
            }
        }
        quantap_packed_pipe_rebuild_apply_effect(hostCtx, duties);
        pushPackedTail(hostCtx, quantapPackedPipeRebuildHostLog, &rebuild);
        return;
    }
    if (rebuild.targetRateOK == 0) {
        pushPackedTail(hostCtx, quantapPackedPipeRebuildHostSyncUI, &rebuild);
        return;
    }
    if (rebuild.isStreaming != 0 && rebuild.pipeMatches == 0) {
        pushPackedTail(hostCtx, quantapPackedPipeRebuildHostRebuildDownstream, &rebuild);
        return;
    }
    if (rebuild.isStreaming != 0 && rebuild.sessionOn == 0 && rebuild.dacEngaged != 0) {
        if (rebuild.usbSets == 0) {
            pushPackedTail(hostCtx, quantapPackedPipeRebuildHostAdoptNoRestamp, &rebuild);
        } else {
            pushPackedTail(hostCtx, quantapPackedPipeRebuildHostRebuildDownstream, &rebuild);
        }
        return;
    }
    if (rebuild.isStreaming != 0 && rebuild.sessionOn == 0) {
        pushPackedTail(hostCtx, quantapPackedPipeRebuildHostDiscontinuity, &rebuild);
    }
    pushPackedTail(hostCtx, quantapPackedPipeRebuildHostAssignFormat, &rebuild);
    pushPackedTail(hostCtx, quantapPackedPipeRebuildHostAdopt, &rebuild);
    if (rebuild.isStreaming == 0 && rebuild.idleShouldClaim != 0) {
        if (rebuild.usesLocalDAC != 0) {
            pushPackedTail(hostCtx, quantapPackedPipeRebuildHostClaimLocal, &rebuild);
        } else if (rebuild.mayWriteClock != 0) {
            pushPackedTail(hostCtx, quantapPackedPipeRebuildHostHogClock, &rebuild);
        } else {
            pushPackedTail(hostCtx, quantapPackedPipeRebuildHostOpenNominalOrHold, &rebuild);
        }
    }
    pushPackedTail(hostCtx, quantapPackedPipeRebuildHostSyncUI, &rebuild);
    pushPackedTail(hostCtx, quantapPackedPipeRebuildHostLog, &rebuild);
}

void pushTrailingBuffer(
    void* hostCtx,
    QuantapDSPPrepareCommitSession* facts) {
    if (facts == nullptr || facts->aborting != 0) {
        return;
    }
    if (facts->kind == quantapDSPPrepareCommitKindOff && facts->deferShrink != 0 &&
        facts->willRebuild != 0) {
        if (quantap_host_session_bound(hostCtx) != 0) {
            applyPrepareCommitEffect(hostCtx, facts, quantapDSPPrepareCommitDutyApplyBuffer);
        } else {
            pushTail(hostCtx, quantapDSPPrepareCommitHostApplyBuffer, facts);
        }
    }
}

void publishRebuild(
    void* hostCtx,
    QuantapDSPPrepareCommitSession* facts,
    const QuantapPackedPipeRebuildSession& rebuild) {
    if (rebuild.lifecycleBlocks != 0) {
        if (quantap_host_session_bound(hostCtx) != 0) {
            uint32_t duties = quantapPackedPipeRebuildDutySyncUI;
            if (rebuild.targetRateOK != 0) {
                duties |= quantapPackedPipeRebuildDutyAssignFormat;
            }
            quantap_packed_pipe_rebuild_apply_effect(hostCtx, duties);
        } else {
            if (rebuild.targetRateOK != 0) {
                pushTail(hostCtx, quantapPackedPipeRebuildHostAssignFormat, facts);
            }
            pushTail(hostCtx, quantapPackedPipeRebuildHostSyncUI, facts);
        }
        pushTrailingBuffer(hostCtx, facts);
        facts->phase = quantapDSPPrepareCommitPhaseDone;
        return;
    }
    if (rebuild.rebuildKernel != 0) {
        pushTail(hostCtx, quantapPackedPipeRebuildHostReconfigure, facts);
        facts->phase = quantapDSPPrepareCommitPhaseAfterKernel;
        facts->needsFacts = 1;
        return;
    }
    pushSuffix(hostCtx, rebuild);
    pushTrailingBuffer(hostCtx, facts);
    facts->phase = quantapDSPPrepareCommitPhaseDone;
}

} // namespace

void quantap_dsp_prepare_commit_publish(
    void* hostCtx,
    QuantapDSPPrepareCommitSession* facts,
    const QuantapPackedPipeRebuildSession* rebuild) {
    if (facts == nullptr) {
        return;
    }
    const int32_t phaseWas = facts->phase;
    facts->needsFacts = 0;
    const int isOff = facts->kind == quantapDSPPrepareCommitKindOff;
    const QuantapPackedPipeRebuildSession flags = kernelFlags(rebuild, facts->aborting, isOff);
    if (facts->phase == quantapDSPPrepareCommitPhaseDone) {
        return;
    }
    if (facts->phase == quantapDSPPrepareCommitPhaseTail && facts->aborting != 0) {
        pushTail(hostCtx, quantapDSPPrepareCommitHostRestoreAbort, facts);
        facts->phase = quantapDSPPrepareCommitPhaseRebuild;
        facts->needsFacts = 1;
    } else if (facts->phase == quantapDSPPrepareCommitPhaseTail) {
        const uint32_t queuedDuties = gPendingPrepareTailDuties;
        gPendingPrepareTailDuties = 0;
        if (isOff != 0) {
            if (facts->sessionOn != 0) {
                facts->phase = quantapDSPPrepareCommitPhaseDone;
                return;
            }
        } else if (facts->sessionOn == 0) {
            facts->phase = quantapDSPPrepareCommitPhaseDone;
            return;
        }
        if (quantap_host_session_bound(hostCtx) != 0) {
            uint32_t duties = queuedDuties;
            if (facts->gateOpen != 0) {
                duties |= quantapDSPPrepareCommitDutyApplyVolume;
            }
            if (facts->deferShrink == 0) {
                duties |= quantapDSPPrepareCommitDutyApplyBuffer;
            }
            applyPrepareCommitEffect(hostCtx, facts, duties);
        } else {
            if (facts->gateOpen != 0) {
                pushTail(hostCtx, quantapDSPPrepareCommitHostApplyVolume, facts);
            }
            if (facts->deferShrink == 0) {
                pushTail(hostCtx, quantapDSPPrepareCommitHostApplyBuffer, facts);
            }
        }
        if (facts->willRebuild == 0) {
            facts->phase = quantapDSPPrepareCommitPhaseDone;
        } else {
            publishRebuild(hostCtx, facts, flags);
        }
    } else if (facts->phase == quantapDSPPrepareCommitPhaseRebuild ||
               facts->phase == quantapDSPPrepareCommitPhaseAfterKernel) {
        if (facts->phase == quantapDSPPrepareCommitPhaseRebuild) {
            publishRebuild(hostCtx, facts, flags);
        } else {
            pushSuffix(hostCtx, flags);
            pushTrailingBuffer(hostCtx, facts);
            facts->phase = quantapDSPPrepareCommitPhaseDone;
        }
    }
    if (facts->needsFacts != 0 && facts->phase == phaseWas) {
        facts->needsFacts = 0;
        facts->phase = quantapDSPPrepareCommitPhaseDone;
    }
}

void quantap_dsp_prepare_commit_arm(
    uint64_t jobGeneration, uint64_t offEpoch, int32_t hasMixHz, double mixHz) {
    quantap::support::UnfairLockGuard lock(gPrepareArm.mu);
    gPrepareArm.jobGeneration = jobGeneration;
    gPrepareArm.offEpoch = offEpoch;
    gPrepareArm.hasMixHz = hasMixHz;
    gPrepareArm.mixHz = mixHz;
    gPrepareArm.armed = 1;
}

void quantap_dsp_prepare_commit_flow(
    void* ctx, int32_t kind, int32_t deferShrink, int32_t willRebuild) {
    if (ctx == nullptr) {
        return;
    }
    const HostFlowScope hostFlow(ctx);
    gPendingPrepareTailDuties = 0;
    QuantapDSPPrepareCommitSession facts = {};
    facts.kind = kind;
    facts.deferShrink = deferShrink;
    facts.willRebuild = willRebuild;
    takePrepareArm(&facts);
    const int isOff = kind == quantapDSPPrepareCommitKindOff;
    if (isOff != 0) {
        quantap_dsp_prepare_commit_perform(ctx, quantapDSPPrepareCommitHostStopDSP, &facts);
    }
    quantap_host_sample(ctx, quantapHostSamplePrepareMay, &facts);
    if (facts.mayCommit == 0) {
        quantap_dsp_prepare_commit_perform(ctx, quantapDSPPrepareCommitHostLogAbort, &facts);
        if (isOff != 0 && facts.sessionOn != 0) {
            facts.phase = quantapDSPPrepareCommitPhaseTail;
            bindTail(ctx, &facts, 1, 1);
            return;
        }
        bindTail(ctx, &facts, 0, 0);
        return;
    }
    if (isOff != 0) {
        if (quantap_host_session_bound(ctx) != 0) {
            applyPrepareCommitEffect(ctx, &facts, quantapDSPPrepareCommitDutyPush);
        } else {
            quantap_dsp_prepare_commit_perform(ctx, quantapDSPPrepareCommitHostPush, &facts);
        }
    }
    // Run `quantap_pipe_commit_flow` synchronously on this serial queue to avoid self-deadlock.
    quantap_dsp_prepare_commit_perform(ctx, quantapDSPPrepareCommitHostCommit, &facts);
    quantap_pipe_commit_flow(ctx);
    quantap_host_sample(ctx, quantapHostSamplePrepareAfter, &facts);
    if (isOff != 0) {
        if (facts.sessionOn != 0) {
            bindTail(ctx, &facts, 0, 0);
            return;
        }
    } else if (facts.sessionOn == 0) {
        bindTail(ctx, &facts, 0, 0);
        return;
    }
    if (quantap_host_session_bound(ctx) != 0) {
        gPendingPrepareTailDuties =
            quantapDSPPrepareCommitDutyPush | quantapDSPPrepareCommitDutyApplyChain;
    } else {
        quantap_dsp_prepare_commit_perform(ctx, quantapDSPPrepareCommitHostPush, &facts);
        quantap_dsp_prepare_commit_perform(ctx, quantapDSPPrepareCommitHostApplyChain, &facts);
    }
    facts.phase = quantapDSPPrepareCommitPhaseTail;
    bindTail(ctx, &facts, 1, 0);
}
