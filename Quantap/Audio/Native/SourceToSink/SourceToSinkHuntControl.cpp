#include "SourceToSinkInternal.hpp"
#include "DSPBlockXInternal.h"
#include "DACDeadline.h"
#include "DSPBlock.h"
#include "GridHuntListen.h"
#include "HTTPIdleRearm.h"
#include "MusicPostLockBridge.h"
#include "PolicyTables.h"
#include "QuantapNow.h"
#include "QuantapRTLog.h"
#include "TapPath.h"
#include "TrackRateNotify.h"

#include <atomic>
#include <mutex>

namespace quantap {
namespace sourcesink {

namespace {

bool egressWaitPending(const Slot* slot) {
    const MusicTapSourceState* m = musicStateIf(slot);
    return m != nullptr && (m->liveRateHandoff != 0 || m->listenEgressPolls != 0);
}

void wakeAudio(Slot* slot, const char* why) {
    auto* hunt = slot->hal.hunt;
    if (hunt == nullptr || slot->huntWaitAudio.exchange(0) == 0) {
        return;
    }
    const double hz = quantap_grid_hunt_next_candidate(0, quantap_grid_hunt_mask_insert(0, slotLoopState(slot).parkHz));
    quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentHunt, "grid-hunt wake-audio hz=%d why=%s", quantap_round_hz(hz), why);
    halHuntStepTo(slot, hz, 0);
}

void huntWake(void* ctx, int kind) {
    auto* slot = static_cast<Slot*>(ctx);
    if (slot == nullptr) {
        return;
    }
    if (kind == 0) {
        if (slot->huntWaitAudio.load() != 0) {
            wakeAudio(slot, "kick");
            return;
        }
        halArmHunt(slot);
        return;
    }
    if (halHuntRunApplyWake(slot) != 0) {
        return;
    }
    halDrainHunt(slot);
}

} // namespace

void halHuntStepTo(Slot* slot, double hz, int32_t triedMask) {
    auto* hunt = slot != nullptr ? slot->hal.hunt : nullptr;
    if (slot == nullptr || hunt == nullptr) {
        return;
    }
    const uint32_t dacMax = effectiveDACMaxHz(slot->settings.dacMaxRateHz, slot->hal.liveDACMaxHz);
    if (dacMax >= quantap_pcm_min_rate() && hz > static_cast<double>(dacMax) + 0.5) {
        // Source is above what the DAC can play. Keep the current lock and drop DSP.
        slot->settings.dspOn = 0;
        quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentDAC,
                                "play dac unplayable hz=%.0f max=%u", hz, (unsigned)dacMax);
        return;
    }
    // Drop unfinished live-rate handoff so its poll cap cannot fail-open on a later lock.
    halCancelLiveRateHandoff(slot);
    halResetPostLockRestartState(slot, true);
    SlotJobState& ls = slotLoopState(slot);
    MusicTapSourceState* m = musicStateIf(slot);
    const int keepFill = m != nullptr ? quantap_sourcesink_keep_opening_fill_at(m->openingFillArmed, m->openingFillHz, 0, hz) : 0;
    if (keepFill == 0) {
        slotClearOpeningFill(slot);
        if (ls.playing != 0 && m != nullptr) {
            m->playFromZeroCause = quantapPlayFromZeroCauseHuntFoundRate;
        }
        halCloseFeed(slot, "leave", true);
        slot->facts.lockedHz = 0;
        slot->facts.gridPhase = quantapTrackRatePhaseHunting;
        quantap_grid_hunt_set_session_phase(hunt, quantapTrackRatePhaseHunting);
    } else if (slot->hal.deadline != nullptr) {
        quantap_dac_deadline_set_egress_accepting(
            slot->hal.deadline, 0);
    }
    const double prevPark = ls.parkHz;
    const double prevCand = slot->facts.candidateHz;
    ls.parkHz = hz;
    slot->facts.candidateHz = hz;
    const int mixed = halMix(slot, quantapMixPathGridHunt);
    if (mixed == 0) {
        ls.parkHz = prevPark;
        slot->facts.candidateHz = prevCand;
    } else if (slot->hal.ioArmed == 0) {
        halPrepare(slot);
    }
    quantap_grid_hunt_apply_disarm(hunt);
    halArmHunt(slot, triedMask);
    quantap_control_nudge_main(slot->control);
}

