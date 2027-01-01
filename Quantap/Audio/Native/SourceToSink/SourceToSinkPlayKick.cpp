#include "SourceToSinkInternal.hpp"
#include "DSPBlockXInternal.h"
#include "DSPCrossfeed.h"
#include "DSPLoudness.h"
#include "SourceToSinkAB.hpp"
#include "SourceToSinkSettingsLog.hpp"
#include "SourceToSink.h"
#include "SourceToSinkLiveDSP.h"
#include "DACControl.h"
#include "DACDeadline.h"
#include "AudioDeadlinePolicy.h"
#include "Control.h"
#include "DSPBlock.h"
#include "MixPlaybackBridge.h"
#include "PolicyTables.h"
#include "QuantapFieldTrace.h"
#include "QuantapRTLog.h"
#include "SessionOrchestrationState.h"
#include "TapPath.h"
#include "PCMRingBridge.h"
#include <cmath>
#include <mutex>
#include <string>
#include <time.h>
#include <vector>
#include "AudioHALProperty.hpp"
#include "ControlLoop.hpp"
#include "DACControl.hpp"
#include "GridHuntListen.h"
#include "MixClockControl.h"
#include "MixHALBridge.h"
#include "TrackRateNotify.h"
#include "SourceToSinkClockTest.h"
#include "MusicPostLockBridge.h"
#include "MusicAutomationBridge.h"
#include "SerialQueueSources.hpp"
#include <CoreAudio/CoreAudio.h>
#include <cstring>

