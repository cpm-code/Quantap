#include "GridHuntInternal.hpp"
#include <algorithm>
#include <sched.h>

static bool isArmStateCmd(uint32_t kind) {
    return kind == kHuntCmdArm || kind == kHuntCmdDisarm || kind == kHuntCmdProven || kind == kHuntCmdHeld;
}

static void applyHuntCmdBody(QuantapGridHunt* hunt, const QuantapGridHunt::HuntCmd& c);

// Overflow holds only commands newer than every queued one (post keeps
// stashing while any overflow bit is set), so it applies after the queue.
static void applyOverflowLocked(QuantapGridHunt* hunt) {
    // Take the bits first: a stash racing this drain re-sets its bit and is
    // applied next drain (possibly twice; latest-value commands are idempotent).
    const uint32_t mask = hunt->overflowMask.exchange(0, std::memory_order_acq_rel);
    if (mask == 0) return;
    const uint64_t floorTicket = hunt->appliedArmTicket.load(std::memory_order_acquire);
    uint64_t bestTicket = 0;
    QuantapGridHunt::HuntCmd bestArm{};
    bool haveArm = false;
    const uint32_t armKinds[] = {kHuntCmdDisarm, kHuntCmdArm, kHuntCmdProven, kHuntCmdHeld};
    for (uint32_t k : armKinds) {
        if ((mask & (1u << k)) == 0) continue;
        QuantapGridHunt::HuntCmd cmd{};
        if (!hunt->overflow[k].tryRead(cmd)) continue;
        if (cmd.armTicket != 0 && cmd.armTicket < floorTicket) continue;
        if (!haveArm || cmd.armTicket >= bestTicket) {
            haveArm = true;
            bestTicket = cmd.armTicket;
            bestArm = cmd;
        }
    }
    if (haveArm) {
        applyHuntCmdBody(hunt, bestArm);
        if (bestTicket != 0) hunt->appliedArmTicket.store(bestTicket, std::memory_order_release);
    }
    const uint64_t tailFloor = std::max(floorTicket, bestTicket);
    const uint32_t tailKinds[] = {kHuntCmdTried, kHuntCmdDedupe};
    for (uint32_t kind : tailKinds) {
        if ((mask & (1u << kind)) == 0) continue;
        QuantapGridHunt::HuntCmd cmd{};
        if (!hunt->overflow[kind].tryRead(cmd)) continue;
        if (cmd.armTicket != 0 && cmd.armTicket < tailFloor) continue;
        applyHuntCmdBody(hunt, cmd);
    }
}

static void drainLocked(QuantapGridHunt* hunt) {
    // RT-BOUND: at most kCmdSlots queued commands plus overflow kinds.
    for (size_t i = 0; i < QuantapGridHunt::kCmdSlots; ++i) {
        QuantapGridHunt::HuntCmd c{};
        if (!hunt->cmds.tryPop(c)) break;
        const uint64_t appliedTicket = hunt->appliedArmTicket.load(std::memory_order_acquire);
        if ((isArmStateCmd(c.kind) || c.kind == kHuntCmdTried || c.kind == kHuntCmdDedupe) &&
            c.armTicket != 0 && c.armTicket < appliedTicket) {
            continue;
        }
        applyHuntCmdBody(hunt, c);
        if (isArmStateCmd(c.kind) && c.armTicket != 0) {
            hunt->appliedArmTicket.store(c.armTicket, std::memory_order_release);
        }
    }
    applyOverflowLocked(hunt);
    publishHuntState(hunt);
}

static void stashOverflow(QuantapGridHunt* hunt, const QuantapGridHunt::HuntCmd& c) {
    if (c.kind >= 9) return;
    {
        quantap::support::UnfairLockGuard guard(hunt->overflowLock);
        const bool slotPending =
            (hunt->overflowMask.load(std::memory_order_acquire) & (1u << c.kind)) != 0;
        if (slotPending && c.armTicket != 0) {
            const QuantapGridHunt::HuntCmd& existing = hunt->overflow[c.kind].writerView();
            if (existing.armTicket != 0 && c.armTicket < existing.armTicket) {
                hunt->droppedCmds.fetch_add(1, std::memory_order_relaxed);
                return;
            }
        }
        hunt->overflow[c.kind].write(c);
        hunt->overflowMask.fetch_or(1u << c.kind, std::memory_order_release);
    }
    hunt->droppedCmds.fetch_add(1, std::memory_order_relaxed);
}

