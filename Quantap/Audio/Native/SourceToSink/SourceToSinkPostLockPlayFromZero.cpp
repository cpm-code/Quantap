#include "SourceToSinkPostLockSeek.hpp"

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

namespace quantap {
namespace sourcesink {
namespace {
int handoffWantsLocalDAC(const Slot* slot) {
    return (slot->hal.output != 0 && slot->hal.output != slot->hal.mixDevice) ? 1 : 0;
}

int handoffRestampCalled(const Slot* slot) {
    const double egress = halEgressRate(slot);
    const MusicTapSourceState* m = musicStateIf(slot);
    if (m != nullptr && m->postLockClockArmed != 0) {
        return 1;
    }
    return quantap_sourcesink_live_rate_handoff_should_set_nominal(handoffClockHz(slot), egress) == 0 ? 1
                                                                                                      : 0;
}

int handoffDACReady(const Slot* slot) {
    const double egress = halEgressRate(slot);
    const int clockAt = (slot->hal.physicalHz >= quantap_pcm_min_rate() &&
                         quantap_hal_rate_matches(slot->hal.physicalHz, egress) != 0)
                            ? 1
                            : 0;
    return quantap_music_post_lock_is_dac_ready(
        handoffWantsLocalDAC(slot),
        slot->hal.output != 0 ? 1 : 0,
        clockAt,
        1,
        handoffRestampCalled(slot));
}

void armPostLockRestartGrace(Slot* slot) {
    if (slot == nullptr || slot->hal.hunt == nullptr) {
        return;
    }
    const MusicTapSourceState* m = musicStateIf(slot);
    const double sec = (m != nullptr && m->postLockPreSeekSec > 0.0) ? m->postLockPreSeekSec + 2.0 : 0.0;
    auto* hunt = slot->hal.hunt;
    quantap_grid_hunt_arm_post_lock_restart_grace_seconds(hunt, slot->facts.lockedHz, sec);
    const int allowLossy = quantap_grid_hunt_allow_lossy_intro_get();
    if (sec > 1.5 && allowLossy != 0 && slotLoopState(slot).playing != 0 && slotMayOpenEgress(slot) != 0) {
        quantap_grid_hunt_apply_open_egress(hunt);
    }
    if (sec > 1.5) {
        quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentMusic,
                                "play post-lock restart-grace hz=%.0f sec=%.1f allowLossy=%d",
                                slot->facts.lockedHz, sec, allowLossy);
    }
}

int playAfterPostLockPause(Slot* slot) {
    armPostLockRestartGrace(slot);
    int ok =
#if QUANTAP_TEST_HOOKS
        testHasMusicRestartHook() != 0 ? testRunMusicPlayAfterRestart() :
#endif
                                       quantap_music_automation_play_after_restart(quantap_music_automation_access(0));
    if (ok != 0) {
        quantap_music_post_lock_set_restart_paused(0);
    } else if (slot != nullptr && slot->hal.hunt != nullptr) {
        quantap_grid_hunt_arm_post_lock_restart_grace(
            slot->hal.hunt, 0.0);
    }
    return ok;
}

void disarmSeekPath(Slot* slot);

void finishPostLockSeek(Slot* slot, bool disarmHold = true) {
    if (quantap_music_post_lock_restart_paused() != 0) (void)playAfterPostLockPause(slot);
    if (disarmHold) {
        disarmSeekPath(slot);
    }
    if (MusicTapSourceState* m = musicStateIf(slot)) {
        m->playFromZeroCause = quantapPlayFromZeroCauseNone;
        m->postLockSeekTries = 0;
        m->postLockSpliceStep = 0;
        m->postLockRestartNs = 0;
        m->postLockSeekNs = 0;
        m->postLockPreSeekSec = 0.0;
        m->huntSeekLeftoverWipe = 0;
    }
}

void logPlayFromZero(Slot* slot, int hasPos, double pos, int outcome) {
    const MusicTapSourceState* m = musicStateIf(slot);
    const int tries = m != nullptr ? m->postLockSeekTries : 0;
    const int retries = tries < 0 ? -tries : tries;
    quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentMusic,
                            "play post-lock play-from-zero hz=%.0f has=%d pos=%.2f retries=%d outcome=%d",
                            slot->facts.lockedHz,
                            hasPos,
                            pos,
                            retries,
                            outcome);
#if QUANTAP_TEST_HOOKS
    testNotePlayFromZeroResult(hasPos, pos, retries, outcome);
#endif
}

void skipPlayFromZero(Slot* slot, const char* why) {
    quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentMusic,
                            "play post-lock play-from-zero hz=%.0f skip=%s", slot->facts.lockedHz, why);
    finishPostLockSeek(slot);
}

