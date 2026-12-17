#include "SourceToSinkInternal.hpp"
#include "SourceToSinkPostLockSeek.hpp"

#include "DACAUHALDoor.h"
#include "GridHuntListen.h"
#include "TrackRateNotify.h"
#include "DACDeadline.h"
#include "DSPBlock.h"
#include "DSPBlockX.h"
#include "PCMRingDoor.h"
#include "MusicPostLockDoor.h"
#include "PolicyTables.h"
#include "LocalDACProgramInternal.hpp"
#include "QuantapRTLog.h"
#include "TapPath.h"

#include <CoreAudio/CoreAudio.h>

namespace quantap {
namespace sourcesink {

int halRetargetAU(Slot* slot) {
    if (slot->hal.unit == nullptr) {
        return 0;
    }
    auto* unit = static_cast<AudioUnit>(slot->hal.unit);
    const int wasRunning = slot->hal.unitRunning;
    if (wasRunning != 0) {
        quantap_dac_auhal_stop(unit);
        slot->hal.unitRunning = 0;
        quantap_dac_deadline_unbind_timing(static_cast<QuantapDACDeadline*>(slot->hal.deadline));
    }
    quantap_dac_auhal_uninitialize(unit);
    const double egress = halEgressRate(slot);
    if (slot->rateWaits == 0) {
        halSetOutputClock(slot, egress);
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
    return halBringUpAU(slot, unit, egress, wasRunning != 0 || slot->playing != 0 ? 1 : 0);
}

void setLockedGridPhase(Slot* slot, int phase) {
    if (slot == nullptr) return;
    slot->facts.gridPhase = phase;
    if (auto* hunt = static_cast<QuantapGridHunt*>(slot->hal.hunt)) {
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
    if (handoffPacked(slot) == 0 && slot->hal.dspRun == nullptr) {
        const int musicBits = slot->facts.confirmBits >= 16 ? slot->facts.confirmBits : 24;
        const int endpointBits = quantap_sourcesink_park_endpoint_bits(
            slot->settings.endpointBits, slot->settings.dspOutputCeilingBits);
        return quantap_sourcesink_park_play_ring_bytes_per_frame(musicBits, endpointBits);
    }
    if (slot->hal.dspRun != nullptr) {
        QuantapDSPRunPipelineDiag dsp{};
        quantap_dsp_run_pipeline_diag(static_cast<QuantapDSPRun*>(slot->hal.dspRun), &dsp);
        if (dsp.packedBpf > 0) {
            return dsp.packedBpf;
        }
    }
    return 8;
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
        static_cast<QuantapPCMRing*>(slot->hal.egressRing));
    return n > static_cast<size_t>(0x7fffffff) ? 0x7fffffff : static_cast<int>(n);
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
    quantap_grid_hunt_set_lock_hold(static_cast<QuantapGridHunt*>(slot->hal.hunt), hold);
}

namespace {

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
        auto* unit = static_cast<AudioUnit>(slot->hal.unit);
        if (slot->hal.unitRunning != 0) {
            quantap_dac_auhal_stop(unit);
            slot->hal.unitRunning = 0;
            quantap_dac_deadline_unbind_timing(static_cast<QuantapDACDeadline*>(slot->hal.deadline));
        }
        quantap_dac_auhal_uninitialize(unit);
        handoffProgramClockIfNeeded(slot);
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
            slot->postLockClockArmed = 0;
            (void)halFailIntegerClient(slot, egress, slot->hal.physicalHz, "handoff-rate-wait");
            if (handoffPacked(slot) == 0 && unit != nullptr) {
                if (halBringUpAU(slot, unit, egress, slot->playing != 0 ? 1 : 0) != 0) {
                    quantap_rt_log_notef_at(
                        quantapLogAmountGeneral, quantapLogComponentDAC, "play handoff fallback au-fail egress=%.0f", egress);
                } else {
                    halReopenEgress(slot);
                }
            }
            slot->liveRateHandoff = 0;
            setHandoffLockHold(slot, 0);
            return;
        }
        if (halBringUpAU(slot, unit, egress, slot->playing != 0 ? 1 : 0) != 0) {
            quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentDAC, "play handoff au-fail egress=%.0f", egress);
        }
    } else if (slot->hal.unit == nullptr) {
        handoffProgramClockIfNeeded(slot);
    } else {
        quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentDAC, "play handoff keep-client egress=%.0f", egress);
    }
    slot->rateWaits = 0;
    halReopenEgress(slot);
    slot->liveRateHandoff = 0;
    setHandoffLockHold(slot, 0);
    slot->listenEgressPolls = 0;
    handoffClearPostLockClockArmed(slot);
    setLockedGridPhase(slot, quantapTrackRatePhasePlaying);
    quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentMusic,
                            "play handoff-go-live egress=%.0f locked=%.0f playing=%d",
                            egress,
                            slot->facts.lockedHz,
                            (int)slot->playing);
}

} // namespace

