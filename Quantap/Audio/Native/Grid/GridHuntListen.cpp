#include "GridHuntInternal.hpp"
#include <memory>

namespace {

constexpr uint64_t kHzMask = (uint64_t{1} << 40) - 1u;
constexpr unsigned kBitsShift = 40;
constexpr unsigned kChannelsShift = 48;
constexpr unsigned kUnprovenShift = 56;
constexpr unsigned kOpenedShift = AudioLockBroadcast::kOpenedShift;

uint64_t packAudioLock(const AudioLockSnapshot& snap) QUANTAP_RT {
    const double clampedHz = std::isfinite(snap.hz) ? std::clamp(snap.hz, 0.0, 1.0e9) : 0.0;
    const uint64_t hzMilli = static_cast<uint64_t>(std::llround(clampedHz * 1000.0)) & kHzMask;
    const uint64_t bitsField = static_cast<uint64_t>(std::clamp(snap.bits, 0, 255));
    const uint64_t chField = static_cast<uint64_t>(std::clamp(snap.channels, 0, 255));
    const uint64_t unprovenBit = snap.huntUnproven != 0 ? 1ULL : 0ULL;
    const uint64_t openedBit = snap.egressOpened != 0 ? 1ULL : 0ULL;
    return hzMilli | (bitsField << kBitsShift) | (chField << kChannelsShift) |
           (unprovenBit << kUnprovenShift) | (openedBit << kOpenedShift);
}

AudioLockSnapshot unpackAudioLock(uint64_t raw) QUANTAP_RT {
    AudioLockSnapshot snap{};
    snap.hz = static_cast<double>(raw & kHzMask) / 1000.0;
    snap.bits = static_cast<int>((raw >> kBitsShift) & 0xFFu);
    snap.channels = static_cast<int>((raw >> kChannelsShift) & 0xFFu);
    snap.huntUnproven = static_cast<int>((raw >> kUnprovenShift) & 1u);
    snap.egressOpened = static_cast<int>((raw >> kOpenedShift) & 1u);
    return snap;
}

enum class AudioLockField : int {
    kBits,
    kChannels,
    kHz,
    kHuntUnproven,
    kEgressOpened,
};

void updateAudioLockField(AudioLockField field, double hz, int value) QUANTAP_RT {
    uint64_t cur = gAudioLock.packed.load(std::memory_order_acquire);
    // RT-BOUND: 64 CAS retries; contended non-RT writers finish within a few instructions.
    for (int attempt = 0; attempt < 64; ++attempt) {
        AudioLockSnapshot next = unpackAudioLock(cur);
        switch (field) {
        case AudioLockField::kBits:
            next.bits = value;
            break;
        case AudioLockField::kChannels:
            next.channels = value;
            break;
        case AudioLockField::kHz:
            next.hz = hz;
            if (hz == 0) {
                next.bits = 0;
                next.channels = 0;
            }
            break;
        case AudioLockField::kHuntUnproven:
            next.huntUnproven = value;
            break;
        case AudioLockField::kEgressOpened:
            next.egressOpened = value;
            break;
        }
        const uint64_t packed = packAudioLock(next);
        if (gAudioLock.packed.compare_exchange_weak(
                cur, packed, std::memory_order_acq_rel, std::memory_order_acquire)) {
            return;
        }
    }
}

} // namespace

void storeAudioLockedBits(int bits) {
    const int stored = (bits == 16 || bits == 24) ? bits : 0;
    updateAudioLockField(AudioLockField::kBits, 0.0, stored);
}

void storeAudioLockedChannels(int channels) {
    const int stored = channels > 0 ? channels : 0;
    updateAudioLockField(AudioLockField::kChannels, 0.0, stored);
}

void storeAudioLockedHz(double hz) {
    if (!std::isfinite(hz) || hz < huntPCMMin()) hz = 0;
    updateAudioLockField(AudioLockField::kHz, hz, 0);
}

void storeAudioHuntUnproven(int on) {
    updateAudioLockField(AudioLockField::kHuntUnproven, 0.0, on ? 1 : 0);
}

void storeAudioHuntEgressOpened(int on) {
    updateAudioLockField(AudioLockField::kEgressOpened, 0.0, on ? 1 : 0);
}

