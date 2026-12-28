#include "HTTPIdleRearm.h"
#include "FilePlaybackBridge.h"
#include "HTTPServeBridgeInternal.hpp"
#include "HTTPStreamPump.h"
#include "GridSessionBridge.h"
#include "HostPipeCommitCallbacks.h"
#include "PolicyTablesSourceToSink.h"
#include "ReadyOutputSession.h"
#include "ReclockState.h"
#include "SessionExecutionPlayPath.h"
#include "SessionOrchestrationState.h"
#include <atomic>
#include <time.h>
#include "UnfairLock.hpp"
#include "AudioDeadlinePolicy.h"
#include "HuntPackFormat.h"
#include "OutputPolicyBridge.h"
#include "PCMRingBridge.h"
#include "PolicyTables.h"
#include "QuiescedGlobal.hpp"
#include "QuantapNow.h"
#include "RendererCapabilitiesBridge.h"

namespace {

quantap::support::QuiescedGlobal<QuantapPCMHTTPServer> gServer;
quantap::support::UnfairLock gDueLock;
double gDue = 0;

int reclockReady() {
    QuantapSessionExecutionPlayBindings path{};
    if (quantap_play_path_copy(&path) != 0 && path.reclockBox != nullptr) {
        QuantapReclockState state{};
        quantap_reclock_box_export(static_cast<QuantapReclockBox*>(path.reclockBox), &state);
        return state.phase == quantapReclockReady ? 1 : 0;
    }
    return quantap_session_orch_reclock_phase() == quantapReclockReady ? 1 : 0;
}

int huntStreaming(int32_t* phase) {
    int32_t streaming = 0;
    if (quantap_sourcesink_copy_hunt_lock(phase, nullptr, &streaming) != 0) {
        return streaming;
    }
    QuantapSessionExecutionPlayBindings path{};
    if (quantap_play_path_copy(&path) == 0) {
        return 0;
    }
    *phase = path.sessionHuntPhase;
    return path.isStreaming;
}

void fireOnMain(void* ctx) {
    quantap_pipeline_rearm_http(ctx, quantapReadyOutputHostRearmHTTP);
}

} // namespace