void halBindHunt(Slot* slot) {
    auto* path = slot->hal.path;
    if (path == nullptr) {
        return;
    }
    QuantapGridHunt* hunt = slot->hal.hunt;
    if (hunt == nullptr) {
        hunt = quantap_grid_hunt_create();
        if (hunt == nullptr) {
            return;
        }
        std::lock_guard<std::mutex> lock(gTapPathMu);
        slot->hal.hunt = hunt;
    }
    quantap_tap_path_set_grid_hunt(
        path,
        hunt,
        &slot->hal.cadenceWindowSeq,
        huntWake,
        slot);
    slot->facts.huntArmed = 0;
}

void halArmHunt(Slot* slot, int32_t armListenTriedMask) {
    auto* hunt = slot->hal.hunt;
    if (hunt == nullptr) {
        return;
    }
    const double parkHz = slotLoopState(slot).parkHz;
    const double hz = parkHz >= quantap_pcm_min_rate() ? parkHz : quantap_grid_hunt_order_first_hz();
    const int bits = slot->facts.sourceBits >= 16 ? slot->facts.sourceBits : 24;
    const uint64_t nowNs = quantap_now_ns();
    slot->hal.cadenceWindowSeq += 1;
    // Negative armListenTriedMask preserves the existing triedMask across Step re-arms.
    const uint32_t triedMask = armListenTriedMask < 0
                                   ? quantap_grid_hunt_tried_mask(hunt)
                                   : static_cast<uint32_t>(armListenTriedMask);
    quantap_grid_hunt_apply_arm_listen(
        hunt,
        quantapGridHuntStateHunting,
        hz,
        hz,
        triedMask,
        nowNs,
        slot->hal.cadenceWindowSeq,
        bits);
    slot->facts.huntArmed = 1;
    slot->facts.candidateHz = hz;
    if (slot->facts.lockedHz < quantap_pcm_min_rate()) {
        slot->facts.gridPhase = quantapTrackRatePhaseHunting;
        // Kick/launch arms hunt here, often before Start, and while playing is still 0.
        if (MusicTapSourceState* m = musicStateIf(slot)) m->playFromZeroCause = quantapPlayFromZeroCauseHuntFoundRate;
    }
}

void halDrainHunt(Slot* slot) {
    auto* hunt = slot->hal.hunt;
    if (hunt == nullptr) {
        return;
    }
    QuantapGridHuntDecision decision = quantap_grid_hunt_take_apply(hunt);
    if (decision.apply == 0) {
        halPromoteSameRateDepthIfNeeded(slot);
        (void)halPauseHoldReopen(slot);
        return;
    }
    if (decision.action == quantapGridHuntActionPlay) {
        halDrainHuntPlay(slot, hunt, decision);
        return;
    }
    if (decision.action == quantapGridHuntActionStep) {
        // Tried list used up: a fresh sweep while audio plays, else wait for it.
        const bool exhausted = decision.nextHz < quantap_pcm_min_rate();
        const double next = exhausted ? halHuntResweepHz(decision) : decision.nextHz;
        const double fromHz = slot->facts.lockedHz >= quantap_pcm_min_rate()
                                  ? slot->facts.lockedHz
                                  : decision.candidateHz;
        const char* why =
            decision.why == quantapGridHuntWhyGridOff   ? "gridOff"
            : decision.why == quantapGridHuntWhyWrongHz ? "wrongHz"
            : decision.why == quantapGridHuntWhySilent  ? "silent"
                                                        : "other";
        quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentHunt,
                                "grid-hunt bounce hz=%d why=%s next=%d",
                                quantap_round_hz(fromHz),
                                why,
                                quantap_round_hz(next));
        if (next < quantap_pcm_min_rate()) {
            quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentHunt, "grid-hunt wait-audio hz=%d", quantap_round_hz(decision.candidateHz));
            slot->huntWaitAudio.store(1);
            slot->facts.gridPhase = quantapTrackRatePhaseHeld;
            quantap_grid_hunt_apply_set_held(hunt);
            quantap_control_nudge_main(slot->control);
            return;
        }
        if (exhausted) {
            if (MusicTapSourceState* m = musicStateIf(slot)) {
                if (m->huntSweeps < 9999) m->huntSweeps += 1;
                quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentHunt, "grid-hunt resweep hz=%d reason=exhausted sweeps=%d", quantap_round_hz(next), (int)m->huntSweeps);
            }
        }
        // Negative armListenTriedMask preserves triedMask across Step re-arms (wipe would circle 44.1↔48).
        halHuntStepTo(slot, next, exhausted ? 0 : -1);
        return;
    }
    if (decision.action == quantapGridHuntActionPark && slot->huntWaitAudio.load() != 0) {
        wakeAudio(slot, "audio");
        return;
    }
    if (decision.action == quantapGridHuntActionHeld) {
        slot->facts.gridPhase = quantapTrackRatePhaseHeld;
        quantap_grid_hunt_apply_set_held(hunt);
        quantap_control_nudge_main(slot->control);
    }
}

