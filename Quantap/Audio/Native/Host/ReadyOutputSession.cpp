#include "ReadyOutputSession.h"

#include "AudioDeadlinePolicy.h"
#include "HostPipeCommitCallbacks.h"
#include "HTTPWireDoor.h"
#include "PCMFanoutRT.h"
#include "PCMRingDoor.h"
#include "PolicyTables.h"
#include "PostLockSession.hpp"
#include "ReclockState.h"
#include "SessionExecutionPlayPath.h"

#include <array>

namespace quantap::readyOutput {

enum {
    kStart = 0,
    kAfterDisable = 1,
    kAfterResolve = 2,
    kAfterTapClock = 3,
    kAfterMultiplier = 4,
    kAfterAdopt = 5,
    kAfterDSP = 6,
    kAfterPublish = 7,
    kAfterBuffer = 8,
    kAfterTapFormat = 9,
    kAfterDLNA = 10,
    kAfterRings = 11,
    kAfterHTTP = 12,
    kAfterLive = 13,
    kAfterRestamp = 14,
    kAfterHunt = 15,
    kHuntCause = 16,
    kHuntPhase = 17,
    kHuntSync = 18,
    kHuntUI = 19,
    kHuntLog = 20,
    kAfterMedia = 21,
    kAfterRearm = 22,
    kAfterEgress = 23,
    kAfterMarkGate = 24,
    kAfterLock = 25,
    kGateHold = 26,
    kHoldUI = 27,
    kAfterMark = 28,
    kAfterReadPhase = 29,
    kAfterPipeUnchecked = 30,
    kAfterBegin = 31,
    kAfterSecondMark = 32,
    kAfterAbortUnchecked = 33,
    kAbortSync = 34,
    kAbortRestore = 35,
    kAbortLog = 36,
    kAbortUI = 37,
    kAfterReady = 38,
    kAfterPipe = 39,
    kPipeHold = 40,
    kPipeClear = 41,
    kPipeUI = 42,
    kPipeClock = 43,
    kPipeLog = 44,
    kAfterPlayback = 45,
    kAfterRestore = 46,
    kAfterOpen = 47,
    kOpenClear = 48,
    kOpenSync = 49,
    kFinishUI = 50,
    kFinishLog = 51,
    kDone = 52
};

constexpr int kNoEmitRow = -1;

namespace {

constexpr auto kEmitRows = std::to_array<quantap::hostSession::EmitRow>({
    {kStart, quantapReadyOutputHostDisableIngest, kAfterDisable},
    {kAfterDisable, quantapReadyOutputHostResolve, kAfterResolve},
    {kAfterResolve, quantapReadyOutputHostTapClock, kAfterTapClock},
    {kAfterTapClock, quantapReadyOutputHostMultiplier, kAfterMultiplier},
    {kAfterMultiplier, quantapReadyOutputHostAdopt, kAfterAdopt},
    {kAfterDSP, quantapReadyOutputHostPublishFormat, kAfterPublish},
    {kAfterPublish, quantapReadyOutputHostLiveBuffer, kAfterBuffer},
    {kAfterBuffer, quantapReadyOutputHostTapFormat, kAfterTapFormat},
    {kAfterTapFormat, quantapReadyOutputHostDLNA, kAfterDLNA},
    {kAfterDLNA, quantapReadyOutputHostRings, kAfterRings},
    {kAfterRings, quantapReadyOutputHostHTTP, kAfterHTTP},
    {kAfterHTTP, quantapReadyOutputHostLiveMode, kAfterLive},
    {kAfterLive, quantapReadyOutputHostRestamp, kAfterRestamp},
    {kAfterRestamp, quantapReadyOutputHostSampleHunt, kAfterHunt},
    {kHuntCause, quantapReadyOutputHostSetHoldCause, kHuntPhase},
    {kHuntPhase, quantapReadyOutputHostPhaseReclocking, kHuntSync},
    {kHuntSync, quantapReadyOutputHostSyncLive, kHuntUI},
    {kHuntUI, quantapReadyOutputHostSyncUI, kHuntLog},
    {kHuntLog, quantapReadyOutputHostLogHunt, kDone},
    {kAfterMedia, quantapReadyOutputHostRearmHTTP, kAfterRearm},
    {kAfterRearm, quantapReadyOutputHostRequestEgress, kAfterEgress},
    {kAfterEgress, quantapReadyOutputHostSampleMarkGate, kAfterMarkGate},
    {kGateHold, quantapReadyOutputHostHoldPlay, kHoldUI},
    {kHoldUI, quantapReadyOutputHostSyncUI, kDone},
    {kAbortSync, quantapReadyOutputHostSyncLive, kAbortRestore},
    {kAbortRestore, quantapReadyOutputHostRestoreAborted, kAbortLog},
    {kAbortLog, quantapReadyOutputHostLogAbort, kAbortUI},
    {kAbortUI, quantapReadyOutputHostSyncUI, kDone},
    {kAfterReady, quantapReadyOutputHostSamplePipe, kAfterPipe},
    {kPipeHold, quantapReadyOutputHostHoldPlay, kPipeClear},
    {kPipeClear, quantapReadyOutputHostClearHold, kPipeUI},
    {kPipeUI, quantapReadyOutputHostSyncUI, kPipeClock},
    {kPipeClock, quantapReadyOutputHostLogPipeClock, kPipeLog},
    {kPipeLog, quantapReadyOutputHostLogPipeHold, kDone},
    {kOpenClear, quantapReadyOutputHostClearHold, kOpenSync},
    {kOpenSync, quantapReadyOutputHostSyncLive, kFinishUI},
    {kFinishUI, quantapReadyOutputHostSyncUI, kFinishLog},
    {kFinishLog, quantapReadyOutputHostLogFormat, kDone},
});

} // namespace

int32_t emit(QuantapReadyOutputSession* session, int32_t op, int phase) {
    return quantap::hostSession::emit(session, op, phase);
}

int32_t finish(QuantapReadyOutputSession* session) {
    return emit(session, quantapReadyOutputHostDone, kDone);
}

int32_t step(QuantapReadyOutputSession* session) {
    if (const int32_t rowOp = quantap::hostSession::tryEmitRow(session, kEmitRows, kNoEmitRow);
        rowOp != kNoEmitRow) {
        return rowOp;
    }
    switch (session->phase) {
    case kAfterAdopt:
        if (session->upsampling != 0) {
            return emit(session, quantapReadyOutputHostReconfigureDSP, kAfterDSP);
        }
        session->phase = kAfterDSP;
        return step(session);
    case kAfterHunt:
        if (session->huntHolds != 0) {
            return emit(session, quantapReadyOutputHostHoldPlay, kHuntCause);
        }
        return emit(session, quantapReadyOutputHostEnsureMedia, kAfterMedia);
    case kAfterMarkGate:
        if (session->gateOpen == 0) {
            return emit(session, quantapReadyOutputHostSampleLock, kAfterLock);
        }
        return emit(session, quantapReadyOutputHostTryMark, kAfterMark);
    case kAfterLock:
        if (session->holdsUntilLock != 0) {
            return emit(session, quantapReadyOutputHostSetHoldCause, kGateHold);
        }
        return emit(session, quantapReadyOutputHostHoldPlay, kHoldUI);
    case kAfterMark:
        if (session->markOk != 0) {
            return emit(session, quantapReadyOutputHostPhaseReady, kAfterReady);
        }
        return emit(session, quantapReadyOutputHostReadPhase, kAfterReadPhase);
    case kAfterReadPhase:
        if (session->reclockPhaseCode == quantapReclockPipeRebuild) {
            return emit(session, quantapReadyOutputHostTryUnchecked, kAfterPipeUnchecked);
        }
        return emit(session, quantapReadyOutputHostBeginReclock, kAfterBegin);
    case kAfterPipeUnchecked:
        if (session->uncheckedOk == 0) {
            return emit(session, quantapReadyOutputHostHoldPlay, kHoldUI);
        }
        return emit(session, quantapReadyOutputHostPhaseReady, kAfterReady);
    case kAfterBegin:
        if (session->beginOk != 0) {
            return emit(session, quantapReadyOutputHostTryMark, kAfterSecondMark);
        }
        return emit(session, quantapReadyOutputHostTryUnchecked, kAfterAbortUnchecked);
    case kAfterSecondMark:
        if (session->markOk != 0) {
            return emit(session, quantapReadyOutputHostPhaseReady, kAfterReady);
        }
        return emit(session, quantapReadyOutputHostTryUnchecked, kAfterAbortUnchecked);
    case kAfterAbortUnchecked:
        if (session->uncheckedOk == 0) {
            return emit(session, quantapReadyOutputHostHoldPlay, kHoldUI);
        }
        return emit(session, quantapReadyOutputHostPhaseReady, kAbortSync);
    case kAfterPipe:
        if (session->pipeReady == 0) {
            return emit(session, quantapReadyOutputHostHoldSilent, kPipeHold);
        }
        return emit(session, quantapReadyOutputHostSamplePlayback, kAfterPlayback);
    case kAfterPlayback:
        if (session->playbackLive != 0) {
            return emit(session, quantapReadyOutputHostRestoreSwitch, kAfterRestore);
        }
        return emit(session, quantapReadyOutputHostSampleOpenGate, kAfterOpen);
    case kAfterRestore:
        if (session->restored == 0) {
            return emit(session, quantapReadyOutputHostHoldPlay, kFinishUI);
        }
        return emit(session, quantapReadyOutputHostClearHold, kFinishUI);
    case kAfterOpen:
        if (session->openGate != 0) {
            return emit(session, quantapReadyOutputHostAcceptEgress, kOpenClear);
        }
        return emit(session, quantapReadyOutputHostSyncUI, kFinishLog);
    case kDone:
        return finish(session);
    default:
        return finish(session);
    }
}

} // namespace quantap::readyOutput