void armSeekPath(Slot* slot) {
    if (slotKeepsOpeningFill(slot) != 0) {
        return; // keep the open path; the playhead jump may be delayed
    }
    auto* path = slot->hal.path;
    if (path != nullptr) {
        quantap_tap_path_arm_egress_for_seek(path);
        quantap_tap_path_note_seek_scrub_issued(path);
    }
}

void disarmSeekPath(Slot* slot) {
    auto* path = slot->hal.path;
    if (path != nullptr) {
        quantap_tap_path_disarm_egress_hold(path);
    }
}

void closeAfterVerifiedSeek(Slot* slot) {
    auto* path = slot->hal.path;
    MusicTapSourceState* m = musicStateIf(slot);
    if (slotKeepsOpeningFill(slot) == 0) {
        halCloseFeed(slot, "scrub", false);
        slotArmOpeningFill(slot);
        QuantapSessionExecutionPlayBindings bindings{};
        if (quantap_play_path_copy(&bindings) != 0) {
            QuantapPlayPathWipe wipe{};
            wipe.fanout = bindings.fanout;
            wipe.packRing = bindings.packRing;
            wipe.httpRing = bindings.httpRing;
            wipe.rendererRing = static_cast<QuantapPCMRing*>(bindings.rendererRing);
            wipe.deadline = bindings.deadline;
            wipe.silenceSlot = 0;
            quantap_source_to_sink_wipe_play_path(&wipe, "scrub");
        }
        if (m != nullptr) {
            m->huntSeekLeftoverWipe = 1;
            if (m->liveRateHandoff != 0) {
                m->listenEgressPolls = 0;
            } else if (m->listenEgressPolls > 1) {
                // Keep > 0 so halListen does not re-run halListenPrepareTransport.
                m->listenEgressPolls = 1;
            }
        }
    } else if (m != nullptr && m->huntSeekLeftoverWipe != 0) {
        halMuteKeptFillForSeek(slot);
    }
    if (path != nullptr) {
        quantap_tap_path_reset_sliding_depth(path);
    }
}

double elapsedSeconds(uint64_t fromNs, uint64_t nowNs) {
    return nowNs >= fromNs ? static_cast<double>(nowNs - fromNs) / 1000000000.0 : 0.0;
}

void tryBringUpAUForPostLockSplice(Slot* slot) {
    const double egress = halEgressRate(slot);
    if (!halPostLockSpliceNeedsBringUp(slot, egress)) {
        return;
    }
    if (slot->hal.unitRunning != 0 && handoffStopUninitAU(slot) == 0) {
        return;
    }
    const int lag = integerClientRateStillLags(slot, egress);
    if (lag > 0) {
        slot->rateWaits += 1;
        return;
    }
    slot->rateWaits = 0;
    if (lag == 0 &&
        halBringUpAU(slot, slot->hal.unit, egress, slotLoopState(slot).playing != 0 ? 1 : 0) !=
            0) {
        return;
    }
}

