#include "SourceToSinkInternal.hpp"
#include "DSPBlockXInternal.h"
#include "SourceToSinkPostLockSeek.hpp"

#include "DACAUHALBridge.h"
#include "GridHuntListen.h"
#include "TrackRateNotify.h"
#include "DACDeadline.h"
#include "DSPBlock.h"
#include "DSPBlockX.h"
#include "PCMRingBridge.h"
#include "MusicPostLockBridge.h"
#include "PolicyTables.h"
#include "LocalDACProgramInternal.hpp"
#include "QuantapPCMWord.hpp"
#include "QuantapRTLog.h"
#include "SessionExecutionPlayPath.h"
#include "SessionOrchestrationState.h"
#include "TapPath.h"

#include <CoreAudio/CoreAudio.h>

namespace quantap {
namespace sourcesink {

int halRetargetAU(Slot* slot) {
    if (slot->hal.unit == nullptr) {
        return 0;
    }
    auto* unit = slot->hal.unit;
    const int wasRunning = slot->hal.unitRunning;
    if (halStopRunningAU(slot) == 0) {
        return 1;
    }
    if (halUninitAU(unit) == 0) {
        return 1;
    }
    slot->hal.unitUninitialized = 1;
    const double egress = halEgressRate(slot);
    if (slot->rateWaits == 0 && halSetOutputClock(slot, egress) == 0) {
        return 1;
    }
    const int lag = integerClientRateStillLags(slot, egress);
    if (lag > 0) {
        slot->rateWaits += 1;
        slot->retargetClockWait = 1;
        if (armListenEgressWait(slot) == 0) {
            slot->retargetClockWait = 0;
            slot->rateWaits = 0;
            quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentDAC, "play retarget rate-wait arm-fail");
            return halFailIntegerClient(slot, egress, slot->hal.physicalHz, "rate-wait");
        }
        return 0;
    }
    slot->retargetClockWait = 0;
    if (lag < 0) {
        slot->rateWaits = 0;
        return halFailIntegerClient(slot, egress, slot->hal.physicalHz, "rate-wait");
    }
    slot->rateWaits = 0;
    return halBringUpAU(slot, unit, egress, wasRunning != 0 || slotLoopState(slot).playing != 0 ? 1 : 0);
}

void setLockedGridPhase(Slot* slot, int phase) {
    if (slot == nullptr) return;
    slot->facts.gridPhase = phase;
    if (auto* hunt = slot->hal.hunt) {
        quantap_grid_hunt_set_session_phase(hunt, phase);
    }
}

namespace {

int handoffPacked(const Slot* slot) {
    const int dsp = slot->settings.dspOn != 0 && slot->hal.dspRun != nullptr ? 1 : 0;
    return quantap_source_to_sink_dsp_deadline_packed_egress(
        dsp, slot->hal.dspRun != nullptr ? 1 : 0, slot->hal.egressRing != nullptr ? 1 : 0);
}

int handoffBpf(const Slot* slot) {
    return halCurrentEgressBpf(slot, handoffPacked(slot));
}

int handoffNeed(const Slot* slot) {
    return quantap_sourcesink_listen_min_egress_bytes(
        quantap_sourcesink_listen_egress_multiplier(handoffPacked(slot), appliedMultiplier(slot)),
        handoffBpf(slot));
}

int handoffHave(const Slot* slot) {
    if (slot->hal.egressRing == nullptr) {
        return 0;
    }
    const size_t n = quantap_pcm_ring_storage_available(
        slot->hal.egressRing);
    return quantap::pcm::clampToInt32(n);
}

int handoffPrimed(const Slot* slot) {
    return quantap_sourcesink_live_rate_handoff_egress_primed(
        handoffHave(slot),
        quantap_sourcesink_listen_egress_multiplier(handoffPacked(slot), appliedMultiplier(slot)),
        handoffBpf(slot));
}

} // namespace

int integerClientRateStillLags(Slot* slot, double egress) {
    if (slot == nullptr || quantap_source_to_sink_au_want_integer_client(0) == 0 ||
        slot->hal.output == 0) {
        return 0;
    }
    QuantapPhysicalASBD physical{};
    const int has = quantap::dacprog::readFirstPhysical(slot->hal.output, &physical);
    if (has == 0 || !(egress >= quantap_pcm_min_rate())) return 0;
    halNotePhysical(slot, physical);
    if (quantap_hal_rate_matches(physical.sampleRate, egress) != 0) return 0;
    // Ten polls, then stop; proceeding on a stale rate fails packed Mix×L.
    return slot->rateWaits >= 10 ? -1 : 1;
}

void setHandoffLockHold(Slot* slot, int hold) {
    if (slot == nullptr || slot->hal.hunt == nullptr) return;
    quantap_grid_hunt_set_lock_hold(slot->hal.hunt, hold);
}

namespace {

void handoffRetryLater(Slot* slot, const char* why) {
    if (armListenEgressWait(slot) == 0) {
        quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentDAC, "play handoff %s arm-fail", why);
    }
}

void completeLiveRateHandoff(Slot* slot) {
    const double egress = halEgressRate(slot);
    const double deviceHz = slot->hal.physicalHz >= quantap_pcm_min_rate() ? slot->hal.physicalHz
                                                                           : slot->hal.clientHz;
    const int wantInteger = quantap_source_to_sink_au_want_integer_client(0);
    const int restart = slot->hal.unit == nullptr
                            ? 0
                            : quantap_sourcesink_live_rate_handoff_restarts_client(
                                  slot->hal.unitRunning,
                                  deviceHz,
                                  slot->hal.clientHz,
                                  egress,
                                  slot->hal.auClientIsFloat,
                                  wantInteger);
    if (restart != 0) {
        auto* unit = slot->hal.unit;
        if (halStopRunningAU(slot) == 0) {
            handoffRetryLater(slot, "stop-fail");
            return;
        }
        if (halUninitAU(unit) == 0) {
            handoffRetryLater(slot, "uninit-fail");
            return;
        }
        slot->hal.unitUninitialized = 1;
        if (handoffProgramClockIfNeeded(slot) == 0) {
            handoffRetryLater(slot, "clock-fail");
            return;
        }
        // Wait until a later poll sees the rate so one early physical read doesn't fail integer client.
        const int lag = integerClientRateStillLags(slot, egress);
        if (lag > 0) {
            slot->rateWaits += 1;
            if (armListenEgressWait(slot) == 0) {
                quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentDAC, "play handoff rate-wait arm-fail");
            }
            return;
        }
        if (lag < 0) {
            quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentDAC,
                                    "play handoff rate-wait give-up egress=%.0f physical=%.0f",
                                    egress,
                                    slot->hal.physicalHz);
            slot->rateWaits = 0;
            MusicTapSourceState* music = musicStateIf(slot);
            if (music != nullptr) music->postLockClockArmed = 0;
            (void)halFailIntegerClient(slot, egress, slot->hal.physicalHz, "handoff-rate-wait");
            if (handoffPacked(slot) == 0 && unit != nullptr) {
                if (halBringUpAU(slot, unit, egress, slotLoopState(slot).playing != 0 ? 1 : 0) != 0) {
                    quantap_rt_log_notef_at(
                        quantapLogAmountGeneral, quantapLogComponentDAC, "play handoff fallback au-fail egress=%.0f", egress);
                } else {
                    halReopenEgress(slot);
                }
            } else {
                (void)halFailOpenDAC(slot);
            }
            if (music != nullptr) {
                music->liveRateHandoff = 0;
                music->listenEgressPolls = 0;
            }
            setHandoffLockHold(slot, 0);
            return;
        }
        if (halBringUpAU(slot, unit, egress, slotLoopState(slot).playing != 0 ? 1 : 0) != 0) {
            quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentDAC, "play handoff au-fail egress=%.0f", egress);
            handoffRetryLater(slot, "au-fail");
            return;
        }
    } else if (slot->hal.unit == nullptr) {
        if (handoffProgramClockIfNeeded(slot) == 0) {
            handoffRetryLater(slot, "clock-fail");
            return;
        }
    } else {
        quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentDAC, "play handoff keep-client egress=%.0f", egress);
    }
    slot->rateWaits = 0;
    halReopenEgress(slot);
    if (halMayAcceptEgress(slot) != 0) {
        quantap_session_orch_set_hold_cause(quantapMusicPostLockHoldNone);
        quantap_session_orch_set_reclock_phase(quantapReclockReady);
        QuantapSessionExecutionPlayBindings path{};
        if (quantap_play_path_copy(&path) != 0 && path.reclockBox != nullptr) {
            auto* box = static_cast<QuantapReclockBox*>(path.reclockBox);
            (void)quantap_reclock_box_mark_unchecked(box, quantap_reclock_box_generation(box));
        }
        if (MusicTapSourceState* music = musicStateIf(slot)) {
            music->liveRateHandoff = 0;
            music->listenEgressPolls = 0;
        }
        setHandoffLockHold(slot, 0);
        handoffClearPostLockClockArmed(slot);
        setLockedGridPhase(slot, quantapTrackRatePhasePlaying);
    } else {
        handoffRetryLater(slot, "reopen-hold");
        return;
    }
    quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentMusic,
                            "play handoff-go-live egress=%.0f locked=%.0f playing=%d",
                            egress,
                            slot->facts.lockedHz,
                            (int)slotLoopState(slot).playing);
}

} // namespace

