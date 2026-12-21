#include "HTTPIdleRearm.h"
#include "HTTPServeDoorInternal.hpp"
#include "HTTPStreamPump.h"
#include "GridSessionDoor.h"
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
#include "OutputPolicyDoor.h"
#include "PCMRingDoor.h"
#include "PolicyTables.h"
#include "QuiescedGlobal.hpp"
#include "QuantapNow.h"
#include "RendererCapabilitiesDoor.h"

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
    if (quantap_grid_session_holds_egress_until_proven(phase) != 0) {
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

quantap::support::UnfairLock gMu;
int gMode = quantapOutputModeLocalDAC;
int gLANMonitor = 1;
int gRemote = 0;
int gOutputHave = 0;
double gMusicRate = 0;
int gMusicBits = 0;
int gMusicChannels = 0;
int gMusicFloat = 0;
int gMusicHave = 0;
int gBind = 0;
quantap::support::UnfairLock gPackLock;
void* gRing = nullptr;
void* gMeter = nullptr;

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
    quantap::support::UnfairLockGuard lock(gMu);
    gMode = outputMode;
    gLANMonitor = lanMonitorEnabled != 0 ? 1 : 0;
    gRemote = remoteSelected != 0 ? 1 : 0;
    gOutputHave = 1;
}

void quantap_http_idle_rearm_note_music(double sampleRate, int bits, int channels, int isFloat) {
    quantap::support::UnfairLockGuard lock(gMu);
    gMusicRate = sampleRate;
    gMusicBits = bits;
    gMusicChannels = channels;
    gMusicFloat = isFloat != 0 ? 1 : 0;
    gMusicHave = 1;
}

void quantap_http_idle_rearm_note_bind(int inProgress) {
    quantap::support::UnfairLockGuard lock(gMu);
    gBind = inProgress != 0 ? 1 : 0;
}

void quantap_http_idle_rearm_bind_pack(void* ring, void* meter) {
    quantap::support::UnfairLockGuard lock(gPackLock);
    gRing = ring;
    gMeter = meter;
}

void quantap_http_idle_rearm_unbind_pack(void* ring) {
    quantap::support::UnfairLockGuard lock(gPackLock);
    if (gRing == ring) {
        gRing = nullptr;
        gMeter = nullptr;
    }
}

double quantap_http_idle_rearm_pcm_cushion_seconds(void) {
    return 0.08;
}

int quantap_http_idle_rearm_http_out_now(void) {
    quantap::support::UnfairLockGuard lock(gMu);
    if (gOutputHave == 0) {
        return 0;
    }
    return httpOutFrom(gMode, gLANMonitor, gRemote);
}

int quantap_http_idle_rearm_local_dac_now(void) {
    quantap::support::UnfairLockGuard lock(gMu);
    if (gOutputHave == 0) {
        return 0;
    }
    return gMode == quantapOutputModeLocalDAC ? 1 : 0;
}

int quantap_http_idle_rearm_uses_local_dac_now(void) {
    quantap::support::UnfairLockGuard lock(gMu);
    if (gOutputHave == 0) {
        return 1;
    }
    return quantap_output_policy_router(gMode, gLANMonitor, gRemote).localMode ==
                   quantapLocalMonitorLocalDAC
               ? 1
               : 0;
}

int quantap_http_idle_rearm_remote_renderer_now(void) {
    quantap::support::UnfairLockGuard lock(gMu);
    if (gOutputHave == 0) {
        return 0;
    }
    return gMode == quantapOutputModeRemoteRenderer && gRemote != 0 ? 1 : 0;
}

int quantap_http_idle_rearm_remote_without_local_monitor_now(void) {
    quantap::support::UnfairLockGuard lock(gMu);
    if (gOutputHave == 0) {
        return 0;
    }
    return gMode == quantapOutputModeRemoteRenderer && gRemote != 0 && gLANMonitor == 0 ? 1 : 0;
}

int quantap_http_idle_rearm_sink_idle_now(void) {
    int remote = 0;
    double rate = 0;
    int bits = 0;
    int channels = 0;
    int isFloat = 0;
    int haveMusic = 0;
    {
        quantap::support::UnfairLockGuard lock(gMu);
        if (gOutputHave == 0) {
            return 0;
        }
        remote = httpOutFrom(gMode, gLANMonitor, gRemote) != 0 && quantap_output_policy_router(gMode, gLANMonitor, gRemote).remoteSelected != 0 ? 1 : 0;
        haveMusic = gMusicHave;
        rate = gMusicRate;
        bits = gMusicBits;
        channels = gMusicChannels;
        isFloat = gMusicFloat;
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
    quantap::support::UnfairLockGuard lock(gMu);
    return gBind;
}

int quantap_http_idle_rearm_route_open(void) {
    return quantap_http_idle_rearm_http_out_now() != 0 && quantap_http_idle_rearm_sink_idle_now() == 0 &&
                   quantap_http_idle_rearm_bind_now() == 0
               ? 1
               : 0;
}

int quantap_http_idle_rearm_pcm_waiting_now(void) {
    quantap::support::UnfairLockGuard lock(gPackLock);
    auto* ring = static_cast<QuantapPCMRing*>(gRing);
    auto* meter = static_cast<QuantapPCMRingMeter*>(gMeter);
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
                           static_cast<double>(bpf * fps);
    return seconds > quantap_http_idle_rearm_pcm_cushion_seconds() ? 1 : 0;
}

void quantap_http_idle_rearm_reset_facts(void) {
    {
        quantap::support::UnfairLockGuard lock(gMu);
        gMode = quantapOutputModeLocalDAC;
        gLANMonitor = 1;
        gRemote = 0;
        gOutputHave = 0;
        gMusicRate = 0;
        gMusicBits = 0;
        gMusicChannels = 0;
        gMusicFloat = 0;
        gMusicHave = 0;
        gBind = 0;
    }
    {
        quantap::support::UnfairLockGuard packLock(gPackLock);
        gRing = nullptr;
        gMeter = nullptr;
    }
}

} // extern "C"
