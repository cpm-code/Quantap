#include "PlayPathDoor.h"
#include "SourceToSink.h"
#include "AudioDeadlinePolicy.h"
#include "DACDeadline.h"
#include "DSPMultiplierSession.h"
#include "DSPTapClockAdoptSession.h"
#include "HostPipeCommitCallbacks.h"
#include "HTTPWireDoor.h"
#include "PipeReadyHandoffSession.h"
#include "LocalDACProgram.h"
#include "MixClockControl.h"
#include "PackedPipeRebuildSession.h"
#include "PCMFanoutRT.h"
#include "PCMRingDoor.h"
#include "LocalDACProgramInternal.hpp"
#include "GridSessionDoor.h"
#include "PipeModeDoor.h"
#include "PolicyTables.h"
#include "ReadyOutputSession.h"
#include "SessionExecutionPlayPath.h"
#include "ReclockState.h"
#include "TapPath.h"
#include "TrackRateNotify.h"

struct QuantapDSPRun;
extern "C" void quantap_dsp_run_request_reset(QuantapDSPRun* run);

namespace {

QuantapReclockBox* publishedReclockBox() {
    QuantapSessionExecutionPlayBindings bindings{};
    if (quantap_play_path_copy(&bindings) == 0 || bindings.reclockBox == nullptr) {
        return nullptr;
    }
    return static_cast<QuantapReclockBox*>(bindings.reclockBox);
}

} // namespace

extern "C" {

void quantap_mix_follow_facts_overlay_play_path(QuantapMixFollowFacts* facts) {
    if (facts == nullptr) {
        return;
    }
    QuantapSessionExecutionPlayBindings bindings{};
    if (quantap_play_path_copy(&bindings) == 0) {
        return;
    }
    if (bindings.control != nullptr) {
        const double loopback = quantap_control_mix_clock_loopback_hz(
            static_cast<QuantapControl*>(bindings.control));
        if (loopback >= quantap_pcm_min_rate()) {
            facts->loopbackRate = loopback;
        }
    }
    QuantapReclockBox* gate = publishedReclockBox();
    if (gate != nullptr) {
        QuantapReclockState state{};
        if (quantap_reclock_box_export(gate, &state) != 0) {
            facts->gatePhase = state.phase;
            facts->gateGeneration = state.generation;
            facts->publishedReclockPhase = state.phase;
            facts->gateTarget = state.targetRate;
        }
    }
}

void quantap_mix_follow_facts_overlay_dac_transport(QuantapMixFollowFacts* facts) {
    if (facts == nullptr) {
        return;
    }
    QuantapSessionExecutionPlayBindings bindings{};
    if (quantap_play_path_copy(&bindings) == 0 || bindings.deadline == nullptr) {
        return;
    }
    int32_t egress = 0;
    int32_t silent = 0;
    quantap_dac_deadline_gain_snapshot(
        bindings.deadline, nullptr, nullptr, &egress, &silent, nullptr);
    facts->digitallySilent = silent;
    if (egress != 0 && bindings.egressAccepting != 0) {
        facts->dacLive = 1;
    }
}
int32_t quantap_mix_follow_play_path_ready_output_flow(void* ctx) {
    if (quantap_host_session_bound(ctx) == 0) {
        return 0;
    }
    quantap_ready_output_flow(ctx);
    return 1;
}

int32_t quantap_mix_follow_should_hold_after_abort(int32_t grid_phase, int32_t gate_phase) {
    if (quantap_grid_session_holds_egress_until_proven(grid_phase) != 0) {
        return 1;
    }
    if (gate_phase != quantapReclockReady) {
        return 1;
    }
    return 0;
}

void quantap_mix_follow_play_path_hold_after_abort_for_phase(
    int32_t grid_phase,
    int32_t gate_phase) {
    if (quantap_mix_follow_should_hold_after_abort(grid_phase, gate_phase) != 0) {
        quantap_mix_follow_play_path_hold_downstream();
    }
}

void quantap_mix_follow_play_path_hold_after_abort(int32_t gridHoldsEgress, int32_t gateNotReady) {
    if (gridHoldsEgress != 0 || gateNotReady != 0) {
        quantap_mix_follow_play_path_hold_downstream();
    }
}

} // extern "C"

namespace {

void wipePathRings(const QuantapSessionExecutionPlayBindings* path) {
    if (path == nullptr) {
        return;
    }
    QuantapPlayPathWipe wipe{};
    wipe.fanout = path->fanout;
    wipe.packRing = path->packRing;
    wipe.httpRing = path->httpRing;
    wipe.rendererRing = static_cast<QuantapPCMRing*>(path->rendererRing);
    wipe.deadline = path->deadline;
    quantap_source_to_sink_wipe_play_path(&wipe, "mix-follow wipe");
}

void muteViaPlayPath(const QuantapSessionExecutionPlayBindings* path) {
    if (path == nullptr) {
        return;
    }
    // Close egress first so the DAC never reads the emptied rings while still accepting.
    quantap_dac_deadline_set_egress_accepting(path->deadline, 0);
    wipePathRings(path);
}

int formatBytesPerFrame(const QuantapMixFollowFormat* pipe) {
    const int channels = pipe->channels > 0 ? pipe->channels : 2;
    const int width = pipe->bits > 8 ? pipe->bits / 8 : (pipe->bits > 0 ? 1 : 2);
    return channels * width;
}

void* mixFollowHostCtx(void* ctx) {
    if (quantap_host_session_bound(ctx) != 0) {
        return ctx;
    }
    void* host = quantap_play_path_host_ctx();
    if (host != nullptr) {
        return host;
    }
    return nullptr;
}

} // namespace

