#include "EgressRateDoor.h"

#include "AudioDeadlinePolicy.h"
#include "HostSessionFlow.hpp"
#include "MixPlaybackDoor.h"
#include "PipeModeDoor.h"

namespace {

enum {
    kNote = 0,
    kResolve = 1,
    kAfterSnap = 2,
    kDispatch = 3,
    kLogThenDone = 4,
    kHoldThenDone = 5,
    kAfterStamp = 6,
    kPlayEntry = 7,
    kPlayDecide = 8,
    kDoPlay = 9,
    kAfterPlay = 10,
    kMaybeRetry = 11,
    kAfterIdle = 12,
    kReady = 13,
    kRestamp = 14,
    kColdPlay = 15,
    kColdGate = 16,
    kDone = 17
};

using quantap::hostSession::emit;

int finish(QuantapEgressSession* session) {
    return quantap::hostSession::finish(session, quantapEgressHostDone, kDone);
}

int ioLive(const QuantapEgressSession* session) {
    return (session->sensorLive != 0 || session->monitorLive != 0) ? 1 : 0;
}

int mayUSB(const QuantapEgressSession* session) {
    return quantap_pipe_mode_may_program_pipe_ready_usb(session->holdsPipeReady);
}

int mayProven(const QuantapEgressSession* session) {
    return quantap_pipe_mode_may_program_pipe_ready_usb(session->holdsUntilProven);
}

void resolve(QuantapEgressSession* session) {
    quantap_egress_resolve_ready(
        session->wantHz,
        session->wantBits,
        session->wantChannels,
        session->readyR,
        session->mixHz,
        session->dspOn,
        session->pipeReady,
        session->multiplier,
        &session->playHz,
        &session->playBits,
        &session->playChannels,
        &session->snapped);
}

int noteZeroThen(QuantapEgressSession* session, int phase, int logKind) {
    session->noteHz = 0;
    session->logKind = logKind;
    return emit(session, quantapEgressHostNoteFinal, phase);
}

int beginPlay(QuantapEgressSession* session, int forcePlay, int postAwaitProven) {
    session->forcePlay = forcePlay;
    session->postAwaitProven = postAwaitProven;
    return emit(session, quantapEgressHostRefresh, kPlayDecide);
}

int phaseNote(QuantapEgressSession* session) {
    if (session->clockOnly != 0 && mayUSB(session) == 0) {
        session->logKind = quantapEgressLogVolumeWireHold;
        return emit(session, quantapEgressHostLog, kDone);
    }
    session->noteHz = session->intendedFinalHz;
    return emit(session, quantapEgressHostNoteFinal, kResolve);
}

int phaseResolve(QuantapEgressSession* session) {
    resolve(session);
    if (session->snapped != 0) {
        session->logKind = quantapEgressLogSnap;
        return emit(session, quantapEgressHostLog, kAfterSnap);
    }
    session->phase = kAfterSnap;
    return quantap_egress_session_step(session);
}

int phaseAfterSnap(QuantapEgressSession* session) {
    if (session->playHz < quantap_pcm_min_rate()) return finish(session);
    if (session->clockOnly != 0 && session->device == 0) return finish(session);
    session->logKind = quantapEgressLogCommit;
    session->logSilent = session->clockOnly != 0 ? 0 : session->staySilent;
    const int next = session->clockOnly != 0 ? kRestamp : kDispatch;
    return emit(session, quantapEgressHostLog, next);
}

int phaseRestamp(QuantapEgressSession* session) {
    session->wireRetry = session->reason == quantapEgressReasonVolumeWire ? 1 : 0;
    return finish(session);
}

int phaseDispatch(QuantapEgressSession* session) {
    switch (session->reason) {
    case quantapEgressReasonPipeReadyOff:
        if (mayUSB(session) == 0) {
            return noteZeroThen(session, kLogThenDone, quantapEgressLogPipeReadyOffHold);
        }
        session->phase = kAfterStamp;
        return quantap_egress_session_step(session);
    case quantapEgressReasonPipeReadyOn:
        if (mayUSB(session) == 0) {
            return noteZeroThen(session, kLogThenDone, quantapEgressLogPipeReadyOnHold);
        }
        return beginPlay(session, 0, 0);
    case quantapEgressReasonVolumeWire:
        if (session->device == 0) return finish(session);
        if (mayUSB(session) == 0) {
            session->logKind = quantapEgressLogVolumeWireHold;
            return emit(session, quantapEgressHostLog, kDone);
        }
        session->phase = kRestamp;
        return quantap_egress_session_step(session);
    case quantapEgressReasonReadyOutput:
        return emit(session, quantapEgressHostRefresh, kReady);
    case quantapEgressReasonHuntPlay:
    case quantapEgressReasonColdStart:
        if (mayProven(session) == 0) {
            session->logKind = quantapEgressLogReasonHold;
            return emit(session, quantapEgressHostLog, kDone);
        }
        if (session->reason == quantapEgressReasonColdStart) {
            session->hogPlayWillFollow = 1;
            return emit(session, quantapEgressHostHog, kColdPlay);
        }
        return beginPlay(session, 1, 1);
    default:
        return finish(session);
    }
}

int phaseAfterStamp(QuantapEgressSession* session) {
    session->gateLabel = quantapEgressGateLabelPipeReadyOffStamp;
    return emit(session, quantapEgressHostGate, kPlayEntry);
}

int phasePlayEntry(QuantapEgressSession* session) {
    if (session->gateOpen == 0 && session->gateLabel == quantapEgressGateLabelPipeReadyOffStamp) {
        return noteZeroThen(session, kHoldThenDone, 0);
    }
    return beginPlay(session, 1, 0);
}

int phaseReady(QuantapEgressSession* session) {
    const int live = ioLive(session);
    const int action = quantap_egress_ready_output_action(
        session->isLocalDACMode, live, session->sensorExclusive);
    if (action == quantapReadyOutputIdleHint) {
        return emit(session, quantapEgressHostHint, kDone);
    }
    if (mayUSB(session) == 0) {
        return noteZeroThen(session, kLogThenDone, quantapEgressLogReadyOutputHold);
    }
    const int force = action == quantapReadyOutputPlayForce ? 1 : 0;
    return beginPlay(session, force, 0);
}

int phasePlayDecide(QuantapEgressSession* session) {
    session->savedIOLive = ioLive(session);
    if (session->forcePlay != 0 || session->savedIOLive != 0) {
        int shouldPlay = 0;
        int pending = 0;
        int force = quantapEgressForceReasonNone;
        const int downstream = session->sensorOutputDevice != 0
                                   ? quantapDACDownstreamPresent
                                   : quantapDACDownstreamAbsent;
        quantap_egress_session_play_or_coalesce(
            session->sensorRingAtWant,
            session->ioPhase,
            session->ioPhaseTargetHz,
            session->playHz,
            session->clockMatched,
            session->sensorClientOK,
            downstream,
            session->mixHz,
            session->finalHz,
            session->sensorClientOK,
            session->sensorRenderingOK,
            session->sensorPhysicalOK,
            &shouldPlay,
            &pending,
            &force);
        session->forceReason = force;
        session->coalescePendingOS = pending;
        if (shouldPlay == 0) {
            session->logKind = quantapEgressLogCoalesce;
            return emit(session, quantapEgressHostLog, kAfterIdle);
        }
        if (force != quantapEgressForceReasonNone) {
            session->logKind = quantapEgressLogForce;
            return emit(session, quantapEgressHostLog, kDoPlay);
        }
        session->phase = kDoPlay;
        return quantap_egress_session_step(session);
    }
    session->hogPlayWillFollow = session->isLocalDACMode != 0 ? 1 : 0;
    return emit(session, quantapEgressHostHog, kAfterIdle);
}

int phaseDoPlay(QuantapEgressSession* session) {
    session->playRingKind = quantapEgressPlayRingSession;
    session->phase = kAfterPlay;
    return quantap_egress_session_step(session);
}

int phaseAfterPlay(QuantapEgressSession* session) {
    session->gateLabel = session->postAwaitProven != 0
                             ? quantapEgressGateLabelHuntPlay
                             : quantapEgressGateLabelPlayOrHog;
    return emit(session, quantapEgressHostGate, kAfterIdle);
}

int phaseMaybeRetry(QuantapEgressSession* session) {
    if (session->gateLabel != 0 && session->gateOpen == 0 && (session->forcePlay != 0 || session->savedIOLive != 0)) {
        session->gateLabel = 0;
        return emit(session, quantapEgressHostHold, kDone);
    }
    return finish(session);
}

int phaseColdPlay(QuantapEgressSession* session) {
    session->playRingKind = quantapEgressPlayRingCold;
    session->gateLabel = quantapEgressGateLabelColdStart;
    session->forcePlay = 1;
    session->savedIOLive = 1;
    session->phase = kColdGate;
    return quantap_egress_session_step(session);
}

int phaseColdGate(QuantapEgressSession* session) {
    return emit(session, quantapEgressHostGate, kAfterIdle);
}

} // namespace

