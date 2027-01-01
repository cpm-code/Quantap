#include "SourceToSinkPostLockSeek.hpp"
#include "DSPBlockXInternal.h"
#include "SourceToSinkClockTest.h"
#include "DACAUHALBridge.h"
#include "DACDeadline.h"
#include "LocalDACProgramInternal.hpp"
#include "MusicAutomationBridge.h"
#include "MusicPostLockBridge.h"
#include "SourceToSink.h"
#include "PolicyTables.h"
#include "QuantapNow.h"
#include "QuantapRTLog.h"
#include "SessionExecutionPlayPath.h"
#include "TapPath.h"
#include <CoreAudio/CoreAudio.h>
#include "SourceToSinkInternal.hpp"
#include "ControlLoop.hpp"
#include "PolicyTablesSourceToSink.h"
#include "SourceToSinkStartInternal.hpp"
#include "AudioDeadlinePolicy.h"
#include "KeepLeaveBridge.h"
#include "MixClockControl.h"
#include "MixPlaybackBridge.h"
#include "GridHuntListen.h"
#include "PCMRingBridge.h"
#include "DSPBlock.h"
#include "TrackRateNotify.h"
#include "SourceToSinkControl.hpp"
#include <cmath>
#include <sched.h>
#include <time.h>
#include "AudioDeadlineShared.h"
#include "PCMFanoutRT.h"
#include "SyntheticTapFeed.h"
#include "DACControl.h"
#include "DACQuitClose.h"
#include "TapHALBridge.h"
#include "TapPathHandoff.h"
#include "AudioTimingAcc.hpp"
#include <atomic>

namespace quantap {
namespace sourcesink {
double handoffClockHz(const Slot* slot) {
    return slot->hal.physicalHz >= quantap_pcm_min_rate() ? slot->hal.physicalHz : slot->hal.clientHz;
}

void handoffRefreshPhysical(Slot* slot) {
    if (slot == nullptr || slot->hal.output == 0) {
        return;
    }
    QuantapPhysicalASBD physical{};
    if (quantap::dacprog::readFirstPhysical(slot->hal.output, &physical) != 0) {
        halNotePhysical(slot, physical);
    }
}

int handoffStopUninitAU(Slot* slot) {
    if (slot == nullptr || slot->hal.unit == nullptr) {
        return 1;
    }
    auto* unit = slot->hal.unit;
    if (halStopRunningAU(slot) == 0) {
        return 0;
    }
    return halUninitAU(unit);
}

int handoffNeedsClockHop(const Slot* slot) {
    if (slot == nullptr) {
        return 0;
    }
    const double egress = halEgressRate(slot);
    return (quantap_sourcesink_live_rate_handoff_should_set_nominal(handoffClockHz(slot), egress) != 0 &&
            quantap_sourcesink_may_program_dac(slot->facts.lockedHz) != 0)
               ? 1
               : 0;
}

int handoffProgramClockIfNeeded(Slot* slot) {
    MusicTapSourceState* m = musicStateIf(slot);
    if (m == nullptr || m->postLockClockArmed != 0 || handoffNeedsClockHop(slot) == 0) return 1;
    if (halSetOutputClock(slot, halEgressRate(slot)) == 0) return 0;
    m->postLockClockArmed = 1;
    handoffRefreshPhysical(slot);
    return 1;
}

void handoffClearPostLockClockArmed(Slot* slot) {
    if (MusicTapSourceState* m = musicStateIf(slot)) m->postLockClockArmed = 0;
}

} // namespace sourcesink
} // namespace quantap

