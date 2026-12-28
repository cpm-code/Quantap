#include "HuntPackParkState.h"
#include "CaptureChromePresentationBridge.h"
#include "MusicFileRateBridge.h"
#include "GridHuntListen.h"
#include "GridHuntListenState.h"
#include "PlayPathFacts.h"
#include "MusicPostLockBridge.h"
#include "MusicRateSeedBridge.h"
#include "ReclockState.h"
#include "TrackRateNotify.h"
#include <cstring>
#include <mutex>
#include "AudioDeadlinePolicy.h"
#include "HuntPackEngineLive.h"
#include "HuntPackRebuildBridge.h"
#include "MixPlaybackBridge.h"
#include "TapPath.h"
#include "UnfairLock.hpp"
#include "AlbumBadgeHuntHintBridge.h"
#include "QuantapRTLog.h"
#include <cmath>

extern "C" void quantap_hunt_pack_park_state_init(QuantapHuntPackParkState* state) {
    if (state == nullptr) return;
    std::memset(state, 0, sizeof(*state));
}

extern "C" void quantap_hunt_pack_park_state_clear_pending(QuantapHuntPackParkState* state) {
    if (state == nullptr) return;
    state->hasPendingLock = 0;
    state->pendingLockHz = 0;
}

extern "C" int quantap_hunt_pack_park_state_has_seed(const QuantapHuntPackParkState* state) {
    if (state == nullptr) return 0;
    return state->hasParkSeed != 0 ? 1 : 0;
}

namespace {

double hintedColdParkHz(double coldHz) {
    const double hinted = quantap_grid_hunt_album_badge_hint_park_hz();
    if (hinted >= quantap_pcm_min_rate()) {
        quantap_rt_log_notef_at(
            quantapLogAmountGeneral,
            quantapLogComponentHunt,
            "album-badge cold-park hint=%s hz=%d (was %d)",
            quantap_grid_hunt_album_badge_hint_label(),
            static_cast<int>(std::lround(hinted)),
            static_cast<int>(std::lround(coldHz)));
        return hinted;
    }
    return coldHz;
}

} // namespace

extern "C" void quantap_hunt_pack_park_state_resolve_seed(
    QuantapHuntPackParkState* state,
    int force_cold,
    double* out_hz,
    int32_t* out_seeded) {
    if (out_hz != nullptr) *out_hz = 0;
    if (out_seeded != nullptr) *out_seeded = 0;
    if (state == nullptr) return;

    if (force_cold != 0) {
        state->hasParkSeed = 0;
        state->parkSeedHz = 0;
        state->adoptTrackSeedIdentity = 0;
        const double hz = hintedColdParkHz(quantap_grid_hunt_park_candidate_hz(0, 0, 1, 0, 0));
        if (out_hz != nullptr) *out_hz = hz;
        quantap_music_note_park_seed_origin(quantapCaptureRateOriginDiscovered, 0);
        return;
    }

    double seed = 0;
    int has = 0;
    int32_t origin = quantapCaptureRateOriginDiscovered;
    if (state->hasMusicFileSeed != 0) {
        const double filePlay = quantap_file_play_rate_hz(state->musicFileSeedHz);
        seed = filePlay > 0 ? filePlay : state->musicFileSeedHz;
        has = filePlay > 0 ? 1 : 0;
        origin = filePlay > 0 ? quantapCaptureRateOriginFile : quantapCaptureRateOriginDiscovered;
    } else if (quantap_music_park_seed_hz(
                   state->historyEnabled,
                   0,
                   0,
                   state->hasIdentity,
                   state->identityTrusted,
                   state->hasDbLookup,
                   state->dbLookupHz,
                   &seed) != 0 &&
               quantap_grid_hunt_rate_mask_bit(seed) >= 0) {
        has = 1;
        origin = quantapCaptureRateOriginDB;
    }
    state->hasParkSeed = has;
    state->parkSeedHz = has != 0 ? seed : 0;
    state->adoptTrackSeedIdentity = has != 0 ? 1 : 0;
    const double filePlay = origin == quantapCaptureRateOriginFile ? quantap_file_play_rate_hz(seed) : 0;
    double hz = (filePlay > 0 && quantap_grid_hunt_rate_mask_bit(filePlay) < 0)
                    ? filePlay
                    : quantap_grid_hunt_park_candidate_hz(0, 0, 0, seed, has);
    if (has == 0) {
        hz = hintedColdParkHz(hz);
    }
    if (out_hz != nullptr) *out_hz = hz;
    if (out_seeded != nullptr) {
        *out_seeded = has != 0 ? origin : 0;
    }
    quantap_music_note_park_seed_origin(origin, has != 0 ? seed : 0);
}