extern "C" {

int quantap_http_idle_rearm_advance(int eligible, double now, double* due, int* fire) {
    if (due == nullptr || fire == nullptr) {
        return 0;
    }
    *fire = 0;
    if (eligible == 0) {
        *due = 0;
        return 0;
    }
    if (*due == 0) {
        *due = now + 0.35;
        return 1;
    }
    if (now < *due) {
        return 1;
    }
    *fire = 1;
    *due = now + 2.5;
    return 1;
}

int quantap_http_idle_rearm_needs_now(void) {
    const int waiting = quantap_http_idle_rearm_pcm_waiting_now();
    int needs = 0;
    gServer.withBorrowed([&](QuantapPCMHTTPServer* server) {
        needs = quantap_pcmhttp_server_needs_rearm(server, quantap_now_sec(), waiting);
    });
    return needs;
}

void quantap_http_idle_rearm_copy_gate(int32_t* phase, int32_t* streaming) {
    int32_t localPhase = 0;
    const int32_t live = huntStreaming(&localPhase);
    if (phase != nullptr) {
        *phase = localPhase;
    }
    if (streaming != nullptr) {
        *streaming = live;
    }
}

void quantap_pcmhttp_server_register_live(void* server) {
    gServer.publish(static_cast<QuantapPCMHTTPServer*>(server));
}

void quantap_pcmhttp_server_unregister_live(void* server) {
    gServer.unpublishAndWait(static_cast<QuantapPCMHTTPServer*>(server));
}

static int routeAllows(int requireIdleGet) {
    if (quantap_http_idle_rearm_route_open() == 0) {
        return 0;
    }
    const int waiting = quantap_http_idle_rearm_pcm_waiting_now();
    const double now = quantap_now_sec();
    int needs = 0;
    int live = 0;
    gServer.withBorrowed([&](QuantapPCMHTTPServer* server) {
        needs = quantap_pcmhttp_server_needs_rearm(server, now, waiting);
        live = quantap_pcmhttp_server_has_live(server);
    });
    if (needs == 0) {
        return 0;
    }
    if (requireIdleGet != 0 && waiting == 0 && live != 0) {
        return 0;
    }
    return 1;
}

static int timerEligible() {
    int32_t phase = 0;
    if (huntStreaming(&phase) == 0) {
        return 0;
    }
    if (quantap_source_to_sink_upstream_source() == quantapUpstreamSourceMusicTap &&
        quantap_grid_session_holds_egress_until_proven(phase) != 0) {
        return 0;
    }
    if (reclockReady() == 0) {
        return 0;
    }
    return routeAllows(1);
}

void quantap_http_idle_rearm_service(void) {
    int fire = 0;
    const int eligible = timerEligible();
    const double now = quantap_now_sec();
    {
        quantap::support::UnfairLockGuard lock(gDueLock);
        quantap_http_idle_rearm_advance(eligible, now, &gDue, &fire);
    }
    if (fire == 0) {
        return;
    }
    void* ctx = quantap_host_pipe_bound_ctx();
    dispatch_async_f(dispatch_get_main_queue(), ctx, fireOnMain);
}

uint64_t quantap_http_idle_rearm_delay_ns(void) {
    double due = 0;
    {
        quantap::support::UnfairLockGuard lock(gDueLock);
        due = gDue;
    }
    if (due == 0) {
        return UINT64_MAX;
    }
    const double left = due - quantap_now_sec();
    if (left <= 0) {
        return 0;
    }
    return static_cast<uint64_t>(left * 1e9);
}

void quantap_http_idle_rearm_after_abort(void* ctx) {
    if (quantap_http_idle_rearm_http_out_now() == 0 || quantap_http_idle_rearm_sink_idle_now() != 0) {
        return;
    }
    const double now = quantap_now_sec();
    int needs = 0;
    int live = 0;
    const bool hasServer = gServer.withBorrowed([&](QuantapPCMHTTPServer* server) {
        needs = quantap_pcmhttp_server_needs_rearm(server, now, 1);
        live = quantap_pcmhttp_server_has_live(server);
    });
    if (!hasServer || (live != 0 && needs == 0)) {
        return;
    }
    if (ctx == nullptr) {
        ctx = quantap_host_pipe_bound_ctx();
    }
    quantap_pipeline_rearm_http(ctx, quantapReadyOutputHostRearmHTTP);
}

} // extern "C"

namespace {

struct RearmFactsState {
    quantap::support::UnfairLock mu;
    int mode = quantapOutputModeLocalDAC;
    int lanMonitor = 1;
    int remote = 0;
    int outputHave = 0;
    double musicRate = 0;
    int musicBits = 0;
    int musicChannels = 0;
    int musicFloat = 0;
    int musicHave = 0;
    int bind = 0;

    void resetLocked() {
        mode = quantapOutputModeLocalDAC;
        lanMonitor = 1;
        remote = 0;
        outputHave = 0;
        musicRate = 0;
        musicBits = 0;
        musicChannels = 0;
        musicFloat = 0;
        musicHave = 0;
        bind = 0;
    }
};

struct RearmPackState {
    quantap::support::UnfairLock mu;
    void* ring = nullptr;
    void* meter = nullptr;
};

RearmFactsState gRearmFacts;
RearmPackState gRearmPack;

int httpOutFrom(int mode, int lan, int remote) {
    const QuantapOutputRouterPlan plan = quantap_output_policy_router(mode, lan, remote);
    if (plan.remoteSelected != 0) {
        return 1;
    }
    return plan.localMode == quantapLocalMonitorLocalRenderer ? 1 : 0;
}

} // namespace

