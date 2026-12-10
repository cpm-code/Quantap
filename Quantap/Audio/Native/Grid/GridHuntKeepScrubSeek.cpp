#include "GridHuntProveTick.h"
#include "GridHuntInternal.hpp"

static void publishScrub(QuantapGridHunt* hunt, uint32_t gen, int code) {
    const uint64_t word = ((uint64_t)gen << 32) | (uint32_t)code;
    hunt->scrubVerdict.store(word, std::memory_order_release);
}

static void syncScrubGen(QuantapGridHunt* hunt, uint32_t gen) {
    if ((uint32_t)hunt->scrubLocalGen == gen) return;
    hunt->scrubLocalGen = (int)gen;
    hunt->scrubLoggedLeave = 0;
}

static void zeroScrubGrace(QuantapGridHunt* hunt) {
    hunt->scrubLoggedLeave = 0;
    hunt->sourceOffRunFrames = 0;
    hunt->lockedCadenceMissWindows = 0;
    hunt->lockedPauseMissWindows = 0;
    hunt->lastLockedPauseMissSeq = 0;
    hunt->lastLockedCadenceMissSeq = 0;
    hunt->sourceDwellFrames = 0;
    hunt->ioHold00 = 0;
    hunt->ioLogScrubUnits = -1;
}

void quantap_grid_hunt_scrub_arm(QuantapGridHunt* hunt, double hz, int wantBits) {
    if (hunt == nullptr) return;
    hunt->scrubWatch.store(0, std::memory_order_release);
    hunt->scrubWantBits.store(huntGridBits(wantBits), std::memory_order_relaxed);
    hunt->scrubHzRounded.store(roundedHz(hz), std::memory_order_relaxed);
    hunt->scrubVerdict.store(0, std::memory_order_release);
    zeroScrubGrace(hunt);
    hunt->scrubGen.fetch_add(1, std::memory_order_acq_rel);
    hunt->scrubSeekPending.store(1, std::memory_order_release);
    hunt->scrubWatch.store(1, std::memory_order_release);
}

void quantap_grid_hunt_scrub_settle(QuantapGridHunt* hunt) {
    if (hunt == nullptr) return;
    if (hunt->scrubWatch.load(std::memory_order_acquire) == 0) return;
    zeroScrubGrace(hunt);
    hunt->scrubSeekPending.store(0, std::memory_order_release);
    hunt->scrubWatch.store(0, std::memory_order_release);
    hunt->scrubGen.fetch_add(1, std::memory_order_acq_rel);
    hunt->scrubVerdict.store(0, std::memory_order_release);
}

void quantap_grid_hunt_scrub_clear(QuantapGridHunt* hunt) {
    if (hunt == nullptr) return;
    hunt->scrubWatch.store(0, std::memory_order_release);
    hunt->scrubSeekPending.store(0, std::memory_order_release);
    hunt->scrubGen.fetch_add(1, std::memory_order_acq_rel);
    hunt->scrubVerdict.store(0, std::memory_order_release);
    zeroScrubGrace(hunt);
}

int quantap_grid_hunt_scrub_peek(const QuantapGridHunt* hunt) {
    if (hunt == nullptr || hunt->scrubWatch.load(std::memory_order_acquire) == 0) {
        return quantapKeepProveHold;
    }
    const uint64_t word = hunt->scrubVerdict.load(std::memory_order_acquire);
    const uint32_t gen = hunt->scrubGen.load(std::memory_order_acquire);
    if ((uint32_t)(word >> 32) != gen) return quantapKeepProveHold;
    return (int)(word & 0xffffffffu);
}

int quantap_grid_hunt_scrub_note(
    QuantapGridHunt* hunt,
    double measuredHz,
    int hardResidual) {
    if (hunt == nullptr || hunt->scrubWatch.load(std::memory_order_acquire) == 0) {
        return quantapKeepProveHold;
    }
    if (hunt->scrubSeekPending.load(std::memory_order_acquire) == 0) {
        return quantapKeepProveHold;
    }
    const uint32_t gen = hunt->scrubGen.load(std::memory_order_acquire);
    syncScrubGen(hunt, gen);
    const int code = quantap_grid_hunt_prove_scrub_tick(hunt, measuredHz, hardResidual);
    if (hunt->scrubGen.load(std::memory_order_acquire) != gen || hunt->scrubWatch.load(std::memory_order_acquire) == 0) {
        return quantapKeepProveHold;
    }
    if (code != quantapKeepProveHold) {
        publishScrub(hunt, gen, code);
    }
    return code;
}