void resumePostLockSplice(Slot* slot) {
    const uint64_t now = quantap_now_ns();
    int hasPos = 0;
    double pos = 0;
#if QUANTAP_TEST_HOOKS
    if (testHasMusicRestartHook() != 0) {
        int access = 0;
        testProbeMusicRestart(&access, &hasPos, &pos);
    } else
#endif
    {
        const int access = quantap_music_automation_access(0);
        if (access == quantapMusicAutomationGranted) {
            QuantapMusicAutomationProbe probe{};
            quantap_music_automation_probe(access, &probe);
            hasPos = probe.hasPosition;
            pos = probe.positionSecondsValue;
        }
    }
    MusicTapSourceState& m = musicState(slot);
    const double already = quantap_music_post_lock_already_at_zero_seconds();
    const uint64_t sinceSeek = m.postLockSeekNs != 0 ? m.postLockSeekNs : now;
    if (m.postLockSpliceStep == 1 &&
        elapsedSeconds(sinceSeek, now) < quantap_music_post_lock_post_scrub_splice_wait_seconds()) {
        tryBringUpAUForPostLockSplice(slot);
        return;
    }
    if (m.postLockSpliceStep == 1) {
        tryBringUpAUForPostLockSplice(slot);
        if (halPostLockSpliceNeedsBringUp(slot, halEgressRate(slot))) {
            if (elapsedSeconds(sinceSeek, now) < quantap_music_post_lock_post_scrub_timeout_seconds()) {
                return;
            }
            logPlayFromZero(slot, hasPos, pos, quantapMusicPostLockOutcomePlayFailed);
            finishPostLockSeek(slot);
            return;
        }
        closeAfterVerifiedSeek(slot);
        m.postLockSpliceStep = 2;
    }
    const int played = playAfterPostLockPause(slot);
    const int atZero = quantap_music_post_lock_is_player_at_zero(hasPos, pos, already);
    if (played != 0) {
        logPlayFromZero(
            slot,
            hasPos,
            pos,
            (hasPos == 0 || atZero != 0) ? quantapMusicPostLockOutcomeRestarted
                                         : quantapMusicPostLockOutcomePlayFailed);
        finishPostLockSeek(slot);
        return;
    }
    if (elapsedSeconds(sinceSeek, now) >= quantap_music_post_lock_post_scrub_timeout_seconds()) {
        logPlayFromZero(slot, hasPos, pos, quantapMusicPostLockOutcomePlayFailed);
        finishPostLockSeek(slot);
    }
}

bool checkPostLockRestartPermits(Slot* slot, int* outPermits) {
    const MusicTapSourceState* m = musicStateIf(slot);
    if (m == nullptr || quantap_play_from_zero_permits(m->playFromZeroCause) == 0) {
        skipPlayFromZero(slot, "cause");
        return false;
    }
    if (slotLoopState(slot).playing == 0) {
        skipPlayFromZero(slot, "stopped");
        return false;
    }
#if QUANTAP_TEST_HOOKS
    const bool simRestart = testHasMusicRestartHook() != 0;
#else
    const bool simRestart = false;
#endif
    if (slot->control != nullptr && slot->control->isVirtual() && !simRestart) {
        skipPlayFromZero(slot, "virtual");
        return false;
    }
#if QUANTAP_TEST_HOOKS
    if (!simRestart && testIsNativeRunner() != 0) {
        skipPlayFromZero(slot, "test-runner");
        return false;
    }
#endif
    QuantapTapLifeSnap snap{};
    snap.tapInstalled = slot->hal.tap != 0 ? 1 : 0;
    snap.ioRunning = slot->hal.ioArmed;
    snap.micGranted = 1;
    snap.musicPIDLive = slot->hal.pid > 0 ? 1 : 0;
    snap.ioStartArmed = slot->hal.ioArmed;
    snap.tccMinted = slot->hal.ioArmed;
    const int permits = quantap_allow_once_permits(
        quantapAllowOpTellApplicationMusic, quantapAllowMomentPostLockRestart, snap);
    if (permits == 0) {
        skipPlayFromZero(slot, "not-allowed");
        return false;
    }
    *outPermits = permits;
    return true;
}