extern "C" double quantap_hunt_pack_park_state_candidate(const QuantapHuntPackParkState* state) {
    if (state == nullptr) return 0;
    return state->candidateHz;
}

extern "C" void quantap_hunt_pack_park_state_apply_phase(
    QuantapHuntPackParkState* state,
    double hz) {
    if (state == nullptr) return;
    state->candidateHz = hz;
    state->aliveWindows = 0;
    state->holdCause = quantap_grid_mix_hunt_hold_cause(quantapTrackRatePhaseHunting);
    state->reclockPhase = quantapReclockReclocking;
    state->sessionPhase = quantapMixFollowSessionPreparing;
    state->sourceRateOriginCleared = 1;
}

extern "C" void quantap_hunt_pack_park_state_set_in_flight(
    QuantapHuntPackParkState* state,
    int on) {
    if (state == nullptr) return;
    state->parkJobInFlight = on != 0 ? 1 : 0;
}

extern "C" int quantap_hunt_pack_park_state_park_job_in_flight(
    const QuantapHuntPackParkState* state) {
    if (state == nullptr) return 0;
    return state->parkJobInFlight != 0 ? 1 : 0;
}

extern "C" void quantap_hunt_pack_park_state_note_clear_task(QuantapHuntPackParkState* state) {
    if (state == nullptr) return;
    state->clearHuntTask = 1;
}

extern "C" int quantap_hunt_pack_park_state_should_clear_task(
    const QuantapHuntPackParkState* state) {
    if (state == nullptr) return 0;
    return state->clearHuntTask != 0 ? 1 : 0;
}

namespace {
std::mutex gLiveMu;
QuantapHuntPackParkState gLive{};
int gLiveInited = 0;

void ensureLiveLocked() {
    if (gLiveInited == 0) {
        quantap_hunt_pack_park_state_init(&gLive);
        gLiveInited = 1;
    }
}

} // namespace

extern "C" void quantap_hunt_pack_park_live_copy(QuantapHuntPackParkState* out) {
    std::lock_guard<std::mutex> lock(gLiveMu);
    ensureLiveLocked();
    if (out == nullptr) {
        return;
    }
    *out = gLive;
}

extern "C" void quantap_hunt_pack_park_live_begin(QuantapHuntPackParkState* out) {
    gLiveMu.lock();
    ensureLiveLocked();
    if (out != nullptr) {
        *out = gLive;
    }
}

extern "C" void quantap_hunt_pack_park_live_commit(const QuantapHuntPackParkState* in) {
    if (in != nullptr) {
        gLive = *in;
    }
    gLiveMu.unlock();
}

extern "C" void quantap_hunt_pack_park_live_set_in_flight(int on) {
    std::lock_guard<std::mutex> lock(gLiveMu);
    ensureLiveLocked();
    gLive.parkJobInFlight = on != 0 ? 1 : 0;
}

extern "C" int quantap_hunt_pack_park_live_in_flight(void) {
    std::lock_guard<std::mutex> lock(gLiveMu);
    ensureLiveLocked();
    return gLive.parkJobInFlight != 0 ? 1 : 0;
}

namespace {

quantap::support::UnfairLock gMu;
QuantapHuntPackEngineLive gEngineLive{};

} // namespace

