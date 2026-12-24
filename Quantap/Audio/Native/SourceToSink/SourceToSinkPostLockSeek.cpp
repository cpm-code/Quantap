#include "SourceToSinkPostLockSeek.hpp"
#include "SourceToSinkClockTest.h"
#include "DACAUHALDoor.h"
#include "DACDeadline.h"
#include "LocalDACProgramInternal.hpp"
#include "MusicAutomationDoor.h"
#include "MusicPostLockDoor.h"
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
#include "KeepLeaveDoor.h"
#include "MixClockControl.h"
#include "MixPlaybackDoor.h"
#include "GridHuntListen.h"
#include "PCMRingDoor.h"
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
#include "TapHALDoor.h"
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
    if (slot == nullptr || slot->postLockClockArmed != 0 || handoffNeedsClockHop(slot) == 0) {
        return 1;
    }
    if (halSetOutputClock(slot, halEgressRate(slot)) == 0) {
        return 0;
    }
    slot->postLockClockArmed = 1;
    handoffRefreshPhysical(slot);
    return 1;
}

void handoffClearPostLockClockArmed(Slot* slot) {
    if (slot != nullptr) {
        slot->postLockClockArmed = 0;
    }
}

} // namespace sourcesink
} // namespace quantap

extern "C" int32_t quantap_sourcesink_sleep_stop_entry(void* raw);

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
    for (;;) {
        if (slot->cancel.load(std::memory_order_acquire) != 0) {
            slot->job = Job::kStop;
            slot->sub = JobSub::kInit;
            stopStep(slot);
            return;
        }
        if (slot->control != nullptr && slot->control->isVirtual()) {
            finish(slot);
            return;
        }
        switch (slot->sub) {
        case JobSub::kInit:
            slot->silentNudgeCount = 0;
            slot->lastSilentNudgeNs = 0;
            halStealDefault(slot);
            if (preparePlan(slot) == 0) {
                slot->playing = 0;
                finish(slot);
                return;
            }
            slot->opIndex = 0;
            slot->opSub = OpSub::kEntry;
            slot->sub = JobSub::kAdvance;
            break;
        case JobSub::kAdvance:
            if (slot->opIndex >= slot->plan.count) {
                finish(slot);
                return;
            }
            slot->sub = JobSub::kRunOp;
            break;
        case JobSub::kRunOp: {
            const Yield yield = runOp(slot);
            if (yield == Yield::kPaused) {
                return;
            }
            if (yield == Yield::kStop) {
                slot->playing = 0;
                finish(slot);
                return;
            }
            if (yield == Yield::kOpDone) {
                slot->opIndex += 1;
                slot->opSub = OpSub::kEntry;
                slot->sub = JobSub::kAdvance;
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
    auto* path = slot->hal.path;
    Facts& facts = slot->facts;
    if (path == nullptr) {
        facts.confirmWindows = 0;
        facts.confirmBits = 0;
        facts.slidingOn = 0;
        facts.slidingOff = 0;
        facts.slidingBuilding = 0;
        facts.musicRunningOutput = 0;
        const int atStart = facts.gridPhase == quantapTrackRatePhaseHunting ? 1 : 0;
        slot->sourceDepthHeld24 = quantap_source_depth_held24(
            slot->playing, atStart, slot->sourceDepthHeld24, 0);
        publishHuntLock(slot);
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
    slot->sourceDepthHeld24 = quantap_source_depth_held24(
        slot->playing, atStart, slot->sourceDepthHeld24, facts.confirmBits);
    const int shown = quantap_source_depth_for_play(
        slot->playing, atStart, slot->sourceDepthHeld24, facts.confirmBits);
    if (shown >= 16) {
        facts.sourceBits = shown;
    } else if (facts.sourceBits < 16) {
        facts.sourceBits = 24;
    }
    if (slot->hal.hunt != nullptr) {
        auto* hunt = slot->hal.hunt;
        facts.huntArmed = quantap_grid_hunt_is_armed(hunt) != 0 ? 1 : 0;
        facts.aliveWindows = quantap_grid_hunt_alive_windows(hunt);
    } else {
        facts.huntArmed = 0;
    }
    // Music IO must stay live while Start is playing or confirm windows reset.
    facts.musicRunningOutput = halProbeMusicIsRunningOutput(slot);
    quantap_tap_path_set_hunt_music_io(path, facts.musicRunningOutput);
    publishHuntLock(slot);
    const int prepared = slot->preparedMusicBits.load(std::memory_order_acquire);
    if (facts.gridPhase == quantapTrackRatePhasePlaying &&
        prepared >= 16 &&
        prepared < 24 &&
        facts.confirmBits > prepared) {
        halQueueSameRateDepthPromote(slot);
    }
}

void halPromoteSameRateDepthIfNeeded(Slot* slot) {
    if (slot == nullptr || (slot->hal.path == nullptr && slot->hal.deadline == nullptr) ||
        slot->liveRateHandoff != 0 || slot->job == Job::kStart || slot->job == Job::kStop) {
        return;
    }
    if (slot->facts.gridPhase != quantapTrackRatePhasePlaying) {
        return;
    }
    const int prepared = slot->preparedMusicBits.load(std::memory_order_acquire);
    if (prepared < 16 || prepared >= 24) {
        return;
    }
    auto* path = slot->hal.path;
    const int confirmBits = path != nullptr ? quantap_tap_path_sliding_confirm_bits(path) : 0;
    const int nextBits = confirmBits >= 16 ? confirmBits : slot->facts.confirmBits;
    if (nextBits <= prepared) {
        return;
    }
    slot->facts.confirmBits = nextBits;
    slot->sourceDepthHeld24 = quantap_source_depth_held24(
        slot->playing, 0, slot->sourceDepthHeld24, nextBits);
    const int shown = quantap_source_depth_for_play(
        slot->playing, 0, slot->sourceDepthHeld24, nextBits);
    if (shown >= 16) {
        slot->facts.sourceBits = shown;
    }
    (void)halEgressNewGeneration(slot, "depth-promote");
    if (slot->settings.dspOn != 0 && halDSPNeedsConfigure(slot) != 0) {
        if (halConfigureDSP(slot) == 0) {
            if (slot->hal.deadline != nullptr) {
                quantap_dac_deadline_set_egress_accepting(
                    slot->hal.deadline, 0);
            }
            return;
        }
    } else {
        halPrepare(slot);
    }
    if (slot->playing != 0 && slot->hal.deadline != nullptr) {
        quantap_dac_deadline_set_egress_accepting(
            slot->hal.deadline, halMayAcceptEgress(slot));
    }
    quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentHunt,
                            "play depth promote rate=%.0f %d->%d",
                            slot->parkHz, prepared, nextBits);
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
        quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentHunt, "grid-hunt wake-audio kick park=%.0f", slot->parkHz);
        quantap_grid_hunt_apply_disarm(slot->hal.hunt);
    }
}

} // namespace sourcesink
} // namespace quantap

