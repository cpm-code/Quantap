#pragma once

#include <pthread.h>
#include "LockFreeMPSC.hpp"
#include "RTHandoff.hpp"
#include "GridHuntListen.h"
#include "KeepLeaveDoor.h"
#include "AudioDeadline.h"
#include "AudioDeadlineShared.h"
#include "PolicyTables.h"
#include "QuantapAtomic.h"
#include "QuantapRTLog.h"
#include "TapSlidingGrid.h"
#include "TapGridBins.h"
#include "MixPlaybackDoor.h"
#include "UnfairLock.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <climits>
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <new>

static_assert(quantapGridHuntRateCount == kPCMHuntRateCount, "hunt codes match the first six PCM rates");
inline constexpr double kColdStartHz = kPCMMinRate;
inline constexpr double kPackMatchConfirmLowBandMaxHz = kPCMRate48000;
inline constexpr double kPackMatchConfirmMidBandMaxHz = kPCMRate96000;
/// Fixed canonical order; mask bit indices and persisted rate codes depend on it.
inline constexpr const double* kCanonicalHz = kPCMRates;
inline constexpr double kHuntOrderDefault[quantapGridHuntRateCount] = {
    kPCMRate44100, kPCMRate48000, kPCMRate88200, kPCMRate96000, kPCMRate176400, kPCMRate192000};

inline double huntPCMMin() { return quantap_pcm_min_rate(); }

inline int huntOn(int v) { return v ? 1 : 0; }

/// Off-grid window: a budgeted bad IOProc, otherwise sliding Off.
inline int huntOffGrid(const QuantapGridHuntSensors& s) {
    if (s.ioprocBudget > 0) return s.ioprocBadCount > 0 ? 1 : 0;
    return s.slidingOff ? 1 : 0;
}

inline int huntLiveRate(double rate) { return std::isfinite(rate) && rate >= huntPCMMin(); }
inline int huntMeasuredCadenceLive(double rate) { return pcmMeasuredCadenceLive(rate) ? 1 : 0; }

inline double huntSanitize(double rate) {
    return quantap_sanitized_rate(rate, kColdStartHz);
}

inline double huntSanitizeOrZero(double rate) {
    if (!std::isfinite(rate) || rate < huntPCMMin()) return 0;
    return quantap_sanitized_rate(rate, 0);
}

inline uint64_t slidingBudgetNs(double hz, int streakWindows) {
    if (!(hz >= huntPCMMin()) || streakWindows <= 0) return 0;
    double seconds = (double)streakWindows * quantap_grid_hunt_cadence_window_seconds(hz);
    if (!(seconds > 0) || !std::isfinite(seconds)) return 0;
    double ns = seconds * 1e9;
    if (ns <= 0 || !std::isfinite(ns)) return 0;
    if (ns > (double)UINT64_MAX) return UINT64_MAX;
    return (uint64_t)ns;
}

inline constexpr uint64_t kProbeThrottleNs = 1500000000ull;
/// Never sit: an unlocked candidate with Music playing steps (a held rate re-parks) within this.
inline constexpr uint64_t kHuntStallNs = 10000000000ull;

inline int hzInt(double hz) {
    if (!(hz >= huntPCMMin())) return 0;
    return (int)llround(huntSanitize(hz));
}

inline int fingerprintEqual(
    const QuantapGridHuntLogFingerprint& a,
    const QuantapGridHuntLogFingerprint& b) {
    if (!a.valid || !b.valid) return 0;
    return a.action == b.action && a.state == b.state && a.why == b.why && a.musicIO == b.musicIO && a.mayPlay == b.mayPlay && a.shouldReject == b.shouldReject && a.silent == b.silent && a.lost == b.lost && a.modified24 == b.modified24 && a.absorb == b.absorb && a.confirm16 == b.confirm16 && a.confirm24 == b.confirm24 && a.seenCadenceGap == b.seenCadenceGap && a.candidateHz == b.candidateHz && a.packHz == b.packHz && a.tapHz == b.tapHz;
}

inline int huntCadenceAllows(double measured, double want, int lost) {
    if (!(want >= huntPCMMin()) || lost || !std::isfinite(measured)) return 0;
    return huntOn(std::fabs(measured - want) <= want * kPCMCadenceTolerance);
}

inline int huntGridBits(int bits) {
    if (bits >= 24) return 24;
    if (bits >= 16) return 16;
    return 0;
}

inline int huntSubFloorClock(double hz) {
    return std::isfinite(hz) && hz > 0.0 && hz < huntPCMMin();
}