extern "C" {

void quantap_hunt_pack_engine_live_note(const QuantapHuntPackEngineLive* live) {
    quantap::support::UnfairLockGuard lock(gMu);
    if (live == nullptr) {
        gEngineLive = QuantapHuntPackEngineLive{};
        return;
    }
    gEngineLive = *live;
}

int quantap_hunt_pack_engine_live_copy(QuantapHuntPackEngineLive* out) {
    quantap::support::UnfairLockGuard lock(gMu);
    if (out == nullptr) {
        return 0;
    }
    *out = gEngineLive;
    return 1;
}

void quantap_hunt_pack_engine_live_note_requested(const QuantapHuntPackFormat* format) {
    quantap::support::UnfairLockGuard lock(gMu);
    if (format != nullptr) {
        gEngineLive.requested = *format;
    }
}

void quantap_hunt_pack_engine_live_note_loopback(double hz) {
    quantap::support::UnfairLockGuard lock(gMu);
    gEngineLive.loopbackHz = hz;
}

void quantap_hunt_pack_engine_live_store_tap_native(double hz) {
    quantap::support::UnfairLockGuard lock(gMu);
    gEngineLive.tapHuntNativeHz = hz;
}

void quantap_hunt_pack_engine_live_note_refresh(int32_t tap, uint64_t ns) {
    quantap::support::UnfairLockGuard lock(gMu);
    if (tap != 0) {
        gEngineLive.lastTapRefreshNs = ns;
    } else {
        gEngineLive.lastMusicRefreshNs = ns;
    }
}

void quantap_hunt_pack_engine_live_note_from_plan(
    void* tapPath, const QuantapTapPathPlan* plan) {
    if (plan == nullptr) {
        return;
    }
    quantap::support::UnfairLockGuard lock(gMu);
    gEngineLive.tapPath = tapPath;
    gEngineLive.egressRing = plan->egressRing;
    gEngineLive.ingressRing = plan->ingressRing;
    gEngineLive.loopbackHz = plan->mixRate;
    gEngineLive.buffer.sampleRate = plan->outRate;
    gEngineLive.buffer.bitDepth = plan->outBytesPerSample * 8;
    gEngineLive.buffer.channels = plan->outChannels;
    gEngineLive.buffer.isFloat = 0;
    gEngineLive.upsampling = plan->dspOn;
    gEngineLive.hasIngress = plan->ingressRing != nullptr ? 1 : 0;
    gEngineLive.dspRingHz = plan->dspRate;
}

void quantap_hunt_pack_engine_live_clear_pointers(void) {
    quantap::support::UnfairLockGuard lock(gMu);
    gEngineLive.tapPath = nullptr;
    gEngineLive.egressRing = nullptr;
    gEngineLive.ingressRing = nullptr;
    gEngineLive.hostSession = nullptr;
    gEngineLive.hasIngress = 0;
}

} // extern "C"

extern "C" {

int quantap_mix_hunt_pack_grid_bits(int bits) {
    if (bits >= 24) return 24;
    if (bits >= 16) return 16;
    return 0;
}

double quantap_mix_hunt_pack_live_hz(
    double huntPackHz, double ingressHz, double egressHz, int dspOn) {
    const double minR = quantap_pcm_min_rate();
    if (huntPackHz >= minR) return huntPackHz;
    if (dspOn != 0 && ingressHz >= minR) return ingressHz;
    return egressHz;
}

int quantap_mix_hunt_pack_matches(
    double packHz, int packBits, double wantHz, int wantBits) {
    const double minR = quantap_pcm_min_rate();
    const double want = quantap_sanitized_rate(wantHz, minR);
    if (!(want >= minR)) return 0;
    const double pack =
        packHz >= minR ? quantap_sanitized_rate(packHz, minR) : 0.0;
    if (!(pack >= minR) || quantap_hal_rate_matches(pack, want) == 0) return 0;
    const int pb = quantap_mix_hunt_pack_grid_bits(packBits);
    const int wb = quantap_mix_hunt_pack_grid_bits(wantBits);
    if (!(pb > 0) || !(wb > 0)) return 0;
    return pb == wb ? 1 : 0;
}

} // extern "C"

extern "C" {

int quantap_hunt_pack_rebuild_plan(
    int upsamplingEnabled,
    int mixPackOK,
    int bufferMatchesTarget,
    int dspLoopIsLive,
    int lockOwnsEgress) {
    if (upsamplingEnabled != 0) {
        // Pack+egress match alone is not enough: a Start park stamp can match the Mix ring before any FIR thread exists, so skip only when live.
        if (mixPackOK != 0 && bufferMatchesTarget != 0 && dspLoopIsLive != 0) {
            return quantapHuntPackPlanSkipDone;
        }
        // Never rebuildDownstreamDepth while the lock owns egress.
        if (bufferMatchesTarget == 0 && lockOwnsEgress == 0) {
            return quantapHuntPackPlanRebuild;
        }
        return quantapHuntPackPlanStampOnly;
    }
    if (mixPackOK == 0 || bufferMatchesTarget == 0) {
        if (lockOwnsEgress != 0) {
            return quantapHuntPackPlanStampOnly;
        }
        return quantapHuntPackPlanRebuild;
    }
    return quantapHuntPackPlanSkipDone;
}

void quantap_hunt_pack_apply_steps(int planCode, QuantapHuntPackApplySteps* out) {
    if (out == nullptr) {
        return;
    }
    out->rebuild = 0;
    out->stamp = 0;
    if (planCode == quantapHuntPackPlanRebuild) {
        out->rebuild = 1;
        out->stamp = 1;
    } else if (planCode == quantapHuntPackPlanStampOnly) {
        out->stamp = 1;
    }
}

} // extern "C"