/// Control only. Queues in order; a full queue coalesces latest-per-kind (never waits).
void postHuntCmd(QuantapGridHunt* hunt, const QuantapGridHunt::HuntCmd& c) {
    if (hunt == nullptr) return;
    QuantapGridHunt::HuntCmd queued = c;
    if (isArmStateCmd(c.kind)) {
        const uint64_t ticket = hunt->nextCmdTicket.fetch_add(1, std::memory_order_relaxed) + 1;
        queued.armTicket = ticket;
        const uint64_t nextWord = (ticket << 8) | (c.kind & 0xffu);
        uint64_t cur = hunt->postedArm.load(std::memory_order_relaxed);
        while ((cur >> 8) < ticket &&
               !hunt->postedArm.compare_exchange_weak(
                   cur, nextWord, std::memory_order_release, std::memory_order_relaxed)) {
        }
    } else if (c.kind == kHuntCmdTried || c.kind == kHuntCmdDedupe) {
        queued.armTicket = hunt->nextCmdTicket.fetch_add(1, std::memory_order_relaxed) + 1;
    }
    // Once anything overflowed, keep coalescing so queued commands never outdate overflow.
    if (hunt->overflowMask.load(std::memory_order_acquire) == 0 && hunt->cmds.tryPush(queued)) {
        if (hunt->leased.load(std::memory_order_acquire) == 0) {
            tryDrainHuntCmds(hunt);
        }
        return;
    }
    stashOverflow(hunt, queued);
    if (hunt->leased.load(std::memory_order_acquire) == 0) {
        tryDrainHuntCmds(hunt);
    }
}

static void clearWalkFields(QuantapGridHunt* hunt, int clearSrcBlock) {
    resetWalkCounters(hunt);
    hunt->budgetIoprocUsed = 0;
    quantap_grid_ioproc_clear(hunt);
    if (clearSrcBlock) hunt->srcBlock = 0;
    hunt->loggedProbe = QuantapGridHuntLogFingerprint{};
    hunt->lastProbeLogNs = 0;
    quantap_atomic_store32(&hunt->applyPending, 0);
}

