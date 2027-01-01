#include "SourceToSinkInternal.hpp"
#include "DSPBlockXInternal.h"
#include "SourceToSinkClockTest.h"
#include "SourceToSinkSettingsLog.hpp"
#include "AudioDeadlinePolicy.h"
#include "AudioHALProperty.hpp"
#include "DACAUHALBridge.h"
#include "LocalDACProgramInternal.hpp"
#include "DACDeadline.h"
#include "DACControl.h"
#include "DSPBlock.h"
#include "DSPKernelBridge.h"
#include "DSPQuantizer.h"
#include "LivePipelineBridge.h"
#include "MixClockPlan.hpp"
#include "PolicyTables.h"
#include "MixPlaybackBridge.h"
#include "TapHALBridge.h"
#include "MixHALBridge.h"
#include "LocalDACProgram.h"
#include "GridHuntListen.h"
#include "HTTPIdleRearm.h"
#include "TapPath.h"
#include "TapPathHandoff.h"
#include "AudioTimingAcc.hpp"
#include "PCMRingBridge.h"
#include "QuantapRTLog.h"
#include <CoreFoundation/CoreFoundation.h>
#include "PolicyTablesSourceToSink.h"
#include <cmath>
#include <climits>
#include <time.h>
#include "GridHuntPlayExecutionBridge.h"
#include "GridSessionBridge.h"
#include "HardLeaveBridge.h"
#include "KeepLeaveBridge.h"
#include "MusicPostLockBridge.h"
#include "SessionOrchestrationState.h"
#include "TrackRateNotify.h"

namespace quantap {
namespace sourcesink {

namespace {

void halBumpMixNominal(Slot* slot, double park) {
    if (slot == nullptr || slot->hal.mixDevice == 0 || !(park >= quantap_pcm_min_rate())) {
        return;
    }
    double cur = 0;
    if (quantap_mix_hal_get_nominal_sample_rate(slot->hal.mixDevice, &cur) != 0) {
        return;
    }
    if (std::fabs(cur - park) / park > 0.002) {
        return;
    }
    const double alt = quantap_grid_hunt_next_candidate(park, 0);
    if (!(alt >= quantap_pcm_min_rate()) || quantap_hal_rate_matches(alt, park) != 0) {
        return;
    }
    if (quantap_mix_dump_set_nominal_sample_rate(slot->hal.mixDevice, alt) != 0) {
        quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentMixClock,
                                "play mix-bump alt-fail park=%.0f via=%.0f", park, alt);
        return;
    }
    int restored = 0;
    for (int attempt = 0; attempt < 2; ++attempt) {
        if (quantap_mix_dump_set_nominal_sample_rate(slot->hal.mixDevice, park) == 0) {
            restored = 1;
            break;
        }
    }
    if (restored == 0) {
        slot->hal.mixHz = alt;
        quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentMixClock,
                                "play mix-bump restore-fail park=%.0f via=%.0f", park, alt);
        return;
    }
    slot->hal.mixHz = park;
    quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentMixClock, "play mix-bump park=%.0f via=%.0f", park, alt);
}

int halMixParkShouldBumpNominal(const char* why) {
    if (why == nullptr || why[0] == '\0') {
        return 0;
    }
    return std::strcmp(why, "steal") == 0 || std::strcmp(why, "silence-nudge") == 0 ||
                   std::strcmp(why, "kick") == 0
               ? 1
               : 0;
}

} // namespace

void halEnsureMixPark(Slot* slot, const char* reason) {
    const double parkHz = slot != nullptr ? slotLoopState(slot).parkHz : 0.0;
    if (slot == nullptr || slot->hal.mixDevice == 0 || !(parkHz >= quantap_pcm_min_rate())) {
        return;
    }
    const char* why = reason != nullptr && reason[0] != '\0' ? reason : "park";
    if (quantap_mix_dump_set_nominal_sample_rate(slot->hal.mixDevice, parkHz) == 0) {
        slot->hal.mixHz = parkHz;
        if (slot->control != nullptr) {
            quantap_control_mix_clock_note_loopback_hz(slot->control, parkHz);
        }
        quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentMixClock, "play mix-park hz=%.0f why=%s", parkHz, why);
        if (halMixParkShouldBumpNominal(why) != 0) {
            halBumpMixNominal(slot, parkHz);
            quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentMixClock, "play steal mix-kick hz=%.0f why=%s", parkHz, why);
        }
        slot->hal.monitorMixParked = 1;
        slot->hal.mixKickAfterSteal = 0;
        return;
    }
    quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentMixClock, "play mix-park fail hz=%.0f why=%s", parkHz, why);
}

