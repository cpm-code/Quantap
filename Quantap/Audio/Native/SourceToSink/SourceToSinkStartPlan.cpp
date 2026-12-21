#include "SourceToSinkStartInternal.hpp"
#include "AudioDeadlinePolicy.h"
#include "KeepLeaveDoor.h"
#include "LocalDACProgramInternal.hpp"
#include "MixClockControl.h"
#include "MixPlaybackDoor.h"
#include "PolicyTables.h"
#include "QuantapRTLog.h"
#include "SourceToSinkClockTest.h"
#include "SourceToSinkInternal.hpp"
#include "GridHuntListen.h"
#include "HTTPIdleRearm.h"
#include "MusicAutomationDoor.h"
#include "MusicPostLockDoor.h"
#include "PCMRingDoor.h"
#include "TapPath.h"
#include "DACDeadline.h"
#include "DSPBlock.h"
#include "TrackRateNotify.h"
#include "QuantapNow.h"
#include <atomic>
#include <cmath>
#include <dispatch/dispatch.h>
#include <mutex>
#include <time.h>

namespace quantap {
namespace sourcesink {

namespace {

constexpr uint64_t kSettleNs = 180000000ull;
constexpr uint64_t kLockWaitNs = 50000000ull;

// DSP on uses Mix×L even before the run exists, so Start doesn't click music rate then upsampled rate.
double dacProgramHz(const Slot* slot) {
    const double park = slot->parkHz >= quantap_pcm_min_rate() ? slot->parkHz : quantap_pcm_min_rate();
    if (slot->settings.dspOn == 0) {
        return park;
    }
    const double mixed = quantap_sourcesink_locked_egress_hz(park, 1, appliedMultiplier(slot));
    return mixed >= quantap_pcm_min_rate() ? mixed : park;
}

// 1: poll; 0: bring up; -1: budget spent and physical rate still disagrees. Failed read proceeds.
int outputRateNeedsWait(Slot* slot) {
    if (slot == nullptr || slot->hal.output == 0) return 0;
    if (quantap_source_to_sink_au_want_integer_client(0) == 0) return 0;
    const double egress = dacProgramHz(slot);
    if (!(egress >= quantap_pcm_min_rate())) return 0;
    const int lag = integerClientRateStillLags(slot, egress);
    if (lag < 0) return -1;
    if (lag == 0) return 0;
    if (slot->rateWaits == 0) {
        if (halSetOutputClock(slot, egress) == 0) {
            return -1;
        }
        slot->rateWaits = 1;
        const int again = integerClientRateStillLags(slot, egress);
        if (again <= 0) return again;
    }
    return 1;
}

} // namespace

Yield startRenderer(Slot* slot) {
    halRefresh(slot);
    const double locked = slot->facts.lockedHz;
    if (quantap_sourcesink_may_program_dac(locked) == 0) {
        if (slot->opSub == OpSub::kEntry) {
            slot->opSub = OpSub::kWaiting;
            quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentDAC,
                                    "play dac wait-lock park=%.0f playing=%d dspOn=%d",
                                    slot->parkHz,
                                    (int)slot->playing,
                                    (int)slot->settings.dspOn);
        }
        if (armTimer(slot, kLockWaitNs) == 0) {
            quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentDAC, "play dac wait-lock timer-fail park=%.0f", slot->parkHz);
        }
        return Yield::kPaused;
    }
    if (quantap_sourcesink_endpoint_bits_ready(slot->settings.endpointBits) == 0) {
        if (slot->opSub == OpSub::kEntry) {
            slot->opSub = OpSub::kWaiting;
        }
        if (armTimer(slot, kLockWaitNs) == 0) {
            quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentDAC, "play dac wait-bits park=%.0f", slot->parkHz);
        }
        return Yield::kPaused;
    }
    if (quantap_hal_rate_matches(slot->parkHz, locked) == 0) {
        slot->parkHz = locked;
        halPrepare(slot);
    }
    if (slot->opSub != OpSub::kEntry) {
        quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentDAC, "play dac lock-ready hz=%.0f dspOn=%d", locked, (int)slot->settings.dspOn);
    }
    const uint32_t output = slot->settings.outputDevice != 0 ? slot->settings.outputDevice : slot->hal.output;
    const int mixDump = slot->hal.mixDevice != 0 && output == slot->hal.mixDevice;
    const int remote = quantap_http_idle_rearm_remote_renderer_now();
    const int remoteNoMonitor = quantap_http_idle_rearm_remote_without_local_monitor_now();
    if (remote != 0 && (remoteNoMonitor != 0 || output == 0 || mixDump != 0)) {
        if (slot->hal.deadline != nullptr || slot->hal.unit != nullptr) {
            halTeardownDACOutput(slot, true);
        }
        slot->rateWaits = 0;
        quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentDAC,
                                "play dac skip — remote renderer out=%u monitor=%d",
                                (unsigned)output, remoteNoMonitor == 0 ? 1 : 0);
        return Yield::kOpDone;
    }
    const int rateWait = outputRateNeedsWait(slot);
    if (rateWait < 0) {
        quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentDAC,
                                "play dac rate-wait give-up egress=%.0f physical=%.0f",
                                halEgressRate(slot),
                                slot->hal.physicalHz);
        slot->rateWaits = 0;
        return Yield::kStop;
    }
    if (rateWait != 0) {
        if (slot->rateWaits < 1) {
            slot->rateWaits = 1;
        } else {
            slot->rateWaits += 1;
        }
        if (armTimer(slot, kLockWaitNs) == 0) {
            quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentDAC, "play dac rate-wait timer-fail egress=%.0f", halEgressRate(slot));
        }
        return Yield::kPaused;
    }
    const int opened = halOpenDAC(slot);
    if (opened == 2) {
        slot->rateWaits += 1;
        if (armTimer(slot, kLockWaitNs) == 0) {
            quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentDAC, "play dac rate-wait timer-fail egress=%.0f", halEgressRate(slot));
        }
        return Yield::kPaused;
    }
    slot->rateWaits = 0;
    return opened == 0 ? Yield::kOpDone : Yield::kStop;
}

