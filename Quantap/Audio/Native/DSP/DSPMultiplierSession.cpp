#include "DSPMultiplierSession.h"
#include "DSPEngineControlSession.h"
#include "AudioDeadlinePolicy.h"
#include "DSPPolicyDoor.h"
#include "HostPipeDSPChromeDoor.h"
#include "PolicyTables.h"
#include "HostPipeCommitCallbacks.h"
#include "HostPostLockInternal.hpp"
#include "HostSessionFlow.hpp"
#include "UnfairLock.hpp"

namespace {

constexpr int kAllowedMultipliers[] = {2, 4, 8, 16};
constexpr int kMinLiveMultiplier = 2;

double sanitizedMusicHz(double hz) {
    return quantap_sanitized_rate(hz, 0.0);
}

} // namespace

void quantap_dsp_multiplier_apply_sample_fill(
    const QuantapDSPMultiplierApplySampleIn* in,
    QuantapDSPMultiplierSession* session) {
    if (in == nullptr || session == nullptr) {
        return;
    }
    const double base = sanitizedMusicHz(in->musicHz);
    const int live = quantap_resolved_multiplier(
        in->modeTyped,
        in->modeFactorOrZero,
        in->modeRaw,
        in->capsUnknown,
        in->ratesEmpty,
        in->pcmRateOpen,
        in->noSharedModes,
        base,
        in->allowed != nullptr ? in->allowed : kAllowedMultipliers,
        in->allowedCount > 0 ? in->allowedCount : int(sizeof(kAllowedMultipliers) / sizeof(kAllowedMultipliers[0])),
        kMinLiveMultiplier,
        in->rates,
        in->rateCount,
        in->modeRates,
        in->modeDepths,
        in->modeCount,
        in->bitDepths,
        in->depthCount);
    session->liveMultiplier = live;
    const int pointless = quantap_dsp_pointless(
        in->capsUnknown,
        in->ratesEmpty,
        in->pcmRateOpen,
        in->noSharedModes,
        base,
        in->allowed != nullptr ? in->allowed : kAllowedMultipliers,
        in->allowedCount > 0 ? in->allowedCount : int(sizeof(kAllowedMultipliers) / sizeof(kAllowedMultipliers[0])),
        in->rates,
        in->rateCount,
        in->modeRates,
        in->modeDepths,
        in->modeCount,
        in->bitDepths,
        in->depthCount);
    QuantapDSPEnableGateSampleIn gateIn = {};
    gateIn.pointless = pointless;
    gateIn.capsUnresolved =
        quantap_dsp_caps_unresolved(in->capsUnknown, in->ratesEmpty, in->noSharedModes);
    session->capsUnresolved = gateIn.capsUnresolved;
    QuantapDSPEnableGateSampleOut gateOut = {};
    quantap_dsp_enable_gate_sample_fill(&gateIn, &gateOut);
    session->mayEnable = gateOut.mayEnable;
    session->changed = in->currentMultiplier != live ? 1 : 0;
    session->isPreview = in->isPreview;
    session->dspLoopIsLive = in->dspLoopIsLive;
    session->isAuto = in->isAuto;
    session->maxRendererRate = in->maxRendererRate;
}