bool preparePostLockSeekDAC(Slot* slot, uint64_t now, int* outDACReady) {
    if (handoffNeedsClockHop(slot) != 0 && handoffStopUninitAU(slot) == 0) {
        return false;
    }
    if (handoffProgramClockIfNeeded(slot) == 0) {
        return false;
    }
    handoffRefreshPhysical(slot);
    const int dacReady = handoffDACReady(slot);
    if (dacReady != 0) {
        tryBringUpAUForPostLockSplice(slot);
    }
    const int auReady = halPostLockSpliceNeedsBringUp(slot, halEgressRate(slot)) ? 0 : 1;
    const int maySeek = (slot->facts.cadenceMatches != 0 &&
                         quantap_music_post_lock_may_play(dacReady) != 0 &&
                         auReady != 0)
                            ? 1
                            : 0;
    if (maySeek == 0) {
        if (elapsedSeconds(musicState(slot).postLockRestartNs, now) >=
            quantap_music_post_lock_dac_ready_timeout_seconds()) {
            logPlayFromZero(slot, 0, 0.0, quantapMusicPostLockOutcomeDACReadyTimeout);
            finishPostLockSeek(slot);
        }
        return false;
    }
    *outDACReady = dacReady;
    return true;
}

void probeMusicRestartPosition(int* access, int* hasPos, double* pos, int* initialIsPlaying) {
#if QUANTAP_TEST_HOOKS
    if (testHasMusicRestartHook() != 0) {
        testProbeMusicRestart(access, hasPos, pos);
        return;
    }
#endif
    *access = quantap_music_automation_access(1);
    if (*access == quantapMusicAutomationGranted) {
        QuantapMusicAutomationProbe probe{};
        quantap_music_automation_probe(*access, &probe);
        *hasPos = probe.hasPosition;
        *pos = probe.positionSecondsValue;
        if (probe.hasPosition != 0) {
            *initialIsPlaying = probe.isPlayingFlag;
        }
    }
}

void handlePostLockScrubOutcome(
    Slot* slot,
    int scriptResult,
    int hasPos,
    double pos,
    int isPlaying,
    int dacReady,
    double already,
    uint64_t toldAt) {
    MusicTapSourceState& m = musicState(slot);
    const int atZero = quantap_music_post_lock_is_player_at_zero(hasPos, pos, already);
    if (scriptResult == 2) {
        closeAfterVerifiedSeek(slot);
        quantap_music_post_lock_set_restart_paused(1);
        if (hasPos == 0 || atZero != 0) {
            m.postLockSpliceStep = 1;
            tryBringUpAUForPostLockSplice(slot);
            return;
        }
        if (elapsedSeconds(m.postLockSeekNs, toldAt) >= quantap_music_post_lock_post_scrub_timeout_seconds()) {
            logPlayFromZero(slot, hasPos, pos, quantapMusicPostLockOutcomePlayFailed);
            finishPostLockSeek(slot);
        }
        return;
    }
    if (scriptResult == 3) {
        if (hasPos != 0 && atZero == 0) {
            if (elapsedSeconds(m.postLockSeekNs, toldAt) >= quantap_music_post_lock_post_scrub_timeout_seconds()) {
                disarmSeekPath(slot);
                logPlayFromZero(slot, hasPos, pos, quantapMusicPostLockOutcomePlayFailed);
                finishPostLockSeek(slot);
            }
            return;
        }
        armPostLockRestartGrace(slot);
        closeAfterVerifiedSeek(slot);
        if (isPlaying == 0) {
            quantap_music_post_lock_set_restart_paused(1);
            m.postLockSpliceStep = 1;
            return;
        }
        logPlayFromZero(slot, hasPos, pos, quantap_music_post_lock_restart_outcome(quantapMusicPostLockActionRestart, dacReady, 1, 1, 1));
        // Keep seek egress hold armed until pre-seek audio flushes to silence/splice.
        finishPostLockSeek(slot, false);
        return;
    }
    if (scriptResult == 1 || atZero != 0) {
        armPostLockRestartGrace(slot);
        closeAfterVerifiedSeek(slot);
        if (isPlaying == 0) {
            quantap_music_post_lock_set_restart_paused(1);
            m.postLockSpliceStep = 1;
            return;
        }
        logPlayFromZero(slot, hasPos, pos, quantap_music_post_lock_restart_outcome(quantapMusicPostLockActionRestart, dacReady, 1, 1, 1));
        finishPostLockSeek(slot, scriptResult == 1 && m.postLockSeekTries <= 1);
        return;
    }
    if (elapsedSeconds(m.postLockSeekNs, toldAt) >= quantap_music_post_lock_post_scrub_timeout_seconds()) {
        disarmSeekPath(slot);
        logPlayFromZero(slot, hasPos, pos, quantap_music_post_lock_restart_outcome(quantapMusicPostLockActionRestart, dacReady, 1, 0, 0));
        finishPostLockSeek(slot);
    }
}