namespace {

QuantapTapLifeSnap lifeSnap(const Facts& facts) {
    QuantapTapLifeSnap snap{};
    snap.tapInstalled = facts.tapInstalled;
    snap.ioRunning = facts.ioRunning;
    snap.tapHALBusy = facts.tapHALBusy;
    snap.micGranted = facts.micGranted;
    snap.musicPIDLive = facts.musicPIDLive;
    snap.ioStartArmed = facts.ioStartArmed;
    snap.tccMinted = facts.tccMinted;
    snap.reclocking = facts.reclocking;
    return snap;
}

} // namespace

Yield waitTap(Slot* slot) {
    switch (slot->opSub) {
    case OpSub::kEntry:
        slot->tapAttempts = 0;
        if (slot->parkSkip != 0) {
            halRefresh(slot);
            if (slot->facts.cadenceMatches != 0) {
                slot->opSub = OpSub::kReady;
                break;
            }
        }
        slot->opSub = OpSub::kWaiting;
        if (armTimer(slot, kSettleNs) == 0) {
            break;
        }
        return Yield::kPaused;
    case OpSub::kWaiting: {
        double ioTimeout = 0;
        uint64_t ioPoll = 0;
        uint64_t pollNs = 0;
        int attempts = 0;
        int slowLogMs = 0;
        quantap_tap_shell_wait_plan(&ioTimeout, &ioPoll, &pollNs, &attempts, &slowLogMs);
        slot->tapMax = attempts > 0 ? attempts : 1;
        halRefresh(slot);
        const int ready = slot->facts.cadenceMatches;
        slot->tapAttempts += 1;
        if (ready != 0 || slot->tapAttempts >= slot->tapMax) {
            slot->opSub = OpSub::kReady;
            break;
        }
        if (armTimer(slot, pollNs) == 0) {
            slot->opSub = OpSub::kReady;
            break;
        }
        return Yield::kPaused;
    }
    case OpSub::kReady:
        if (halDSPNeedsConfigure(slot) != 0) {
            if (halConfigureDSP(slot) == 0) {
                return Yield::kStop;
            }
        } else if (slot->settings.dspOn != 0 && slot->hal.dspRun != nullptr) {
            halPublishDSPMixRate(slot);
        }
        return Yield::kOpDone;
    default:
        return Yield::kOpDone;
    }
    return Yield::kContinue;
}