static void applyHuntCmdBody(QuantapGridHunt* hunt, const QuantapGridHunt::HuntCmd& c) {
    switch (c.kind) {
    case kHuntCmdArm:
        hunt->armed = 1;
        hunt->state = c.state;
        hunt->candidateHz = huntSanitize(c.candidateHz);
        hunt->packHz = huntSanitizeOrZero(c.packHz);
        hunt->candidateBits = huntGridBits(c.candidateBits);
        hunt->triedMask = c.triedMask;
        hunt->aliveWindows = 0;
        hunt->lastCadenceSeq = 0;
        hunt->candidateStartNs = c.candidateStartNs;
        hunt->stallSinceNs = 0;
        hunt->parkLiveWindows = 0;
        hunt->parkLivePartialFrames = 0;
        hunt->parkFramesSinceClose = 0;
        hunt->lastParkLiveSeq = 0;
        hunt->armCadenceSeq = c.armCadenceSeq;
        hunt->seenCadenceGap = 0;
        resetCadenceTight(hunt);
        hunt->dedupedSameRateRepark = 0;
        hunt->lockedHz = 0;
        hunt->lockedBits = 0;
        clearWalkFields(hunt, 0);
        quantap_grid_ioproc_log_set(hunt);
        break;
    case kHuntCmdDisarm:
        hunt->armed = 0;
        hunt->state = quantapGridHuntStateIdle;
        hunt->lockedHz = 0;
        hunt->lockedBits = 0;
        clearWalkFields(hunt, 1);
        break;
    case kHuntCmdProven: {
        // Preserve Cadence and IO counters on same-rate keep-open; reset on rate change or scrub.
        const double provenHz = huntSanitize(c.lockedHz);
        const int keepCadence =
            hunt->cadenceReady != 0 && huntLiveRate(provenHz) &&
            huntLiveRate(hunt->candidateHz) &&
            quantap_hal_rate_matches(hunt->candidateHz, provenHz) != 0;
        hunt->armed = 1;
        hunt->state = quantapGridHuntStateHunting;
        hunt->lockedHz = provenHz;
        hunt->candidateHz = provenHz;
        hunt->triedMask = 0;
        hunt->aliveWindows = 0;
        hunt->lockedPauseMusicSeen = 0;
        hunt->dedupedSameRateRepark = 0;
        if (keepCadence != 0) {
            // Clear Off accumulators even when keeping Cadence so prior off-run frames cannot carry into Play.
            hunt->sourceOffRunFrames = 0;
            hunt->sourceDwellFrames = 0;
            hunt->lastSourceOffIoprocSeq = 0;
            hunt->lockedCadenceMissWindows = 0;
            hunt->lockedPauseMissWindows = 0;
            hunt->lastLockedCadenceMissSeq = 0;
            hunt->lastLockedPauseMissSeq = 0;
            quantap_atomic_store32(&hunt->applyPending, 0);
            hunt->srcBlock = 0;
            quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentHunt,
                                    "grid-hunt stick hz=%d cadence=keep offRun=cleared",
                                    quantap_round_hz(provenHz));
        } else {
            resetCadenceTight(hunt);
            clearWalkFields(hunt, 1);
            quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentHunt,
                                    "grid-hunt stick hz=%d cadence=reset offRun=cleared",
                                    quantap_round_hz(provenHz));
        }
        break;
    }
    case kHuntCmdHeld:
        hunt->armed = 1;
        hunt->state = quantapGridHuntStateHeld;
        hunt->lockedHz = 0;
        hunt->lockedBits = 0;
        hunt->triedMask = 0;
        clearWalkFields(hunt, 1);
        break;
    case kHuntCmdDedupe:
        hunt->dedupedSameRateRepark = huntOn(c.onFlag);
        break;
    case kHuntCmdTried:
        hunt->triedMask = c.triedMask;
        break;
    default:
        break;
    }
}

void drainHuntCmdsLocked(QuantapGridHunt* hunt) {
    if (hunt == nullptr) return;
    if (hunt->leased.load(std::memory_order_acquire) != 0) {
        hunt->owner.store(pthread_self(), std::memory_order_release);
    }
    drainLocked(hunt);
}

void drainHuntCmds(QuantapGridHunt* hunt) {
    if (hunt == nullptr) return;
    if (hunt->cmdApplyGate.test_and_set(std::memory_order_seq_cst)) return;
    drainHuntCmdsLocked(hunt);
    hunt->cmdApplyGate.clear(std::memory_order_release);
}

void tryDrainHuntCmds(QuantapGridHunt* hunt) {
    if (hunt == nullptr) return;
    if (hunt->leased.load(std::memory_order_acquire) == 0) {
        // Never apply under a live window (a window thread not yet leased).
        if (hunt->cmdApplyGate.test_and_set(std::memory_order_seq_cst)) return;
        if (hunt->packInWindow.load(std::memory_order_seq_cst) == 0) drainLocked(hunt);
        hunt->cmdApplyGate.clear(std::memory_order_release);
        return;
    }
    if (hunt->owner.load(std::memory_order_acquire) == pthread_self()) {
        if (hunt->cmdApplyGate.test_and_set(std::memory_order_seq_cst)) return;
        drainLocked(hunt);
        hunt->cmdApplyGate.clear(std::memory_order_release);
    }
}

extern "C" void quantap_grid_hunt_lease(QuantapGridHunt* hunt, int on) {
    if (hunt == nullptr) return;
    if (on != 0) {
        hunt->leased.store(1, std::memory_order_release);
        return;
    }
    hunt->leased.store(0, std::memory_order_release);
    hunt->owner.store(nullptr, std::memory_order_seq_cst);
    while (hunt->packInWindow.load(std::memory_order_acquire) != 0) {
        sched_yield();
    }
    if (hunt->cmdApplyGate.test_and_set(std::memory_order_seq_cst)) return;
    if (hunt->packInWindow.load(std::memory_order_seq_cst) == 0) {
        drainLocked(hunt);
    }
    hunt->cmdApplyGate.clear(std::memory_order_release);
}