namespace quantap {
namespace sourcesink {

int postSleepStop(Slot* slot) {
    if (slot == nullptr || slot->control == nullptr) return 0;
    if (slot->power.stopPosted() != 0) return 1;
    const bool canBackoff = slot->loop != nullptr &&
                            slot->loop->mode() == quantap::control::ControlLoop::Mode::kThreaded &&
                            !slot->loop->isLoopThread();
    const int maxAttempts = canBackoff ? 32 : 8;
    for (int attempt = 0; attempt < maxAttempts; ++attempt) {
        if (quantap_control_post_run_detached(slot->control, quantap_sourcesink_sleep_stop_entry, slot) != 0) {
            slot->power.markStopPosted();
            return 1;
        }
        if (canBackoff) {
            if (attempt < 16) {
                sched_yield();
            } else {
                const timespec ts{0, 250000};
                nanosleep(&ts, nullptr);
            }
        }
    }
    quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentMusic, "play sleep-stop dropped: queue full");
    return 0;
}

void noteSystemPower(Slot* slot, int asleep) {
    if (slot == nullptr) {
        return;
    }
    if (asleep != 0) {
        slot->power.enterSleep();
        QuantapDACDeadline* deadline = nullptr;
        {
            std::lock_guard<std::mutex> lock(gTapPathMu);
            deadline = slot->hal.deadline;
            if (deadline != nullptr) {
                quantap_dac_deadline_retain(deadline);
            }
        }
        if (deadline != nullptr) {
            quantap_dac_deadline_set_egress_accepting(deadline, 0);
            quantap_dac_deadline_release(deadline);
        }
        (void)postSleepStop(slot);
        return;
    }
    slot->power.beginWake();
    if (slot->power.stopPosted() == 0) {
        (void)postSleepStop(slot);
    }
    if (quantap_sourcesink_sleep_wake_clears_stop(slot->power.stopRan()) != 0) {
        slot->power.clearSleepStop();
    }
}

} // namespace sourcesink
} // namespace quantap

extern "C" int quantap_sourcesink_sleep_wake_clears_stop(int stopRan) {
    return stopRan != 0 ? 1 : 0;
}

extern "C" int32_t quantap_sourcesink_sleep_stop_entry(void* raw) {
    auto* slot = static_cast<quantap::sourcesink::Slot*>(raw);
    if (slot == nullptr) {
        return 0;
    }
    // Set again so a Start that cleared the flag before this queued Stop still ends stopped.
    slot->power.forceSleepStop();
    quantap::sourcesink::clearDeviceChangeResumeOnStop(slot);
    quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentMusic,
                            "play sleep-stop asleep=%d stopped=1",
                            slot->power.asleep());
    if (quantap::sourcesink::slotUpstreamSource(slot) == quantap::sourcesink::UpstreamSource::kFile) {
        quantap::sourcesink::halStopFileForPowerSleep(slot);
        slot->power.markStopRan();
        if (slot->power.asleep() == 0 &&
            quantap_sourcesink_sleep_wake_clears_stop(1) != 0) {
            slot->power.clearSleepStop();
        }
        return 0;
    }
    if (quantap::sourcesink::postStop(slot) == 0) {
        slot->power.clearStopPosted();
        return 0;
    }
    slot->power.markStopRan();
    if (slot->power.asleep() == 0 &&
        quantap_sourcesink_sleep_wake_clears_stop(1) != 0) {
        slot->power.clearSleepStop();
    }
    return 0;
}