static Yield runMusicVolumeForceOp(Slot* slot) {
#if QUANTAP_TEST_HOOKS
    if (testIsNativeRunner() != 0) {
        return Yield::kOpDone;
    }
#endif
    if (slot->control != nullptr && slot->control->isVirtual() != 0) {
        return Yield::kOpDone;
    }
    const int tapInstalled = slot->hal.tap != 0 ? 1 : 0;
    const int ioArmed = slot->hal.ioArmed != 0 ? 1 : 0;
    const int pidLive = slot->hal.pid > 0 ? 1 : 0;
    const int loopback = halMixDumpIsLoopback(slot);
    const int onMix = halDefaultOnMixDump(slot);
    if (quantap_music_volume_force_route_safe(tapInstalled, ioArmed, pidLive, loopback, onMix) == 0) {
        quantap_rt_log_notef_at(
            quantapLogAmountGeneral,
            quantapLogComponentMusic,
            "music volume force skipped — route not isolated tap=%d armed=%d pid=%d loopback=%d defaultOnMix=%d",
            tapInstalled,
            ioArmed,
            pidLive,
            loopback,
            onMix);
        return Yield::kOpDone;
    }
    const int access = quantap_music_automation_access(1);
    if (access != quantapMusicAutomationGranted) {
        quantap_rt_log_notef_at(
            quantapLogAmountGeneral,
            quantapLogComponentMusic,
            "music volume force skipped — automation=%d",
            access);
        return Yield::kOpDone;
    }
    static std::atomic<int> inFlight{0};
    if (inFlight.exchange(1, std::memory_order_acq_rel) == 0) {
        struct VolumeForceJob {
            Slot* slot;
            int32_t access;
            std::atomic<int>* inFlight;
        };
        static dispatch_queue_t volumeForceQueue =
            dispatch_queue_create("com.quantap.music-volume-force", DISPATCH_QUEUE_SERIAL);
        auto* job = new VolumeForceJob{slot, access, &inFlight};
        dispatch_async_f(volumeForceQueue, job, [](void* raw) {
            auto* item = static_cast<VolumeForceJob*>(raw);
            Slot* s = item->slot;
            const int32_t acc = item->access;
            std::atomic<int>* flag = item->inFlight;
            delete item;
            int32_t outcome = quantapMusicVolumeOutcomeScriptFailed;
            int32_t volume = -1;
            int32_t didWrite = 0;
            int32_t beforeVol = -1;
            int32_t wasMuted = -1;
            quantap_music_automation_force_volume(acc, 100, &outcome, &volume, &didWrite, &beforeVol, &wasMuted);
            quantap_rt_log_notef_at(
                quantapLogAmountGeneral,
                quantapLogComponentMusic,
                "music volume force outcome=%d vol=%d didWrite=%d before=%d wasMuted=%d",
                (int)outcome, (int)volume, (int)didWrite, (int)beforeVol, (int)wasMuted);
            if (outcome == quantapMusicVolumeOutcomeAlreadyMax || outcome == quantapMusicVolumeOutcomeSetConfirmed) {
                QuantapControl* ctrl = nullptr;
                {
                    std::lock_guard<std::mutex> lock(gTapPathMu);
                    if (s->occupied && s->control != nullptr) {
                        s->musicControlsSeq.fetch_add(1, std::memory_order_relaxed);
                        ctrl = s->control;
                    }
                }
                if (ctrl != nullptr) {
                    quantap_control_nudge_main(ctrl);
                }
            }
            flag->store(0, std::memory_order_release);
        });
    }
    return Yield::kOpDone;
}