namespace {

enum {
    kEntry = 0,
    kAfterSampleEnable = 1,
    kAfterFirstClamp = 2,
    kAfterSampleApply = 3,
    kAfterSecondClamp = 4,
    kAfterApply = 5,
    kAfterSyncAB = 6,
    kAfterLog = 7,
    kDone = 8
};

using quantap::hostSession::emit;

int32_t finish(QuantapDSPMultiplierSession* session) {
    return quantap::hostSession::finish(session, quantapDSPMultiplierHostDone, kDone);
}

int shouldReconfigure(const QuantapDSPMultiplierSession* session) {
    if (session->reconfigure == 0 || session->isPreview != 0) {
        return 0;
    }
    if (session->changed == 0 && session->dspLoopIsLive != 0) {
        return 0;
    }
    return 1;
}

int32_t afterApply(QuantapDSPMultiplierSession* session) {
    if (session->changed != 0) {
        return emit(session, quantapDSPMultiplierHostSyncAB, kAfterSyncAB);
    }
    if (shouldReconfigure(session) != 0) {
        return emit(session, quantapDSPMultiplierHostReconfigure, kDone);
    }
    return finish(session);
}

int32_t afterLog(QuantapDSPMultiplierSession* session) {
    if (shouldReconfigure(session) != 0) {
        return emit(session, quantapDSPMultiplierHostReconfigure, kDone);
    }
    return finish(session);
}

int32_t afterSampleApply(QuantapDSPMultiplierSession* session) {
    // Caps not known yet: keep the session as it is; the reconcile after caps land picks L.
    if (session->capsUnresolved != 0) {
        return finish(session);
    }
    if (session->mayEnable == 0) {
        return emit(session, quantapDSPMultiplierHostClamp, kAfterSecondClamp);
    }
    return emit(session, quantapDSPMultiplierHostApply, kAfterApply);
}

} // namespace

int32_t quantap_dsp_multiplier_session_step(QuantapDSPMultiplierSession* session) {
    if (session == nullptr) {
        return quantapDSPMultiplierHostDone;
    }
    switch (session->phase) {
    case kEntry:
        return emit(
            session, quantapDSPMultiplierHostSampleEnable, kAfterSampleEnable);
    case kAfterSampleEnable:
        if (session->sessionOn == 0) {
            return finish(session);
        }
        return emit(session, quantapDSPMultiplierHostClamp, kAfterFirstClamp);
    case kAfterFirstClamp:
        if (session->didClamp != 0) {
            return finish(session);
        }
        return emit(
            session, quantapDSPMultiplierHostSampleApply, kAfterSampleApply);
    case kAfterSampleApply:
        return afterSampleApply(session);
    case kAfterSecondClamp:
        return finish(session);
    case kAfterApply:
        return afterApply(session);
    case kAfterSyncAB:
        session->logKind = session->isAuto != 0
                               ? quantapDSPMultiplierLogAuto
                               : quantapDSPMultiplierLogManual;
        return emit(session, quantapDSPMultiplierHostLog, kAfterLog);
    case kAfterLog:
        return afterLog(session);
    default:
        return finish(session);
    }
}

extern "C" void quantap_dsp_multiplier_sample_preamble(
    int32_t reconfigure, QuantapDSPMultiplierSession* session) {
    if (session == nullptr || session->op != 0) {
        return;
    }
    session->reconfigure = reconfigure;
}

extern "C" void quantap_dsp_multiplier_sample_policy_fill(
    int32_t op,
    const QuantapDSPMultiplierSampleEnableIn* enableIn,
    const QuantapDSPMultiplierApplySampleIn* applyIn,
    QuantapDSPMultiplierSession* session) {
    if (session == nullptr) {
        return;
    }
    switch (op) {
    case quantapDSPMultiplierHostSampleEnable:
        if (enableIn != nullptr) {
            session->sessionOn = enableIn->sessionOn;
            QuantapDSPClampPlanOut plan = {};
            quantap_dsp_clamp_decide(enableIn->sessionOn, enableIn->blocked, "", &plan);
            session->didClamp = plan.didClamp;
        }
        return;
    case quantapDSPMultiplierHostSampleApply:
        if (applyIn != nullptr) {
            quantap_dsp_multiplier_apply_sample_fill(applyIn, session);
        }
        return;
    default:
        return;
    }
}

namespace {

void stageMultiplierLog(void* ctx, const QuantapDSPMultiplierSession* session) {
    if (ctx == nullptr || session == nullptr) {
        return;
    }
    char buf[128] = {};
    const int32_t ok = quantap_dsp_multiplier_log_format(
        session->logKind,
        session->liveMultiplier,
        session->maxRendererRate,
        buf,
        static_cast<int32_t>(sizeof(buf)));
    if (ok == 0) {
        return;
    }
    if (quantap_host_session_bound(ctx) != 0) {
        hostPostLockLog(ctx, buf);
    } else {
        quantap_host_set_text(ctx, quantapHostTextFormatLog, buf);
    }
}

} // namespace