namespace quantap {
namespace sourcesink {

Yield halStartRenderer(Slot* slot) {
    return startRenderer(slot);
}

void clearSleepStopForStart(Slot* slot) {
    if (slot == nullptr || slot->cancel.load(std::memory_order_acquire) != 0) {
        return;
    }
    slot->power.clearSleepStop();
}

void clearDeviceChangeResumeForStart(Slot* slot) {
    if (slot == nullptr || slot->cancel.load(std::memory_order_acquire) != 0) {
        return;
    }
    const int pending = slot->resumeAfterDeviceChange.exchange(0, std::memory_order_acq_rel);
    if (pending != 0) {
        quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentDAC, "play resume device=%u", (unsigned)slot->hal.unitDevice);
    }
}

void startStep(Slot* slot) {
    clearSleepStopForStart(slot);
    clearDeviceChangeResumeForStart(slot);
    SlotJobState& ls = slotLoopState(slot);
    MusicTapSourceState* m = musicStateIf(slot);
    for (;;) {
        if (slot->cancel.load(std::memory_order_acquire) != 0) {
            ls.job = Job::kStop;
            ls.sub = JobSub::kInit;
            stopStep(slot);
            return;
        }
        if (slot->control != nullptr && slot->control->isVirtual()) {
            finish(slot);
            return;
        }
        switch (ls.sub) {
        case JobSub::kInit:
            if (m != nullptr) {
                m->silentNudgeCount = 0;
                m->lastSilentNudgeNs = 0;
            }
            halStealDefault(slot);
            if (preparePlan(slot) == 0) {
                ls.playing = 0;
                finish(slot);
                return;
            }
            ls.opIndex = 0;
            ls.opSub = OpSub::kEntry;
            ls.sub = JobSub::kAdvance;
            break;
        case JobSub::kAdvance:
            if (ls.opIndex >= slot->plan.count) {
                finish(slot);
                return;
            }
            ls.sub = JobSub::kRunOp;
            break;
        case JobSub::kRunOp: {
            const Yield yield = runOp(slot);
            if (yield == Yield::kPaused) return;
            if (yield == Yield::kStop) {
                ls.playing = 0;
                finish(slot);
                return;
            }
            if (yield == Yield::kOpDone) {
                ls.opIndex += 1;
                ls.opSub = OpSub::kEntry;
                ls.sub = JobSub::kAdvance;
            }
            break;
        }
        }
    }
}

} // namespace sourcesink
} // namespace quantap

