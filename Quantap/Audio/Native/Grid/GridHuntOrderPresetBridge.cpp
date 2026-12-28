#include "GridHuntOrderPresetBridge.h"
#include "AlbumBadgeHuntHintBridge.h"
#include "PresentationTable.hpp"
#include "GridSessionBridge.h"
#include "TrackRateNotify.h"
#include "AudioDeadlinePolicy.h"
#include "AudioDeadlineShared.h"
#include "TapGridBins.h"
#include "TapDepthBridge.h"
#include <cmath>
#include <cstring>
#include "GridHuntInternal.hpp"
#include "MusicFileRateBridge.h"
#include "MusicRateSeedBridge.h"
#include "UnfairLock.hpp"

#include "MixPlaybackBridge.h"

namespace {

constexpr double kHiResFirst[] = {
    kPCMRate44100, kPCMRate88200, kPCMRate176400, kPCMRate48000, kPCMRate96000, kPCMRate192000};
constexpr double kHiResLadder[] = {
    kPCMRate88200, kPCMRate176400, kPCMRate192000, kPCMRate44100, kPCMRate48000, kPCMRate96000};
constexpr double kDescending[] = {
    kPCMRate192000, kPCMRate176400, kPCMRate96000, kPCMRate88200, kPCMRate48000, kPCMRate44100};

int32_t copyRates(const double* src, int32_t n, double* out, int32_t cap) {
    if (out == nullptr || cap <= 0) {
        return 0;
    }
    const int32_t count = n < cap ? n : cap;
    for (int32_t i = 0; i < count; ++i) {
        out[i] = src[i];
    }
    return count;
}

} // namespace

extern "C" {

void quantap_grid_hunt_order_preset_title(int32_t code, char* buf, int32_t cap) {
    if (buf == nullptr || cap <= 0) {
        return;
    }
    const char* text = "Custom order";
    switch (code) {
    case quantapGridHuntOrderProduction:
        text = "Production (44.1 → 48 → 88.2 → 96 → 176.4 → 192)";
        break;
    case quantapGridHuntOrderHiResFirst:
        text = "Hi-res first (44.1 → 88.2 → 176.4 → 48 → 96 → 192)";
        break;
    case quantapGridHuntOrderHiResLadder:
        text = "Hi-res ladder (88.2 → 176.4 → 192 → 44.1 → 48 → 96)";
        break;
    case quantapGridHuntOrderDescending:
        text = "Descending (192 → 176.4 → 96 → 88.2 → 48 → 44.1)";
        break;
    default:
        break;
    }
    presentationCopy(buf, std::size_t(cap), text);
}

void quantap_grid_hunt_order_preset_help(int32_t code, char* buf, int32_t cap) {
    if (buf == nullptr || cap <= 0) {
        return;
    }
    const char* text = "Reorder the six hunt rates below. Affects initial park / cold start only.";
    switch (code) {
    case quantapGridHuntOrderProduction:
        text = "Ship default. Tries CD rates before hi-res pairs.";
        break;
    case quantapGridHuntOrderHiResFirst:
        text = "After 44.1, try 88.2 / 176.4 before 48 / 96 / 192.";
        break;
    case quantapGridHuntOrderHiResLadder:
        text = "Start on hi-res ladder, then fall back to 44.1 / 48 / 96.";
        break;
    case quantapGridHuntOrderDescending:
        text = "Try highest rates first — fastest when Music is already hi-res.";
        break;
    default:
        break;
    }
    presentationCopy(buf, std::size_t(cap), text);
}

int32_t quantap_grid_hunt_order_preset_rates(int32_t code, double* out, int32_t cap) {
    switch (code) {
    case quantapGridHuntOrderProduction: {
        if (out == nullptr || cap <= 0) {
            return 0;
        }
        const int32_t count = cap < 6 ? cap : 6;
        for (int32_t i = 0; i < count; ++i) {
            out[i] = quantap_grid_hunt_rate_hz(i);
        }
        return count;
    }
    case quantapGridHuntOrderHiResFirst:
        return copyRates(kHiResFirst, 6, out, cap);
    case quantapGridHuntOrderHiResLadder:
        return copyRates(kHiResLadder, 6, out, cap);
    case quantapGridHuntOrderDescending:
        return copyRates(kDescending, 6, out, cap);
    default:
        return 0;
    }
}

} // extern "C"

