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
#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/IOKitLib.h>
#include <IOKit/IOMessage.h>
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

void handoffStopUninitAU(Slot* slot) {
    if (slot->hal.unit == nullptr) {
        return;
    }
    auto* unit = static_cast<AudioUnit>(slot->hal.unit);
    if (slot->hal.unitRunning != 0) {
        quantap_dac_auhal_stop(unit);
        slot->hal.unitRunning = 0;
        quantap_dac_deadline_unbind_timing(static_cast<QuantapDACDeadline*>(slot->hal.deadline));
    }
    quantap_dac_auhal_uninitialize(unit);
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

void handoffProgramClockIfNeeded(Slot* slot) {
    if (slot == nullptr || slot->postLockClockArmed != 0 || handoffNeedsClockHop(slot) == 0) {
        return;
    }
    halSetOutputClock(slot, halEgressRate(slot));
    slot->postLockClockArmed = 1;
    handoffRefreshPhysical(slot);
}

void handoffClearPostLockClockArmed(Slot* slot) {
    if (slot != nullptr) {
        slot->postLockClockArmed = 0;
    }
}

} // namespace sourcesink
} // namespace quantap

#if !defined(QUANTAP_TEST_HOOKS)
namespace quantap {
namespace sourcesink {
namespace power {

io_connect_t gPowerRoot = 0;

void systemPowerCallback(void*, io_service_t, natural_t messageType, void* argument) {
    const intptr_t note = (intptr_t)argument;
    if (messageType == kIOMessageCanSystemSleep) {
        IOAllowPowerChange(gPowerRoot, note);
        return;
    }
    if (messageType == kIOMessageSystemWillSleep) {
        quantap_sourcesink_note_system_power(1);
        IOAllowPowerChange(gPowerRoot, note);
        return;
    }
    if (messageType == kIOMessageSystemHasPoweredOn) {
        quantap_sourcesink_note_system_power(0);
    }
}

} // namespace power
} // namespace sourcesink
} // namespace quantap
#endif

extern "C" int32_t quantap_sourcesink_sleep_stop_entry(void* raw);

namespace quantap {
namespace sourcesink {

int postSleepStop(Slot* slot) {
    if (slot == nullptr || slot->control == nullptr) {
        return 0;
    }
    if (slot->sleepStopPosted.load(std::memory_order_acquire) != 0) {
        return 1;
    }
    for (int attempt = 0; attempt < 8; ++attempt) {
        if (quantap_control_post_run_detached(slot->control, quantap_sourcesink_sleep_stop_entry, slot) != 0) {
            slot->sleepStopPosted.store(1, std::memory_order_release);
            return 1;
        }
    }
    return 0;
}

void noteSystemPower(Slot* slot, int asleep) {
    if (slot == nullptr) {
        return;
    }
    if (asleep != 0) {
        slot->systemAsleep.store(1, std::memory_order_release);
        slot->sleepStop.store(1, std::memory_order_release);
        slot->sleepStopRan.store(0, std::memory_order_release);
        slot->sleepStopPosted.store(0, std::memory_order_release);
        if (auto* deadline = static_cast<QuantapDACDeadline*>(slot->hal.deadline)) {
            quantap_dac_deadline_set_egress_accepting(deadline, 0);
        }
        (void)postSleepStop(slot);
        return;
    }
    slot->systemAsleep.store(0, std::memory_order_release);
    if (slot->sleepStopPosted.load(std::memory_order_acquire) == 0) {
        (void)postSleepStop(slot);
    }
    if (quantap_sourcesink_sleep_wake_clears_stop(slot->sleepStopRan.load(std::memory_order_acquire)) != 0) {
        slot->sleepStop.store(0, std::memory_order_release);
    }
}

} // namespace sourcesink
} // namespace quantap

extern "C" int quantap_sourcesink_sleep_wake_clears_stop(int stopRan) {
    return stopRan != 0 ? 1 : 0;
}

extern "C" int quantap_sourcesink_power_notify_keep(int rootConnected, int portReady) {
    return (rootConnected != 0 && portReady != 0) ? 1 : 0;
}

extern "C" int32_t quantap_sourcesink_sleep_stop_entry(void* raw) {
    auto* slot = static_cast<quantap::sourcesink::Slot*>(raw);
    if (slot == nullptr) {
        return 0;
    }
    // Set again so a Start that cleared the flag before this queued Stop still ends stopped.
    slot->sleepStop.store(1, std::memory_order_release);
    quantap::sourcesink::clearDeviceChangeResumeOnStop(slot);
    quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentMusic,
                            "play sleep-stop asleep=%d stopped=1",
                            slot->systemAsleep.load(std::memory_order_acquire));
    if (quantap::sourcesink::postStop(slot) == 0) {
        slot->sleepStopPosted.store(0, std::memory_order_release);
        return 0;
    }
    slot->sleepStopRan.store(1, std::memory_order_release);
    if (slot->systemAsleep.load(std::memory_order_acquire) == 0 &&
        quantap_sourcesink_sleep_wake_clears_stop(1) != 0) {
        slot->sleepStop.store(0, std::memory_order_release);
    }
    return 0;
}