void executePostLockMusicScrub(
    Slot* slot,
    int access,
    int hasPos,
    double pos,
    int dacReady,
    double already) {
    if (musicStateIf(slot) == nullptr) {
        return;
    }
    armSeekPath(slot);
    int scriptResult = 0;
    int isPlaying = 1;
    int playOK = 0;
#if QUANTAP_TEST_HOOKS
    if (testHasMusicRestartHook() != 0) {
        testRunMusicRestart(&access, &hasPos, &pos, &playOK);
        testProbeMusicRestart(&access, &hasPos, &pos);
        scriptResult = testMusicRestartScriptResult();
    } else
#endif
    {
        (void)playOK;
        scriptResult = quantap_music_automation_restart_if_past(access, already);
        QuantapMusicAutomationProbe probe{};
        quantap_music_automation_probe(access, &probe);
        hasPos = probe.hasPosition;
        pos = probe.positionSecondsValue;
        isPlaying = probe.isPlayingFlag;
    }
    MusicTapSourceState& m = musicState(slot);
    m.postLockSeekTries += 1;
    const uint64_t toldAt = quantap_now_ns();
    if (m.postLockSeekNs == 0) {
        m.postLockSeekNs = toldAt;
    }
    quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentMusic,
                            "play post-lock scrub result=%d has=%d pos=%.2f", scriptResult, hasPos, pos);
    handlePostLockScrubOutcome(slot, scriptResult, hasPos, pos, isPlaying, dacReady, already, toldAt);
}

} // namespace

void halRestartTrackFromZeroAfterHunt(Slot* slot) {
    MusicTapSourceState* mp = musicStateIf(slot);
    if (mp == nullptr || mp->playFromZeroCause == quantapPlayFromZeroCauseNone) {
        return;
    }
    MusicTapSourceState& m = *mp;
    int permits = 0;
    if (!checkPostLockRestartPermits(slot, &permits)) {
        return;
    }
    if (m.postLockSpliceStep > 0) {
        resumePostLockSplice(slot);
        return;
    }
    const int keepFill = slotKeepsOpeningFill(slot);
    if (quantap_sourcesink_may_program_dac(slot->facts.lockedHz) == 0) {
        tellMusicGoToZero(slot); // no seek hold; the FIR keeps filling
        return;
    }
    if (keepFill != 0 && m.postLockSeekTries == 0) {
        skipPlayFromZero(slot, "keep-fill");
        return;
    }
    if (keepFill == 0) {
        if (auto* deadline = slot->hal.deadline) {
            quantap_dac_deadline_set_egress_accepting(deadline, 0);
        }
    }
    const uint64_t now = quantap_now_ns();
    if (m.postLockRestartNs == 0) {
        m.postLockRestartNs = now;
    }
    int dacReady = 0;
    if (!preparePostLockSeekDAC(slot, now, &dacReady)) {
        return;
    }

    int access = quantapMusicAutomationQueryFailed;
    int hasPos = 0;
    double pos = 0;
    int initialIsPlaying = 1;
    probeMusicRestartPosition(&access, &hasPos, &pos, &initialIsPlaying);
    const double already = quantap_music_post_lock_already_at_zero_seconds();
    const int action = quantap_music_post_lock_restart_action(
        quantapMusicPostLockTriggerGridLock, access == quantapMusicAutomationGranted ? 1 : 0,
        permits, hasPos, pos, already);
    if (m.postLockPreSeekSec <= 0.0) {
        if (hasPos != 0 && pos > 0.0) {
            m.postLockPreSeekSec = pos;
        } else if (m.trackStartNs != 0) {
            m.postLockPreSeekSec = elapsedSeconds(m.trackStartNs, now);
        }
    }
    if (action == quantapMusicPostLockActionSkipAlreadyAtZero && m.postLockSeekTries != 0) {
        if (initialIsPlaying == 0) {
            quantap_music_post_lock_set_restart_paused(1);
        }
        armPostLockRestartGrace(slot);
        closeAfterVerifiedSeek(slot);
        logPlayFromZero(slot, hasPos, pos, quantapMusicPostLockOutcomeRestarted);
        finishPostLockSeek(slot, false);
        return;
    }
    if (action != quantapMusicPostLockActionRestart) {
        logPlayFromZero(slot, hasPos, pos, quantap_music_post_lock_restart_outcome(action, dacReady, 1, 1, 1));
        finishPostLockSeek(slot);
        return;
    }
    constexpr int kScrubTellCap = 3;
    const uint64_t sinceSeek = m.postLockSeekNs != 0 ? m.postLockSeekNs : now;
    if (hasPos == 0 && m.postLockSeekTries >= kScrubTellCap) {
        if (elapsedSeconds(sinceSeek, now) >= quantap_music_post_lock_post_scrub_timeout_seconds()) {
            disarmSeekPath(slot);
            logPlayFromZero(slot, hasPos, pos, quantap_music_post_lock_restart_outcome(quantapMusicPostLockActionRestart, dacReady, 1, 0, 0));
            finishPostLockSeek(slot);
        }
        return;
    }

    executePostLockMusicScrub(slot, access, hasPos, pos, dacReady, already);
}