/// Unread (<= 0 or non-finite) counts as matching; finite sub-floor Hz (< 44.1 kHz) mismatches.
inline int huntRateAtCandidate(double hz, double candidateHz) {
    if (huntSubFloorClock(hz)) return 0;
    const double v = huntSanitizeOrZero(hz);
    if (!(v >= huntPCMMin())) return 1;
    const double want = huntLiveRate(candidateHz) ? huntSanitize(candidateHz) : 0;
    if (!(want >= huntPCMMin())) return 0;
    return huntOn(quantap_hal_rate_matches(v, want) != 0);
}

extern std::atomic<double> gAudioLockedHz;
extern std::atomic<int> gAudioLockedBits;
extern std::atomic<int> gAudioLockedChannels;
extern std::atomic<int> gAudioHuntUnproven;
/// Set by open_egress while locked; gates scrub false-Off recovery so sticky-closed egress cannot auto-reopen.
extern std::atomic<int> gAudioHuntEgressOpened;

void storeAudioLockedHz(double hz);
void storeAudioLockedBits(int bits);
void storeAudioLockedChannels(int channels);
void storeAudioHuntUnproven(int onFlag);
void storeAudioHuntEgressOpened(int onFlag);

struct QuantapGridHunt {
    QuantapGridHunt() = default;
    QuantapGridHunt(const QuantapGridHunt&) = delete;
    QuantapGridHunt& operator=(const QuantapGridHunt&) = delete;

    std::atomic<int> packInWindow{0};
    std::atomic_flag cmdApplyGate = ATOMIC_FLAG_INIT;
    /// Window thread that owns command draining while leased, avoiding cross-thread locks on the pack path.
    std::atomic<pthread_t> owner{nullptr};
    struct HuntCmd {
        uint32_t kind = 0;
        int state = 0;
        double candidateHz = 0;
        double packHz = 0;
        double lockedHz = 0;
        uint32_t triedMask = 0;
        uint64_t candidateStartNs = 0;
        uint64_t armCadenceSeq = 0;
        int candidateBits = 0;
        int onFlag = 0;
        uint64_t armTicket = 0;
    };
    static constexpr size_t kCmdSlots = 64;
    LockFreeMPSC<HuntCmd, kCmdSlots> cmds;
    /// Latest posted arm-state command: (ticket << 8) | kind.
    std::atomic<uint64_t> postedArm{0};
    std::atomic<uint64_t> appliedArmTicket{0};
    std::atomic<uint32_t> droppedCmds{0};
    std::atomic<int> leased{0};
    Seqlock<HuntCmd> overflow[9];
    quantap::support::UnfairLock overflowLock;
    std::atomic<uint32_t> overflowMask{0};
    int armed = 0;
    int state = quantapGridHuntStateIdle;
    std::atomic<int> sessionPhase{0};
    double candidateHz = kColdStartHz;
    double lockedHz = 0;
    double packHz = 0;
    int candidateBits = 0;
    uint32_t triedMask = 0;
    int aliveWindows = 0;
    uint64_t lastCadenceSeq = 0;
    uint64_t candidateStartNs = 0;
    uint64_t armCadenceSeq = 0;
    double stallCandidateHz = 0;
    uint64_t stallSinceNs = 0;
    int seenCadenceGap = 0;
    int cadenceTightWindows = 0;
    int cadenceReady = 0;
    uint64_t lastCadenceTightSeq = 0;
    int badSamples = 0;
    int budgetIoprocUsed = 0;
    int cutFrames = 0;
    int goodSamples = 0;
    int sourceOffRunFrames = 0;
    uint64_t lastSourceOffIoprocSeq = 0;
    int sourceDwellFrames = 0;
    int lockedCadenceMissWindows = 0;
    std::atomic<int> lockHold{0};
    std::atomic<int> postLockRestartGraceFrames{0};
    uint64_t lastLockedCadenceMissSeq = 0;
    int lockedPauseMissWindows = 0;
    uint64_t lastLockedPauseMissSeq = 0;
    int lockedPauseMusicSeen = 0; // Music IO read 1 at the lock since it was proven
    int lockedBits = 0;
    int srcBlock = 0;
    int earlyProveWindows = 0;
    uint64_t lastEarlyProveSeq = 0;
    int huntingOffGraceArmed = 0;
    int liveAfterCadenceFrames = 0;
    uint64_t lastLiveAfterCadenceSeq = 0;
    int parkLiveWindows = 0;
    int parkLivePartialFrames = 0;
    uint64_t lastParkLiveSeq = 0;
    int parkFramesSinceClose = 0;
    int ioDiscardLeft = quantapTapIOProcFrames;
    int ioSinceFrames = 0;
    int ioCleanFrames = 0;
    int ioLookOffFrames = 0;
    int ioPostOffFrames = 0;
    int ioEnergyRun = 0;
    // 1 until silence is seen: use noGapWait. After silence, 0 (huntWait) until
    // energy is already live and a new off-grid run starts.
    int ioOffNeedLong = 1;
    int ioPastCadence = 0;
    int ioEarlyReady = 0;
    int ioLoggedCadence = 0;
    int ioLoggedWait = 0;
    int ioHold00 = 0;
    int ioLogCleanUnits = -1;
    int ioLogOffUnits = -1;
    int ioLogVerdict = 0;
    int ioLogScrubUnits = -1;
    int dedupedSameRateRepark = 0;
    int lastSlidingOn = 0;
    Seqlock<QuantapGridHuntDecision> last;
    uint32_t applyPending = 0;
    Seqlock<QuantapGridHuntDecision> applySlot;
    /// Control only: decision re-queued by control without racing the pack thread's `applySlot`.
    QuantapGridHuntDecision requeuedApply{};
    QuantapGridHuntLogFingerprint loggedProbe{};
    uint64_t lastProbeLogNs = 0;

