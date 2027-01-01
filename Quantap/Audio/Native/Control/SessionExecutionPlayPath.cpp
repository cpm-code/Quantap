#include "SessionExecutionPlayPath.h"
#include "Control.h"
#include "ReadyOutputSession.h"
#include "MixClockControl.h"
#include "SessionExecutionControlState.h"

#include "LockFreePCMRingBuffer.h"
#include "PCMFanoutRT.h"
#include "DACDeadline.h"
#include "GridHuntApplyOrchestrator.h"
#include "GridHuntListen.h"
#include "GridSessionBridge.h"
#include "SessionOrchestrationState.h"
#include "HardLeaveBridge.h"
#include "KeepLeaveBridge.h"
#include "MusicPostLockBridge.h"
#include "QuantapRTLog.h"
#include "ReclockState.h"
#include "TrackRateNotify.h"
#include "TapPath.h"
#include "TapDepthBridge.h"
#include "HostPostLockCallbacks.h"
#include "HostHuntPackCallbacks.h"
#include "HostPipeCommitCallbacks.h"
#include "HuntPackEngineLive.h"
#include "SourceToSink.h"
#include "FilePlaybackBridge.h"
#include "PolicyTablesSourceToSink.h"
#include "PipeModeBridge.h"
#include "TapSlidingGrid.h"

#include "UnfairLock.hpp"

#include <atomic>
#include <mutex>
#include <type_traits>
#include <utility>
#include <vector>
#include "FixedText.hpp"