extern "C" {

int quantap_egress_session_step(QuantapEgressSession* session) {
    if (session == nullptr) return quantapEgressHostDone;
    switch (session->phase) {
    case kNote:
        return phaseNote(session);
    case kResolve:
        return phaseResolve(session);
    case kAfterSnap:
        return phaseAfterSnap(session);
    case kDispatch:
        return phaseDispatch(session);
    case kLogThenDone:
        return emit(session, quantapEgressHostLog, kDone);
    case kHoldThenDone:
        return emit(session, quantapEgressHostHold, kDone);
    case kAfterStamp:
        return phaseAfterStamp(session);
    case kPlayEntry:
        return phasePlayEntry(session);
    case kPlayDecide:
        return phasePlayDecide(session);
    case kDoPlay:
        return phaseDoPlay(session);
    case kAfterPlay:
        return phaseAfterPlay(session);
    case kMaybeRetry:
        return phaseMaybeRetry(session);
    case kAfterIdle:
        return emit(session, quantapEgressHostRefresh, kMaybeRetry);
    case kReady:
        return phaseReady(session);
    case kRestamp:
        return phaseRestamp(session);
    case kColdPlay:
        return phaseColdPlay(session);
    case kColdGate:
        return phaseColdGate(session);
    default:
        return finish(session);
    }
}

} // extern "C"