void halResetPostLockRestartState(Slot* slot, bool keepCause) {
    if (slot == nullptr) {
        return;
    }
    if (MusicTapSourceState* m = musicStateIf(slot)) {
        if (!keepCause) {
            m->playFromZeroCause = quantapPlayFromZeroCauseNone;
        }
        m->postLockSeekTries = 0;
        m->postLockSpliceStep = 0;
        m->postLockRestartNs = 0;
        m->postLockSeekNs = 0;
        m->postLockPreSeekSec = 0.0;
        m->huntSeekLeftoverWipe = 0;
    }
    quantap_music_post_lock_set_restart_paused(0);
    disarmSeekPath(slot);
}

void executePostLockMusicScrub(
    Slot* slot,
    int access,
    int hasPos,
    double pos,
    int dacReady,
    double already) {
    if (musicStateIf(slot) == nullptr) {
        return;
    }
    armSeekPath(slot);
    int scriptResult = 0;
    int isPlaying = 1;
    int playOK = 0;
#if QUANTAP_TEST_HOOKS
    if (testHasMusicRestartHook() != 0) {
        testRunMusicRestart(&access, &hasPos, &pos, &playOK);
        testProbeMusicRestart(&access, &hasPos, &pos);
        scriptResult = testMusicRestartScriptResult();
    } else
#endif
    {
        (void)playOK;
        scriptResult = quantap_music_automation_restart_if_past(access, already);
        QuantapMusicAutomationProbe probe{};
        quantap_music_automation_probe(access, &probe);
        hasPos = probe.hasPosition;
        pos = probe.positionSecondsValue;
        isPlaying = probe.isPlayingFlag;
    }
    MusicTapSourceState& m = musicState(slot);
    m.postLockSeekTries += 1;
    const uint64_t toldAt = quantap_now_ns();
    if (m.postLockSeekNs == 0) {
        m.postLockSeekNs = toldAt;
    }
    quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentMusic,
                            "play post-lock scrub result=%d has=%d pos=%.2f", scriptResult, hasPos, pos);
    handlePostLockScrubOutcome(slot, scriptResult, hasPos, pos, isPlaying, dacReady, already, toldAt);
}

} // namespace sourcesink
} // namespace quantap