extern "C" {

void quantap_http_idle_rearm_note_output(int outputMode, int lanMonitorEnabled, int remoteSelected) {
    quantap::support::UnfairLockGuard lock(gRearmFacts.mu);
    gRearmFacts.mode = outputMode;
    gRearmFacts.lanMonitor = lanMonitorEnabled != 0 ? 1 : 0;
    gRearmFacts.remote = remoteSelected != 0 ? 1 : 0;
    gRearmFacts.outputHave = 1;
}

void quantap_http_idle_rearm_note_music(double sampleRate, int bits, int channels, int isFloat) {
    quantap::support::UnfairLockGuard lock(gRearmFacts.mu);
    gRearmFacts.musicRate = sampleRate;
    gRearmFacts.musicBits = bits;
    gRearmFacts.musicChannels = channels;
    gRearmFacts.musicFloat = isFloat != 0 ? 1 : 0;
    gRearmFacts.musicHave = 1;
}

void quantap_http_idle_rearm_note_bind(int inProgress) {
    quantap::support::UnfairLockGuard lock(gRearmFacts.mu);
    gRearmFacts.bind = inProgress != 0 ? 1 : 0;
}

void quantap_http_idle_rearm_bind_pack(void* ring, void* meter) {
    quantap::support::UnfairLockGuard lock(gRearmPack.mu);
    gRearmPack.ring = ring;
    gRearmPack.meter = meter;
}

void quantap_http_idle_rearm_unbind_pack(void* ring) {
    quantap::support::UnfairLockGuard lock(gRearmPack.mu);
    if (gRearmPack.ring == ring) {
        gRearmPack.ring = nullptr;
        gRearmPack.meter = nullptr;
    }
}

double quantap_http_idle_rearm_pcm_cushion_seconds(void) {
    return 0.08;
}

int quantap_http_idle_rearm_http_out_now(void) {
    quantap::support::UnfairLockGuard lock(gRearmFacts.mu);
    if (gRearmFacts.outputHave == 0) {
        return 0;
    }
    return httpOutFrom(gRearmFacts.mode, gRearmFacts.lanMonitor, gRearmFacts.remote);
}

int quantap_http_idle_rearm_local_dac_now(void) {
    quantap::support::UnfairLockGuard lock(gRearmFacts.mu);
    if (gRearmFacts.outputHave == 0) {
        return 0;
    }
    return gRearmFacts.mode == quantapOutputModeLocalDAC ? 1 : 0;
}

int quantap_http_idle_rearm_uses_local_dac_now(void) {
    quantap::support::UnfairLockGuard lock(gRearmFacts.mu);
    if (gRearmFacts.outputHave == 0) {
        return 1;
    }
    return quantap_output_policy_router(gRearmFacts.mode, gRearmFacts.lanMonitor, gRearmFacts.remote).localMode ==
                   quantapLocalMonitorLocalDAC
               ? 1
               : 0;
}

int quantap_http_idle_rearm_remote_renderer_now(void) {
    quantap::support::UnfairLockGuard lock(gRearmFacts.mu);
    if (gRearmFacts.outputHave == 0) {
        return 0;
    }
    return gRearmFacts.mode == quantapOutputModeRemoteRenderer && gRearmFacts.remote != 0 ? 1 : 0;
}

int quantap_http_idle_rearm_remote_without_local_monitor_now(void) {
    quantap::support::UnfairLockGuard lock(gRearmFacts.mu);
    if (gRearmFacts.outputHave == 0) {
        return 0;
    }
    return gRearmFacts.mode == quantapOutputModeRemoteRenderer && gRearmFacts.remote != 0 &&
                   gRearmFacts.lanMonitor == 0
               ? 1
               : 0;
}

int quantap_http_idle_rearm_sink_idle_now(void) {
    int remote = 0;
    double rate = 0;
    int bits = 0;
    int channels = 0;
    int isFloat = 0;
    int haveMusic = 0;
    {
        quantap::support::UnfairLockGuard lock(gRearmFacts.mu);
        if (gRearmFacts.outputHave == 0) {
            return 0;
        }
        remote = httpOutFrom(gRearmFacts.mode, gRearmFacts.lanMonitor, gRearmFacts.remote) != 0 &&
                         quantap_output_policy_router(gRearmFacts.mode, gRearmFacts.lanMonitor, gRearmFacts.remote)
                                 .remoteSelected != 0
                     ? 1
                     : 0;
        haveMusic = gRearmFacts.musicHave;
        rate = gRearmFacts.musicRate;
        bits = gRearmFacts.musicBits;
        channels = gRearmFacts.musicChannels;
        isFloat = gRearmFacts.musicFloat;
    }
    if (remote == 0 || haveMusic == 0 || !(rate >= quantap_pcm_min_rate())) {
        return 0;
    }
    QuantapHuntPackFormatFactsLive facts{};
    if (quantap_hunt_pack_format_facts_copy(&facts) == 0) {
        return 0;
    }
    QuantapHuntPackFormat music{};
    music.sampleRate = rate;
    music.bitDepth = bits;
    music.channels = channels;
    music.isFloat = isFloat;
    QuantapHuntPackFormat formatted{};
    quantap_hunt_pack_packed_pipe(&facts, &facts.endpoint, &music, &formatted);
    const QuantapHuntPackCaps& caps = facts.remote;
    const int accepts = quantap_renderer_accepts(
        formatted.sampleRate,
        formatted.bitDepth,
        formatted.channels,
        formatted.isFloat,
        caps.isUnknown,
        caps.pcmRateOpen,
        caps.noSharedModes,
        caps.rateCount > 0 ? caps.rates : nullptr,
        caps.rateCount,
        caps.depthCount > 0 ? caps.depths : nullptr,
        caps.depthCount,
        caps.modeCount > 0 ? caps.modeRates : nullptr,
        caps.modeCount > 0 ? caps.modeDepths : nullptr,
        caps.modeCount);
    return quantap_remote_http_idle_cause(1, caps.isUnknown, accepts) != quantapRemoteHTTPIdleNone ? 1 : 0;
}

int quantap_http_idle_rearm_bind_now(void) {
    quantap::support::UnfairLockGuard lock(gRearmFacts.mu);
    return gRearmFacts.bind;
}

int quantap_http_idle_rearm_route_open(void) {
    return quantap_http_idle_rearm_http_out_now() != 0 && quantap_http_idle_rearm_sink_idle_now() == 0 &&
                   quantap_http_idle_rearm_bind_now() == 0
               ? 1
               : 0;
}

int quantap_http_idle_rearm_pcm_waiting_now(void) {
    quantap::support::UnfairLockGuard lock(gRearmPack.mu);
    auto* ring = static_cast<QuantapPCMRing*>(gRearmPack.ring);
    auto* meter = static_cast<QuantapPCMRingMeter*>(gRearmPack.meter);
    if (meter != nullptr) {
        float l = 0;
        float r = 0;
        quantap_pcm_ring_meter_peek_ingest_slices(meter, &l, &r);
        if (quantap_pcm_ring_ingest_has_signal(l, r) != 0) {
            return 1;
        }
    }
    if (ring == nullptr) {
        return 0;
    }
    const QuantapPCMRingFormat fmt = quantap_pcm_ring_load_format(ring);
    const int bpf = quantap_stream_bytes_per_frame(fmt.channels, fmt.bitDepth);
    const int fps = quantap_stream_frames_per_second(fmt.sampleRate);
    if (bpf < 1 || fps < 1) {
        return 0;
    }
    const double seconds = static_cast<double>(quantap_pcm_ring_storage_available(ring)) /
                           (static_cast<double>(bpf) * static_cast<double>(fps));
    return seconds > quantap_http_idle_rearm_pcm_cushion_seconds() ? 1 : 0;
}

void quantap_http_idle_rearm_reset_facts(void) {
    {
        quantap::support::UnfairLockGuard lock(gRearmFacts.mu);
        gRearmFacts.resetLocked();
    }
    {
        quantap::support::UnfairLockGuard packLock(gRearmPack.mu);
        gRearmPack.ring = nullptr;
        gRearmPack.meter = nullptr;
    }
}

} // extern "C"