extern "C" {

int quantap_grid_session_may_arm_pending_keep_egress(int phase) {
    return ((phase == quantapTrackRatePhasePlaying) ? 1 : 0);
}

int quantap_grid_session_cadence_duties(int phase) {
    switch (phase) {
    case quantapTrackRatePhaseIdle:
        return quantapGridCadenceDutyNone;
    case quantapTrackRatePhaseHunting:
    case quantapTrackRatePhaseHeld:
        return quantapGridCadenceDutyProveGate | quantapGridCadenceDutyPackSafety;
    case quantapTrackRatePhaseHandingOff:
    case quantapTrackRatePhasePlaying:
        return quantapGridCadenceDutyMeterOnly;
    default:
        return quantapGridCadenceDutyNone;
    }
}

int quantap_grid_session_cadence_gates_prove(int phase) {
    return ((
                (quantap_grid_session_cadence_duties(phase) & quantapGridCadenceDutyProveGate) != 0)
                ? 1
                : 0);
}

int quantap_grid_session_cadence_pauses_pack(int phase, int cadenceAliveAtCandidate) {
    if ((quantap_grid_session_cadence_duties(phase) & quantapGridCadenceDutyPackSafety) == 0) {
        return 0;
    }
    return ((cadenceAliveAtCandidate == 0) ? 1 : 0);
}

int quantap_grid_session_cadence_may_decide_keep_wipe(int phase) {
    return ((quantap_grid_session_owns_lock_rate(phase) == 0) ? 1 : 0);
}

int quantap_grid_session_cadence_may_leave_lock(void) {
    return 0;
}

int quantap_grid_session_soft_album_keep_ignores_cadence(int phase) {
    return quantap_grid_session_owns_lock_rate(phase);
}

} // extern "C"

namespace {
constexpr double kMixHopSnapCapHz = kPCMMaxRate;
constexpr double kMixHopSanitizeFallbackHz = kPCMMinRate;

uint64_t bitPattern(double hz) {
    uint64_t w = 0;
    static_assert(sizeof(double) == sizeof(uint64_t), "IEEE754 double");
    std::memcpy(&w, &hz, sizeof(w));
    return w;
}

} // namespace

extern "C" {

int quantap_mix_hop_snapped_hz(double hz, double* outHz) {
    if (outHz == nullptr) return 0;
    if (!std::isfinite(hz) || !(hz >= quantap_pcm_min_rate())) return 0;
    if (hz <= kMixHopSnapCapHz) {
        *outHz = quantap_sanitized_rate(hz, kMixHopSanitizeFallbackHz);
    } else {
        *outHz = hz;
    }
    return 1;
}

int quantap_mix_hop_rate_key(double hz, int32_t* outKey) {
    if (outKey == nullptr) return 0;
    double snapped = 0;
    if (quantap_mix_hop_snapped_hz(hz, &snapped) == 0) return 0;
    *outKey = static_cast<int32_t>(std::llround(snapped));
    return 1;
}

uint64_t quantap_mix_hop_target_word(double hz) {
    const double minR = quantap_pcm_min_rate();
    if (!std::isfinite(hz) || !(hz >= minR)) return 0;
    return bitPattern(hz);
}

int quantap_mix_set_lag_delta_ms(uint64_t earlierNs, uint64_t laterNs, int32_t* outMs) {
    if (outMs == nullptr) return 0;
    if (!(earlierNs > 0) || !(laterNs >= earlierNs)) return 0;
    const uint64_t delta = laterNs - earlierNs;
    const uint64_t millis = delta / 1000000ULL;
    const uint64_t rem = delta % 1000000ULL;
    const uint64_t rounded = millis + (rem >= 500000ULL ? 1ULL : 0ULL);
    *outMs = static_cast<int32_t>(rounded);
    return 1;
}

} // extern "C"