extern "C" {

int32_t quantap_ready_output_session_step(QuantapReadyOutputSession* session) {
    if (session == nullptr) return quantapReadyOutputHostDone;
    return quantap::readyOutput::step(session);
}

int quantap_ready_play_op(void* ctx, QuantapReadyOutputSession* session, int32_t op) {
    if (session == nullptr) return 0;
    QuantapSessionExecutionPlayBindings path{};
    quantap_play_path_copy(&path);
    const int channels = session->readyChannels > 0 ? session->readyChannels : 2;
    const int width = session->readyBits > 8 ? session->readyBits / 8 : 1;
    const int bpf = width * channels;
    switch (op) {
    case quantapReadyOutputHostDisableIngest:
        if (path.reclockBox != nullptr) {
            quantap_reclock_box_disable_ingest(static_cast<QuantapReclockBox*>(path.reclockBox));
        }
        return 1;
    case quantapReadyOutputHostHoldPlay:
        (void)quantap_play_path_hold_downstream();
        return 1;
    case quantapReadyOutputHostHoldSilent:
        return 1;
    case quantapReadyOutputHostHTTP:
        if (session->readyHz >= quantap_pcm_min_rate()) {
            quantap_http_packed_pipe_note(session->readyHz, session->readyBits, channels, bpf);
        }
        return 1;
    case quantapReadyOutputHostRings:
        if (path.fanout != nullptr && session->readyHz >= quantap_pcm_min_rate()) {
            quantap_fanout_set_format(
                path.fanout,
                bpf,
                channels,
                session->readyBits,
                0,
                quantap_fanout_max_chunk_frames(),
                quantap_fanout_empty_poll_seconds(session->readyHz));
            quantap_fanout_start(path.fanout);
        } else if (path.fanout != nullptr) {
            quantap_fanout_stop(path.fanout);
        }
        return 1;
    case quantapReadyOutputHostAdopt:
        return 1;
    default:
        return 0;
    }
}

} // extern "C"