void halNoteAUClient(Slot* slot, const AudioStreamBasicDescription& client) {
    if (slot == nullptr) {
        return;
    }
    const int channels = std::max(static_cast<int>(client.mChannelsPerFrame), 1);
    const bool planar = (client.mFormatFlags & kAudioFormatFlagIsNonInterleaved) != 0;
    int container = static_cast<int>(client.mBytesPerFrame);
    if (!planar) {
        container /= channels;
    }
    slot->hal.auClientContainerBytes = std::max(container, 1);
    slot->hal.auClientBits =
        client.mBitsPerChannel > 0 ? static_cast<int32_t>(client.mBitsPerChannel) : 32;
    slot->hal.auClientAlignedHigh =
        (client.mFormatFlags & kAudioFormatFlagIsAlignedHigh) != 0 ? 1 : 0;
    slot->hal.auClientIsFloat =
        (client.mFormatFlags & kAudioFormatFlagIsFloat) != 0 ? 1 : 0;
    if (client.mSampleRate >= quantap_pcm_min_rate()) {
        slot->hal.clientHz = client.mSampleRate;
    }
    slot->hal.integerDeclined = 0;
    slot->hal.integerDeclineStatus = 0;
    slot->hal.integerDeclineRateHz = 0;
}

void halNotePhysical(Slot* slot, const QuantapPhysicalASBD& physical) {
    slot->hal.physical = physical;
    slot->hal.physicalHz = physical.sampleRate;
}

int halAdoptTapNominal(Slot* slot) {
    const double parkHz = slot != nullptr ? slotLoopState(slot).parkHz : 0.0;
    if (slot == nullptr || slot->hal.ioArmed == 0 || slot->hal.aggregate == 0 || !(parkHz >= quantap_pcm_min_rate())) {
        return 1;
    }
    double cur = 0;
    if (quantap_mix_hal_get_nominal_sample_rate(slot->hal.aggregate, &cur) == 0 &&
        quantap_live_pipeline_adopt_tap_rate_skip(cur, parkHz) != 0) {
        return 1;
    }
    if (quantap_tap_set_nominal_sample_rate(slot->hal.aggregate, parkHz) != 0) {
        quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentMixClock, "play tap-adopt fail hz=%.0f", parkHz);
        return 0;
    }
    return 1;
}

QuantapMixClockRoute halMixRoute(const Slot* slot) {
    QuantapMixClockRoute route{};
    route.loopback = slot->hal.mixDevice;
    // Mix hops set Music's output (Mix dump), never the DAC.
    route.outputDevice = slot->hal.mixDevice != 0 ? slot->hal.mixDevice : slot->hal.output;
    route.localDAC = slot->hal.output;
    route.tapDevice = slot->hal.aggregate;
    route.tapProcessID = slot->hal.process;
    route.tapASBDHz = slotLoopState(slot).parkHz;
    route.processTapCapture = 1;
    route.tapIOStartArmed = slot->hal.ioArmed;
    route.tapBoundOrMinted = slot->hal.tap != 0 ? 1 : 0;
    return route;
}

int halMix(Slot* slot, int mixPath) {
    if (slot == nullptr || slot->loop == nullptr) {
        return 0;
    }
    QuantapMixClockPlanC plan = quantap_mix_clock_plan_for_path(mixPath, 0, 0, 0, 0, 0);
    slot->loop->mixClock().setRoute(halMixRoute(slot));
    QuantapControlMixClockRequestPayload req{};
    req.rate = slotLoopState(slot).parkHz;
    req.authority = plan.authority;
    req.path = mixPath;
    const auto result = slot->loop->mixClock().run(req);
    if (mixPath == quantapMixPathGridHunt) {
        if (MusicTapSourceState* music = musicStateIf(slot)) music->lastSilentNudgeNs = quantap_now_ns();
    }
    if (result.mStatus != 0) {
        return 0;
    }
    if (mixPath == quantapMixPathGridHunt && slot->hal.ioArmed != 0) {
        if (halAdoptTapNominal(slot) == 0) {
            return 0;
        }
        halPrepare(slot);
    }
    return 1;
}