namespace {
struct HuntOrder {
    double hz[quantapGridHuntRateCount];
};

HuntOrder defaultOrder() {
    HuntOrder o{};
    std::memcpy(o.hz, kHuntOrderDefault, sizeof(o.hz));
    return o;
}

// File-scope storage avoids __cxa_guard_acquire (pthread_mutex_lock) on the RT path.
quantap::support::UnfairLock huntOrderLock;
Seqlock<HuntOrder> huntOrderStorage(defaultOrder());

Seqlock<HuntOrder>& huntOrder() {
    return huntOrderStorage;
}

/// Bounded read; falls back to default order on concurrent write.
HuntOrder loadOrder() QUANTAP_RT {
    HuntOrder o;
    if (!huntOrder().tryRead(o)) std::memcpy(o.hz, kHuntOrderDefault, sizeof(o.hz));
    return o;
}
} // namespace

static int walkOrderIndex(double hz) {
    if (!huntLiveRate(hz)) return -1;
    const double s = huntSanitize(hz);
    const HuntOrder order = loadOrder();
    for (int i = 0; i < quantapGridHuntRateCount; ++i) {
        if (quantap_hal_rate_matches(order.hz[i], s) != 0) return i;
    }
    return -1;
}

extern "C" {
double quantap_grid_hunt_cold_start_hz(void) { return kColdStartHz; }
int quantap_grid_hunt_order_count(void) { return quantapGridHuntRateCount; }

double quantap_grid_hunt_order_hz(int index) {
    if (index < 0 || index >= quantapGridHuntRateCount) return 0;
    return loadOrder().hz[index];
}

int quantap_grid_hunt_set_order(const double* rates, int count) {
    if (!rates || count != quantapGridHuntRateCount) return 0;
    double next[quantapGridHuntRateCount];
    uint32_t seen = 0;
    for (int i = 0; i < quantapGridHuntRateCount; ++i) {
        if (!huntLiveRate(rates[i])) return 0;
        double hz = huntSanitize(rates[i]);
        int bit = -1;
        for (int j = 0; j < quantapGridHuntRateCount; ++j) {
            if (quantap_hal_rate_matches(kCanonicalHz[j], hz) != 0) {
                bit = j;
                break;
            }
        }
        if (bit < 0) return 0;
        if ((seen & (uint32_t)(1u << bit)) != 0) return 0;
        seen |= (uint32_t)(1u << bit);
        next[i] = kCanonicalHz[bit];
    }
    HuntOrder order{};
    std::memcpy(order.hz, next, sizeof(order.hz));
    quantap::support::UnfairLockGuard guard(huntOrderLock);
    huntOrder().write(order);
    return 1;
}

void quantap_grid_hunt_reset_order(void) {
    quantap::support::UnfairLockGuard guard(huntOrderLock);
    huntOrder().write(defaultOrder());
}

double quantap_grid_hunt_order_first_hz(void) {
    return quantap_grid_hunt_order_hz(0);
}

double quantap_grid_hunt_start_hz(double dbHz, int hasDb) {
    if (!hasDb || !huntLiveRate(dbHz)) return quantap_grid_hunt_order_first_hz();
    double hz = huntSanitize(dbHz);
    for (int i = 0; i < quantapGridHuntRateCount; ++i) {
        if (quantap_hal_rate_matches(kCanonicalHz[i], hz) != 0) return hz;
    }
    return quantap_grid_hunt_order_first_hz();
}

double quantap_grid_hunt_park_start_hz(
    double dbHz, int hasDb, double lastLockedHz, int hasLastLocked) {
    if (hasDb && quantap_grid_hunt_rate_mask_bit(dbHz) >= 0) {
        return huntSanitize(dbHz);
    }
    if (hasLastLocked && quantap_grid_hunt_rate_mask_bit(lastLockedHz) >= 0) {
        return huntSanitize(lastLockedHz);
    }
    return quantap_grid_hunt_start_hz(hasDb ? dbHz : 0.0, hasDb ? 1 : 0);
}

double quantap_grid_hunt_park_candidate_hz(
    double preselectedHz, int hasPreselected,
    int forceColdStart,
    double dbSeedHz, int hasDbSeed) {
    if (hasPreselected && preselectedHz >= huntPCMMin()) {
        if (quantap_grid_hunt_rate_mask_bit(preselectedHz) >= 0) {
            return huntSanitize(preselectedHz);
        }
        const double filePlay = quantap_file_play_rate_hz(preselectedHz);
        if (filePlay > 0) return filePlay;
    }
    if (forceColdStart) {
        return quantap_grid_hunt_start_hz(0.0, 0);
    }
    if (hasDbSeed && quantap_grid_hunt_rate_mask_bit(dbSeedHz) >= 0) {
        return quantap_grid_hunt_start_hz(dbSeedHz, 1);
    }
    return quantap_grid_hunt_start_hz(0.0, 0);
}

double quantap_grid_hunt_park_from_tap_rearm_hz(double candidateHz) {
    if (huntLiveRate(candidateHz)) {
        return huntSanitize(candidateHz);
    }
    return quantap_grid_hunt_order_first_hz();
}

int quantap_grid_hunt_park_was_seeded(
    int hasDbSeed) {
    return hasDbSeed ? 1 : 0;
}

double quantap_grid_hunt_tap_native_jump_hz(
    double tapHz,
    double candidateHz,
    uint32_t triedMask) {
    const double tap = huntSanitizeOrZero(tapHz);
    if (!(tap >= huntPCMMin())) return 0;
    const int tapBit = quantap_grid_hunt_rate_mask_bit(tap);
    if (tapBit < 0) return 0;
    if (huntLiveRate(candidateHz) && quantap_hal_rate_matches(huntSanitize(candidateHz), tap) != 0) {
        return 0;
    }
    if ((triedMask & (uint32_t)(1u << tapBit)) != 0) {
        // If lagging measured rate was already tried, advance ladder; if exhausted, fall back to measured rate.
        if (quantap_tap_hunt_is_behind(tap, candidateHz)) {
            const double next = quantap_grid_hunt_next_candidate(candidateHz, triedMask);
            return next > 0 ? next : tap;
        }
        return 0;
    }
    if (walkOrderIndex(tap) < 0) return 0;
    if (huntLiveRate(candidateHz) && walkOrderIndex(candidateHz) < 0) return 0;
    return tap;
}

double quantap_grid_hunt_tap_native_file_hz(double tapHz, double candidateHz) {
    const double tap = huntSanitizeOrZero(tapHz);
    if (!(tap >= huntPCMMin())) return 0;
    const double filePlay = quantap_music_park_origin_is_file() != 0 ? quantap_file_play_rate_hz(tap) : 0;
    const int stream = quantap_grid_hunt_rate_mask_bit(tap) >= 0;
    if (filePlay <= 0 && stream == 0) return 0;
    if (huntLiveRate(candidateHz) && quantap_hal_rate_matches(huntSanitize(candidateHz), tap) != 0) return 0;
    return filePlay > 0 ? filePlay : tap;
}

int quantap_grid_hunt_locked_rate_punch(
    double measuredHz,
    double lockHz,
    int hardResidual) {
    if (hardResidual) return 1;
    return quantap_grid_hunt_tap_native_file_hz(measuredHz, lockHz) >= huntPCMMin() ? 1 : 0;
}

int quantap_grid_hunt_is_dense_hard(
    int hardResidual,
    int ioprocBadCount,
    int ioprocFrames) {
    if (!hardResidual) return 0;
    if (ioprocFrames <= 0) return 1;
    if (ioprocBadCount <= 0) return 0;
    return (long long)ioprocBadCount * 8LL >= (long long)ioprocFrames ? 1 : 0;
}

int quantap_grid_hunt_rate_mask_bit(double hz) {
    if (!huntLiveRate(hz)) return -1;
    double s = huntSanitize(hz);
    for (int i = 0; i < quantapGridHuntRateCount; ++i) {
        if (quantap_hal_rate_matches(kCanonicalHz[i], s) != 0) return i;
    }
    return -1;
}

int quantap_tap_hunt_is_behind(double hz, double candidateHz) {
    const int a = quantap_grid_hunt_rate_mask_bit(hz);
    const int b = quantap_grid_hunt_rate_mask_bit(candidateHz);
    if (a < 0 || b < 0) return 0;
    return a < b ? 1 : 0;
}

int quantap_tap_hunt_is_ahead(double hz, double candidateHz) {
    const int a = quantap_grid_hunt_rate_mask_bit(hz);
    const int b = quantap_grid_hunt_rate_mask_bit(candidateHz);
    if (a < 0 || b < 0) return 0;
    return a > b ? 1 : 0;
}

double quantap_tap_hunt_hz(double physHz, double asbdHz) {
    if (huntLiveRate(physHz)) return huntSanitize(physHz);
    if (huntLiveRate(asbdHz)) return huntSanitize(asbdHz);
    if (huntSubFloorClock(physHz)) return physHz;
    if (huntSubFloorClock(asbdHz)) return asbdHz;
    return 0.0;
}

double quantap_tap_hunt_hz_keeping_unset_until_match(
    double physHz, double asbdHz, double candidateHz) {
    const double combined = quantap_tap_hunt_hz(physHz, asbdHz);
    if (!huntLiveRate(candidateHz) || !huntLiveRate(combined)) return combined;
    const double want = huntSanitize(candidateHz);
    if (quantap_hal_rate_matches(combined, want) != 0) return want;
    return 0.0;
}

uint32_t quantap_grid_hunt_mask_insert(uint32_t mask, double hz) {
    int bit = quantap_grid_hunt_rate_mask_bit(hz);
    if (bit < 0) return mask;
    return mask | (uint32_t)(1u << bit);
}

/// Fill remaining untried canonical rates after `currentHz` (step up, then wrap ascending or walk down from top); returns count written.
static int fillCandidateQueueRaw(
    double currentHz,
    uint32_t triedMask,
    double* out,
    int maxOut) {
    if (out == nullptr || maxOut <= 0) return 0;
    uint32_t seen = quantap_grid_hunt_mask_insert(triedMask, currentHz);
    const double cur = huntLiveRate(currentHz) ? huntSanitize(currentHz) : 0;
    const int cap = maxOut < quantapGridHuntRateCount ? maxOut : quantapGridHuntRateCount;
    int n = 0;
    if (!(cur >= huntPCMMin())) {
        for (int i = 0; i < quantapGridHuntRateCount; ++i) {
            const double hz = kCanonicalHz[i];
            const int bit = quantap_grid_hunt_rate_mask_bit(hz);
            if (bit < 0) continue;
            if ((seen & (uint32_t)(1u << bit)) != 0) continue;
            out[n++] = hz;
            if (n >= cap) return n;
        }
        return n;
    }
    int hasAbove = 0;
    // kCanonicalHz is ascending: 44.1 → … → 192.
    for (int i = 0; i < quantapGridHuntRateCount; ++i) {
        const double hz = kCanonicalHz[i];
        const int bit = quantap_grid_hunt_rate_mask_bit(hz);
        if (bit < 0) continue;
        if ((seen & (uint32_t)(1u << bit)) != 0) continue;
        if (hz > cur + 0.5) {
            out[n++] = hz;
            hasAbove = 1;
            if (n >= cap) return n;
        }
    }
    if (hasAbove) {
        // Wrap to lowest untried below, walk up.
        for (int i = 0; i < quantapGridHuntRateCount; ++i) {
            const double hz = kCanonicalHz[i];
            const int bit = quantap_grid_hunt_rate_mask_bit(hz);
            if (bit < 0) continue;
            if ((seen & (uint32_t)(1u << bit)) != 0) continue;
            if (hz + 0.5 < cur) {
                out[n++] = hz;
                if (n >= cap) return n;
            }
        }
        return n;
    }
    // From top with only lowers left: walk remaining down.
    for (int i = quantapGridHuntRateCount - 1; i >= 0; --i) {
        const double hz = kCanonicalHz[i];
        const int bit = quantap_grid_hunt_rate_mask_bit(hz);
        if (bit < 0) continue;
        if ((seen & (uint32_t)(1u << bit)) != 0) continue;
        if (hz + 0.5 < cur) {
            out[n++] = hz;
            if (n >= cap) return n;
        }
    }
    return n;
}

int quantap_grid_hunt_fill_candidate_queue(
    double currentHz,
    uint32_t triedMask,
    double* out,
    int maxOut) {
    const int n = fillCandidateQueueRaw(currentHz, triedMask, out, maxOut);
    quantap_grid_hunt_album_badge_prioritize_queue(out, n);
    return n;
}

double quantap_grid_hunt_next_candidate(double rejectedHz, uint32_t triedMask) {
    double queue[quantapGridHuntRateCount];
    const int n = quantap_grid_hunt_fill_candidate_queue(
        rejectedHz, triedMask, queue, quantapGridHuntRateCount);
    return n > 0 ? queue[0] : 0;
}

} // extern "C"