extern "C" void quantap_sourcesink_note_system_power(int asleep) {
    quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentMusic, "play power asleep=%d", asleep != 0 ? 1 : 0);
    quantap::sourcesink::noteSystemPower(quantap::sourcesink::live(), asleep);
}

extern "C" void quantap_sourcesink_install_system_power_notify(void) {
#if !defined(QUANTAP_TEST_HOOKS)
    static int installed = 0;
    if (installed != 0) {
        return;
    }
    IONotificationPortRef port = nullptr;
    io_object_t notifier = 0;
    using quantap::sourcesink::power::gPowerRoot;
    using quantap::sourcesink::power::systemPowerCallback;
    gPowerRoot = IORegisterForSystemPower(nullptr, &port, systemPowerCallback, &notifier);
    if (quantap_sourcesink_power_notify_keep(gPowerRoot != 0 ? 1 : 0, port != nullptr ? 1 : 0) == 0) {
        if (notifier != 0) {
            IOObjectRelease(notifier);
        }
        if (port != nullptr) {
            IONotificationPortDestroy(port);
        }
        if (gPowerRoot != 0) {
            IOServiceClose(gPowerRoot);
            gPowerRoot = 0;
        }
        quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentMusic, "play power register-fail");
        return;
    }
    installed = 1;
    CFRunLoopAddSource(CFRunLoopGetMain(), IONotificationPortGetRunLoopSource(port), kCFRunLoopCommonModes);
#endif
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
    slot->sleepStop.store(0, std::memory_order_release);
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
            slot->sub = 0;
            stopStep(slot);
            return;
        }
        if (slot->control != nullptr && slot->control->isVirtual()) {
            finish(slot);
            return;
        }
        switch (slot->sub) {
        case 0:
            slot->silentNudgeCount = 0;
            slot->lastSilentNudgeNs = 0;
            halStealDefault(slot);
            if (preparePlan(slot) == 0) {
                // Clear latch so chrome drops "Opening …" when TAP wait-sheet leaves an empty plan.
                if (slot->plan.blockedWaitSheet != 0) {
                    slot->playing = 0;
                }
                finish(slot);
                return;
            }
            slot->opIndex = 0;
            slot->opSub = 0;
            slot->sub = 1;
            break;
        case 1:
            if (slot->opIndex >= slot->plan.count) {
                finish(slot);
                return;
            }
            slot->sub = 2;
            break;
        case 2: {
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
                slot->opSub = 0;
                slot->sub = 1;
            }
            break;
        }
        default:
            finish(slot);
            return;
        }
    }
}

} // namespace sourcesink
} // namespace quantap

