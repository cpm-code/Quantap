#include "PipeCommitSession.h"

#include "HostSessionFlow.hpp"
#include "MixPlaybackDoor.h"

namespace {

enum {
    kStart = 0,
    kOffAfterPacked = 1,
    kOffAfterSample1 = 2,
    kOffAfterAdopt = 3,
    kOffAfterSample2 = 4,
    kOffAfterDefer = 5,
    kOffAfterReenter = 6,
    kOffAfterEgress = 7,
    kOffAfterSample3 = 8,
    kOnAfterMay1 = 9,
    kOnAfterReconfig = 10,
    kOnAfterMay2 = 11,
    kOnAfterResolve = 12,
    kOnAfterPublish = 13,
    kOnAfterAdopt = 14,
    kOnAfterMay3 = 15,
    kOnAfterReenter = 16,
    kOnAfterRoute = 17,
    kOnAfterEgress = 18,
    kOnAfterRebuild = 19,
    kOnAfterMay4 = 20,
    kOffLog = 22,
    kOnEgressLog = 23,
    kOnRebuildLog = 24,
    kOnAfterRebuildClock = 25,
    kDone = 21
};

using quantap::hostSession::emit;

int32_t finish(QuantapPipeCommitSession* session) {
    return quantap::hostSession::finish(session, quantapPipeCommitHostDone, kDone);
}

int32_t sampleThen(QuantapPipeCommitSession* session, int phase) {
    return emit(session, quantapPipeCommitHostSample, phase);
}

int mayOn(const QuantapPipeCommitSession* session) {
    return quantap_dsp_pipe_may_commit_on(
        session->jobGeneration, session->currentGeneration, session->sessionDSPOn);
}

int32_t phaseStart(QuantapPipeCommitSession* session) {
    if (session->kind == quantapPipeCommitKindOn) return sampleThen(session, kOnAfterMay1);
    return emit(session, quantapPipeCommitHostCommitPacked, kOffAfterPacked);
}

int32_t phaseOffAfterSample1(QuantapPipeCommitSession* session) {
    if (session->upsampling != 0) return finish(session);
    return emit(session, quantapPipeCommitHostAdoptMix, kOffAfterAdopt);
}

int32_t phaseOffAfterSample2(QuantapPipeCommitSession* session) {
    if (session->upsampling != 0) return finish(session);
    return sampleThen(session, kOffAfterDefer);
}

int32_t phaseOffAfterDefer(QuantapPipeCommitSession* session) {
    if (session->deferUSB != 0) {
        session->logKind = quantapPipeCommitLogDefer;
        return emit(session, quantapPipeCommitHostNoteDefer, kDone);
    }
    session->reenterKind = quantapPipeCommitReenterOff;
    return emit(session, quantapPipeCommitHostReenter, kOffAfterReenter);
}

int32_t phaseOffAfterReenter(QuantapPipeCommitSession* session) {
    if (session->gateOpen == 0) {
        return emit(session, quantapPipeCommitHostNoteFinalZero, kDone);
    }
    return emit(session, quantapPipeCommitHostRequestEgress, kOffAfterEgress);
}

int32_t assertThenLog(QuantapPipeCommitSession* session, int32_t kind, int phase) {
    return quantap::hostSession::logThen(session, quantapPipeCommitHostAssert, kind, phase);
}

int32_t phaseOffAfterSample3(QuantapPipeCommitSession* session) {
    if (session->upsampling != 0) return finish(session);
    return assertThenLog(session, quantapPipeCommitLogOff, kOffLog);
}

int32_t phaseOnAfterMay(QuantapPipeCommitSession* session, int next) {
    if (mayOn(session) == 0) return finish(session);
    return next == kOnAfterReconfig
               ? emit(session, quantapPipeCommitHostReconfigure, next)
               : sampleThen(session, next);
}

int32_t phaseOnAfterMay2(QuantapPipeCommitSession* session) {
    if (mayOn(session) == 0) return finish(session);
    return emit(session, quantapPipeCommitHostResolve, kOnAfterResolve);
}

int32_t phaseOnAfterResolve(QuantapPipeCommitSession* session) {
    if (session->pipeHzOk == 0) return finish(session);
    return emit(session, quantapPipeCommitHostPublish, kOnAfterPublish);
}

int32_t phaseOnAfterMay3(QuantapPipeCommitSession* session) {
    if (mayOn(session) == 0) return finish(session);
    session->reenterKind = quantapPipeCommitReenterOn;
    return emit(session, quantapPipeCommitHostReenter, kOnAfterReenter);
}

int32_t phaseOnAfterReenter(QuantapPipeCommitSession* session) {
    if (session->gateOpen == 0) {
        return emit(session, quantapPipeCommitHostNoteFinalZero, kDone);
    }
    return sampleThen(session, kOnAfterRoute);
}

int32_t phaseOnAfterRoute(QuantapPipeCommitSession* session) {
    if (session->streaming != 0 && session->needsRebuild != 0) {
        return emit(session, quantapPipeCommitHostRebuild, kOnAfterRebuild);
    }
    return emit(session, quantapPipeCommitHostRequestEgress, kOnAfterEgress);
}

int32_t phaseOnAfterMay4(QuantapPipeCommitSession* session) {
    if (mayOn(session) == 0) return finish(session);
    // Rebuild changed the pipe to Mix×L. Program the speaker before the ready-quad check.
    return emit(session, quantapPipeCommitHostRequestEgress, kOnAfterRebuildClock);
}

constexpr auto kCommitRows = std::to_array<quantap::hostSession::EmitRow>({
    {kOffAfterPacked, quantapPipeCommitHostSample, kOffAfterSample1},
    {kOffAfterAdopt, quantapPipeCommitHostSample, kOffAfterSample2},
    {kOffAfterEgress, quantapPipeCommitHostSample, kOffAfterSample3},
    {kOnAfterReconfig, quantapPipeCommitHostSample, kOnAfterMay2},
    {kOnAfterPublish, quantapPipeCommitHostAdopt, kOnAfterAdopt},
    {kOnAfterAdopt, quantapPipeCommitHostSample, kOnAfterMay3},
    {kOnAfterRebuild, quantapPipeCommitHostSample, kOnAfterMay4},
    {kOffLog, quantapPipeCommitHostLog, kDone},
    {kOnEgressLog, quantapPipeCommitHostLog, kDone},
    {kOnRebuildLog, quantapPipeCommitHostLog, kDone},
});

} // namespace