namespace quantap {
namespace sourcesink {

namespace {

bool slotNeedsControlLoopMarshal(const Slot* slot) {
    return isOffLoop(slot) && slot->control != nullptr;
}

void runSilentSourceNudgeOnLoop(Slot* slot, float tapPeak) {
    if (slot == nullptr || slot->control == nullptr || slot->control->isVirtual()) {
        return;
    }
    if (slotUpstreamSource(slot) != UpstreamSource::kMusicTap) {
        return;
    }
    SlotJobState& ls = slotLoopState(slot);
    MusicTapSourceState* music = musicStateIf(slot);
    if (music == nullptr || (ls.job != Job::kArmed && ls.job != Job::kMonitor)) {
        return;
    }
    if (slot->hal.tap == 0 || slot->hal.ioArmed == 0 || slot->facts.huntArmed == 0) {
        return;
    }
    if (slot->facts.lockedHz >= quantap_pcm_min_rate()) {
        return;
    }
    const uint64_t nowNs = quantap_now_ns();
    if (!(tapPeak >= 0.f) || tapPeak > 0.00005f) {
        music->lastSilentNudgeNs = nowNs;
        return;
    }
    if (music->lastSilentNudgeNs == 0) {
        music->lastSilentNudgeNs = nowNs;
        return;
    }
    if (quantap_sourcesink_silent_nudge_due(
            music->silentNudgeCount, music->lastSilentNudgeNs, nowNs) == 0) {
        return;
    }
    // Stamp even when probe says no, so a failed Get isn't repeated at 120 Hz.
    if (halDefaultOnMixDump(slot) == 0) {
        music->lastSilentNudgeNs = nowNs;
        return;
    }
    if (halProbeMusicIsRunningOutput(slot) == 0) {
        music->lastSilentNudgeNs = nowNs;
        return;
    }
    music->lastSilentNudgeNs = nowNs;
    music->silentNudgeCount += 1;
    quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentMusic,
                            "play silent-nudge n=%d park=%.0f peak=%.4g",
                            music->silentNudgeCount,
                            ls.parkHz,
                            (double)tapPeak);
    halKickMusicOutputGraph(slot, 1);
    halEnsureMixPark(slot, "silence-nudge");
    if (slot->hal.ioArmed != 0 && ls.parkHz >= quantap_pcm_min_rate()) {
        if (halAdoptTapNominal(slot) != 0) {
            halPrepare(slot);
        }
    }
}

int32_t silentSourceNudgeEntry(void* raw) {
    auto* slot = static_cast<Slot*>(raw);
    if (slot == nullptr) {
        return 0;
    }
    const float peak = slot->silentNudgePeak.load(std::memory_order_acquire);
    slot->silentNudgeQueued.store(0, std::memory_order_release);
    runSilentSourceNudgeOnLoop(slot, peak);
    return 0;
}

} // namespace

void halMaybeSilentSourceNudge(Slot* slot, float tapPeak) {
    if (slot == nullptr || slot->control == nullptr || slot->control->isVirtual()) {
        return;
    }
    if (slotUpstreamSource(slot) != UpstreamSource::kMusicTap) {
        return;
    }
    if (!slotNeedsControlLoopMarshal(slot)) {
        runSilentSourceNudgeOnLoop(slot, tapPeak);
        return;
    }
    slot->silentNudgePeak.store(tapPeak, std::memory_order_release);
    int32_t expected = 0;
    if (!slot->silentNudgeQueued.compare_exchange_strong(expected, 1, std::memory_order_acq_rel)) {
        return;
    }
    if (queueOnControlLoop(slot, silentSourceNudgeEntry) == 0) {
        slot->silentNudgeQueued.store(0, std::memory_order_release);
    }
}

void halMusicPlayKick(Slot* slot) {
    if (slot == nullptr || slot->control == nullptr || slot->control->isVirtual()) {
        return;
    }
    if (slotUpstreamSource(slot) != UpstreamSource::kMusicTap) {
        return;
    }
    if (slot->hal.tap == 0) {
        return;
    }
    halHuntWaitAudioKick(slot);
    if (MusicTapSourceState* music = musicStateIf(slot)) {
        music->silentNudgeCount = 0;
        music->lastSilentNudgeNs = 0;
    }
    halKickMusicOutputGraph(slot, 1);
    SlotJobState& ls = slotLoopState(slot);
    if (ls.parkHz < quantap_pcm_min_rate()) {
        ls.parkHz = quantap_grid_hunt_order_first_hz();
    }
    const double confirmed = slot->pendingTrackHz.exchange(0.0, std::memory_order_acq_rel);
    halMusicPlayKickApply(slot, confirmed);
}

namespace {

struct MusicGoToZeroWork {
    int access;
    double already;
};

void runMusicGoToZeroAsync(void* ctx) {
    auto* work = static_cast<MusicGoToZeroWork*>(ctx);
    const int access = work->access;
    const double already = work->already;
    delete work;
    (void)quantap_music_automation_restart_if_past(access, already);
}

dispatch_queue_t musicKickAutomationQueue() {
    static quantap::support::OwnedSerialQueue queue("com.quantap.music-kick-automation");
    return queue.get();
}

} // namespace

void tellMusicGoToZero(Slot* slot) {
    if (slot == nullptr || slotLoopState(slot).playing == 0) {
        return;
    }
#if QUANTAP_TEST_HOOKS
    if (testHasMusicRestartHook() != 0) {
        int access = 0;
        int hasPos = 0;
        int playOK = 0;
        double pos = 0;
        testRunMusicRestart(&access, &hasPos, &pos, &playOK);
        return;
    }
#endif
    const int access = quantap_music_automation_access(1);
    if (access == quantapMusicAutomationGranted) {
        auto* work = new MusicGoToZeroWork{access, quantap_music_post_lock_already_at_zero_seconds()};
        dispatch_async_f(musicKickAutomationQueue(), work, runMusicGoToZeroAsync);
    }
}

void halMusicPlayKickApply(Slot* slot, double confirmedTrackHz) {

    if (slot == nullptr) {
        return;
    }
    SlotJobState& ls = slotLoopState(slot);
    MusicTapSourceState* music = musicStateIf(slot);
    if (music != nullptr) {
        music->trackStartNs = quantap_now_ns();
        music->postLockPreSeekSec = 0.0;
    }
    if (slot->hal.hunt != nullptr) {
        quantap_grid_hunt_arm_post_lock_restart_grace(slot->hal.hunt, 0.0);
    }
    int mayMixPark = quantap_sourcesink_music_play_kick_may_mix_park_at(
        ls.playing,
        slot->facts.lockedHz,
        ls.parkHz,
        confirmedTrackHz);
    int32_t notifyAction = 0;
    if (quantap_hunt_identity_take_notify_action(&notifyAction) == 0) {
        notifyAction = quantap_hunt_identity_taken_notify_action();
    }
    mayMixPark = quantap_hunt_identity_adjust_play_kick_may_mix_park(
        mayMixPark, notifyAction);
    const int gaplessAlbumKeep = quantap_hunt_identity_taken_gapless_album_keep();
    if (gaplessAlbumKeep == 0) {
        ls.sourceDepthHeld24 = 0;
    }
    if (mayMixPark == 0) {
        if (confirmedTrackHz >= quantap_pcm_min_rate() &&
            quantap_hal_rate_matches(slot->facts.lockedHz, confirmedTrackHz) != 0 &&
            quantap_hunt_identity_play_kick_may_reset_fir(notifyAction, gaplessAlbumKeep) != 0) {
            if (auto* run = slot->hal.dspRun) {
                quantap_dsp_run_request_reset(run);
            }
            (void)halEgressNewGeneration(slot, "kick");
        }
        quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentMusic,
                                "play music-play kick park=%.0f mixPark=skip locked-live",
                                ls.parkHz);
        return;
    }
    const int confirmedOk = confirmedTrackHz >= quantap_pcm_min_rate() ? 1 : 0;
    const double nextPark = confirmedOk != 0
                                ? confirmedTrackHz
                                : quantap_grid_hunt_order_first_hz();
    const int leaveLock =
        slot->facts.lockedHz >= quantap_pcm_min_rate() && confirmedOk != 0 &&
        quantap_hal_rate_matches(slot->facts.lockedHz, nextPark) == 0;
    if (leaveLock != 0) {
        if (ls.playing != 0 && music != nullptr) {
            music->playFromZeroCause = quantapPlayFromZeroCauseHuntFoundRate;
        }
        halCloseFeed(slot, "leave", true);
        if (slot->hal.hunt != nullptr) {
            halHuntStepTo(slot, nextPark, 0);
        } else {
            halCancelLiveRateHandoff(slot);
            ls.parkHz = nextPark;
            slot->facts.lockedHz = 0;
            slot->facts.candidateHz = nextPark;
            slot->facts.gridPhase = quantapTrackRatePhaseHunting;
        }
    } else if (nextPark >= quantap_pcm_min_rate()) {
        ls.parkHz = nextPark;
    }
    if (ls.parkHz < quantap_pcm_min_rate()) {
        ls.parkHz = quantap_grid_hunt_order_first_hz();
    }
    if (leaveLock != 0 && slot->settings.dspOn != 0 &&
        ls.parkHz >= quantap_pcm_min_rate() &&
        halLocalDACWaitingForDevice(slot) == 0) {
        if (halDSPNeedsConfigure(slot) != 0) {
            (void)halConfigureDSP(slot);
        }
        if (auto* run = slot->hal.dspRun) {
            quantap_dsp_run_set_ingest(run, 1);
            // Zero egress lead: DAC is muted, so FIR can fill immediately without prove/scrub hold.
            quantap_dsp_run_set_egress_lead(run, 0);
        }
        slotArmOpeningFillAt(slot, ls.parkHz);
        if (slot->hal.deadline != nullptr) {
            quantap_dac_deadline_set_egress_accepting(
                slot->hal.deadline, 0);
        }
        if (music != nullptr && music->playFromZeroCause != quantapPlayFromZeroCauseNone) {
            tellMusicGoToZero(slot);
        }
    }
    if (leaveLock == 0) {
        if (slot->hal.hunt != nullptr) {
            quantap_grid_hunt_set_tried_mask(slot->hal.hunt, 0);
        }
        halEnsureMixPark(slot, "kick");
    }
    quantap_control_nudge_main(slot->control);
    quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentMusic, "play music-play kick park=%.0f", ls.parkHz);
}