void halBeginLiveRateHandoff(Slot* slot) {
    MusicTapSourceState* music = musicStateIf(slot);
    if (music == nullptr) {
        return;
    }
    const int32_t playing = slotLoopState(slot).playing;
    const int holdLock = (playing != 0 && slot->facts.lockedHz >= quantap_pcm_min_rate()) ? 1 : 0;
    setHandoffLockHold(slot, holdLock);
    if (auto* deadline = slot->hal.deadline) {
        quantap_dac_deadline_set_egress_accepting(deadline, 0);
    }
    music->liveRateHandoff = 1;
    music->listenEgressPolls = 0;
    music->listenHoldPolls = 0;
    // Callers already published new plan and took a new generation; wipe stale pre-handoff bytes.
    const int keepFill = slotKeepsOpeningFill(slot);
    const double egress = halEgressRate(slot);
    const double current = slot->hal.physicalHz >= quantap_pcm_min_rate()
                               ? slot->hal.physicalHz
                               : slot->hal.clientHz;
    const int staleEgress =
        quantap_sourcesink_live_rate_handoff_should_set_nominal(current, egress) != 0 ? 1 : 0;
    // Ingress of a kept fill is already at the new rate feeding the FIR, so keep it.
    const int wipeEgress = keepFill == 0 || staleEgress != 0 ? 1 : 0;
    const int wipeIngress = keepFill == 0 ? 1 : 0;
    const int wiped = wipeEgress != 0 || wipeIngress != 0 ? handoffHave(slot) : 0;
    if (wipeEgress != 0 && slot->hal.egressRing != nullptr) {
        quantap_pcm_ring_storage_wipe(slot->hal.egressRing);
    }
    if (wipeIngress != 0 && slot->hal.ingressRing != nullptr) {
        quantap_pcm_ring_storage_wipe(slot->hal.ingressRing);
    }
    if (wipeIngress != 0 && slot->hal.dspRun != nullptr) {
        quantap_dsp_run_request_reset(slot->hal.dspRun);
    }
    if (playing != 0 && slot->hal.dspRun != nullptr) {
        quantap_dsp_run_set_ingest(slot->hal.dspRun, 1);
    }
    if (music->playFromZeroCause != quantapPlayFromZeroCauseNone) {
        halRestartTrackFromZeroAfterHunt(slot);
    }
    const int primed = handoffPrimed(slot);
    quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentDAC,
                            "play handoff wait-prime egress=%.0f locked=%.0f primed=%d playing=%d wiped=%d",
                            halEgressRate(slot),
                            slot->facts.lockedHz,
                            primed,
                            (int)playing,
                            wiped);
    if (music->playFromZeroCause == quantapPlayFromZeroCauseNone &&
        quantap_sourcesink_live_rate_handoff_may_go_live(primed, slot->facts.lockedHz) != 0) {
        completeLiveRateHandoff(slot);
        return;
    }
    if (armListenEgressWait(slot) == 0) {
        quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentDAC, "play handoff wait-prime arm-fail");
        music->liveRateHandoff = 0;
        music->listenEgressPolls = 0;
        setHandoffLockHold(slot, 0);
        return;
    }
    // A fill already armed at this rate stays in Playing so the lock is visible while egress is muted.
    if (music->liveRateHandoff != 0 && keepFill == 0) {
        setLockedGridPhase(slot, quantapTrackRatePhaseHandingOff);
    }
}