bool halPauseHoldMayReopen(const Slot* slot, const QuantapGridHuntDecision& last, int gated, double audioLockedHz) {
    const SlotJobState& ls = slotLoopState(slot);
    const double lock = slot->facts.lockedHz;
    const bool steady = ls.job == Job::kArmed || ls.job == Job::kMonitor;
    // A pending wait reopens only the hunt gate (its go-live owns the DAC), so the unit need not run.
    const bool dacUp = slot->hal.unitRunning != 0 && slot->hal.deadline != nullptr;
    const bool remoteUp = quantap_http_idle_rearm_remote_renderer_now() != 0;
    return ls.playing != 0 && steady && (egressWaitPending(slot) || dacUp || remoteUp) && gated != 0 &&
           lock >= quantap_pcm_min_rate() && quantap_hal_rate_matches(audioLockedHz, lock) != 0 &&
           last.action == quantapGridHuntActionWait && last.mayPlay != 0 &&
           quantap_hal_rate_matches(last.candidateHz, lock) != 0;
}

bool halPauseHoldDefersDAC(const Slot* slot) {
    const MusicTapSourceState* m = musicStateIf(slot);
    return egressWaitPending(slot) ||
           (m != nullptr && (m->playFromZeroCause != quantapPlayFromZeroCauseNone || m->postLockSpliceStep > 0)) ||
           quantap_music_post_lock_restart_paused() != 0;
}

void halPauseHoldFreezeFIR(Slot* slot) {
    if (slot == nullptr || slot->hal.dspRun == nullptr) {
        return;
    }
    if (slotLoopState(slot).playing == 0 || slot->facts.lockedHz < quantap_pcm_min_rate()) {
        return;
    }
    if (quantap_music_post_lock_restart_paused() != 0) {
        return;
    }
    // A pending hunt restart must still seek Music. Mid-track audio is not a from-zero fill.
    const MusicTapSourceState* m = musicStateIf(slot);
    if (m != nullptr && m->playFromZeroCause != quantapPlayFromZeroCauseNone) {
        return;
    }
    quantap::sourcesink::RetainedRef<QuantapDSPRun, quantap_dsp_run_release> run =
        retainHALPointer<QuantapDSPRun, quantap_dsp_run_retain, quantap_dsp_run_release>(slot, &HAL::dspRun);
    if (run) {
        quantap_dsp_run_set_ingest(run.get(), 0);
    }
    slot->pauseHoldFIRFrozen = 1;
    // Keep warm FIR as opening fill so prepare does not re-add DSP ingress preroll at resume.
    slotArmOpeningFill(slot);
}