extern "C" {

uint64_t quantap_mix_follow_play_path_reclock_bump(void) {
    QuantapReclockBox* box = publishedReclockBox();
    if (box == nullptr) {
        return 0;
    }
    return quantap_reclock_box_bump(box);
}

int32_t quantap_mix_follow_play_path_reclock_begin(double targetRate, uint64_t expected) {
    QuantapReclockBox* box = publishedReclockBox();
    if (box == nullptr) {
        return 0;
    }
    return quantap_reclock_box_begin(box, targetRate, expected);
}

int32_t quantap_mix_follow_play_path_reclock_matches(double rate) {
    QuantapReclockBox* box = publishedReclockBox();
    if (box == nullptr) {
        return 0;
    }
    return quantap_reclock_box_matches(box, rate, quantap_pcm_min_rate());
}

int32_t quantap_mix_follow_play_path_reclock_chrome_matches(int32_t phase) {
    QuantapReclockBox* box = publishedReclockBox();
    if (box == nullptr) {
        return 0;
    }
    QuantapReclockState state{};
    if (quantap_reclock_box_export(box, &state) == 0) {
        return 0;
    }
    return state.phase == phase ? 1 : 0;
}

int32_t quantap_mix_follow_play_path_note_http(const QuantapMixFollowFormat* pipe) {
    if (pipe == nullptr || !(pipe->sampleRate >= quantap_pcm_min_rate())) {
        return 0;
    }
    const int channels = pipe->channels > 0 ? pipe->channels : 2;
    const int width = pipe->bits > 8 ? pipe->bits / 8 : (pipe->bits > 0 ? 1 : 2);
    quantap_http_packed_pipe_note(pipe->sampleRate, pipe->bits, channels, channels * width);
    return 1;
}

int32_t quantap_mix_follow_play_path_note_http_host(void* ctx, const QuantapMixFollowFormat* pipe) {
    if (pipe == nullptr || !(pipe->sampleRate >= quantap_pcm_min_rate())) {
        return 0;
    }
    const int channels = pipe->channels > 0 ? pipe->channels : 2;
    int contentBits = pipe->bits > 0 ? pipe->bits : 16;
    int bytesPerFrame = formatBytesPerFrame(pipe);
    if (quantap_host_session_bound(ctx) != 0) {
        QuantapDownstreamPipeFacts facts{};
        quantap_host_sample(ctx, quantapHostSampleDownstreamPipe, &facts);
        if (facts.contentBits > 0) {
            contentBits = facts.contentBits;
        }
        if (facts.bytesPerFrame > 0) {
            bytesPerFrame = facts.bytesPerFrame;
        }
    }
    quantap_http_packed_pipe_note(pipe->sampleRate, contentBits, channels, bytesPerFrame);
    return 1;
}

int32_t quantap_mix_follow_play_path_needs_http_adopt(const QuantapMixFollowFormat* pipe) {
    if (pipe == nullptr) {
        return 0;
    }
    return pipe->bits >= 32 ? 1 : 0;
}

int32_t quantap_mix_follow_play_path_needs_swift_http_adopt(const QuantapMixFollowFormat* pipe) {
    return quantap_mix_follow_play_path_needs_http_adopt(pipe);
}

int32_t quantap_mix_follow_play_path_http_wire_peel(const QuantapMixFollowFormat* pipe) {
    return quantap_mix_follow_play_path_http_wire_peel_host(nullptr, pipe);
}

int32_t quantap_mix_follow_play_path_http_wire_peel_host(void* ctx, const QuantapMixFollowFormat* pipe) {
    if (pipe == nullptr) {
        return 0;
    }
    if (quantap_mix_follow_play_path_needs_http_adopt(pipe) != 0) {
        if (quantap_host_session_bound(ctx) != 0) {
            QuantapDownstreamPipeFacts facts{};
            quantap_host_sample(ctx, quantapHostSampleDownstreamPipe, &facts);
            if (facts.contentBits > 0 &&
                (facts.contentBits == pipe->bits || facts.contentBits < pipe->bits)) {
                return quantap_mix_follow_play_path_note_http_host(ctx, pipe);
            }
        }
        return 0;
    }
    if (quantap_host_session_bound(ctx) != 0) {
        return quantap_mix_follow_play_path_note_http_host(ctx, pipe);
    }
    return quantap_mix_follow_play_path_note_http(pipe);
}

int32_t quantap_mix_follow_play_path_http_peel_host(void* ctx, const QuantapMixFollowFormat* pipe) {
    if (quantap_mix_follow_play_path_http_wire_peel_host(ctx, pipe) != 0) {
        return 0;
    }
    return quantap_mix_follow_play_path_needs_swift_http_adopt(pipe);
}

int32_t quantap_mix_follow_may_mute_fade_wipe_via_host(void* ctx) {
    return quantap_host_session_bound(ctx);
}

int32_t quantap_mix_follow_play_path_source_to_sink_silence_fallback(void) {
    if (quantap_source_to_sink_may_silence() == 0) {
        return 0;
    }
    quantap_source_to_sink_silence();
    return 1;
}

int32_t quantap_mix_follow_play_path_source_to_sink_listen_after_set_mix(int32_t set_mix_ok) {
    if (set_mix_ok == 0 || quantap_source_to_sink_may_set_mix() == 0) {
        return 0;
    }
    quantap_source_to_sink_listen();
    return 1;
}

int32_t quantap_mix_follow_play_path_mute_fade_wipe(void* ctx) {
    if (quantap_mix_follow_may_mute_fade_wipe_via_host(ctx) != 0) {
        quantap_pipe_mute_switch_flow(ctx);
        return 1;
    }
    QuantapSessionExecutionPlayBindings bindings{};
    if (quantap_play_path_copy(&bindings) == 0) {
        return 0;
    }
    muteViaPlayPath(&bindings);
    return 1;
}

int32_t quantap_mix_follow_play_path_rebuild_packed_pipe(void* ctx, const char* reason) {
    void* flowCtx = mixFollowHostCtx(ctx);
    if (flowCtx == nullptr) {
        return 0;
    }
    quantap_packed_pipe_rebuild_flow(
        flowCtx, reason != nullptr ? reason : "", 0, 0);
    return 1;
}

int32_t quantap_mix_follow_play_path_dsp_multiplier(
    void* ctx,
    const QuantapMixFollowFormat* native,
    int32_t reconfigure) {
    void* flowCtx = mixFollowHostCtx(ctx);
    if (flowCtx == nullptr || native == nullptr) {
        return 0;
    }
    if (!(native->sampleRate >= quantap_pcm_min_rate())) {
        return 0;
    }
    const int channels = native->channels > 0 ? native->channels : 2;
    const int bits = native->bits > 0 ? native->bits : 16;
    quantap_dsp_multiplier_apply(
        flowCtx, native->sampleRate, bits, channels, reconfigure != 0 ? 1 : 0);
    return 1;
}

int32_t quantap_mix_follow_play_path_dsp_tap_adopt(void* ctx) {
    void* flowCtx = mixFollowHostCtx(ctx);
    if (flowCtx == nullptr) {
        return 0;
    }
    quantap_dsp_tap_clock_adopt_at(flowCtx, 0.0, 0);
    return 1;
}

int32_t quantap_mix_follow_play_path_run_rebuild_downstream(void* ctx) {
    if (quantap_host_session_bound(ctx) == 0) {
        return 0;
    }
    quantap_run_rebuild_downstream(ctx);
    // The host still mirrors chrome via `quantap_downstream_host` after the ring pass.
    return 0;
}

int32_t quantap_mix_follow_play_path_run_rebuild_downstream_pipe(
    void* ctx,
    const QuantapMixFollowFormat* pipe) {
    if (pipe == nullptr || quantap_host_session_bound(ctx) == 0) {
        return 0;
    }
    if (!(pipe->sampleRate >= quantap_pcm_min_rate())) {
        return 0;
    }
    QuantapDownstreamPipeFacts facts{};
    quantap_host_sample(ctx, quantapHostSampleDownstreamPipe, &facts);
    const int channels = pipe->channels > 0 ? pipe->channels : 2;
    const int width = pipe->bits > 8 ? pipe->bits / 8 : (pipe->bits > 0 ? 1 : 2);
    facts.targetRate = pipe->sampleRate;
    facts.targetBits = pipe->bits;
    facts.targetChannels = channels;
    facts.isFloat = pipe->isFloat;
    facts.bytesPerFrame = channels * width;
    if (facts.contentBits <= 0) {
        facts.contentBits = pipe->bits;
    }
    quantap_run_rebuild_downstream_with_facts(ctx, &facts, 1);
    int32_t audioDone = 0;
    quantap_downstream_host(nullptr, nullptr, nullptr, &audioDone, nullptr, nullptr, nullptr);
    return audioDone != 0 ? 1 : 0;
}

int32_t quantap_mix_follow_play_path_set_egress_accepting(int32_t accepting) {
    QuantapSessionExecutionPlayBindings bindings{};
    if (quantap_play_path_copy(&bindings) == 0 || bindings.deadline == nullptr) {
        return 0;
    }
    quantap_dac_deadline_set_egress_accepting(bindings.deadline, accepting);
    return 1;
}

void quantap_mix_follow_play_path_hold_downstream(void) {
    (void)quantap_play_path_hold_downstream();
}

} // extern "C"