namespace quantap {
namespace sourcesink {

void halPublishSourceFacts(Slot* slot) {
    auto pathRef = retainHALPointer<QuantapTapPath, quantap_tap_path_retain, quantap_tap_path_release>(slot, &HAL::path);
    auto* path = pathRef.get();
    Facts& facts = slot->facts;
    auto& ls = slotLoopState(slot);
    if (path == nullptr) {
        facts.confirmWindows = 0;
        facts.confirmBits = 0;
        facts.slidingOn = 0;
        facts.slidingOff = 0;
        facts.slidingBuilding = 0;
        facts.musicRunningOutput = 0;
        const int atStart = facts.gridPhase == quantapTrackRatePhaseHunting ? 1 : 0;
        ls.sourceDepthHeld24 = quantap_source_depth_held24(ls.playing, atStart, ls.sourceDepthHeld24, 0);
        publishHuntLock(slot);
        publishSourceChromeSnapshot(slot);
        return;
    }
    QuantapTapSlidingStatus slide{};
    quantap_tap_path_sliding_status(path, &slide);
    facts.confirmWindows = slide.confirmWindows;
    facts.confirmBits = quantap_tap_path_sliding_confirm_bits(path);
    facts.slidingOn = slide.on;
    facts.slidingOff = slide.off;
    facts.slidingBuilding = slide.building;
    const int atStart = facts.gridPhase == quantapTrackRatePhaseHunting ? 1 : 0;
    ls.sourceDepthHeld24 = quantap_source_depth_held24(ls.playing, atStart, ls.sourceDepthHeld24, facts.confirmBits);
    const int shown = quantap_source_depth_for_play(ls.playing, atStart, ls.sourceDepthHeld24, facts.confirmBits);
    if (shown >= 16) {
        facts.sourceBits = shown;
    } else if (facts.sourceBits < 16) {
        facts.sourceBits = 24;
    }
    {
        std::lock_guard<std::mutex> lock(gTapPathMu);
        if (slot->hal.hunt != nullptr) {
            facts.huntArmed = quantap_grid_hunt_is_armed(slot->hal.hunt) != 0 ? 1 : 0;
            facts.aliveWindows = quantap_grid_hunt_alive_windows(slot->hal.hunt);
        } else {
            facts.huntArmed = 0;
        }
    }
    // Music IO must stay live while Start is playing or confirm windows reset.
    facts.musicRunningOutput = halProbeMusicIsRunningOutput(slot);
    quantap_tap_path_set_hunt_music_io(path, facts.musicRunningOutput);
    publishHuntLock(slot);
    publishSourceChromeSnapshot(slot);
    const int prepared = slot->preparedMusicBits.load(std::memory_order_acquire);
    if (facts.gridPhase == quantapTrackRatePhasePlaying &&
        prepared >= 16 &&
        prepared < 24 &&
        facts.confirmBits > prepared) {
        halQueueSameRateDepthPromote(slot);
    }
}

void halPromoteSameRateDepthIfNeeded(Slot* slot) {
    if (slot == nullptr || (slot->hal.path == nullptr && slot->hal.deadline == nullptr)) return;
    auto& ls = slotLoopState(slot);
    const MusicTapSourceState* m = musicStateIf(slot);
    if ((m != nullptr && m->liveRateHandoff != 0) || ls.job == Job::kStart || ls.job == Job::kStop) return;
    if (slot->facts.gridPhase != quantapTrackRatePhasePlaying) return;
    const int prepared = slot->preparedMusicBits.load(std::memory_order_acquire);
    if (prepared < 16 || prepared >= 24) return;
    auto* path = slot->hal.path;
    const int confirmBits = path != nullptr ? quantap_tap_path_sliding_confirm_bits(path) : 0;
    const int nextBits = confirmBits >= 16 ? confirmBits : slot->facts.confirmBits;
    if (nextBits <= prepared) return;
    slot->facts.confirmBits = nextBits;
    ls.sourceDepthHeld24 = quantap_source_depth_held24(ls.playing, 0, ls.sourceDepthHeld24, nextBits);
    const int shown = quantap_source_depth_for_play(ls.playing, 0, ls.sourceDepthHeld24, nextBits);
    if (shown >= 16) slot->facts.sourceBits = shown;
    (void)halEgressNewGeneration(slot, "depth-promote");
    if (slot->settings.dspOn != 0 && halLocalDACWaitingForDevice(slot) == 0 && halDSPNeedsConfigure(slot) != 0) {
        if (halConfigureDSP(slot) == 0) {
            if (slot->hal.deadline != nullptr) quantap_dac_deadline_set_egress_accepting(slot->hal.deadline, 0);
            return;
        }
    } else {
        halPrepare(slot);
    }
    if (ls.playing != 0 && slot->hal.deadline != nullptr) {
        quantap_dac_deadline_set_egress_accepting(slot->hal.deadline, halMayAcceptEgress(slot));
    }
    quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentHunt,
                            "play depth promote rate=%.0f %d->%d", ls.parkHz, prepared, nextBits);
}

void halQueueSameRateDepthPromote(Slot* slot) {
    if (slot == nullptr || slot->control == nullptr) {
        return;
    }
    int32_t idle = 0;
    if (!slot->depthPromoteQueued.compare_exchange_strong(
            idle, 1, std::memory_order_acq_rel)) {
        return;
    }
    const auto entry = [](void* raw) -> int32_t {
        auto* queued = static_cast<Slot*>(raw);
        queued->depthPromoteQueued.store(0, std::memory_order_release);
        halPromoteSameRateDepthIfNeeded(queued);
        return 0;
    };
    if (queueOnControlLoop(slot, entry) == 0) {
        slot->depthPromoteQueued.store(0, std::memory_order_release);
    }
}

double halHuntResweepHz(const QuantapGridHuntDecision& decision) {
    if (decision.silent != 0 || decision.musicIO == 0) {
        return 0;
    }
    return quantap_grid_hunt_next_candidate(0, quantap_grid_hunt_mask_insert(0, decision.candidateHz));
}

void halHuntWaitAudioKick(Slot* slot) {
    if (slot->huntWaitAudio.load() != 0 && slot->hal.hunt != nullptr) {
        quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentHunt, "grid-hunt wake-audio kick park=%.0f", slotLoopState(slot).parkHz);
        quantap_grid_hunt_apply_disarm(slot->hal.hunt);
    }
}

} // namespace sourcesink
} // namespace quantap