namespace {

void wipePlayPathUnderBarrier(const QuantapSessionExecutionPlayBindings* bindings) {
    QuantapPlayPathWipe wipe{};
    wipe.silenceSlot = 1;
    if (bindings != nullptr) {
        wipe.fanout = bindings->fanout;
        wipe.packRing = bindings->packRing;
        wipe.httpRing = bindings->httpRing;
        wipe.rendererRing = static_cast<QuantapPCMRing*>(bindings->rendererRing);
        wipe.deadline = bindings->deadline;
    }
    quantap_source_to_sink_wipe_play_path(&wipe, "play-path wipe");
}

void deadlineHoldSilent(const QuantapSessionExecutionPlayBindings* bindings) {
    if (bindings == nullptr || bindings->deadline == nullptr) {
        return;
    }
    quantap_dac_deadline_io_phase_apply_mute_stop(bindings->deadline);
    quantap_dac_deadline_snap_gain(bindings->deadline, 0.f);
    quantap_dac_deadline_set_egress_accepting(bindings->deadline, 0);
    quantap_dac_deadline_reset_preroll(bindings->deadline);
}

void holdDownstreamPlayPath(const QuantapSessionExecutionPlayBindings* bindings) {
    if (bindings == nullptr) {
        return;
    }
    if (bindings->deadline != nullptr) {
        quantap_dac_deadline_set_egress_accepting(bindings->deadline, 0);
    }
    quantapSessionExecutionDisablePlayPathIngest(bindings);
    wipePlayPathUnderBarrier(bindings);
    if (bindings->fanout != nullptr) {
        quantap_fanout_stop(bindings->fanout);
    }
}

void fillHuntStepGateState(
    const QuantapSessionExecutionPlayBindings* bindings,
    QuantapSessionExecutionHuntStepGateState* outState) {
    outState->holdCauseCode = quantapMusicPostLockHoldMixHuntWait;
    outState->reclockPhaseCode = quantapReclockReclocking;
    outState->syncLocalDACSilent = 1;
    if (bindings != nullptr &&
        quantap_grid_session_owns_lock_rate(bindings->sessionHuntPhase) != 0) {
        outState->leaveLockRate = 1;
        outState->gridHuntPhaseCode = quantapTrackRatePhaseHunting;
    }
    if (bindings != nullptr &&
        quantap_sourcesink_execution_is_playing(bindings->isStreaming) != 0) {
        outState->syncLiveSessionPhase = 1;
    } else if (bindings != nullptr && bindings->captureRunning != 0) {
        outState->sessionPreparing = 1;
    }
}

quantap::support::UnfairLock gPlayPathMu;
// Serializes HTTP feed arm/disarm with the stack update that decided it.
// Kept separate from gPlayPathMu so arm/disarm can wait without blocking play-path copies.
std::mutex gPlayPathApplyMu;
std::vector<QuantapSessionExecutionPlayBindings> gPlayPathStack;
std::atomic<int32_t> gPlayPathHoldCount{0};

void* playPathOwnerKey(const QuantapSessionExecutionPlayBindings& b) {
    return b.hostSession != nullptr ? b.hostSession : b.engineCtx;
}

template <typename Fn>
auto withPublishedPlayPath(Fn&& fn, typename std::invoke_result<Fn, const QuantapSessionExecutionPlayBindings&>::type fallback) {
    quantap::support::UnfairLockGuard lock(gPlayPathMu);
    if (gPlayPathStack.empty()) {
        return fallback;
    }
    return fn(gPlayPathStack.back());
}

int playPathUsable(const QuantapSessionExecutionPlayBindings* bindings) {
    if (bindings == nullptr) return 0;
    return (bindings->deadline != nullptr || bindings->fanout != nullptr || bindings->control != nullptr ||
            bindings->engineCtx != nullptr || bindings->reclockBox != nullptr || bindings->hostSession != nullptr)
               ? 1
               : 0;
}

void publishPlayPath(const QuantapSessionExecutionPlayBindings* bindings) {
    std::lock_guard<std::mutex> applyLock(gPlayPathApplyMu);
    bool arm = false;
    QuantapSessionExecutionPlayBindings top{};
    {
        quantap::support::UnfairLockGuard lock(gPlayPathMu);
        if (playPathUsable(bindings) == 0) {
            gPlayPathStack.clear();
        } else {
            void* owner = playPathOwnerKey(*bindings);
            for (auto it = gPlayPathStack.begin(); it != gPlayPathStack.end(); ++it) {
                if (playPathOwnerKey(*it) == owner) {
                    gPlayPathStack.erase(it);
                    break;
                }
            }
            gPlayPathStack.push_back(*bindings);
            top = gPlayPathStack.back();
            arm = true;
        }
    }
    if (arm) {
        quantap_source_to_sink_arm_http_feed_from_path(&top);
    } else {
        quantap_source_to_sink_disarm_http_feed();
        quantap_hunt_pack_engine_live_clear_pointers();
    }
}

void clearPlayPath() {
    std::lock_guard<std::mutex> applyLock(gPlayPathApplyMu);
    {
        quantap::support::UnfairLockGuard lock(gPlayPathMu);
        gPlayPathStack.clear();
    }
    quantap_source_to_sink_disarm_http_feed();
    quantap_hunt_pack_engine_live_clear_pointers();
}

void clearPlayPathOwner(void* owner) {
    if (owner == nullptr) {
        return;
    }
    std::lock_guard<std::mutex> applyLock(gPlayPathApplyMu);
    bool removed = false;
    bool hasTop = false;
    QuantapSessionExecutionPlayBindings top{};
    {
        quantap::support::UnfairLockGuard lock(gPlayPathMu);
        for (auto it = gPlayPathStack.begin(); it != gPlayPathStack.end();) {
            if (playPathOwnerKey(*it) == owner) {
                it = gPlayPathStack.erase(it);
                removed = true;
            } else {
                ++it;
            }
        }
        if (removed && !gPlayPathStack.empty()) {
            top = gPlayPathStack.back();
            hasTop = true;
        }
    }
    if (!removed) {
        return;
    }
    if (hasTop) {
        quantap_source_to_sink_arm_http_feed_from_path(&top);
    } else {
        quantap_source_to_sink_disarm_http_feed();
        quantap_hunt_pack_engine_live_clear_pointers();
    }
}

int holdPublishedPlayPath() {
    QuantapSessionExecutionPlayBindings copy{};
    {
        quantap::support::UnfairLockGuard lock(gPlayPathMu);
        if (gPlayPathStack.empty()) return 0;
        copy = gPlayPathStack.back();
    }
    holdDownstreamPlayPath(&copy);
    gPlayPathHoldCount.fetch_add(1, std::memory_order_relaxed);
    return 1;
}

void publishEngineHuntSensors() {
    struct Target {
        void* ctx = nullptr;
        void (*fn)(void*) = nullptr;
    };
    const Target target = withPublishedPlayPath(
        [](const QuantapSessionExecutionPlayBindings& p) {
            return Target{p.engineCtx, p.publishHuntSensors};
        },
        Target{});
    if (target.ctx == nullptr || target.fn == nullptr) return;
    target.fn(target.ctx);
}

} // namespace