void stopStep(Slot* slot) {
    SlotJobState& ls = slotLoopState(slot);
    if (ls.job != Job::kStop) {
        return;
    }
    if (ls.sub == JobSub::kInit && slot->hal.deadline != nullptr && slot->hal.unitRunning != 0) {
        const double rate = ls.parkHz >= quantap_pcm_min_rate() ? ls.parkHz : quantap_pcm_min_rate();
        const int fadeOut = quantap_mix_hunt_fade_out_frames();
        const int frames = fadeOut > 1 ? fadeOut : 1;
        quantap_dac_deadline_fade(slot->hal.deadline, 0.f, frames);
        ls.sub = JobSub::kAdvance;
        const uint64_t waitNs = static_cast<uint64_t>(static_cast<double>(frames) / rate * 1000000000.0);
        if (armTimer(slot, waitNs > 0 ? waitNs : 1) != 0) {
            return;
        }
    }
    if (slot->control != nullptr) {
        quantap_control_dac_enter_silent_frames(slot->control, quantap_mix_hunt_fade_out_frames());
    }
    halCancelLiveRateHandoff(slot);
    halResetPostLockRestartState(slot, false);
    quantap_session_orch_set_hold_cause(quantapMusicPostLockHoldNone);
    halStopIngest(slot);
    slot->cancel.store(0, std::memory_order_release);
    ls.pendingMonitor = 0;
    ls.sub = JobSub::kInit;
    if (slotPendingKick(slot) != 0 || slot->restartAfterUnplug.exchange(0, std::memory_order_acq_rel) != 0) {
        ls.job = Job::kStart;
        ls.playing = 1;
        ls.opIndex = 0;
        ls.opSub = OpSub::kEntry;
        slot->busy.store(1, std::memory_order_release);
        publishPlayingSnapshots(slot);
        setPendingKick(slot, 0);
        (void)postStepEntryOrRunInline(slot, slot->control);
        return;
    }
    slot->busy.store(0, std::memory_order_release);
    ls.job = slot->hal.tap != 0 ? Job::kArmed : Job::kIdle;
}