void halStepLiveRateHandoff(Slot* slot) {
    MusicTapSourceState* music = musicStateIf(slot);
    if (music == nullptr || music->liveRateHandoff == 0) {
        return;
    }
    if (auto* path = slot->hal.path) {
        if (music->playFromZeroCause == quantapPlayFromZeroCauseNone &&
            quantap_tap_path_egress_hold_state(path) != 0 &&
            music->listenEgressPolls >= 12) {
            quantap_tap_path_disarm_egress_hold(path);
        }
    }
    if (music->playFromZeroCause != quantapPlayFromZeroCauseNone) {
        halRestartTrackFromZeroAfterHunt(slot);
    }
    if (quantap_audio_hunt_egress_gated() != 0) {
        (void)halPauseHoldReopen(slot);
    }
    const int primed = handoffPrimed(slot);
    if (music->postLockSpliceStep > 0 ||
        quantap_music_post_lock_restart_paused() != 0 ||
        (music->playFromZeroCause != quantapPlayFromZeroCauseNone &&
         slotKeepsOpeningFill(slot) == 0) ||
        quantap_sourcesink_live_rate_handoff_may_go_live(primed, slot->facts.lockedHz) == 0) {
        music->listenEgressPolls += 1;
        if (auto* deadline = slot->hal.deadline) {
            quantap_dac_deadline_set_egress_accepting(deadline, 0);
        }
        quantap_rt_log_notef_at(quantapLogAmountDebug, quantapLogComponentDAC,
                                "play handoff wait-prime outB=%d need=%d poll=%d",
                                handoffHave(slot),
                                handoffNeed(slot),
                                music->listenEgressPolls);
        if (armListenEgressWait(slot) == 0) {
            quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentDAC, "play handoff wait-prime arm-fail");
            music->liveRateHandoff = 0;
            music->listenEgressPolls = 0;
            setHandoffLockHold(slot, 0);
        }
        return;
    }
    completeLiveRateHandoff(slot);
}

void halCancelLiveRateHandoff(Slot* slot) {
    MusicTapSourceState* music = musicStateIf(slot);
    if (slot == nullptr) {
        return;
    }
    setHandoffLockHold(slot, 0);
    if (music == nullptr || (music->liveRateHandoff == 0 && music->listenEgressPolls == 0)) {
        return;
    }
    const int polls = music->listenEgressPolls;
    music->liveRateHandoff = 0;
    music->listenEgressPolls = 0;
    handoffClearPostLockClockArmed(slot);
    if (slot->facts.lockedHz >= quantap_pcm_min_rate() &&
        (slot->facts.gridPhase == quantapTrackRatePhasePlaying ||
         slot->facts.gridPhase == quantapTrackRatePhaseHandingOff)) {
        setLockedGridPhase(slot, quantapTrackRatePhasePlaying);
    }
    quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentDAC,
                            "play handoff cancel polls=%d locked=%.0f", polls, slot->facts.lockedHz);
}

} // namespace sourcesink
} // namespace quantap