double halEgressRate(const Slot* slot) {
    const double park = slotLoopState(slot).parkHz >= quantap_pcm_min_rate() ? slotLoopState(slot).parkHz : quantap_pcm_min_rate();
    if (slot->settings.dspOn != 0 && slot->hal.dspRun != nullptr) {
        return park * appliedMultiplier(slot);
    }
    return park;
}

int halSetOutputClock(Slot* slot, double rate) {
    if (slot == nullptr || slot->hal.output == 0 || !(rate >= quantap_pcm_min_rate())) {
        return 1;
    }
    if (slot->hal.mixDevice != 0 && slot->hal.output == slot->hal.mixDevice) {
        return 1;
    }
    if (quantap_sourcesink_endpoint_bits_ready(slot->settings.endpointBits) == 0) {
        return 1;
    }
#if QUANTAP_TEST_HOOKS
    testNoteOutputClock(rate);
#endif
    const int bits = quantap_sourcesink_park_endpoint_bits(
        slot->settings.endpointBits, slot->settings.dspOutputCeilingBits);
    if (quantap_local_dac_program_set_output_sample_rate(slot->hal.output, rate, bits, 0, 0, 0, 0) == 0) {
        quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentDAC,
                                "play dac SetNominal fail out=%u rate=%.0f bits=%d",
                                (unsigned)slot->hal.output,
                                rate,
                                bits);
        return 0;
    }
    quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentDAC,
                            "play dac SetNominal out=%u rate=%.0f bits=%d",
                            (unsigned)slot->hal.output,
                            rate,
                            bits);
    return 1;
}

int halCurrentEgressBpf(const Slot* slot, int packedEgress) {
    if (slot == nullptr) {
        return 8;
    }
    auto run = retainHALPointer<QuantapDSPRun, quantap_dsp_run_retain, quantap_dsp_run_release>(
        const_cast<Slot*>(slot), &HAL::dspRun);
    if (packedEgress == 0 && !run) {
        const int musicBits = slot->facts.confirmBits >= 16 ? slot->facts.confirmBits : 24;
        const int endpointBits = quantap_sourcesink_park_endpoint_bits(
            slot->settings.endpointBits, slot->settings.dspOutputCeilingBits);
        return quantap_sourcesink_park_play_ring_bytes_per_frame(musicBits, endpointBits);
    }
    if (run) {
        QuantapDSPRunPipelineDiag dsp{};
        quantap_dsp_run_pipeline_diag(run.get(), &dsp);
        if (dsp.packedBpf > 0) {
            return dsp.packedBpf;
        }
    }
    return 8;
}

void slotTrimKeptFillDSPLead(Slot* slot) {
    if (slot == nullptr) {
        return;
    }
    if (slot->control != nullptr && !slot->control->isVirtual() &&
        slot->loop != nullptr && slot->loop->mode() == quantap::control::ControlLoop::Mode::kThreaded &&
        !slot->loop->isLoopThread()) {
        (void)queueOnControlLoop(slot, [](void* raw) -> int32_t {
            slotTrimKeptFillDSPLead(static_cast<Slot*>(raw));
            return 0;
        });
        return;
    }
    auto run = retainHALPointer<QuantapDSPRun, quantap_dsp_run_retain, quantap_dsp_run_release>(slot, &HAL::dspRun);
    if (!run) {
        return;
    }
    if (slotKeepsOpeningFill(slot) == 0 && slot->pauseHoldFIRFrozen == 0) {
        return;
    }
    quantap_dsp_run_set_egress_lead(run.get(), 0);
}

} // namespace sourcesink
} // namespace quantap