void halBeginLiveRateHandoff(Slot* slot) {
    if (slot == nullptr) {
        return;
    }
    const int holdLock = (slot->playing != 0 && slot->facts.lockedHz >= quantap_pcm_min_rate()) ? 1 : 0;
    setHandoffLockHold(slot, holdLock);
    if (auto* deadline = static_cast<QuantapDACDeadline*>(slot->hal.deadline)) {
        quantap_dac_deadline_set_egress_accepting(deadline, 0);
    }
    slot->liveRateHandoff = 1;
    slot->listenEgressPolls = 0;
    slot->listenHoldPolls = 0;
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
        quantap_pcm_ring_storage_wipe(static_cast<QuantapPCMRing*>(slot->hal.egressRing));
    }
    if (wipeIngress != 0 && slot->hal.ingressRing != nullptr) {
        quantap_pcm_ring_storage_wipe(static_cast<QuantapPCMRing*>(slot->hal.ingressRing));
    }
    if (wipeIngress != 0 && slot->hal.dspRun != nullptr) {
        quantap_dsp_run_request_reset(static_cast<QuantapDSPRun*>(slot->hal.dspRun));
    }
    if (slot->playing != 0 && slot->hal.dspRun != nullptr) {
        quantap_dsp_run_set_ingest(static_cast<QuantapDSPRun*>(slot->hal.dspRun), 1);
    }
    if (slot->playFromZeroCause != quantapPlayFromZeroCauseNone) {
        halRestartTrackFromZeroAfterHunt(slot);
    }
    const int primed = handoffPrimed(slot);
    quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentDAC,
                            "play handoff wait-prime egress=%.0f locked=%.0f primed=%d playing=%d wiped=%d",
                            halEgressRate(slot),
                            slot->facts.lockedHz,
                            primed,
                            (int)slot->playing,
                            wiped);
    if (slot->playFromZeroCause == quantapPlayFromZeroCauseNone &&
        quantap_sourcesink_live_rate_handoff_may_go_live(primed, slot->facts.lockedHz) != 0) {
        completeLiveRateHandoff(slot);
        return;
    }
    if (armListenEgressWait(slot) == 0) {
        quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentDAC, "play handoff wait-prime arm-fail");
    }
    // A fill already armed at this rate stays in Playing so the lock is visible while egress is muted.
    if (slot->liveRateHandoff != 0 && keepFill == 0) {
        setLockedGridPhase(slot, quantapTrackRatePhaseHandingOff);
    }
}

void halStepLiveRateHandoff(Slot* slot) {
    if (slot == nullptr || slot->liveRateHandoff == 0) {
        return;
    }
    const int polls = slot->listenEgressPolls;
    if (auto* path = static_cast<QuantapTapPath*>(slot->hal.path)) {
        if (quantap_tap_path_egress_hold_state(path) != 0 && polls >= 12) {
            quantap_tap_path_disarm_egress_hold(path);
        }
    }
    if (slot->playFromZeroCause != quantapPlayFromZeroCauseNone) {
        halRestartTrackFromZeroAfterHunt(slot);
    }
    if (quantap_audio_hunt_egress_gated() != 0) {
        (void)halPauseHoldReopen(slot);
    }
    const int primed = handoffPrimed(slot);
    if (slot->postLockSpliceStep > 0 ||
        quantap_music_post_lock_restart_paused() != 0 ||
        (slot->playFromZeroCause != quantapPlayFromZeroCauseNone &&
         slotKeepsOpeningFill(slot) == 0) ||
        quantap_sourcesink_live_rate_handoff_may_go_live(primed, slot->facts.lockedHz) == 0) {
        slot->listenEgressPolls = polls + 1;
        if (auto* deadline = static_cast<QuantapDACDeadline*>(slot->hal.deadline)) {
            quantap_dac_deadline_set_egress_accepting(deadline, 0);
        }
        quantap_rt_log_notef_at(quantapLogAmountDebug, quantapLogComponentDAC,
                                "play handoff wait-prime outB=%d need=%d poll=%d",
                                handoffHave(slot),
                                handoffNeed(slot),
                                slot->listenEgressPolls);
        if (armListenEgressWait(slot) == 0) {
            quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentDAC, "play handoff wait-prime arm-fail");
        }
        return;
    }
    completeLiveRateHandoff(slot);
}

void halCancelLiveRateHandoff(Slot* slot) {
    if (slot == nullptr) {
        return;
    }
    setHandoffLockHold(slot, 0);
    if (slot->liveRateHandoff == 0 && slot->listenEgressPolls == 0) {
        return;
    }
    const int polls = slot->listenEgressPolls;
    slot->liveRateHandoff = 0;
    slot->listenEgressPolls = 0;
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