namespace quantap {
namespace sourcesink {

void dropArm(QuantapControl* control) {
    Slot* slot = find(control);
    if (slot == nullptr || slot->pendingKick == 0) {
        return;
    }
    slot->pendingKick = 0;
    if (slot->job == Job::kIdle) {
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
    const int keepFill = quantap::sourcesink::slotKeepsOpeningFill(slot);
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

static bool stopAndDestroySyntheticFeed(quantap::sourcesink::Slot* slot) {
    if (slot->hal.syntheticFeed == nullptr) {
        return false;
    }
    auto* prev = slot->hal.syntheticFeed;
    slot->hal.syntheticFeed = nullptr;
    slot->hal.syntheticSampleRate = 0;
    quantap_synthetic_tap_feed_stop(prev);
    quantap_synthetic_tap_feed_destroy(prev);
    return true;
}

static void restorePreSyntheticUpstreamSource(quantap::sourcesink::Slot* slot) {
    using namespace quantap::sourcesink;
    if (slot == nullptr || slotUpstreamSource(slot) != UpstreamSource::kSyntheticTest) {
        return;
    }
    const auto prev = slot->preSyntheticUpstreamSource.load(std::memory_order_acquire);
    const auto restore = prev == static_cast<int32_t>(UpstreamSource::kFile)
                             ? UpstreamSource::kFile
                             : UpstreamSource::kMusicTap;
    halSetUpstreamSource(slot, restore);
}

int32_t quantap_source_to_sink_begin_synthetic_tap(
    const float* left,
    const float* right,
    int32_t frames,
    double sampleRate) {
    using namespace quantap::sourcesink;
    if (left == nullptr || right == nullptr || frames <= 0 ||
        !std::isfinite(sampleRate) || sampleRate < quantap_pcm_min_rate()) {
        return 0;
    }
    Slot* slot = live();
    if (slot == nullptr) {
        slot = sourceToSinkSlotForMixSet();
    }
    if (slot == nullptr || slot->hal.path == nullptr) {
        return 0;
    }
    constexpr int32_t kCallbackFrames = 512;
    QuantapSyntheticTapFeed* feed = quantap_synthetic_tap_feed_create(frames, kCallbackFrames);
    if (feed == nullptr) {
        return 0;
    }
    if (quantap_synthetic_tap_feed_load(feed, left, right, frames) == 0) {
        quantap_synthetic_tap_feed_destroy(feed);
        return 0;
    }
    (void)stopAndDestroySyntheticFeed(slot);
    if (const auto prev = slotUpstreamSource(slot); prev != UpstreamSource::kSyntheticTest) {
        slot->preSyntheticUpstreamSource.store(static_cast<int32_t>(prev), std::memory_order_release);
    }
    halSetUpstreamSource(slot, UpstreamSource::kSyntheticTest);
    auto* path = slot->hal.path;
    slot->hal.syntheticFeed = feed;
    slot->hal.syntheticSampleRate = sampleRate;
    if (quantap_tap_path_set_input_source(path, 1) != 0) {
        slot->hal.syntheticFeed = nullptr;
        slot->hal.syntheticSampleRate = 0;
        quantap_synthetic_tap_feed_destroy(feed);
        restorePreSyntheticUpstreamSource(slot);
        return 0;
    }
    quantap_tap_path_disarm_egress_hold(path);
    (void)quantap::sourcesink::halEgressNewGeneration(slot, "synthetic-tap-begin");
    quantap::sourcesink::halPublish(slot);
    if (auto* run = slot->hal.dspRun) {
        quantap_dsp_run_set_ingest(run, 1);
    }
    if (auto* deadline = slot->hal.deadline) {
        quantap_dac_deadline_set_live(deadline, 1);
        const int open = quantap::sourcesink::halMayAcceptEgress(slot);
        quantap_dac_deadline_set_egress_accepting(deadline, open);
    }
    if (quantap_synthetic_tap_feed_start(feed, path, sampleRate, kCallbackFrames, 0) == 0) {
        slot->hal.syntheticFeed = nullptr;
        slot->hal.syntheticSampleRate = 0;
        (void)quantap_tap_path_set_input_source(path, 0);
        if (auto* run = slot->hal.dspRun) {
            quantap_dsp_run_set_ingest(run, 0);
        }
        if (auto* deadline = slot->hal.deadline) {
            quantap_dac_deadline_set_live(deadline, 0);
            quantap_dac_deadline_set_egress_accepting(deadline, 0);
        }
        quantap::sourcesink::halPublish(slot);
        quantap_synthetic_tap_feed_destroy(feed);
        restorePreSyntheticUpstreamSource(slot);
        return 0;
    }
    return 1;
}

void quantap_source_to_sink_end_synthetic_tap(void) {
    quantap::sourcesink::Slot* slot = quantap::sourcesink::live();
    if (slot == nullptr) {
        slot = sourceToSinkSlotForMixSet();
    }
    if (slot == nullptr) {
        return;
    }
    (void)stopAndDestroySyntheticFeed(slot);
    restorePreSyntheticUpstreamSource(slot);
    if (auto* path = slot->hal.path) {
        (void)quantap_tap_path_set_input_source(path, 0);
        (void)quantap::sourcesink::halEgressNewGeneration(slot, "synthetic-tap-end");
        quantap::sourcesink::halPublish(slot);
    }
}

namespace quantap {
namespace sourcesink {

void halStopSyntheticFeed(Slot* slot) {
    (void)stopAndDestroySyntheticFeed(slot);
}

void muteHoldBeforeStop(Slot* slot) {
    if (slot->hal.deadline != nullptr) {
        auto* dead = slot->hal.deadline;
        quantap_dac_deadline_snap_gain(dead, 0.f);
        quantap_dac_deadline_set_egress_accepting(dead, 0);
    }
}

void halStopIngest(Slot* slot) {
    muteHoldBeforeStop(slot);
    slot->playing = 0;
    halResetPostLockRestartState(slot, false);
    quantap_hunt_identity_clear_notify_action();
    slotClearOpeningFill(slot);
    if (stopAndDestroySyntheticFeed(slot) && slot->hal.path != nullptr) {
        (void)quantap_tap_path_set_input_source(slot->hal.path, 0);
    }
    if (slot->hal.path != nullptr) {
        quantap_tap_path_disarm_egress_hold(slot->hal.path);
        halPublish(slot);
    }
    if (auto* run = slot->hal.dspRun) {
        quantap_dsp_run_set_ingest(run, 0);
        quantap_dsp_run_request_reset(run);
    }
    if (slot->hal.deadline != nullptr) {
        quantap_dac_deadline_set_egress_accepting(slot->hal.deadline, 0);
        quantap_dac_deadline_set_live(slot->hal.deadline, 0);
    }
    (void)halEgressNewGeneration(slot, "stop");
    (void)halStopRunningAU(slot);
}

int halStopTapIO(Slot* slot) {
    if (slot == nullptr || slot->hal.proc == nullptr || slot->hal.aggregate == 0) {
        return 1;
    }
    if (quantap_tap_device_stop(slot->hal.aggregate, slot->hal.proc) != noErr &&
        quantap_tap_device_stop(slot->hal.aggregate, slot->hal.proc) != noErr) {
        return 0;
    }
    if (quantap_tap_destroy_io_proc(slot->hal.aggregate, slot->hal.proc) != noErr &&
        quantap_tap_destroy_io_proc(slot->hal.aggregate, slot->hal.proc) != noErr) {
        return 0;
    }
    slot->hal.proc = nullptr;
    return 1;
}

bool halTeardownMusicTapUpstream(Slot* slot) {
    if (slot == nullptr) {
        return true;
    }
    quantap_timing_bind_handoff(nullptr);
    bool tapStopped = true;
    if (slot->hal.proc != nullptr && slot->hal.aggregate != 0) {
        quantap_timing_health_detach(slot->hal.aggregate);
        quantap_tap_path_unbind_timing_io(slot->hal.path);
        QuantapTapHandoff* handoff = nullptr;
        {
            std::lock_guard<std::mutex> lock(gTapPathMu);
            handoff = slot->hal.handoff;
            slot->hal.handoff = nullptr;
        }
        quantap_tap_handoff_retire(handoff);
        if (halStopTapIO(slot) == 0) {
            std::lock_guard<std::mutex> lock(gTapPathMu);
            slot->hal.handoff = handoff;
            tapStopped = false;
        } else {
            quantap_tap_handoff_finish_destroy(handoff);
        }
    }
    if (!tapStopped) {
        halRestoreDefault(slot);
        return false;
    }
    if (slot->hal.path != nullptr) {
        quantap_tap_path_set_grid_hunt(
            slot->hal.path, nullptr, nullptr, nullptr, nullptr);
        QuantapTapPath* path = nullptr;
        {
            std::lock_guard<std::mutex> lock(gTapPathMu);
            path = slot->hal.path;
            slot->hal.path = nullptr;
            slot->spectrumArmedPath = nullptr;
        }
        quantap_tap_path_destroy(path);
    }
    QuantapGridHunt* hunt = nullptr;
    {
        std::lock_guard<std::mutex> lock(gTapPathMu);
        hunt = slot->hal.hunt;
        slot->hal.hunt = nullptr;
    }
    quantap_grid_hunt_destroy(hunt);
    if (slot->hal.aggregateDict != nullptr) {
        CFRelease(slot->hal.aggregateDict);
        slot->hal.aggregateDict = nullptr;
    }
    if (slot->hal.description != nullptr) {
        CFRelease(slot->hal.description);
        slot->hal.description = nullptr;
    }
    if (slot->hal.aggregate != 0) {
        quantap_tap_destroy_aggregate(slot->hal.aggregate);
    }
    if (slot->hal.tap != 0) {
        quantap_tap_destroy_process_tap(slot->hal.tap);
    }
    slot->hal.tap = 0;
    slot->hal.aggregate = 0;
    slot->hal.ioArmed = 0;
    slot->hal.pid = 0;
    slot->hal.process = 0;
    slot->hal.monitorMixParked = 0;
    slot->hal.musicGraphKicked = 0;
    slot->facts.lockedHz = 0;
    slot->facts.gridPhase = 0;
    slot->facts.confirmBits = 0;
    slot->pubLockedHz.store(0, std::memory_order_release);
    slot->pubGridPhase.store(0, std::memory_order_release);
    halRestoreDefault(slot);
    return true;
}

void halRelease(Slot* slot) {
    halStopFileFeeder();
    halStopIngest(slot);
    const bool tapStopped = halTeardownMusicTapUpstream(slot);
    // Always tear down DSP, unhog/destroy Local DAC, and restore default output even if tap IO stop failed.
    if (tapStopped) {
        halTeardownDSP(slot);
    }
    halTeardownDACOutput(slot, true);
    if (!tapStopped) {
        halRestoreDefault(slot);
        return;
    }
    QuantapPCMRing* egressRing = nullptr;
    QuantapPCMRing* ingressRing = nullptr;
    {
        std::lock_guard<std::mutex> lock(gTapPathMu);
        egressRing = slot->hal.egressRing;
        slot->hal.egressRing = nullptr;
        ingressRing = slot->hal.ingressRing;
        slot->hal.ingressRing = nullptr;
    }
    quantap_pcm_ring_storage_destroy(egressRing);
    quantap_pcm_ring_storage_destroy(ingressRing);
    // After mute, IO stop, and unhog — not while DAC is still live.
    halRestoreDefault(slot);
}

} // namespace sourcesink
} // namespace quantap
