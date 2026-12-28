#include "ReadyOutputSession.h"
#include "UnfairLock.hpp"

#include "GridSessionBridge.h"
#include "HTTPIdleRearm.h"
#include "FilePlaybackBridge.h"
#include "HTTPWireBridge.h"
#include "HostPipeCommitCallbacks.h"
#include "PipeReadyHandoffSession.h"
#include "AudioDeadlinePolicy.h"
#include "DACDeadline.h"
#include "PCMFanoutRT.h"
#include "PCMRingBridge.h"
#include "PolicyTables.h"
#include "QuantapRTLog.h"
#include "SourceToSink.h"
#include "ReclockState.h"
#include "SessionExecutionPlayPath.h"
#include "SessionOrchestrationState.h"
#include "UPnPBridge.h"

#include <ctime>
#include <cstring>

#include "FixedText.hpp"
#include "PostLockSession.hpp"

namespace {

void waitLocalDACLive() {
    QuantapSessionExecutionPlayBindings path{};
    if (quantap_play_path_copy(&path) == 0 || path.deadline == nullptr) return;
    const double began = quantap::postLockHost::monotonicSeconds();
    while (quantap::postLockHost::monotonicSeconds() - began < 2.5) {
        if (quantap_dac_deadline_hal_live(path.deadline) != 0) return;
        quantap::postLockHost::pollSleepMs(20);
    }
}

} // namespace
void quantap_pipeline_ensure_media(void* ctx) {
    if (quantap_host_session_bound(ctx) == 0) return;
    QuantapPipelineHTTPFacts facts{};
    quantap_host_sample(ctx, quantapHostSamplePipelineHTTP, &facts);
    double avRate = 0;
    int avBits = 0;
    int avChannels = 0;
    int avWAV = 0;
    if (quantap_av_transport_media_shape(facts.av, &avRate, &avBits, &avChannels, &avWAV) != 0) {
        double heldRate = 0;
        int heldBits = 0;
        int heldChannels = 0;
        int heldBpf = 0;
        if (quantap_http_packed_pipe_load(&heldRate, &heldBits, &heldChannels, &heldBpf) == 0 || heldBpf <= 0) {
            const int width = avBits > 8 ? avBits / 8 : 1;
            heldBpf = width * (avChannels > 0 ? avChannels : 2);
            quantap_http_packed_pipe_note(avRate, avBits, avChannels, heldBpf);
        }
    }
    (void)quantap_http_tcp_server_ensure(facts.httpServer, facts.matches == 0 ? 1 : 0);
}

int quantap_pipeline_http_rearm_action(
    int streaming, int httpOut, int sinkIdle, int needsRearm, int huntHolds, int localDAC) {
    if (streaming == 0 || httpOut == 0 || sinkIdle != 0 || needsRearm == 0) {
        return quantapPipelineHTTPRearmSkip;
    }
    if (huntHolds != 0) {
        return quantapPipelineHTTPRearmHuntHold;
    }
    if (localDAC != 0) {
        return quantapPipelineHTTPRearmWaitDAC;
    }
    return quantapPipelineHTTPRearmPost;
}

void quantap_pipeline_rearm_http(void* ctx, int32_t op) {
    if (ctx == nullptr) {
        return;
    }
    if (quantap_host_session_bound(ctx) == 0) {
        quantap_host_perform(ctx, op);
        return;
    }
    int32_t phase = 0;
    int32_t streaming = 0;
    quantap_http_idle_rearm_copy_gate(&phase, &streaming);
    const int holdsUntilProven =
        quantap_source_to_sink_upstream_source() == quantapUpstreamSourceMusicTap
            ? quantap_grid_session_holds_egress_until_proven(phase)
            : 0;
    const int action = quantap_pipeline_http_rearm_action(
        streaming,
        quantap_http_idle_rearm_http_out_now(),
        quantap_http_idle_rearm_sink_idle_now(),
        quantap_http_idle_rearm_needs_now(),
        holdsUntilProven,
        quantap_http_idle_rearm_local_dac_now());
    if (action == quantapPipelineHTTPRearmSkip) {
        return;
    }
    if (action == quantapPipelineHTTPRearmHuntHold) {
        quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentHTTP, "%s", "HTTP rearm hunt hold — no SetURI+Play");
        return;
    }
    if (action == quantapPipelineHTTPRearmWaitDAC) {
        waitLocalDACLive();
        return;
    }
    QuantapPipelineHTTPFacts facts{};
    quantap_host_sample(ctx, quantapHostSamplePipelineHTTP, &facts);
    if (quantap_av_transport_post(facts.av, 0) == 0) {
        return;
    }
    quantap_http_idle_rearm_copy_gate(&phase, &streaming);
    const int stillHeld =
        quantap_source_to_sink_upstream_source() == quantapUpstreamSourceMusicTap
            ? quantap_grid_session_holds_egress_until_proven(phase)
            : 0;
    if (stillHeld == 0) {
        (void)quantap_av_transport_post(facts.av, 1);
    }
}

