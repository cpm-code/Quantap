#include "HuntPackHostControlInternal.hpp"

#include "HuntPackEngineLive.h"
#include "HuntPackHostControl.h"
#include "HuntPackParkState.h"
#include "LockedState.hpp"
#include "MixClockControl.h"
#include "MixClockWriteExecutionDoor.h"
#include "PipeModeDoor.h"
#include "PlayPathDoor.h"
#include "PlayPathFacts.h"
#include "SessionExecutionPlayPath.h"
#include "SessionExecutionRunHandle.h"
#include "SessionOrchestrationState.h"
#include "TapPath.h"

#include <atomic>

extern std::atomic<QuantapControl*> g_session_execution_control;

namespace {

QuantapControl* controlLoop() {
    QuantapSessionExecutionPlayBindings path{};
    if (quantap_play_path_copy(&path) != 0 && path.control != nullptr) {
        return (QuantapControl*)path.control;
    }
    return g_session_execution_control.load(std::memory_order_acquire);
}

void logMix(void*, int32_t, const char* message) {
    if (message != nullptr && message[0] != '\0') {
        pushMixClockNote(message);
    }
}

int32_t followsMusic(void*) {
    return quantap_mix_clock_follow_bound_reads();
}

uint64_t mintEpoch(void*) {
    QuantapControl* loop = controlLoop();
    return loop != nullptr ? quantap_control_mix_clock_mint_hunt_epoch(loop) : 0;
}

uint64_t parkEpochFn(void*) {
    QuantapControl* loop = controlLoop();
    return loop != nullptr ? quantap_control_mix_clock_hunt_epoch(loop) : 0;
}

template <typename Fn>
void mutatePark(Fn&& fn) {
    quantap::support::withLiveMutation<
        QuantapHuntPackParkState,
        quantap_hunt_pack_park_live_begin,
        quantap_hunt_pack_park_live_commit>(std::forward<Fn>(fn));
}

template <typename Fn>
auto copyPark(Fn&& fn) {
    return quantap::support::withLiveCopy<
        QuantapHuntPackParkState,
        quantap_hunt_pack_park_live_copy>(std::forward<Fn>(fn));
}

void clearPending(void*) {
    mutatePark([](QuantapHuntPackParkState& state) { quantap_hunt_pack_park_state_clear_pending(&state); });
}

int32_t hasSeed(void*) {
    return copyPark([](const QuantapHuntPackParkState& state) {
        return quantap_hunt_pack_park_state_has_seed(&state);
    });
}

void resolveSeed(void*, int32_t forceCold, double* outHz, int32_t* outSeeded) {
    double hz = 0;
    int32_t seeded = 0;
    mutatePark([&](QuantapHuntPackParkState& state) {
        quantap_hunt_pack_park_state_resolve_seed(&state, forceCold, &hz, &seeded);
    });
    if (outHz != nullptr) {
        *outHz = hz;
    }
    if (outSeeded != nullptr) {
        *outSeeded = seeded;
    }
}

int32_t phase(void*) {
    return quantap_pipe_source_bound_phase();
}

double candidate(void*) {
    return copyPark([](const QuantapHuntPackParkState& state) {
        return quantap_hunt_pack_park_state_candidate(&state);
    });
}

void applyPhase(void*, double hz) {
    quantap_pipe_source_snapshot_leave_lock_rate();
    mutatePark([hz](QuantapHuntPackParkState& state) { quantap_hunt_pack_park_state_apply_phase(&state, hz); });
}

double sessionLoopback(void*) {
    QuantapControl* loop = controlLoop();
    return loop != nullptr ? quantap_control_mix_clock_loopback_hz(loop) : 0;
}

void clearTask(void*) {
    mutatePark([](QuantapHuntPackParkState& state) { quantap_hunt_pack_park_state_note_clear_task(&state); });
}

void setInFlight(void*, int32_t on) {
    mutatePark([on](QuantapHuntPackParkState& state) { quantap_hunt_pack_park_state_set_in_flight(&state, on); });
    if (on == 0) {
        quantap_session_execution_note_grid_hunt_park_job_ended();
    }
}

void noteHold(void*) {
    quantap_session_orch_set_hold_cause(1);
    mutatePark([](QuantapHuntPackParkState& state) { state.holdCause = 1; });
}

void fadeWipe(void*) {
    QuantapSessionExecutionPlayBindings path{};
    if (quantap_play_path_copy(&path) != 0) {
        quantap_mix_follow_play_path_mute_fade_wipe(path.engineCtx);
    }
}

void holdDown(void*) {
    (void)quantap_play_path_hold_downstream();
}

} // namespace

void huntPackHostFillPark(QuantapHostHuntPack* table) {
    if (table == nullptr) {
        return;
    }
    table->logMixClock = logMix;
    table->followsMusic = followsMusic;
    table->mintMixEpoch = mintEpoch;
    table->parkEpoch = parkEpochFn;
    table->clearPendingLock = clearPending;
    table->hasParkSeedChrome = hasSeed;
    table->resolveParkSeed = resolveSeed;
    table->gridHuntPhase = phase;
    table->gridHuntCandidateHz = candidate;
    table->applyParkPhase = applyPhase;
    table->sessionLoopbackHz = sessionLoopback;
    table->clearHuntTask = clearTask;
    table->setParkJobInFlight = setInFlight;
    table->noteMixHuntHold = noteHold;
    table->digitallySilent = nullptr;
    table->muteFadeThenWipe = fadeWipe;
    table->holdSilentOnEngine = nullptr;
    table->holdDownstream = holdDown;
}

void quantap_hunt_pack_host_install_control(void) {
    QuantapHostHuntPack table{};
    huntPackHostFillPark(&table);
    huntPackHostFillEngine(&table);
    quantap_host_hunt_pack_register(&table);
}

void quantap_hunt_pack_publish_engine_sensors(void*) {
    QuantapHuntPackEngineLive live{};
    quantap_hunt_pack_engine_live_copy(&live);
    auto* path = (QuantapTapPath*)live.tapPath;
    if (path == nullptr) {
        return;
    }
    quantap_tap_path_set_hunt_sensors(
        path,
        live.modified24,
        live.silent,
        (float)live.huntMessyRate,
        (float)live.huntMeanBest,
        live.musicIO,
        live.gridProve,
        live.gridSoftFeed);
    quantap_tap_path_set_hunt_tap_native_hz(path, live.tapHuntNativeHz);
}

#if defined(__APPLE__)
__attribute__((constructor)) static void quantapHuntPackHostControlInit(void) {
    quantap_hunt_pack_host_install_control();
}
#endif