namespace quantap::control {

void armPublishedPlayPathHTTPFeed() {
    std::lock_guard<std::mutex> applyLock(gPlayPathApplyMu);
    QuantapSessionExecutionPlayBindings top{};
    {
        quantap::support::UnfairLockGuard lock(gPlayPathMu);
        if (gPlayPathStack.empty()) {
            return;
        }
        top = gPlayPathStack.back();
    }
    quantap_source_to_sink_arm_http_feed_from_path(&top);
}

} // namespace quantap::control

extern "C" {

void quantap_session_execution_wipe_hunt_egress_rings(
    const QuantapSessionExecutionPlayBindings* bindings) {
    wipePlayPathUnderBarrier(bindings);
}

void quantap_session_execution_hold_downstream_play_path(
    const QuantapSessionExecutionPlayBindings* bindings) {
    holdDownstreamPlayPath(bindings);
}

void quantap_play_path_publish(const QuantapSessionExecutionPlayBindings* bindings) {
    publishPlayPath(bindings);
}

void quantap_play_path_publish_ready_facts(
    const QuantapSessionExecutionPlayBindings* bindings,
    const QuantapReadyOutputFacts* facts) {
    quantap_ready_output_facts_publish(facts);
    publishPlayPath(bindings);
}

void quantap_play_path_clear(void) {
    clearPlayPath();
}

void quantap_play_path_clear_owner(void* owner) {
    clearPlayPathOwner(owner);
}

int quantap_play_path_is_published(void) {
    quantap::support::UnfairLockGuard lock(gPlayPathMu);
    return !gPlayPathStack.empty() ? 1 : 0;
}

int quantap_play_path_hold_downstream(void) {
    return holdPublishedPlayPath();
}

int quantap_play_path_hold_count(void) {
    return gPlayPathHoldCount.load(std::memory_order_relaxed);
}

void quantap_play_path_hold_count_reset(void) {
    gPlayPathHoldCount.store(0, std::memory_order_relaxed);
}

void quantap_play_path_publish_hunt_sensors(void) {
    publishEngineHuntSensors();
}

void quantap_play_path_nudge_main(void) {
    quantap::support::UnfairLockGuard lock(gPlayPathMu);
    if (gPlayPathStack.empty() || gPlayPathStack.back().control == nullptr) {
        return;
    }
    quantap_control_nudge_main(static_cast<QuantapControl*>(gPlayPathStack.back().control));
}

int quantap_play_path_copy(QuantapSessionExecutionPlayBindings* out) {
    quantap::support::UnfairLockGuard lock(gPlayPathMu);
    if (out == nullptr || gPlayPathStack.empty()) {
        return 0;
    }
    *out = gPlayPathStack.back();
    return 1;
}

void quantap_session_execution_apply_hunt_step_gate(
    const QuantapSessionExecutionPlayBindings* bindings,
    const char* reason,
    QuantapSessionExecutionHuntStepGateState* outState) {
    QuantapSessionExecutionHuntStepGateState localState{};
    QuantapSessionExecutionHuntStepGateState* state = outState != nullptr ? outState : &localState;
    *state = QuantapSessionExecutionHuntStepGateState{};
    deadlineHoldSilent(bindings);
    holdDownstreamPlayPath(bindings);
    fillHuntStepGateState(bindings, state);
    quantap_session_execution_commit_hunt_step_gate_session(state);
    if (reason != nullptr && reason[0] != '\0') {
        char buf[192];
        (void)formatInto(buf, "hunt Step egress gate — {}", reason);
        pushMixClockNote(buf);
    }
}

const char* quantap_session_execution_hunt_step_gate_reason(int32_t gateExec) {
    switch (gateExec) {
    case quantapGridHuntApplyExecRehunt:
        return "grid hunt drop→rehunt";
    case quantapGridHuntApplyExecPark:
        return "grid hunt park";
    case quantapGridHuntApplyExecStep:
    default:
        return "grid hunt step";
    }
}

int quantap_pipe_mode_source_confirmed_now(void) {
    if (quantap_source_to_sink_upstream_source() != quantapUpstreamSourceMusicTap) {
        double locked = 0;
        if (quantap_sourcesink_copy_hunt_lock(nullptr, &locked, nullptr) != 0) {
            return locked >= quantap_pcm_min_rate() ? 1 : 0;
        }
        return 1;
    }
    int32_t phase = 0;
    double locked = 0;
    if (quantap_sourcesink_copy_hunt_lock(&phase, &locked, nullptr) != 0) {
        return quantap_pipe_mode_source_rate_confirmed(
            quantap_grid_session_owns_lock_rate(phase), locked);
    }
    if (quantap_pipe_source_snapshot_is_bound() != 0) {
        return quantap_pipe_mode_source_rate_confirmed(
            quantap_grid_session_owns_lock_rate(quantap_pipe_source_bound_phase()),
            quantap_pipe_source_bound_locked_hz());
    }
    return 0;
}

int quantap_grid_session_may_program_pipe_ready_usb_now(void) {
    if (quantap_source_to_sink_upstream_source() != quantapUpstreamSourceMusicTap) {
        return 1;
    }
    int32_t phase = 0;
    int32_t streaming = 0;
    if (quantap_sourcesink_copy_hunt_lock(&phase, nullptr, &streaming) != 0) {
        return quantap_grid_session_may_program_pipe_ready_usb(phase, streaming);
    }
    int havePhase = 0;
    if (quantap_pipe_source_snapshot_is_bound() != 0) {
        phase = quantap_pipe_source_bound_phase();
        havePhase = 1;
    }
    QuantapSessionExecutionPlayBindings path{};
    if (quantap_play_path_copy(&path) == 0) {
        return 0;
    }
    if (havePhase == 0) {
        phase = path.sessionHuntPhase;
    }
    return quantap_grid_session_may_program_pipe_ready_usb(phase, path.isStreaming);
}

int32_t quantap_mix_follow_play_path_mute_fade_wipe(void* ctx) {
    if (quantap_host_session_bound(ctx) != 0) {
        quantap_pipe_mute_switch_flow(ctx);
        return 1;
    }
    QuantapSessionExecutionPlayBindings path{};
    if (quantap_play_path_copy(&path) == 0) {
        return 0;
    }
    // Close egress first so the DAC never reads the emptied rings while still accepting.
    quantap_dac_deadline_set_egress_accepting(path.deadline, 0);
    QuantapPlayPathWipe wipe{};
    wipe.fanout = path.fanout;
    wipe.packRing = path.packRing;
    wipe.httpRing = path.httpRing;
    wipe.rendererRing = static_cast<QuantapPCMRing*>(path.rendererRing);
    wipe.deadline = path.deadline;
    quantap_source_to_sink_wipe_play_path(&wipe, "mix-follow wipe");
    return 1;
}

} // extern "C"