namespace quantap {
namespace sourcesink {

namespace {

void halDrainHuntPlayPrepare(Slot* slot) {
    const SlotJobState& ls = slotLoopState(slot);
    if (halLocalDACWaitingForDevice(slot) == 0 &&
        quantap_sourcesink_hunt_may_configure_dsp(
            ls.job == Job::kStart ? 1 : 0, (slot->settings.dspOn != 0 && halDSPNeedsConfigure(slot) != 0) ? 1 : 0) != 0) {
        (void)halConfigureDSP(slot);
        return;
    }
    if (ls.playing != 0 && ls.job != Job::kStart && slot->hal.unit != nullptr) {
        const double egress = halEgressRate(slot);
        const double current = slot->hal.physicalHz >= quantap_pcm_min_rate() ? slot->hal.physicalHz : slot->hal.clientHz;
        halPrepare(slot);
        const MusicTapSourceState* m = musicStateIf(slot);
        if (quantap_sourcesink_live_rate_handoff_should_set_nominal(current, egress) != 0 ||
            (m != nullptr && m->playFromZeroCause != quantapPlayFromZeroCauseNone)) {
            halBeginLiveRateHandoff(slot);
        }
        return;
    }
    halPrepare(slot);
}

void halDrainHuntPlayDeadline(
    Slot* slot,
    const QuantapGridHuntPlayApplyResult& play,
    int* outAccepting,
    const char** outAcceptWhy) {
    const SlotJobState& ls = slotLoopState(slot);
    const MusicTapSourceState* m = musicStateIf(slot);
    const int handoff = m != nullptr ? m->liveRateHandoff : 0;
    const int cause = m != nullptr ? m->playFromZeroCause : quantapPlayFromZeroCauseNone;
    if (quantap_http_idle_rearm_remote_renderer_now() != 0 &&
        quantap_http_idle_rearm_remote_without_local_monitor_now() != 0 &&
        (slot->hal.deadline != nullptr || slot->hal.unit != nullptr)) {
        halTeardownDACOutput(slot, true);
    }
    if (slot->hal.deadline == nullptr) {
        const int remoteAction = quantap_listen_action(
            slot->facts.cadenceMatches, slot->facts.cadenceLost, slot->facts.measuredHz,
            slot->hal.unit != nullptr ? 1 : 0, 0, ls.playing != 0 ? 1 : 0);
        if (quantap_http_idle_rearm_remote_renderer_now() != 0 && ls.playing != 0 &&
            handoff == 0 && slotMayOpenEgress(slot) != 0 &&
            remoteAction != quantapListenHoldMuted && remoteAction != quantapListenHoldMutedRetry) {
            if (auto* hunt = slot->hal.hunt) quantap_grid_hunt_apply_open_egress(hunt);
            if (slot->settings.dspOn != 0 && slot->hal.dspRun != nullptr) quantap_dsp_run_set_ingest(slot->hal.dspRun, 1);
            *outAccepting = 1;
            *outAcceptWhy = "remote";
        }
        return;
    }
    auto* deadline = slot->hal.deadline;
    if (handoff != 0 || ls.job == Job::kStart) {
        quantap_dac_deadline_set_egress_accepting(deadline, 0);
        *outAcceptWhy = handoff != 0 ? "handoff" : "start-wait-listen";
    } else if (ls.playing != 0) {
        if (play.runPostLockRestart != 0 && cause != quantapPlayFromZeroCauseNone) {
            halRestartTrackFromZeroAfterHunt(slot);
            halBeginLiveRateHandoff(slot);
            *outAcceptWhy = "handoff";
        } else {
            // Hunt Play verdict (bit-level grid votes) is the unmute proof.
            halReopenEgress(slot);
            *outAccepting = quantap_dac_deadline_egress_accepting(deadline);
            *outAcceptWhy = *outAccepting != 0 ? "listen" : "reopen-hold";
        }
    } else {
        quantap_dac_deadline_set_egress_accepting(deadline, 0);
        *outAcceptWhy = "pre-start-mute";
    }
}

struct HuntPlaySnap {
    double lockedHz = 0;
    double candidateHz = 0;
    double measuredHz = 0;
    int cadenceLost = 0;
    int cadenceMatches = 0;
    int phase = 0;
    double parkHz = 0;
    int sourceBits = 0;
    int confirmBits = 0;
    int sourceDepthHeld24 = 0;
    int huntSweeps = 0;
    int silentNudgeCount = 0;
    uint64_t lastSilentNudgeNs = 0;
    int huntWaitAudio = 0;
};

HuntPlaySnap captureHuntPlay(const Slot* slot) {
    const SlotJobState& ls = slotLoopState(slot);
    const MusicTapSourceState* m = musicStateIf(slot);
    HuntPlaySnap snap{};
    snap.lockedHz = slot->facts.lockedHz;
    snap.candidateHz = slot->facts.candidateHz;
    snap.measuredHz = slot->facts.measuredHz;
    snap.cadenceLost = slot->facts.cadenceLost;
    snap.cadenceMatches = slot->facts.cadenceMatches;
    snap.phase = slot->facts.gridPhase;
    snap.parkHz = ls.parkHz;
    snap.sourceBits = slot->facts.sourceBits;
    snap.confirmBits = slot->facts.confirmBits;
    snap.sourceDepthHeld24 = ls.sourceDepthHeld24;
    snap.huntSweeps = m != nullptr ? m->huntSweeps : 0;
    snap.silentNudgeCount = m != nullptr ? m->silentNudgeCount : 0;
    snap.lastSilentNudgeNs = m != nullptr ? m->lastSilentNudgeNs : 0;
    snap.huntWaitAudio = slot->huntWaitAudio.load();
    return snap;
}

void restoreHuntPlay(Slot* slot, QuantapGridHunt* hunt, const HuntPlaySnap& snap) {
    SlotJobState& ls = slotLoopState(slot);
    MusicTapSourceState* m = musicStateIf(slot);
    slot->facts.lockedHz = snap.lockedHz;
    slot->facts.candidateHz = snap.candidateHz;
    slot->facts.measuredHz = snap.measuredHz;
    slot->facts.cadenceLost = snap.cadenceLost;
    slot->facts.cadenceMatches = snap.cadenceMatches;
    slot->facts.gridPhase = snap.phase;
    ls.parkHz = snap.parkHz;
    slot->facts.sourceBits = snap.sourceBits;
    slot->facts.confirmBits = snap.confirmBits;
    ls.sourceDepthHeld24 = snap.sourceDepthHeld24;
    if (m != nullptr) {
        m->huntSweeps = snap.huntSweeps;
        m->silentNudgeCount = snap.silentNudgeCount;
        m->lastSilentNudgeNs = snap.lastSilentNudgeNs;
    }
    slot->huntWaitAudio.store(snap.huntWaitAudio);
    if (m == nullptr || m->liveRateHandoff == 0) quantap_grid_hunt_set_session_phase(hunt, snap.phase);
}

} // namespace

void halDrainHuntPlay(Slot* slot, QuantapGridHunt* hunt, const QuantapGridHuntDecision& decision) {
    SlotJobState& ls = slotLoopState(slot);
    MusicTapSourceState* m = musicStateIf(slot);
    const HuntPlaySnap saved = captureHuntPlay(slot);
    slot->huntWaitAudio.store(0);
    if (m != nullptr) {
        m->silentNudgeCount = 0;
        m->lastSilentNudgeNs = 0;
    }
    const double hz = decision.candidateHz >= quantap_pcm_min_rate() ? decision.candidateHz : ls.parkHz;
    const int bits = decision.bits >= 16 ? decision.bits : slot->facts.sourceBits;
    const int hold = quantap_session_orch_hold_cause();
    const int cancelled = slot->cancel.load() != 0 ? 1 : 0;
    QuantapGridHuntPlayApplyResult play{};
    // Consult before phase is overwritten so scrub vs keep-open has one owner.
    quantap_grid_hunt_play_execution_consult(
        slot->facts.gridPhase,
        hold,
        0,
        0,
        0,
        hz,
        bits,
        slot->settings.dspOn != 0 ? 1 : 0,
        0,
        0,
        cancelled,
        0,
        &play);
    if (play.aborted != 0) {
        restoreHuntPlay(slot, hunt, saved);
        quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentHunt, "grid-hunt play aborted hz=%d", quantap_round_hz(hz));
        return;
    }
    const int sameLock =
        (slot->facts.gridPhase == quantapTrackRatePhasePlaying ||
         slot->facts.gridPhase == quantapTrackRatePhaseHandingOff) &&
        slot->facts.lockedHz >= quantap_pcm_min_rate() &&
        quantap_hal_rate_matches(slot->facts.lockedHz, hz) != 0;
    if (m != nullptr) m->huntSweeps = 0;
    slot->facts.lockedHz = hz;
    slot->facts.candidateHz = hz;
    slot->facts.measuredHz = hz;
    slot->facts.cadenceLost = 0;
    slot->facts.cadenceMatches = 1;
    if (m == nullptr || m->liveRateHandoff == 0) {
        slot->facts.gridPhase = quantapTrackRatePhasePlaying;
        quantap_grid_hunt_set_session_phase(hunt, quantapTrackRatePhasePlaying);
    }
    if (decision.bits >= 16) {
        const int atStart = slot->facts.gridPhase == quantapTrackRatePhaseHunting ? 1 : 0;
        ls.sourceDepthHeld24 = quantap_source_depth_held24(ls.playing, atStart, ls.sourceDepthHeld24, decision.bits);
        const int shown = quantap_source_depth_for_play(ls.playing, atStart, ls.sourceDepthHeld24, decision.bits);
        if (shown >= 16) {
            slot->facts.sourceBits = shown;
            if (shown == decision.bits) slot->facts.confirmBits = decision.bits;
        }
    }
    // Honor cause set at step-to; a cleared cause means restart already happened.
    ls.parkHz = hz;
    if (sameLock == 0 || quantap_hal_rate_matches(ls.parkHz, hz) == 0) {
        if (halMix(slot, quantapMixPathGridHunt) == 0) {
            restoreHuntPlay(slot, hunt, saved);
            return;
        }
        if (play.setProvenRate != 0) quantap_grid_hunt_apply_set_proven_rate(hunt, hz);
        if (play.keepOpenPlay != 0) quantap_grid_hunt_apply_open_egress(hunt);
    }
    // Keep DAC bring-up on StartRenderer/ListenStart rather than auto-starting DAC on hunt lock.
    int accepting = 0;
    const char* acceptWhy = "no-dac";
    if (sameLock == 0) {
        halDrainHuntPlayPrepare(slot);
    } else {
        halPromoteSameRateDepthIfNeeded(slot);
    }
    halDrainHuntPlayDeadline(slot, play, &accepting, &acceptWhy);
    int ingest = ls.playing != 0 || slot->facts.lockedHz >= quantap_pcm_min_rate() ? 1 : 0;
    if (slot->hal.dspRun != nullptr) {
        QuantapDSPRunPipelineDiag diag{};
        quantap_dsp_run_pipeline_diag(slot->hal.dspRun, &diag);
        ingest = diag.ingestOn;
    }
    if (sameLock == 0) {
        quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentHunt,
                                "grid-hunt play hz=%d bits=%d accept=%d why=%s ingest=%d",
                                quantap_round_hz(hz),
                                bits,
                                accepting,
                                acceptWhy,
                                ingest);
        quantap_control_nudge_main(slot->control);
    }
}