Yield runOp(Slot* slot) {
    switch (slot->plan.ops[slot->opIndex]) {
    case quantapStartIngestOpInstallTap:
        if (slot->opSub != OpSub::kEntry) {
            return Yield::kOpDone;
        }
        slot->opSub = OpSub::kWaiting;
        if (halInstall(slot) != 0) {
            return Yield::kStop;
        }
        if (slot->hal.ioArmed == 0 && halArm(slot) != 0) {
            return Yield::kStop;
        }
        return Yield::kOpDone;
    case quantapStartIngestOpArmTapIO:
        if (halArm(slot) != 0) {
            return Yield::kStop;
        }
        return Yield::kOpDone;
    case quantapStartIngestOpPrepareFormats:
        halRefresh(slot);
        if (slot->hal.tap == 0 || slot->hal.ioArmed == 0) {
            return Yield::kStop;
        }
        halPrepare(slot);
        return Yield::kOpDone;
    case quantapStartIngestOpMusicVolumeForce:
        return runMusicVolumeForceOp(slot);
    case quantapStartIngestOpParkHunt:
        if (halPark(slot) == 0) {
            return Yield::kStop;
        }
        return Yield::kOpDone;
    case quantapStartIngestOpWriteMixClock:
        if (halMix(slot) == 0) {
            return Yield::kStop;
        }
        return Yield::kOpDone;
    case quantapStartIngestOpStartRenderer:
        return startRenderer(slot);
    case quantapStartIngestOpWaitTapDSP:
        return waitTap(slot);
    case quantapStartIngestOpFinishBringUp:
        return Yield::kOpDone;
    case quantapStartIngestOpListenStart:
        halListen(slot);
        return Yield::kOpDone;
    default:
        return Yield::kOpDone;
    }
}

int preparePlan(Slot* slot) {
    halRefresh(slot);
    const double minRate = quantap_pcm_min_rate();
    const int phase = slot->facts.gridPhase;
    const double locked = slot->facts.lockedHz;
    const double candidate = slot->facts.candidateHz;
    const double mix = slot->facts.mixHz;
    double park = quantap_monitoring_start_park_hz(
        phase,
        locked,
        candidate,
        mix,
        slot->facts.followsMusic,
        slot->facts.huntArmed,
        slot->facts.aliveWindows);
    if (park < minRate) {
        // Prefer the live lock or candidate even when mix Nominal lags behind.
        if ((phase == quantapKeepLeavePhasePlaying ||
             phase == quantapKeepLeavePhaseHandingOff) &&
            locked >= minRate) {
            park = locked;
        } else if (phase == quantapKeepLeavePhaseHunting &&
                   slot->facts.huntArmed != 0 && candidate >= minRate) {
            park = candidate;
        } else {
            park = slot->settings.endpointRate >= minRate ? slot->settings.endpointRate
                                                          : mix;
        }
    }
    if (park < minRate) {
        park = minRate;
    }
    slot->parkHz = park;
    slot->parkSkip = quantap_start_park_skip(
        phase,
        park,
        locked,
        candidate,
        mix,
        slot->facts.followsMusic,
        slot->facts.huntArmed,
        slot->facts.aliveWindows);
    // Preserve an active lock or hunt candidate even when followsMusic or mix Nominal has not caught up.
    if (slot->parkSkip == quantapStartParkSkipNone) {
        if ((phase == quantapKeepLeavePhasePlaying ||
             phase == quantapKeepLeavePhaseHandingOff) &&
            locked >= minRate && quantap_hal_rate_matches(locked, park) != 0) {
            slot->parkSkip = quantapStartParkSkipPreserveLock;
        } else if (phase == quantapKeepLeavePhaseHunting &&
                   slot->facts.huntArmed != 0 && candidate >= minRate &&
                   quantap_hal_rate_matches(candidate, park) != 0) {
            slot->parkSkip = quantapStartParkSkipPreserveHunt;
        }
    }
    const int action = quantap_tap_lifecycle_action(quantapTapEventStartIngest, lifeSnap(slot->facts));
    quantap_start_ingest_execution_plan_write(action, slot->parkSkip, park, &slot->plan);
    if (slot->hal.hunt != nullptr &&
        slot->parkSkip == quantapStartParkSkipNone) {
        // Re-arm only when Start parks a new candidate; PreserveLock/PreserveHunt keep lockedHz.
        quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentHunt,
                                "grid-hunt start arm park=%.0f phase=%d locked=%.0f mix=%.0f follows=%d (no lock to keep)",
                                slot->parkHz,
                                phase,
                                locked,
                                mix,
                                slot->facts.followsMusic);
        slot->playFromZeroCause = quantapPlayFromZeroCauseHuntFoundRate;
        halArmHunt(slot);
    } else if (slot->hal.hunt != nullptr) {
        if (slot->parkSkip == quantapStartParkSkipPreserveHunt) {
            slot->playFromZeroCause = quantapPlayFromZeroCauseHuntFoundRate;
        }
        quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentHunt,
                                "grid-hunt start keep park=%.0f skip=%d phase=%d locked=%.0f mix=%.0f",
                                slot->parkHz,
                                slot->parkSkip,
                                phase,
                                locked,
                                mix);
    }
    return slot->plan.blockedWaitSheet == 0 ? 1 : 0;
}

} // namespace sourcesink
} // namespace quantap