int halPauseHoldReopen(Slot* slot) {
    QuantapGridHunt* hunt = copyHALPointer(slot, &HAL::hunt);
    if (hunt == nullptr || slot->busy.load(std::memory_order_acquire) != 0) {
        return 0;
    }
    const QuantapGridHuntDecision last = quantap_grid_hunt_last_decision(hunt);
    if (!halPauseHoldMayReopen(slot, last, quantap_audio_hunt_egress_gated(), quantap_audio_locked_hz())) {
        return 0;
    }
    if (auto run = retainHALPointer<QuantapDSPRun, quantap_dsp_run_retain, quantap_dsp_run_release>(slot, &HAL::dspRun)) {
        quantap_dsp_run_set_ingest(run.get(), 1);
    }
    slot->pauseHoldFIRFrozen = 0;
    const int wait = halPauseHoldDefersDAC(slot) ? 1 : 0;
    if (wait == 0) {
        // The prime wait already finished, so this reopen owns the DAC feed.
        if (auto deadline = retainHALPointer<QuantapDACDeadline, quantap_dac_deadline_retain, quantap_dac_deadline_release>(slot, &HAL::deadline)) {
            halReopenEgress(slot);
            if (quantap_dac_deadline_egress_accepting(deadline.get()) == 0) {
                return 0;
            }
        }
    }
    quantap_grid_hunt_apply_open_egress(hunt);
    quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentHunt, "play hunt reopen after-pause hz=%.0f wait=%d", slot->facts.lockedHz, wait);
    return 1;
}

void halPauseHoldThawFIR(Slot* slot) {
    if (slot == nullptr || slot->pauseHoldFIRFrozen == 0) {
        return;
    }
    if (auto run = retainHALPointer<QuantapDSPRun, quantap_dsp_run_retain, quantap_dsp_run_release>(slot, &HAL::dspRun)) {
        quantap_dsp_run_set_ingest(run.get(), 1);
    }
    slot->pauseHoldFIRFrozen = 0;
}

namespace {

bool pauseHoldNeedsMarshal(const Slot* slot) {
    return isOffLoop(slot) && slot->control != nullptr;
}

int32_t pauseHoldFreezeEntry(void* raw) {
    auto* queued = static_cast<Slot*>(raw);
    if (queued == nullptr) {
        return 0;
    }
    const int32_t wantFreeze = queued->pauseHoldFreezeWant.load(std::memory_order_acquire);
    queued->pauseHoldFreezeQueued.store(0, std::memory_order_release);
    if (wantFreeze != 0) {
        halPauseHoldFreezeFIR(queued);
    } else {
        halPauseHoldThawFIR(queued);
    }
    return 0;
}

} // namespace

void halQueuePauseHoldReopen(Slot* slot) {
    if (slot == nullptr) {
        return;
    }
    const bool marshal = pauseHoldNeedsMarshal(slot);
    const int32_t playing = isOffLoop(slot) ? copyPublishedState(slot).slotPlaying : slotLoopState(slot).playing;
    if (playing == 0 || copyHALPointer(slot, &HAL::hunt) == nullptr) {
        return;
    }
    if (quantap_audio_hunt_egress_gated() == 0) {
        if (!marshal) {
            halPauseHoldThawFIR(slot);
            return;
        }
        slot->pauseHoldFreezeWant.store(0, std::memory_order_release);
        int32_t idleFreeze = 0;
        if (slot->pauseHoldFreezeQueued.compare_exchange_strong(idleFreeze, 1, std::memory_order_acq_rel)) {
            if (queueOnControlLoop(slot, pauseHoldFreezeEntry) == 0) {
                slot->pauseHoldFreezeQueued.store(0, std::memory_order_release);
            }
        }
        return;
    }
    if (!marshal) {
        halPauseHoldFreezeFIR(slot);
    }
    int32_t idle = static_cast<int32_t>(PauseHoldPhase::kIdle);
    if (!slot->pauseHoldPhase.compare_exchange_strong(
            idle, static_cast<int32_t>(PauseHoldPhase::kQueued), std::memory_order_acq_rel)) return;
    const auto entry = [](void* raw) -> int32_t {
        auto* queued = static_cast<Slot*>(raw);
        queued->pauseHoldPhase.store(static_cast<int32_t>(PauseHoldPhase::kIdle), std::memory_order_release);
        if (quantap_audio_hunt_egress_gated() != 0) {
            halPauseHoldFreezeFIR(queued);
        }
        (void)halPauseHoldReopen(queued);
        return 0;
    };
    if (queueOnControlLoop(slot, entry) == 0) {
        slot->pauseHoldPhase.store(static_cast<int32_t>(PauseHoldPhase::kIdle), std::memory_order_release);
    }
}

} // namespace sourcesink
} // namespace quantap