namespace quantap {
namespace sourcesink {

void dropArm(QuantapControl* control) {
    Slot* slot = find(control);
    if (slot == nullptr || slotPendingKick(slot) == 0) return;
    setPendingKick(slot, 0);
    if (isOnControlLoop(slot) && slotLoopState(slot).job == Job::kIdle) {
        slot->busy.store(0, std::memory_order_release);
    }
}

void unbind(QuantapControl* control) {
    unbindSlot(control);
}

int resolveAppliedMultiplier(const QuantapControlSessionPayload& payload) {
    if (payload.dspOn == 0) {
        return payload.multiplier > 1 ? payload.multiplier : 1;
    }
    const int mode = payload.multiplier;
    if (mode == 1) {
        return 1;
    }
    const double native = payload.endpointRate >= quantap_pcm_min_rate()
                              ? payload.endpointRate
                              : kPCMMinRate;
    const double dacMax = static_cast<double>(payload.dacMaxRateHz);
    if (dacMax < quantap_pcm_min_rate()) {
        return mode >= 2 ? mode : 2;
    }
    // Auto takes the largest L under the DAC max; manual L is capped to it.
    const int ceiling = mode >= 2 ? mode : 16;
    static const int kAllowed[] = {2, 4, 8, 16};
    int best = 1;
    for (int L : kAllowed) {
        if (L <= ceiling && native * static_cast<double>(L) <= dacMax + 0.5) {
            best = L;
        }
    }
    return best;
}

} // namespace sourcesink
} // namespace quantap

void quantap_source_to_sink_wipe_live_slot(const char* why) {
    quantap::sourcesink::Slot* slot = sourceToSinkSlotForMixSet();
    if (slot == nullptr) {
        return;
    }
    const int keepFill = quantap::sourcesink::isOffLoop(slot) ? 0 : quantap::sourcesink::slotKeepsOpeningFill(slot);
    quantap::sourcesink::RetainedRef<QuantapDSPRun, quantap_dsp_run_release> run;
    {
        std::lock_guard<std::mutex> lock(quantap::sourcesink::gTapPathMu);
        if (keepFill == 0) {
            run = quantap::sourcesink::retainFrom<QuantapDSPRun, quantap_dsp_run_retain, quantap_dsp_run_release>(slot->hal.dspRun);
        }
        if (slot->hal.hunt != nullptr) quantap_grid_hunt_silence_egress(slot->hal.hunt);
    }
    if (run) quantap_dsp_run_request_reset(run.get());
    if (keepFill == 0) {
        (void)quantap::sourcesink::halEgressNewGeneration(slot, why != nullptr ? why : "wipe");
    }
}

void quantap_source_to_sink_wipe_play_path(const QuantapPlayPathWipe* wipe, const char* why) {
    const char* reason = why != nullptr ? why : "play-path wipe";
    QuantapPlayPathWipe rings{};
    if (wipe != nullptr) {
        rings = *wipe;
    }
    if (rings.fanout != nullptr) {
        quantap_fanout_begin_wipe_barrier(rings.fanout);
    }
    if (rings.silenceSlot != 0) {
        quantap_source_to_sink_wipe_live_slot(reason);
    } else if (quantap::sourcesink::Slot* slot = sourceToSinkSlotForMixSet()) {
        (void)quantap::sourcesink::halEgressNewGeneration(slot, reason);
    }
    if (rings.packRing != nullptr) {
        quantap_pcm_ring_storage_wipe(rings.packRing);
    }
    if (rings.httpRing != nullptr) {
        quantap_pcm_ring_storage_wipe(rings.httpRing);
    }
    if (rings.rendererRing != nullptr) {
        quantap_pcm_ring_storage_wipe(rings.rendererRing);
    }
    if (rings.fanout != nullptr) {
        quantap_fanout_end_wipe_barrier(rings.fanout);
    }
    if (rings.deadline != nullptr) {
        quantap_dac_deadline_reset_preroll(rings.deadline);
    }
}