static void publishKeep(QuantapGridHunt* hunt, uint32_t gen, int code) {
    const uint64_t word = ((uint64_t)gen << 32) | (uint32_t)code;
    hunt->keepVerdict.store(word, std::memory_order_release);
}

static void syncKeepGen(QuantapGridHunt* hunt, uint32_t gen) {
    if ((uint32_t)hunt->keepLocalGen == gen) return;
    hunt->keepLocalGen = (int)gen;
    hunt->keepOffFrames = 0;
    hunt->keepCleanFrames = 0;
    hunt->keepSinceFrames = 0;
    hunt->keepLoggedLeave = 0;
    hunt->keepLastLeaveWasWall = 0;
    hunt->keepProvePostedRelease = 0;
    hunt->keepProvePostedLeave = 0;
}

void quantap_grid_hunt_keep_arm(QuantapGridHunt* hunt, double hz, int wantBits) {
    quantap_grid_hunt_keep_arm_ride(hunt, hz, wantBits, 0, 0.0, 0);
}

void quantap_grid_hunt_keep_arm_ride(
    QuantapGridHunt* hunt,
    double hz,
    int wantBits,
    int softRide,
    double preferredHz,
    int hasPreferred) {
    if (hunt == nullptr) return;
    hunt->keepWatch.store(0, std::memory_order_release);
    hunt->keepWantBits.store(huntGridBits(wantBits), std::memory_order_relaxed);
    hunt->keepHzRounded.store(roundedHz(hz), std::memory_order_relaxed);
    hunt->keepSoftRide = softRide != 0 ? 1 : 0;
    hunt->keepHasPreferred = hasPreferred != 0 ? 1 : 0;
    hunt->keepPreferredHzRounded =
        hunt->keepHasPreferred != 0 ? roundedHz(preferredHz) : 0;
    hunt->keepModified24 = 0;
    hunt->keepModifiedAtArm = 0;
    hunt->keepProvePostedRelease = 0;
    hunt->keepProvePostedLeave = 0;
    quantap_atomic_store32(&hunt->keepProveApplyPending, 0);
    hunt->keepVerdict.store(0, std::memory_order_relaxed);
    // Reset locked-leave counters so post-keep playback starts with a fresh allowance.
    hunt->sourceOffRunFrames = 0;
    hunt->lockedCadenceMissWindows = 0;
    hunt->lockedPauseMissWindows = 0;
    hunt->lastLockedPauseMissSeq = 0;
    hunt->lastLockedCadenceMissSeq = 0;
    hunt->sourceDwellFrames = 0;
    hunt->ioHold00 = 0;
    hunt->ioLogScrubUnits = -1;
    hunt->keepGen.fetch_add(1, std::memory_order_acq_rel);
    hunt->keepWatch.store(1, std::memory_order_release);
}

void quantap_grid_hunt_keep_clear(QuantapGridHunt* hunt) {
    if (hunt == nullptr) return;
    hunt->keepWatch.store(0, std::memory_order_release);
    hunt->keepGen.fetch_add(1, std::memory_order_acq_rel);
    hunt->keepVerdict.store(0, std::memory_order_release);
    // Clear locked miss counters when keep ends so prior blips do not carry over.
    hunt->lockedCadenceMissWindows = 0;
    hunt->lockedPauseMissWindows = 0;
    hunt->lastLockedPauseMissSeq = 0;
    hunt->lastLockedCadenceMissSeq = 0;
}

int quantap_grid_hunt_keep_peek(const QuantapGridHunt* hunt) {
    if (hunt == nullptr || hunt->keepWatch.load(std::memory_order_acquire) == 0) return quantapKeepProveHold;
    const uint64_t word = hunt->keepVerdict.load(std::memory_order_acquire);
    const uint32_t gen = hunt->keepGen.load(std::memory_order_acquire);
    if ((uint32_t)(word >> 32) != gen) return quantapKeepProveHold;
    return (int)(word & 0xffffffffu);
}