void applyOpenPendingKeepIfPlaying(Slot* slot) {
    if (slot == nullptr || quantap_hunt_egress_pending_open() == 0) {
        return;
    }
    const int phase = slot->facts.gridPhase;
    if (quantap_grid_session_owns_lock_rate(phase) == 0) {
        quantap_hunt_egress_set_pending_open(0);
        return;
    }
    if (quantap_grid_session_may_arm_pending_keep_egress(phase) == 0 ||
        quantap_grid_hunt_may_open_keep_egress(
            slot->facts.digitallySilent, slot->facts.musicRunningOutput) == 0) {
        return;
    }
    if (quantap_audio_hunt_egress_gated() == 0) {
        quantap_hunt_egress_set_pending_open(0);
        return;
    }
    auto* hunt = slot->hal.hunt;
    if (hunt != nullptr) {
        quantap_grid_hunt_apply_open_egress(hunt);
    }
}

int halHuntRunApplyWake(Slot* slot) {
    if (slot == nullptr) {
        return 0;
    }
    QuantapGridHuntApplyWakePlan plan{};
    quantap_grid_hunt_apply_wake_plan(
        quantap_grid_hunt_may_park_from_tap(slot->facts.streaming, slot->hal.ioArmed),
        quantap_grid_hunt_may_drive_hunt(slot->facts.followsMusic),
        &plan);
    if (plan.count <= 0) {
        return 0;
    }
    for (int32_t index = 0; index < plan.count; ++index) {
        const int32_t op = plan.ops[index];
        if (op == quantapGridHuntApplyWakeOpTickHardLeave) {
            QuantapHardLeaveState state{};
            quantap_session_orch_hard_leave_copy(&state);
            int32_t next = 0;
            (void)quantap_hard_leave_orchestrate_tick(&state, &next);
            quantap_session_orch_hard_leave_store(&state);
        } else if (op == quantapGridHuntApplyWakeOpOpenPendingKeepIfPlaying) {
            applyOpenPendingKeepIfPlaying(slot);
        } else if (op == quantapGridHuntApplyWakeOpDrainApply) {
            halDrainHunt(slot);
        }
    }
    return 1;
}

} // namespace sourcesink
} // namespace quantap