extern "C" void quantap_dsp_multiplier_perform(
    void* ctx, int32_t op, QuantapDSPMultiplierSession* session) {
    switch (op) {
    case quantapDSPMultiplierHostSampleEnable:
    case quantapDSPMultiplierHostSampleApply:
    case quantapDSPMultiplierHostClamp:
        return;
    case quantapDSPMultiplierHostLog:
        stageMultiplierLog(ctx, session);
        if (quantap_host_session_bound(ctx) == 0) {
            quantap_host_perform(ctx, op);
        }
        return;
    default:
        quantap_host_perform(ctx, op);
        break;
    }
}

namespace {

struct MultiplierPending {
    quantap::support::UnfairLock mu;
    double hz = 0.0;
    int bits = 0;
    int channels = 0;
    int reconfigure = 0;
    int pending = 0;
};

MultiplierPending gMult;

} // namespace

void quantap_dsp_multiplier_apply(void* ctx, double hz, int bits, int channels, int reconfigure) {
    {
        quantap::support::UnfairLockGuard lock(gMult.mu);
        gMult.hz = hz;
        gMult.bits = bits;
        gMult.channels = channels;
        gMult.reconfigure = reconfigure;
        gMult.pending = 1;
    }
    quantap_dsp_multiplier_flow(ctx);
}

int quantap_dsp_multiplier_take(double* hz, int* bits, int* channels, int* reconfigure) {
    quantap::support::UnfairLockGuard lock(gMult.mu);
    if (gMult.pending == 0) return 0;
    gMult.pending = 0;
    if (hz != nullptr) *hz = gMult.hz;
    if (bits != nullptr) *bits = gMult.bits;
    if (channels != nullptr) *channels = gMult.channels;
    if (reconfigure != nullptr) *reconfigure = gMult.reconfigure;
    return 1;
}

void quantap_dsp_multiplier_flow(void* ctx) {
    if (ctx == nullptr) {
        return;
    }
    const HostFlowScope hostFlow(ctx);
    const int bound = quantap_host_session_bound(ctx);
    QuantapDSPMultiplierSession session = {};
    quantap_host_sample(ctx, quantapHostSampleDSPMultiplier, &session);
    for (;;) {
        const int32_t op = quantap_dsp_multiplier_session_step(&session);
        if (op == quantapDSPMultiplierHostDone) {
            quantap_host_sample(ctx, quantapHostSampleDSPMultiplier, &session);
            return;
        }
        switch (op) {
        case quantapDSPMultiplierHostSampleEnable:
        case quantapDSPMultiplierHostSampleApply:
            quantap_host_sample(ctx, quantapHostSampleDSPMultiplier, &session);
            break;
        case quantapDSPMultiplierHostReconfigure:
            quantap_host_reconfigure_or_perform(ctx, op);
            break;
        case quantapDSPMultiplierHostClamp:
            if (bound != 0) {
                if (session.phase == kAfterSecondClamp || session.didClamp != 0) {
                    QuantapHostEffect effect{};
                    effect.duties = quantapDSPMultiplierDutyClamp;
                    effect.didClamp = session.didClamp;
                    quantap_host_perform_effect(ctx, quantapDSPMultiplierHostApplyEffect, &effect);
                    session.didClamp = effect.didClamp;
                }
            } else {
                quantap_host_perform(ctx, op);
            }
            break;
        case quantapDSPMultiplierHostApply:
            if (bound != 0) {
                QuantapHostEffect effect{};
                effect.duties = quantapDSPMultiplierDutyApply |
                                (session.changed != 0 ? quantapDSPMultiplierDutySyncAB : 0u);
                effect.liveMultiplier = session.liveMultiplier;
                quantap_host_perform_effect(ctx, quantapDSPMultiplierHostApplyEffect, &effect);
            } else {
                quantap_dsp_multiplier_perform(ctx, op, &session);
            }
            break;
        case quantapDSPMultiplierHostSyncAB:
            if (bound == 0) {
                quantap_dsp_multiplier_perform(ctx, op, &session);
            }
            break;
        default:
            quantap_dsp_multiplier_perform(ctx, op, &session);
            break;
        }
    }
}