void quantap_ready_output_bind_decide(
    QuantapReadyOutputSession* session, int32_t huntPhase, int32_t streaming) {
    if (session == nullptr) {
        return;
    }
    session->huntPhase = huntPhase;
    session->streaming = streaming;
    session->huntHolds = quantap_grid_session_holds_pipe_ready_usb(huntPhase, streaming);
    session->holdsUntilLock = quantap_grid_session_holds_until_lock(huntPhase);
    const int32_t may = quantap_grid_session_may_program_pipe_ready_usb(huntPhase, streaming);
    session->gateOpen = may;
    session->openGate = may;
}

namespace {

quantap::support::UnfairLock gReadyOutputFactsMu;
QuantapReadyOutputFacts gReadyOutputFacts{};

} // namespace

void quantap_ready_output_facts_publish(const QuantapReadyOutputFacts* facts) {
    quantap::support::UnfairLockGuard lock(gReadyOutputFactsMu);
    if (facts == nullptr) {
        gReadyOutputFacts = {};
        return;
    }
    gReadyOutputFacts = *facts;
}

int quantap_ready_output_facts_copy(QuantapReadyOutputFacts* out) {
    if (out == nullptr) {
        return 0;
    }
    quantap::support::UnfairLockGuard lock(gReadyOutputFactsMu);
    *out = gReadyOutputFacts;
    return 1;
}

void quantap_ready_output_bind(QuantapReadyOutputSession* session) {
    if (session == nullptr) {
        return;
    }
    QuantapReadyOutputFacts facts{};
    quantap_ready_output_facts_copy(&facts);
    QuantapSessionExecutionPlayBindings path{};
    const int havePath = quantap_play_path_copy(&path);

    session->readyHz = facts.readyHz;
    session->readyBits = facts.readyBits;
    session->readyChannels = facts.readyChannels;
    session->tapHz = facts.tapHz;
    session->tapBits = facts.tapBits;
    session->tapChannels = facts.tapChannels;
    session->upsampling = facts.upsampling;
    session->pipeReady = facts.pipeReady;
    session->playbackLive = facts.playbackLive;
    if (session->upsampling == 0 && havePath != 0 && path.dspUpsampling != 0) {
        session->upsampling = path.dspUpsampling;
    }

    int32_t huntPhase = facts.huntPhase;
    int32_t streaming = facts.streaming;
    if (quantap_pipe_source_snapshot_is_bound() != 0) {
        huntPhase = quantap_pipe_source_bound_phase();
    } else if (huntPhase == 0 && havePath != 0) {
        huntPhase = path.sessionHuntPhase;
    }
    if (streaming == 0 && havePath != 0) {
        streaming = path.isStreaming;
    }
    quantap_ready_output_bind_decide(session, huntPhase, streaming);
}

namespace {

void bindReadyOutputSession(QuantapReadyOutputSession* session) {
    quantap_ready_output_bind(session);
}

} // namespace

