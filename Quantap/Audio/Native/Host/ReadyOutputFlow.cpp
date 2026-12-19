#include "ReadyOutputSession.h"

#include "GridSessionDoor.h"
#include "HTTPIdleRearm.h"
#include "HTTPWireDoor.h"
#include "HostPipeCommitCallbacks.h"
#include "PipeReadyHandoffSession.h"
#include "AudioDeadlinePolicy.h"
#include "DACDeadline.h"
#include "PolicyTables.h"
#include "QuantapRTLog.h"
#include "SourceToSink.h"
#include "ReclockState.h"
#include "SessionExecutionPlayPath.h"
#include "SessionOrchestrationState.h"
#include "UPnPDoor.h"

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
    const int action = quantap_pipeline_http_rearm_action(
        streaming,
        quantap_http_idle_rearm_http_out_now(),
        quantap_http_idle_rearm_sink_idle_now(),
        quantap_http_idle_rearm_needs_now(),
        quantap_grid_session_holds_egress_until_proven(phase),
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
    if (quantap_grid_session_holds_egress_until_proven(phase) == 0) {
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

QuantapReadyOutputFacts gReadyOutputFacts{};

} // namespace

void quantap_ready_output_facts_publish(const QuantapReadyOutputFacts* facts) {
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

int isReadyOutputSampleOp(int32_t op) {
    switch (op) {
    case quantapReadyOutputHostAdopt:
    case quantapReadyOutputHostSampleHunt:
    case quantapReadyOutputHostSampleMarkGate:
    case quantapReadyOutputHostSampleLock:
    case quantapReadyOutputHostSamplePipe:
    case quantapReadyOutputHostSamplePlayback:
    case quantapReadyOutputHostSampleOpenGate:
        return 1;
    default:
        return 0;
    }
}

void bindReadyOutputSession(QuantapReadyOutputSession* session) {
    quantap_ready_output_bind(session);
}

} // namespace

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
            if (auto* deadline = quantap_source_to_sink_deadline(); deadline != nullptr) {
                quantap_dac_deadline_set_egress_accepting(deadline, 1);
            }
        }
        return 1;
    default:
        return 0;
    }
}

void quantap_ready_output_flow(void* ctx) {
    if (ctx == nullptr) {
        return;
    }
    const HostFlowScope hostFlow(ctx);
    QuantapReadyOutputSession session = {};
    bindReadyOutputSession(&session);
    for (;;) {
        const int32_t op = quantap_ready_output_session_step(&session);
        if (op == quantapReadyOutputHostDone) {
            bindReadyOutputSession(&session);
            return;
        }
        switch (op) {
        case quantapReadyOutputHostReconfigureDSP:
            quantap_host_reconfigure_or_perform(ctx, op);
            break;
        case quantapReadyOutputHostRequestEgress:
            bindReadyOutputSession(&session);
            quantap_egress_run(
                ctx,
                quantapEgressReasonReadyOutput,
                session.readyHz,
                session.readyBits,
                session.readyChannels,
                0);
            bindReadyOutputSession(&session);
            break;
        case quantapReadyOutputHostEnsureMedia:
            quantap_pipeline_ensure_media(ctx);
            break;
        case quantapReadyOutputHostRearmHTTP:
            quantap_pipeline_rearm_http(ctx, op);
            break;
        case quantapReadyOutputHostRestoreSwitch: {
            const int restored = quantap_restore_run(ctx, op);
            if (restored >= 0) {
                session.restored = restored;
            }
            break;
        }
        default:
            if (isReadyOutputSampleOp(op)) {
                bindReadyOutputSession(&session);
                if (op != quantapReadyOutputHostAdopt) {
                    break;
                }
            } else if (
                op == quantapReadyOutputHostTryMark || op == quantapReadyOutputHostTryUnchecked ||
                op == quantapReadyOutputHostBeginReclock || op == quantapReadyOutputHostReadPhase) {
                bindReadyOutputSession(&session);
            }
            if (quantap_ready_play_op(ctx, &session, op) == 0 &&
                quantap_ready_gate_op(&session, op) == 0) {
                quantap_host_perform(ctx, op);
            }
            break;
        }
    }
}