namespace quantap {
namespace sourcesink {

namespace {

bool egressWaitPending(const Slot* slot) {
    return slot->liveRateHandoff != 0 || slot->listenEgressPolls != 0;
}

void wakeAudio(Slot* slot, const char* why) {
    auto* hunt = slot->hal.hunt;
    if (hunt == nullptr || slot->huntWaitAudio.exchange(0) == 0) {
        return;
    }
    const double hz = quantap_grid_hunt_next_candidate(0, quantap_grid_hunt_mask_insert(0, slot->parkHz));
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
    const int keepFill = quantap_sourcesink_keep_opening_fill_at(
        slot->openingFillArmed, slot->openingFillHz, 0, hz);
    if (keepFill == 0) {
        slotClearOpeningFill(slot);
        if (slot->playing != 0) {
            slot->playFromZeroCause = quantapPlayFromZeroCauseHuntFoundRate;
        }
        halCloseFeed(slot, "leave", true);
        slot->facts.lockedHz = 0;
        slot->facts.gridPhase = quantapTrackRatePhaseHunting;
        quantap_grid_hunt_set_session_phase(hunt, quantapTrackRatePhaseHunting);
    } else if (slot->hal.deadline != nullptr) {
        quantap_dac_deadline_set_egress_accepting(
            slot->hal.deadline, 0);
    }
    const double prevPark = slot->parkHz;
    const double prevCand = slot->facts.candidateHz;
    slot->parkHz = hz;
    slot->facts.candidateHz = hz;
    const int mixed = halMix(slot, quantapMixPathGridHunt);
    if (mixed == 0) {
        slot->parkHz = prevPark;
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
    if (slot->hal.hunt == nullptr) {
        slot->hal.hunt = quantap_grid_hunt_create();
    }
    if (slot->hal.hunt == nullptr) {
        return;
    }
    quantap_tap_path_set_grid_hunt(
        path,
        slot->hal.hunt,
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
    const double hz = slot->parkHz >= quantap_pcm_min_rate()
                          ? slot->parkHz
                          : quantap_grid_hunt_order_first_hz();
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
        slot->playFromZeroCause = quantapPlayFromZeroCauseHuntFoundRate;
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
            if (slot->huntSweeps < 9999) {
                slot->huntSweeps += 1;
            }
            quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentHunt, "grid-hunt resweep hz=%d reason=exhausted sweeps=%d", quantap_round_hz(next), (int)slot->huntSweeps);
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
    const double lock = slot->facts.lockedHz;
    const bool steady = slot->job == Job::kArmed || slot->job == Job::kMonitor;
    // A pending wait reopens only the hunt gate (its go-live owns the DAC), so the unit need not run.
    const bool dacUp = slot->hal.unitRunning != 0 && slot->hal.deadline != nullptr;
    const bool remoteUp = quantap_http_idle_rearm_remote_renderer_now() != 0;
    return slot->playing != 0 && steady && (egressWaitPending(slot) || dacUp || remoteUp) && gated != 0 &&
           lock >= quantap_pcm_min_rate() && quantap_hal_rate_matches(audioLockedHz, lock) != 0 &&
           last.action == quantapGridHuntActionWait && last.mayPlay != 0 &&
           quantap_hal_rate_matches(last.candidateHz, lock) != 0;
}

bool halPauseHoldDefersDAC(const Slot* slot) {
    return egressWaitPending(slot) ||
           slot->playFromZeroCause != quantapPlayFromZeroCauseNone ||
           slot->postLockSpliceStep > 0 ||
           quantap_music_post_lock_restart_paused() != 0;
}

void halPauseHoldFreezeFIR(Slot* slot) {
    if (slot == nullptr || slot->hal.dspRun == nullptr) {
        return;
    }
    if (slot->playing == 0 || slot->facts.lockedHz < quantap_pcm_min_rate()) {
        return;
    }
    if (quantap_music_post_lock_restart_paused() != 0) {
        return;
    }
    // A pending hunt restart must still seek Music. Mid-track audio is not a from-zero fill.
    if (slot->playFromZeroCause != quantapPlayFromZeroCauseNone) {
        return;
    }
    quantap_dsp_run_set_ingest(slot->hal.dspRun, 0);
    slot->pauseHoldFIRFrozen = 1;
    // Keep warm FIR as opening fill so prepare does not re-add DSP ingress preroll at resume.
    slotArmOpeningFill(slot);
}

int halPauseHoldReopen(Slot* slot) {
    auto* hunt = slot->hal.hunt;
    if (hunt == nullptr || slot->busy.load(std::memory_order_acquire) != 0) {
        return 0;
    }
    const QuantapGridHuntDecision last = quantap_grid_hunt_last_decision(hunt);
    if (!halPauseHoldMayReopen(slot, last, quantap_audio_hunt_egress_gated(), quantap_audio_locked_hz())) {
        return 0;
    }
    if (auto* run = slot->hal.dspRun) {
        quantap_dsp_run_set_ingest(run, 1);
    }
    slot->pauseHoldFIRFrozen = 0;
    const int wait = halPauseHoldDefersDAC(slot) ? 1 : 0;
    if (wait == 0) {
        // The prime wait already finished, so this reopen owns the DAC feed.
        auto* deadline = slot->hal.deadline;
        if (deadline != nullptr) {
            halReopenEgress(slot);
            if (quantap_dac_deadline_egress_accepting(deadline) == 0) {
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
    if (auto* run = slot->hal.dspRun) {
        quantap_dsp_run_set_ingest(run, 1);
    }
    slot->pauseHoldFIRFrozen = 0;
}

void halQueuePauseHoldReopen(Slot* slot) {
    if (slot == nullptr || slot->playing == 0 || slot->hal.hunt == nullptr) {
        return;
    }
    if (quantap_audio_hunt_egress_gated() == 0) {
        halPauseHoldThawFIR(slot);
        return;
    }
    halPauseHoldFreezeFIR(slot);
    int32_t idle = static_cast<int32_t>(PauseHoldPhase::kIdle);
    if (!slot->pauseHoldPhase.compare_exchange_strong(
            idle, static_cast<int32_t>(PauseHoldPhase::kQueued), std::memory_order_acq_rel)) return;
    const auto entry = [](void* raw) -> int32_t {
        auto* queued = static_cast<Slot*>(raw);
        queued->pauseHoldPhase.store(static_cast<int32_t>(PauseHoldPhase::kIdle), std::memory_order_release);
        (void)halPauseHoldReopen(queued);
        return 0;
    };
    if (queueOnControlLoop(slot, entry) == 0) {
        slot->pauseHoldPhase.store(static_cast<int32_t>(PauseHoldPhase::kIdle), std::memory_order_release);
    }
}

} // namespace sourcesink
} // namespace quantap