extern "C" int quantap_ready_play_op(void*, QuantapReadyOutputSession* session, int32_t op) {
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

int quantap_ready_gate_op(QuantapReadyOutputSession* session, int32_t op) {
    if (session == nullptr) return 0;
    QuantapSessionExecutionPlayBindings path{};
    const int have = quantap_play_path_copy(&path);
    auto* box = have != 0 ? static_cast<QuantapReclockBox*>(path.reclockBox) : nullptr;
    const uint64_t generation = box != nullptr ? quantap_reclock_box_generation(box) : 0;
    switch (op) {
    case quantapReadyOutputHostTryMark:
        session->markOk = box != nullptr
                              ? quantap_reclock_box_mark_ready(box, session->tapHz, generation, quantap_pcm_min_rate())
                              : 0;
        return 1;
    case quantapReadyOutputHostTryUnchecked:
        session->uncheckedOk = box != nullptr ? quantap_reclock_box_mark_unchecked(box, generation) : 0;
        return 1;
    case quantapReadyOutputHostBeginReclock:
        session->beginOk = box != nullptr ? quantap_reclock_box_begin(box, session->tapHz, generation) : 0;
        return 1;
    case quantapReadyOutputHostReadPhase: {
        QuantapReclockState state{};
        session->reclockPhaseCode = box != nullptr && quantap_reclock_box_export(box, &state) != 0 ? state.phase : 0;
        return 1;
    }
    case quantapReadyOutputHostAcceptEgress:
        if (have != 0) {
            if (auto* deadline = quantap_source_to_sink_copy_deadline(); deadline != nullptr) {
                quantap_dac_deadline_set_egress_accepting(
                    deadline, quantap_source_to_sink_may_accept_egress());
                quantap_dac_deadline_release(deadline);
            }
        }
        return 1;
    default:
        return 0;
    }
}

namespace {

void performReadyOp(void* ctx, QuantapReadyOutputSession* session, int32_t op) {
    if (quantap_ready_play_op(ctx, session, op) == 0 &&
        quantap_ready_gate_op(session, op) == 0) {
        quantap_host_perform(ctx, op);
    }
}

void performReadyGateOp(void* ctx, QuantapReadyOutputSession* session, int32_t op) {
    bindReadyOutputSession(session);
    performReadyOp(ctx, session, op);
}

void holdAndSyncUI(void* ctx, QuantapReadyOutputSession* session) {
    performReadyOp(ctx, session, quantapReadyOutputHostHoldPlay);
    performReadyOp(ctx, session, quantapReadyOutputHostSyncUI);
    bindReadyOutputSession(session);
}

bool runReadyMarkHandshake(void* ctx, QuantapReadyOutputSession* session) {
    performReadyGateOp(ctx, session, quantapReadyOutputHostTryMark);
    if (session->markOk != 0) {
        return true;
    }
    performReadyGateOp(ctx, session, quantapReadyOutputHostReadPhase);
    if (session->reclockPhaseCode == quantapReclockPipeRebuild) {
        performReadyGateOp(ctx, session, quantapReadyOutputHostTryUnchecked);
        if (session->uncheckedOk == 0) {
            holdAndSyncUI(ctx, session);
            return false;
        }
        return true;
    }
    performReadyGateOp(ctx, session, quantapReadyOutputHostBeginReclock);
    if (session->beginOk != 0) {
        performReadyGateOp(ctx, session, quantapReadyOutputHostTryMark);
        if (session->markOk != 0) {
            return true;
        }
    }
    performReadyGateOp(ctx, session, quantapReadyOutputHostTryUnchecked);
    if (session->uncheckedOk == 0) {
        holdAndSyncUI(ctx, session);
        return false;
    }
    performReadyOp(ctx, session, quantapReadyOutputHostPhaseReady);
    performReadyOp(ctx, session, quantapReadyOutputHostSyncLive);
    performReadyOp(ctx, session, quantapReadyOutputHostRestoreAborted);
    performReadyOp(ctx, session, quantapReadyOutputHostLogAbort);
    performReadyOp(ctx, session, quantapReadyOutputHostSyncUI);
    bindReadyOutputSession(session);
    return false;
}

} // namespace

void quantap_ready_output_flow(void* ctx) {
    if (ctx == nullptr) {
        return;
    }
    const HostFlowScope hostFlow(ctx);
    QuantapReadyOutputSession session = {};
    bindReadyOutputSession(&session);

    performReadyOp(ctx, &session, quantapReadyOutputHostDisableIngest);
    performReadyOp(ctx, &session, quantapReadyOutputHostResolve);
    performReadyOp(ctx, &session, quantapReadyOutputHostTapClock);
    performReadyOp(ctx, &session, quantapReadyOutputHostMultiplier);
    bindReadyOutputSession(&session);
    performReadyOp(ctx, &session, quantapReadyOutputHostAdopt);
    if (session.upsampling != 0) {
        quantap_host_reconfigure_or_perform(ctx, quantapReadyOutputHostReconfigureDSP);
    }
    performReadyOp(ctx, &session, quantapReadyOutputHostPublishFormat);
    performReadyOp(ctx, &session, quantapReadyOutputHostLiveBuffer);
    performReadyOp(ctx, &session, quantapReadyOutputHostTapFormat);
    performReadyOp(ctx, &session, quantapReadyOutputHostDLNA);
    performReadyOp(ctx, &session, quantapReadyOutputHostRings);
    performReadyOp(ctx, &session, quantapReadyOutputHostHTTP);
    performReadyOp(ctx, &session, quantapReadyOutputHostLiveMode);
    performReadyOp(ctx, &session, quantapReadyOutputHostRestamp);

    bindReadyOutputSession(&session);
    if (session.huntHolds != 0) {
        performReadyOp(ctx, &session, quantapReadyOutputHostHoldPlay);
        performReadyOp(ctx, &session, quantapReadyOutputHostSetHoldCause);
        performReadyOp(ctx, &session, quantapReadyOutputHostPhaseReclocking);
        performReadyOp(ctx, &session, quantapReadyOutputHostSyncLive);
        performReadyOp(ctx, &session, quantapReadyOutputHostSyncUI);
        performReadyOp(ctx, &session, quantapReadyOutputHostLogHunt);
        bindReadyOutputSession(&session);
        return;
    }
    quantap_pipeline_ensure_media(ctx);
    quantap_pipeline_rearm_http(ctx, quantapReadyOutputHostRearmHTTP);
    bindReadyOutputSession(&session);
    quantap_egress_run(
        ctx,
        quantapEgressReasonReadyOutput,
        session.readyHz,
        session.readyBits,
        session.readyChannels,
        0);
    bindReadyOutputSession(&session);

    bindReadyOutputSession(&session);
    if (session.gateOpen == 0) {
        bindReadyOutputSession(&session);
        if (session.holdsUntilLock != 0) {
            performReadyOp(ctx, &session, quantapReadyOutputHostSetHoldCause);
        }
        holdAndSyncUI(ctx, &session);
        return;
    }
    if (!runReadyMarkHandshake(ctx, &session)) {
        return;
    }
    performReadyOp(ctx, &session, quantapReadyOutputHostPhaseReady);
    bindReadyOutputSession(&session);
    if (session.pipeReady == 0) {
        performReadyOp(ctx, &session, quantapReadyOutputHostHoldSilent);
        performReadyOp(ctx, &session, quantapReadyOutputHostHoldPlay);
        performReadyOp(ctx, &session, quantapReadyOutputHostClearHold);
        performReadyOp(ctx, &session, quantapReadyOutputHostSyncUI);
        performReadyOp(ctx, &session, quantapReadyOutputHostLogPipeClock);
        performReadyOp(ctx, &session, quantapReadyOutputHostLogPipeHold);
        bindReadyOutputSession(&session);
        return;
    }
    bindReadyOutputSession(&session);
    if (session.playbackLive != 0) {
        const int restored = quantap_restore_run(ctx, quantapReadyOutputHostRestoreSwitch);
        if (restored >= 0) {
            session.restored = restored;
        }
        performReadyOp(
            ctx,
            &session,
            session.restored == 0 ? quantapReadyOutputHostHoldPlay : quantapReadyOutputHostClearHold);
        performReadyOp(ctx, &session, quantapReadyOutputHostSyncUI);
        performReadyOp(ctx, &session, quantapReadyOutputHostLogFormat);
        bindReadyOutputSession(&session);
        return;
    }
    bindReadyOutputSession(&session);
    if (session.openGate != 0) {
        performReadyOp(ctx, &session, quantapReadyOutputHostAcceptEgress);
        performReadyOp(ctx, &session, quantapReadyOutputHostClearHold);
        performReadyOp(ctx, &session, quantapReadyOutputHostSyncLive);
    }
    performReadyOp(ctx, &session, quantapReadyOutputHostSyncUI);
    performReadyOp(ctx, &session, quantapReadyOutputHostLogFormat);
    bindReadyOutputSession(&session);
}