namespace quantap {
namespace sourcesink {

void halPublishSourceFacts(Slot* slot) {
    auto* path = static_cast<QuantapTapPath*>(slot->hal.path);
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
        auto* hunt = static_cast<QuantapGridHunt*>(slot->hal.hunt);
        facts.huntArmed = quantap_grid_hunt_is_armed(hunt) != 0 ? 1 : 0;
        facts.aliveWindows = quantap_grid_hunt_alive_windows(hunt);
    } else {
        facts.huntArmed = 0;
    }
    // Music IO must stay live while Start is playing or confirm windows reset.
    facts.musicRunningOutput = halProbeMusicIsRunningOutput(slot);
    quantap_tap_path_set_hunt_music_io(path, facts.musicRunningOutput);
    publishHuntLock(slot);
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
        quantap_grid_hunt_apply_disarm(static_cast<QuantapGridHunt*>(slot->hal.hunt));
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
    if (auto* run = static_cast<QuantapDSPRun*>(slot->hal.dspRun)) {
        if (keepFill == 0) {
            quantap_dsp_run_request_reset(run);
        }
    }
    if (auto* hunt = static_cast<QuantapGridHunt*>(slot->hal.hunt)) {
        quantap_grid_hunt_silence_egress(hunt);
    }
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

int32_t quantap_source_to_sink_begin_synthetic_tap(
    const float* left,
    const float* right,
    int32_t frames,
    double sampleRate) {
    if (left == nullptr || right == nullptr || frames <= 0 ||
        !std::isfinite(sampleRate) || sampleRate < quantap_pcm_min_rate()) {
        return 0;
    }
    quantap::sourcesink::Slot* slot = quantap::sourcesink::live();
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
    if (slot->hal.syntheticFeed != nullptr) {
        auto* prev = static_cast<QuantapSyntheticTapFeed*>(slot->hal.syntheticFeed);
        slot->hal.syntheticFeed = nullptr;
        slot->hal.syntheticSampleRate = 0;
        quantap_synthetic_tap_feed_stop(prev);
        quantap_synthetic_tap_feed_destroy(prev);
    }
    auto* path = static_cast<QuantapTapPath*>(slot->hal.path);
    slot->hal.syntheticFeed = feed;
    slot->hal.syntheticSampleRate = sampleRate;
    (void)quantap_tap_path_set_input_source(path, 1);
    quantap_tap_path_disarm_egress_hold(path);
    (void)quantap::sourcesink::halEgressNewGeneration(slot, "synthetic-tap-begin");
    quantap::sourcesink::halPublish(slot);
    if (auto* run = static_cast<QuantapDSPRun*>(slot->hal.dspRun)) {
        quantap_dsp_run_set_ingest(run, 1);
    }
    if (auto* deadline = static_cast<QuantapDACDeadline*>(slot->hal.deadline)) {
        quantap_dac_deadline_set_live(deadline, 1);
        const int open = quantap::sourcesink::slotMayOpenEgress(slot);
        quantap_dac_deadline_set_egress_accepting(deadline, open);
    }
    if (quantap_synthetic_tap_feed_start(feed, path, sampleRate, kCallbackFrames, 0) == 0) {
        slot->hal.syntheticFeed = nullptr;
        slot->hal.syntheticSampleRate = 0;
        (void)quantap_tap_path_set_input_source(path, 0);
        quantap::sourcesink::halPublish(slot);
        quantap_synthetic_tap_feed_destroy(feed);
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
    if (slot->hal.syntheticFeed != nullptr) {
        auto* prev = static_cast<QuantapSyntheticTapFeed*>(slot->hal.syntheticFeed);
        slot->hal.syntheticFeed = nullptr;
        slot->hal.syntheticSampleRate = 0;
        quantap_synthetic_tap_feed_stop(prev);
        quantap_synthetic_tap_feed_destroy(prev);
    }
    if (auto* path = static_cast<QuantapTapPath*>(slot->hal.path)) {
        (void)quantap_tap_path_set_input_source(path, 0);
        (void)quantap::sourcesink::halEgressNewGeneration(slot, "synthetic-tap-end");
        quantap::sourcesink::halPublish(slot);
    }
}

namespace quantap {
namespace sourcesink {

void muteHoldBeforeStop(Slot* slot) {
    if (slot->hal.deadline != nullptr) {
        auto* dead = static_cast<QuantapDACDeadline*>(slot->hal.deadline);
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
    if (slot->hal.syntheticFeed != nullptr) {
        auto* synth = static_cast<QuantapSyntheticTapFeed*>(slot->hal.syntheticFeed);
        slot->hal.syntheticFeed = nullptr;
        slot->hal.syntheticSampleRate = 0;
        quantap_synthetic_tap_feed_stop(synth);
        quantap_synthetic_tap_feed_destroy(synth);
        if (slot->hal.path != nullptr) {
            (void)quantap_tap_path_set_input_source(static_cast<QuantapTapPath*>(slot->hal.path), 0);
        }
    }
    if (slot->hal.path != nullptr) {
        quantap_tap_path_disarm_egress_hold(static_cast<QuantapTapPath*>(slot->hal.path));
        halPublish(slot);
    }
    if (slot->hal.dspRun != nullptr) {
        quantap_dsp_run_set_ingest(static_cast<QuantapDSPRun*>(slot->hal.dspRun), 0);
    }
    if (slot->hal.deadline != nullptr) {
        quantap_dac_deadline_set_egress_accepting(static_cast<QuantapDACDeadline*>(slot->hal.deadline), 0);
        quantap_dac_deadline_set_live(static_cast<QuantapDACDeadline*>(slot->hal.deadline), 0);
    }
    (void)halEgressNewGeneration(slot, "stop");
    if (slot->hal.unit != nullptr && slot->hal.unitRunning != 0) {
        quantap_dac_auhal_stop(static_cast<AudioUnit>(slot->hal.unit));
        slot->hal.unitRunning = 0;
        quantap_dac_deadline_unbind_timing(static_cast<QuantapDACDeadline*>(slot->hal.deadline));
    }
}

void halRelease(Slot* slot) {
    halStopIngest(slot);
    quantap_timing_bind_handoff(nullptr);
    if (slot->hal.proc != nullptr && slot->hal.aggregate != 0) {
        quantap_timing_health_detach(slot->hal.aggregate);
        quantap_tap_path_unbind_timing_io(static_cast<QuantapTapPath*>(slot->hal.path));
        QuantapTapHandoff* handoff = nullptr;
        {
            std::lock_guard<std::mutex> lock(gTapPathMu);
            handoff = static_cast<QuantapTapHandoff*>(slot->hal.handoff);
            slot->hal.handoff = nullptr;
        }
        quantap_tap_handoff_retire(handoff);
        quantap_tap_device_stop(slot->hal.aggregate, slot->hal.proc);
        quantap_tap_destroy_io_proc(slot->hal.aggregate, slot->hal.proc);
        quantap_tap_handoff_finish_destroy(handoff);
        slot->hal.proc = nullptr;
    }
    // TAP IOProc is gone: nothing writes ingressRing anymore.
    halTeardownDSP(slot);
    const uint32_t prevUnitDevice = slot->hal.unitDevice;
    if (slot->hal.unit != nullptr) {
        auto* unit = static_cast<AudioUnit>(slot->hal.unit);
        if (slot->hal.unitRunning != 0) {
            quantap_dac_auhal_stop(unit);
            quantap_dac_deadline_unbind_timing(static_cast<QuantapDACDeadline*>(slot->hal.deadline));
        }
        quantap_dac_auhal_uninitialize(unit);
        quantap_dac_auhal_dispose(unit);
        {
            std::lock_guard<std::mutex> lock(gTapPathMu);
            slot->hal.unit = nullptr;
        }
        slot->hal.unitRunning = 0;
        slot->hal.unitDevice = 0;
    }
    if (prevUnitDevice != 0) {
        dacprog::unhogOutput(prevUnitDevice);
    }
    if (slot->hal.output != 0 && slot->hal.output != prevUnitDevice) {
        dacprog::unhogOutput(slot->hal.output);
    }
    slot->hal.exclusive = 0;
    quantap_timing_health_detach_all();
    quantap_control_dac_bind(slot->control, nullptr, 0);
    QuantapDACDeadline* dead = nullptr;
    {
        std::lock_guard<std::mutex> lock(gTapPathMu);
        dead = static_cast<QuantapDACDeadline*>(slot->hal.deadline);
        slot->hal.deadline = nullptr;
    }
    quantap_dac_deadline_destroy(dead);
    if (slot->hal.path != nullptr) {
        quantap_tap_path_set_grid_hunt(
            static_cast<QuantapTapPath*>(slot->hal.path), nullptr, nullptr, nullptr, nullptr);
        QuantapTapPath* path = nullptr;
        {
            // Clear pointer under lock; spectrum read retains path under this lock.
            std::lock_guard<std::mutex> lock(gTapPathMu);
            path = static_cast<QuantapTapPath*>(slot->hal.path);
            slot->hal.path = nullptr;
            slot->spectrumArmedPath = nullptr;
        }
        quantap_tap_path_destroy(path);
    }
    QuantapGridHunt* hunt = nullptr;
    QuantapPCMRing* egressRing = nullptr;
    QuantapPCMRing* ingressRing = nullptr;
    {
        std::lock_guard<std::mutex> lock(gTapPathMu);
        hunt = static_cast<QuantapGridHunt*>(slot->hal.hunt);
        slot->hal.hunt = nullptr;
        egressRing = static_cast<QuantapPCMRing*>(slot->hal.egressRing);
        slot->hal.egressRing = nullptr;
        ingressRing = static_cast<QuantapPCMRing*>(slot->hal.ingressRing);
        slot->hal.ingressRing = nullptr;
    }
    quantap_grid_hunt_destroy(hunt);
    quantap_pcm_ring_storage_destroy(egressRing);
    quantap_pcm_ring_storage_destroy(ingressRing);
    if (slot->hal.aggregateDict != nullptr) {
        CFRelease(slot->hal.aggregateDict);
        slot->hal.aggregateDict = nullptr;
    }
    if (slot->hal.description != nullptr) {
        CFRelease(slot->hal.description);
        slot->hal.description = nullptr;
    }
    // After mute, IO stop, and unhog — not while DAC is still live.
    halRestoreDefault(slot);
}

extern "C" void quantap_dac_quit_close(void) {
    static std::atomic<int> once{0};
    if (once.exchange(1) != 0) {
        return;
    }
    Slot* slot = live();
    QuantapControl* control = slot != nullptr ? slot->control : nullptr;
    if (control != nullptr) {
        quantap_control_stop(control);
    }
    if (slot != nullptr) {
        QuantapDACQuitCloseState state{};
        (void)quantap_dac_quit_close_apply_step(&state, quantapDACQuitStepMute);
        (void)quantap_dac_quit_close_apply_step(&state, quantapDACQuitStepStop);
        halRelease(slot);
        (void)quantap_dac_quit_close_apply_step(&state, quantapDACQuitStepRestore);
    }
    if (control != nullptr) {
        quantap_control_system_output_restore_now(control);
    }
    quantap_rt_log_notef_at(
        quantapLogAmountGeneral, quantapLogComponentDAC, "play quit-close muted=1 stopped=1 restored=1");
}

} // namespace sourcesink
} // namespace quantap