int32_t quantap_pipe_commit_session_step(QuantapPipeCommitSession* session) {
    if (session == nullptr) return quantapPipeCommitHostDone;
    if (const int32_t op = quantap::hostSession::tryEmitRow(session, kCommitRows); op >= 0) {
        return op;
    }
    switch (session->phase) {
    case kStart:
        return phaseStart(session);
    case kOffAfterSample1:
        return phaseOffAfterSample1(session);
    case kOffAfterSample2:
        return phaseOffAfterSample2(session);
    case kOffAfterDefer:
        return phaseOffAfterDefer(session);
    case kOffAfterReenter:
        return phaseOffAfterReenter(session);
    case kOffAfterSample3:
        return phaseOffAfterSample3(session);
    case kOnAfterMay1:
        return phaseOnAfterMay(session, kOnAfterReconfig);
    case kOnAfterMay2:
        return phaseOnAfterMay2(session);
    case kOnAfterResolve:
        return phaseOnAfterResolve(session);
    case kOnAfterMay3:
        return phaseOnAfterMay3(session);
    case kOnAfterReenter:
        return phaseOnAfterReenter(session);
    case kOnAfterRoute:
        return phaseOnAfterRoute(session);
    case kOnAfterEgress:
        return assertThenLog(session, quantapPipeCommitLogOnEgress, kOnEgressLog);
    case kOnAfterMay4:
        return phaseOnAfterMay4(session);
    case kOnAfterRebuildClock:
        return assertThenLog(session, quantapPipeCommitLogOnRebuild, kOnRebuildLog);
    default:
        // Assert sets phase Done and op Assert, but the host must still log, so phase stays short of Done until the log is emitted.
        return finish(session);
    }
}