void halStealDefault(Slot* slot) {
#if QUANTAP_TEST_HOOKS
    if (testIsNativeRunner() != 0 && quantap_mix_hal_test_is_on() == 0) {
        return;
    }
#endif
    if (slot->hal.mixDevice == 0) {
        return;
    }
    uint32_t current = 0;
    if (quantap_mix_hal_get_default_device(kAudioHardwarePropertyDefaultOutputDevice, &current) !=
        noErr) {
        return;
    }
    if (slot->hal.didStealDefault == 0) {
        uint32_t saved = current;
        if (saved == 0 || saved == slot->hal.mixDevice) {
            saved = slot->hal.output;
        }
        if (saved == 0 || saved == slot->hal.mixDevice) {
            return;
        }
        slot->hal.savedDefaultOutput = saved;
        slot->hal.didStealDefault = 1;
    }
    if (slot->hal.output == 0 && slot->hal.savedDefaultOutput != 0) {
        slot->hal.output = slot->hal.savedDefaultOutput;
    }
    if (current != slot->hal.mixDevice) {
        if (quantap_mix_hal_set_default_device(
                kAudioHardwarePropertyDefaultOutputDevice, slot->hal.mixDevice) != noErr) {
            return;
        }
        slot->hal.mixKickAfterSteal = 1;
    }
}

void halRestoreDefault(Slot* slot) {
    if (slot->hal.didStealDefault == 0) {
        return;
    }
    const uint32_t restore = slot->hal.savedDefaultOutput;
    if (restore == 0) {
        slot->hal.didStealDefault = 0;
        slot->hal.savedDefaultOutput = 0;
        return;
    }
    if (quantap_mix_hal_set_default_device(kAudioHardwarePropertyDefaultOutputDevice, restore) !=
            noErr &&
        quantap_mix_hal_set_default_device(kAudioHardwarePropertyDefaultOutputDevice, restore) !=
            noErr) {
        return;
    }
    slot->hal.didStealDefault = 0;
    slot->hal.savedDefaultOutput = 0;
    slot->hal.output = restore;
}

} // namespace sourcesink
} // namespace quantap

int32_t quantap_source_to_sink_resolve_multiplier(
    int32_t modeFactorOrZero,
    double nativeHz,
    uint32_t dacMaxRateHz,
    int32_t dspOn) {
    QuantapControlSessionPayload payload{};
    payload.dspOn = dspOn;
    payload.multiplier = modeFactorOrZero;
    payload.endpointRate = nativeHz;
    payload.dacMaxRateHz = dacMaxRateHz;
    return quantap::sourcesink::resolveAppliedMultiplier(payload);
}