int quantap_grid_hunt_keep_watching(const QuantapGridHunt* hunt) {
    if (hunt == nullptr) return 0;
    return hunt->keepWatch.load(std::memory_order_acquire) != 0 ? 1 : 0;
}

int quantap_grid_hunt_soft_riding(const QuantapGridHunt* hunt, int softFeed) {
    if (softFeed) return 1;
    return quantap_grid_hunt_keep_watching(hunt);
}

int quantap_grid_hunt_keep_note(
    QuantapGridHunt* hunt,
    int frames,
    int packBits,
    double packHz,
    double measuredHz,
    int lost,
    int hardResidual,
    int thisClean,
    int slidingOn,
    int gridMayAbsorb) {
    if (hunt == nullptr || hunt->keepWatch.load(std::memory_order_acquire) == 0) return quantapKeepProveHold;
    const uint32_t gen = hunt->keepGen.load(std::memory_order_acquire);
    syncKeepGen(hunt, gen);
    const int code = quantap_grid_hunt_prove_keep_tick(
        hunt, frames, packBits, packHz, measuredHz, lost, hardResidual, thisClean,
        slidingOn, gridMayAbsorb);
    if (hunt->keepGen.load(std::memory_order_acquire) != gen || hunt->keepWatch.load(std::memory_order_acquire) == 0) {
        return quantapKeepProveHold;
    }
    publishKeep(hunt, gen, code);
    quantap_grid_hunt_keep_post_apply_from_note(hunt, code);
    return code;
}

int quantap_grid_hunt_keep_last_leave_was_wall(const QuantapGridHunt* hunt) {
    if (hunt == nullptr) return 0;
    return hunt->keepLastLeaveWasWall != 0 ? 1 : 0;
}

extern "C" int quantap_grid_hunt_on_tap(
    QuantapGridHunt* hunt,
    const QuantapSlidingGrid* grid,
    int frames,
    int packBits,
    double packHz,
    const uint64_t* cadenceWord) {
    if (hunt == nullptr || frames <= 0) return 0;
    quantap_grid_hunt_add_callback_frames(hunt, frames, nullptr, nullptr);
    int clean = 0;
    int hard = 0;
    int slidingOn = 0;
    if (grid != nullptr) {
        const int budget = quantap_sliding_grid_ioproc_budget(grid);
        clean = budget > 0 && quantap_sliding_grid_ioproc_votes_step(grid) == 0;
        QuantapSlidingGridHuntSnapshot slide{};
        quantap_sliding_grid_snapshot_hunt(grid, &slide);
        slidingOn = slide.slidingOn;
        hard = quantap_grid_hunt_is_dense_hard(slide.offBurstHard > 0 ? 1 : 0, slide.ioprocBadCount, frames);
    }
    const uint64_t word = cadenceWord != nullptr
                              ? __atomic_load_n(cadenceWord, __ATOMIC_ACQUIRE)
                              : 0;
    constexpr uint64_t milliMask = (1ull << 40) - 1;
    constexpr uint64_t lostBit = 1ull << 40;
    const double measured = (double)(word & milliMask) / 1000.0;
    const int lost = (word & lostBit) != 0 ? 1 : 0;
    double candidate = quantap_grid_hunt_candidate_hz(hunt);
    double want = candidate >= huntPCMMin() ? candidate : packHz;
    const int gridMayAbsorb =
        quantap_grid_hunt_may_absorb(measured, lost, want, packHz);
    const int keepCode = quantap_grid_hunt_keep_note(
        hunt, frames, packBits, packHz, measured, lost, hard, clean, slidingOn, gridMayAbsorb);
    const int scrubCode = quantap_grid_hunt_scrub_note(
        hunt, measured, hard);
    const int active = keepCode != quantapKeepProveHold || scrubCode != quantapKeepProveHold;
    const int applyPending = quantap_atomic_load32(&hunt->keepProveApplyPending) != 0;
    return active || applyPending ? 1 : 0;
}