    std::atomic<uint64_t> callbackFrames{0}, keepVerdict{0}, scrubVerdict{0};
    std::atomic<uint32_t> keepGen{0}, scrubGen{0};
    std::atomic<int> scrubWatch{0}, scrubSeekPending{0}, scrubHzRounded{0}, scrubWantBits{0};
    std::atomic<int> keepWatch{0}, keepWantBits{0}, keepHzRounded{0};
    int keepLocalGen = 0, keepOffFrames = 0, keepCleanFrames = 0, keepSinceFrames = 0, keepLoggedLeave = 0,
        keepLastLeaveWasWall = 0;
    int keepSoftRide = 0, keepHasPreferred = 0, keepPreferredHzRounded = 0, keepModified24 = 0;
    /// Snapshot of keepModified24 at arm so mid-keep shape strays do not force a cold leave.
    int keepModifiedAtArm = 0;
    int keepProvePostedRelease = 0, keepProvePostedLeave = 0;
    uint32_t keepProveApplyPending = 0;
    QuantapKeepProveApply keepProveApplySlot{};
    int scrubLocalGen = 0, scrubLoggedLeave = 0;
};

enum : uint32_t {
    kHuntCmdNone = 0,
    kHuntCmdArm = 1,
    kHuntCmdDisarm = 2,
    kHuntCmdProven = 3,
    kHuntCmdHeld = 4,
    kHuntCmdSilence = 5,
    kHuntCmdOpen = 6,
    kHuntCmdDedupe = 7,
    kHuntCmdTried = 8
};

void postHuntCmd(QuantapGridHunt* hunt, const QuantapGridHunt::HuntCmd& c);
void drainHuntCmds(QuantapGridHunt* hunt);
/// Drains queued commands without blocking only when unowned or called on the owner thread.
void tryDrainHuntCmds(QuantapGridHunt* hunt);

struct HuntPackWindowGate {
    QuantapGridHunt* h;
    explicit HuntPackWindowGate(QuantapGridHunt* hunt) : h(hunt) {
        if (h) {
            h->packInWindow.store(1, std::memory_order_release);
            drainHuntCmds(h);
        }
    }
    ~HuntPackWindowGate() {
        if (h) {
            drainHuntCmds(h);
            h->packInWindow.store(0, std::memory_order_release);
        }
    }
    HuntPackWindowGate(const HuntPackWindowGate&) = delete;
    HuntPackWindowGate& operator=(const HuntPackWindowGate&) = delete;
};

int quantap_grid_hunt_apply_locked_pause_gate(
    QuantapGridHunt* hunt,
    const QuantapGridHuntSensors& sensors,
    double candidate);

bool huntStalled(QuantapGridHunt* hunt, double candidate, uint64_t nowNs);
QuantapGridHuntDecision huntVoteIdle(
    QuantapGridHunt* hunt,
    const QuantapGridHuntSensors& sensors,
    QuantapGridHuntDecision d);
QuantapGridHuntDecision huntVoteHeld(
    QuantapGridHunt* hunt,
    const QuantapGridHuntSensors& sensors,
    QuantapGridHuntDecision d);

static inline void resetWalkCounters(QuantapGridHunt* hunt) {
    hunt->parkLiveWindows = 0;
    hunt->parkLivePartialFrames = 0;
    hunt->parkFramesSinceClose = 0;
    hunt->lastParkLiveSeq = 0;
    hunt->badSamples = 0;
    hunt->sourceOffRunFrames = 0;
    hunt->sourceDwellFrames = 0;
    hunt->postLockRestartGraceFrames.store(0, std::memory_order_relaxed);
    hunt->lockedCadenceMissWindows = 0;
    hunt->lockedPauseMissWindows = 0;
    hunt->lastLockedPauseMissSeq = 0;
    hunt->lastLockedCadenceMissSeq = 0;
    hunt->cutFrames = 0;
    hunt->goodSamples = 0;
    hunt->earlyProveWindows = 0;
    hunt->lastEarlyProveSeq = 0;
}

#include "GridHuntInternalIOProc.hpp"
