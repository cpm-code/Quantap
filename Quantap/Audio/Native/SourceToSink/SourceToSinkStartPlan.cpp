#include "SourceToSinkStartInternal.hpp"
#include "StartIngestExecutionBridge.h"
#include "DSPBlockXInternal.h"
#include "AudioDeadlinePolicy.h"
#include "KeepLeaveBridge.h"
#include "LocalDACProgramInternal.hpp"
#include "MixClockControl.h"
#include "MixPlaybackBridge.h"
#include "PolicyTables.h"
#include "QuantapRTLog.h"
#include "SourceToSinkClockTest.h"
#include "SourceToSinkInternal.hpp"
#include "GridHuntListen.h"
#include "HTTPIdleRearm.h"
#include "MusicAutomationBridge.h"
#include "MusicPostLockBridge.h"
#include "PCMRingBridge.h"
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
    const double parkHz = slotLoopState(slot).parkHz;
    const double park = parkHz >= quantap_pcm_min_rate() ? parkHz : quantap_pcm_min_rate();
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
    SlotJobState& ls = slotLoopState(slot);
    halRefresh(slot);
    const double locked = slot->facts.lockedHz;
    if (quantap_sourcesink_may_program_dac(locked) == 0) {
        if (ls.opSub == OpSub::kEntry) {
            ls.opSub = OpSub::kWaiting;
            quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentDAC,
                                    "play dac wait-lock park=%.0f playing=%d dspOn=%d",
                                    ls.parkHz, (int)ls.playing, (int)slot->settings.dspOn);
        }
        if (armTimer(slot, kLockWaitNs) == 0) {
            quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentDAC, "play dac wait-lock timer-fail park=%.0f", ls.parkHz);
        }
        return Yield::kPaused;
    }
    if (quantap_sourcesink_endpoint_bits_ready(slot->settings.endpointBits) == 0) {
        if (ls.opSub == OpSub::kEntry) ls.opSub = OpSub::kWaiting;
        if (armTimer(slot, kLockWaitNs) == 0) {
            quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentDAC, "play dac wait-bits park=%.0f", ls.parkHz);
        }
        return Yield::kPaused;
    }
    if (quantap_hal_rate_matches(ls.parkHz, locked) == 0) {
        ls.parkHz = locked;
        halPrepare(slot);
    }
    if (ls.opSub != OpSub::kEntry) {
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
    SlotJobState& ls = slotLoopState(slot);
    switch (ls.opSub) {
    case OpSub::kEntry:
        slot->tapAttempts = 0;
        if (slot->parkSkip != 0) {
            halRefresh(slot);
            if (slot->facts.cadenceMatches != 0) {
                ls.opSub = OpSub::kReady;
                break;
            }
        }
        ls.opSub = OpSub::kWaiting;
        if (armTimer(slot, kSettleNs) == 0) break;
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
            ls.opSub = OpSub::kReady;
            break;
        }
        if (armTimer(slot, pollNs) == 0) {
            ls.opSub = OpSub::kReady;
            break;
        }
        return Yield::kPaused;
    }
    case OpSub::kReady:
        if (halDSPNeedsConfigure(slot) != 0 &&
            (slot->settings.dspOn == 0 || halLocalDACWaitingForDevice(slot) == 0)) {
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
                nudgeSlotForMusicVolumeForce(s);
            }
            flag->store(0, std::memory_order_release);
        });
    }
    return Yield::kOpDone;
}

Yield runOp(Slot* slot) {
    SlotJobState& ls = slotLoopState(slot);
    switch (slot->plan.ops[ls.opIndex]) {
    case kStartIngestOpInstallTap:
        if (ls.opSub != OpSub::kEntry) {
            return Yield::kOpDone;
        }
        ls.opSub = OpSub::kWaiting;
        if (halInstall(slot) != 0) {
            return Yield::kStop;
        }
        if (slot->hal.ioArmed == 0 && halArm(slot) != 0) {
            return Yield::kStop;
        }
        return Yield::kOpDone;
    case kStartIngestOpArmTapIO:
        if (halArm(slot) != 0) {
            return Yield::kStop;
        }
        return Yield::kOpDone;
    case kStartIngestOpPrepareFormats:
        halRefresh(slot);
        if (slot->hal.tap == 0 || slot->hal.ioArmed == 0) {
            return Yield::kStop;
        }
        halPrepare(slot);
        return Yield::kOpDone;
    case kStartIngestOpMusicVolumeForce:
        return runMusicVolumeForceOp(slot);
    case kStartIngestOpParkHunt:
        if (halPark(slot) == 0) {
            return Yield::kStop;
        }
        return Yield::kOpDone;
    case kStartIngestOpWriteMixClock:
        if (halMix(slot) == 0) {
            return Yield::kStop;
        }
        return Yield::kOpDone;
    case kStartIngestOpStartRenderer:
        return startRenderer(slot);
    case kStartIngestOpWaitTapDSP:
        return waitTap(slot);
    case kStartIngestOpFinishBringUp:
        return Yield::kOpDone;
    case kStartIngestOpListenStart:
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
    SlotJobState& ls = slotLoopState(slot);
    ls.parkHz = park;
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
    MusicTapSourceState* m = musicStateIf(slot);
    if (slot->hal.hunt != nullptr &&
        slot->parkSkip == quantapStartParkSkipNone) {
        // Re-arm only when Start parks a new candidate; PreserveLock/PreserveHunt keep lockedHz.
        quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentHunt,
                                "grid-hunt start arm park=%.0f phase=%d locked=%.0f mix=%.0f follows=%d (no lock to keep)",
                                ls.parkHz, phase, locked, mix, slot->facts.followsMusic);
        if (m != nullptr) m->playFromZeroCause = quantapPlayFromZeroCauseHuntFoundRate;
        halArmHunt(slot);
    } else if (slot->hal.hunt != nullptr) {
        if (slot->parkSkip == quantapStartParkSkipPreserveHunt && m != nullptr) {
            m->playFromZeroCause = quantapPlayFromZeroCauseHuntFoundRate;
        }
        quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentHunt,
                                "grid-hunt start keep park=%.0f skip=%d phase=%d locked=%.0f mix=%.0f",
                                ls.parkHz, slot->parkSkip, phase, locked, mix);
    }
    return slot->plan.blockedWaitSheet == 0 ? 1 : 0;
}

} // namespace sourcesink
} // namespace quantap