void resetCadenceTight(QuantapGridHunt* hunt) {
    if (hunt == nullptr) return;
    hunt->cadenceTightWindows = 0;
    hunt->cadenceReady = 0;
    hunt->lastCadenceTightSeq = 0;
    hunt->budgetIoprocUsed = 0;
    hunt->goodSamples = 0;
    hunt->earlyProveWindows = 0;
    hunt->lastEarlyProveSeq = 0;
    hunt->huntingOffGraceArmed = 0;
    hunt->liveAfterCadenceFrames = 0;
    hunt->lastLiveAfterCadenceSeq = 0;
    quantap_grid_ioproc_on_cadence_reset(hunt);
}

void creditCleanGoodSamples(QuantapGridHunt* hunt, int frames) {
    if (hunt == nullptr || frames <= 0) return;
    if (hunt->goodSamples > quantap::pcm::kInt32Max - frames)
        hunt->goodSamples = quantap::pcm::kInt32Max;
    else
        hunt->goodSamples += frames;
}

int snappedIoprocFrames(int rawFrames) {
    const int q = quantapTapIOProcFrames;
    if (rawFrames <= 0 || q <= 0) return 0;
    long long snapped = (((long long)rawFrames + q - 1) / q) * q;
    if (snapped > quantap::pcm::kInt32Max) snapped = quantap::pcm::kInt32Max;
    return (int)snapped;
}

void applyHuntStep(
    QuantapGridHunt* hunt,
    QuantapGridHuntDecision* d,
    double candidate,
    uint64_t seenSeq) {
    d->shouldReject = 1;
    d->action = quantapGridHuntActionStep;
    d->apply = 1;
    d->candidateHz = candidate;
    hunt->triedMask = quantap_grid_hunt_mask_insert(hunt->triedMask, candidate);
    d->nextHz = quantap_grid_hunt_next_candidate(candidate, hunt->triedMask);
    // Leaving a proven lock with an exhausted triedMask resets the mask so remaining rates are walked instead of holding.
    const double locked = hunt->lockedHz;
    if (!(d->nextHz >= huntPCMMin()) && locked >= huntPCMMin() && quantap_hal_rate_matches(huntSanitize(candidate), huntSanitize(locked)) != 0) {
        hunt->triedMask = quantap_grid_hunt_mask_insert(0, candidate);
        d->nextHz = quantap_grid_hunt_next_candidate(candidate, hunt->triedMask);
    }
    hunt->aliveWindows = 0;
    resetCadenceTight(hunt);
    resetWalkCounters(hunt);
    hunt->lastCadenceSeq = seenSeq;
    hunt->srcBlock = 0;
    quantap_grid_ioproc_clear(hunt);
    // Leave lockedHz and egress gate intact here; hard-leave commit gates downstream so an aborted hold stays gapless.
}

int alreadyLockedAtCandidate(const QuantapGridHunt* hunt, double candidateHz) {
    if (hunt == nullptr) return 0;
    const double locked = hunt->lockedHz;
    if (!(locked >= huntPCMMin())) return 0;
    return huntOn(quantap_hal_rate_matches(huntSanitize(candidateHz), huntSanitize(locked)) != 0);
}

int noteLockedSourceOff(QuantapGridHunt* hunt, const QuantapGridHuntSensors& sensors, int lockedHere, int sawIoproc, int snappedFrames, int depthFrames) {
    return quantap_grid_ioproc_locked_off(hunt, sensors, lockedHere, sawIoproc, snappedFrames, depthFrames);
}
AudioLockBroadcast gAudioLock;

extern "C" {
double quantap_audio_locked_hz(void) QUANTAP_RT {
    return unpackAudioLock(gAudioLock.packed.load(std::memory_order_acquire)).hz;
}

int quantap_audio_locked_bits(void) QUANTAP_RT {
    return unpackAudioLock(gAudioLock.packed.load(std::memory_order_acquire)).bits;
}

void quantap_audio_locked_format(double* hz, int* bits) QUANTAP_RT {
    const AudioLockSnapshot snap = unpackAudioLock(gAudioLock.packed.load(std::memory_order_acquire));
    if (hz != nullptr) *hz = snap.hz;
    if (bits != nullptr) *bits = snap.bits;
}

int quantap_audio_locked_channels(void) QUANTAP_RT {
    return unpackAudioLock(gAudioLock.packed.load(std::memory_order_acquire)).channels;
}

void quantap_audio_locked_seed(double* hz, int* bits, int* channels) QUANTAP_RT {
    const AudioLockSnapshot snap = unpackAudioLock(gAudioLock.packed.load(std::memory_order_acquire));
    if (hz != nullptr) *hz = snap.hz;
    if (bits != nullptr) *bits = snap.bits;
    if (channels != nullptr) *channels = snap.channels;
}

int quantap_audio_hunt_egress_gated(void) QUANTAP_RT {
    return unpackAudioLock(gAudioLock.packed.load(std::memory_order_acquire)).huntUnproven;
}

void quantap_audio_publish_direct_lock(double hz, int bits, int channels, int active) QUANTAP_RT {
    AudioLockSnapshot next{};
    if (active != 0) {
        const double sanitizedHz = (!std::isfinite(hz) || hz < huntPCMMin()) ? 0.0 : hz;
        next.hz = sanitizedHz;
        if (sanitizedHz == 0.0) {
            next.bits = 0;
            next.channels = 0;
        } else {
            next.bits = (bits == 16 || bits == 24 || bits == 32) ? bits : 24;
            next.channels = channels > 0 ? channels : 0;
        }
        next.huntUnproven = 0;
        next.egressOpened = 1;
    } else {
        next.huntUnproven = 1;
        next.egressOpened = 0;
        next.hz = 0;
        next.bits = 0;
        next.channels = 0;
    }
    gAudioLock.packed.store(packAudioLock(next), std::memory_order_release);
}

int quantap_grid_hunt_ioproc_vote_open(
    QuantapGridHunt* hunt,
    int cadenceGood) QUANTAP_RT {
    if (hunt == nullptr) return 0;
    tryDrainHuntCmds(hunt);
    if (hunt->state != quantapGridHuntStateHunting) return 0;
    if (!cadenceGood) {
        resetCadenceTight(hunt);
        publishHuntState(hunt);
        return 0;
    }
    if (!hunt->cadenceReady) return 0;
    return 1;
}

int quantap_grid_hunt_cadence_ready(const QuantapGridHunt* hunt) QUANTAP_RT {
    if (hunt == nullptr) return 0;
    tryDrainHuntCmds(const_cast<QuantapGridHunt*>(hunt));
    return hunt->pub.cadenceReady.load(std::memory_order_acquire) ? 1 : 0;
}

int quantap_grid_hunt_hunting_off_grace_remaining(
    const QuantapGridHunt* hunt,
    double candidateHz) QUANTAP_RT {
    if (hunt == nullptr) return 0;
    tryDrainHuntCmds(const_cast<QuantapGridHunt*>(hunt));
    if (!hunt->pub.huntingOffGraceArmed.load(std::memory_order_acquire)) return 0;
    const double locked = hunt->pub.lockedHz.load(std::memory_order_acquire);
    if (locked >= huntPCMMin() && quantap_hal_rate_matches(huntSanitize(candidateHz), huntSanitize(locked)) != 0) {
        return 0;
    }
    const int depthFrames = quantap_grid_depth_window_frames(candidateHz);
    const int graceDepths = quantap_grid_hunt_lock_confirm_needed(candidateHz);
    const int graceNeedFrames = (depthFrames > 0 && graceDepths > 0)
                                    ? depthFrames * graceDepths
                                    : depthFrames;
    if (graceNeedFrames <= 0) return 0;
    const int have = hunt->pub.liveAfterCadenceFrames.load(std::memory_order_acquire);
    if (have >= graceNeedFrames) return 0;
    return graceNeedFrames - have;
}

int quantap_grid_hunt_budget_ioproc_used(const QuantapGridHunt* hunt) QUANTAP_RT {
    if (hunt == nullptr) return 0;
    tryDrainHuntCmds(const_cast<QuantapGridHunt*>(hunt));
    if (!hunt->pub.cadenceReady.load(std::memory_order_acquire)) return 0;
    return hunt->pub.budgetIoprocUsed.load(std::memory_order_acquire);
}

void quantap_grid_hunt_set_deduped_same_rate_repark(QuantapGridHunt* hunt, int onFlag) {
    if (hunt == nullptr) return;
    QuantapGridHunt::HuntCmd c{};
    c.kind = kHuntCmdDedupe;
    c.onFlag = onFlag;
    postHuntCmd(hunt, c);
    tryDrainHuntCmds(hunt);
}

QuantapGridHunt* quantap_grid_hunt_create(void) {
    return std::unique_ptr<QuantapGridHunt>(new (std::nothrow) QuantapGridHunt()).release();
}

void quantap_grid_hunt_destroy(QuantapGridHunt* hunt) {
    if (hunt == nullptr) return;
    QuantapGridHunt::HuntCmd c{};
    c.kind = kHuntCmdDisarm;
    postHuntCmd(hunt, c);
    storeAudioLockedHz(0);
    storeAudioHuntUnproven(1);
    storeAudioHuntEgressOpened(0);
    // quantap_grid_hunt_lease(0) yields until any in-flight pack window exits.
    quantap_grid_hunt_lease(hunt, 0);
    auto owned = std::unique_ptr<QuantapGridHunt>(hunt);
}

void quantap_grid_hunt_arm(
    QuantapGridHunt* hunt,
    int state,
    double candidateHz,
    double packHz,
    uint32_t triedMask,
    uint64_t candidateStartNs,
    uint64_t armCadenceSeq,
    int candidateBits) {
    if (hunt == nullptr) return;
    QuantapGridHunt::HuntCmd c{};
    c.kind = kHuntCmdArm;
    c.state = state;
    c.candidateHz = candidateHz;
    c.packHz = packHz;
    c.triedMask = triedMask;
    c.candidateStartNs = candidateStartNs;
    c.armCadenceSeq = armCadenceSeq;
    c.candidateBits = candidateBits;
    storeAudioLockedHz(0);
    storeAudioHuntUnproven(1);
    storeAudioHuntEgressOpened(0);
    postHuntCmd(hunt, c);
    tryDrainHuntCmds(hunt);
}

void quantap_grid_hunt_set_proven_rate(QuantapGridHunt* hunt, double lockedHz) {
    if (hunt == nullptr) return;
    QuantapGridHunt::HuntCmd c{};
    c.kind = kHuntCmdProven;
    c.lockedHz = lockedHz;
    storeAudioLockedHz(huntSanitize(lockedHz));
    storeAudioHuntUnproven(1);
    storeAudioHuntEgressOpened(0);
    postHuntCmd(hunt, c);
    tryDrainHuntCmds(hunt);
}

void quantap_grid_hunt_silence_egress(QuantapGridHunt* hunt) {
    if (hunt == nullptr) return;
    // Keep lock Hz for open_egress reopen; leave-lock/disarm/park clear it.
    storeAudioHuntUnproven(1);
    storeAudioHuntEgressOpened(0);
}

void quantap_grid_hunt_set_session_phase(QuantapGridHunt* hunt, int phase) QUANTAP_RT {
    if (hunt == nullptr) return;
    hunt->sessionPhase.store(phase, std::memory_order_release);
}

int quantap_grid_hunt_session_phase(const QuantapGridHunt* hunt) QUANTAP_RT {
    if (hunt == nullptr) return 0;
    return hunt->sessionPhase.load(std::memory_order_acquire);
}

void quantap_grid_hunt_open_egress(QuantapGridHunt* hunt) {
    if (hunt == nullptr) return;
    double locked = hunt->pub.lockedHz.load(std::memory_order_acquire);
    if (locked < huntPCMMin())
        locked = quantap_audio_locked_hz();
    if (locked >= huntPCMMin()) {
        storeAudioHuntUnproven(0);
        storeAudioHuntEgressOpened(1);
    }
}

void quantap_grid_hunt_set_held(QuantapGridHunt* hunt) {
    if (hunt == nullptr) return;
    QuantapGridHunt::HuntCmd c{};
    c.kind = kHuntCmdHeld;
    storeAudioLockedHz(0);
    storeAudioHuntUnproven(1);
    storeAudioHuntEgressOpened(0);
    postHuntCmd(hunt, c);
    tryDrainHuntCmds(hunt);
}

void quantap_grid_hunt_disarm(QuantapGridHunt* hunt) {
    if (hunt == nullptr) return;
    QuantapGridHunt::HuntCmd c{};
    c.kind = kHuntCmdDisarm;
    storeAudioLockedHz(0);
    storeAudioHuntUnproven(1);
    storeAudioHuntEgressOpened(0);
    postHuntCmd(hunt, c);
    tryDrainHuntCmds(hunt);
}

int quantap_grid_hunt_is_armed(const QuantapGridHunt* hunt) QUANTAP_RT {
    if (hunt == nullptr) return 0;
    auto* h = const_cast<QuantapGridHunt*>(hunt);
    tryDrainHuntCmds(h);
    const uint64_t posted = h->postedArm.load(std::memory_order_acquire);
    if ((posted >> 8) > h->appliedArmTicket.load(std::memory_order_acquire)) {
        // An arm-state command is still queued: answer with the latest one.
        uint32_t kind = (uint32_t)(posted & 0xffu);
        if (kind == kHuntCmdArm || kind == kHuntCmdProven || kind == kHuntCmdHeld) return 1;
        if (kind == kHuntCmdDisarm) return 0;
    }
    return hunt->pub.armed.load(std::memory_order_acquire) ? 1 : 0;
}

int quantap_grid_hunt_pre_roll_open(const QuantapGridHunt* hunt) QUANTAP_RT {
    if (hunt == nullptr) return 0;
    tryDrainHuntCmds(const_cast<QuantapGridHunt*>(hunt));
    return huntOn(hunt->pub.badSamples.load(std::memory_order_acquire) != 0 ||
                  hunt->pub.srcBlock.load(std::memory_order_acquire));
}

int quantap_grid_hunt_cut_frames(const QuantapGridHunt* hunt) QUANTAP_RT {
    if (hunt == nullptr) return 0;
    tryDrainHuntCmds(const_cast<QuantapGridHunt*>(hunt));
    return hunt->pub.cutFrames.load(std::memory_order_acquire);
}

void quantap_grid_hunt_credit_clean_ioproc(QuantapGridHunt* hunt, int frames) QUANTAP_RT {
    if (hunt == nullptr) return;
    tryDrainHuntCmds(hunt);
    if (!hunt->armed) return;
    if (hunt->cadenceReady && !hunt->srcBlock) return;
    creditCleanGoodSamples(hunt, snappedIoprocFrames(frames));
}

int quantap_grid_hunt_apply_pending(const QuantapGridHunt* hunt) QUANTAP_RT {
    if (hunt == nullptr) return 0;
    return (hunt->requeuedApply.apply != 0 || quantap_atomic_load32(&hunt->applyPending) != 0) ? 1 : 0;
}

int quantap_grid_hunt_state(const QuantapGridHunt* hunt) QUANTAP_RT {
    if (hunt == nullptr) return quantapGridHuntStateIdle;
    tryDrainHuntCmds(const_cast<QuantapGridHunt*>(hunt));
    return hunt->pub.state.load(std::memory_order_acquire);
}

double quantap_grid_hunt_candidate_hz(const QuantapGridHunt* hunt) QUANTAP_RT {
    if (hunt == nullptr) return kColdStartHz;
    tryDrainHuntCmds(const_cast<QuantapGridHunt*>(hunt));
    return hunt->pub.candidateHz.load(std::memory_order_acquire);
}

int quantap_grid_hunt_alive_windows(const QuantapGridHunt* hunt) QUANTAP_RT {
    if (hunt == nullptr) return 0;
    return hunt->pub.aliveWindows.load(std::memory_order_acquire);
}

uint32_t quantap_grid_hunt_tried_mask(const QuantapGridHunt* hunt) QUANTAP_RT {
    if (hunt == nullptr) return 0;
    tryDrainHuntCmds(const_cast<QuantapGridHunt*>(hunt));
    return hunt->pub.triedMask.load(std::memory_order_acquire);
}

void quantap_grid_hunt_set_tried_mask(QuantapGridHunt* hunt, uint32_t mask) {
    if (hunt == nullptr) return;
    QuantapGridHunt::HuntCmd c{};
    c.kind = kHuntCmdTried;
    c.triedMask = mask;
    postHuntCmd(hunt, c);
    tryDrainHuntCmds(hunt);
}

int quantap_grid_hunt_seen_cadence_gap(const QuantapGridHunt* hunt) {
    if (hunt == nullptr) return 0;
    return hunt->pub.seenCadenceGap.load(std::memory_order_acquire) ? 1 : 0;
}

int quantap_grid_hunt_candidate_bits(const QuantapGridHunt* hunt) {
    if (hunt == nullptr) return 0;
    tryDrainHuntCmds(const_cast<QuantapGridHunt*>(hunt));
    return hunt->pub.candidateBits.load(std::memory_order_acquire);
}

} // extern "C"
