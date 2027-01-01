#include "SourceToSinkInternal.hpp"
#include "DSPBlockXInternal.h"
#include "SourceToSinkHTTPFeed.hpp"

#include "DACControl.h"
#include "DACDeadline.h"
#include "DACDeadlineInternal.hpp"
#include "DSPBlock.h"
#include "HTTPIdleRearm.h"
#include "PCMRingBridge.h"
#include "PolicyTables.h"
#include "QuantapRTLog.h"
#include "TrackRateNotify.h"

#include <chrono>
#include <condition_variable>
#include <functional>
#include <memory>
#include <mutex>
#include <sched.h>
#include <thread>

namespace quantap {
namespace sourcesink {

namespace {

struct ControlLoopSync {
    const std::function<void()>* fn = nullptr;
    Slot* slot = nullptr;
    std::mutex mu;
    std::condition_variable cv;
    bool ran = false;
    bool done = false;
};

using SyncHolder = std::shared_ptr<ControlLoopSync>;

int32_t runSyncOnLoop(void* raw) {
    const auto& ctx = *static_cast<SyncHolder*>(raw);
    if (ctx->fn != nullptr && *ctx->fn) (*ctx->fn)();
    // The waiter is released as soon as this command returns, before drain end.
    publishPlayingSnapshots(ctx->slot);
    {
        std::lock_guard<std::mutex> lock(ctx->mu);
        ctx->ran = true;
    }
    return 0;
}

void releaseSyncOnLoop(void* raw) {
    // Keep ControlLoopSync alive until notify_one and unlock finish even if the waiter returns first.
    std::unique_ptr<SyncHolder> holder(static_cast<SyncHolder*>(raw));
    const auto& ctx = *holder;
    std::lock_guard<std::mutex> lock(ctx->mu);
    ctx->done = true;
    ctx->cv.notify_one();
}

} // namespace

bool runOnSlotControlLoop(Slot* slot, const std::function<void()>& fn) {
    if (halQuitCloseStarted()) {
        return false;
    }
    const bool marshal = isOffLoop(slot) && slot->control != nullptr;
    if (!marshal) {
        fn();
        publishPlayingSnapshots(slot);
        return true;
    }
    auto sync = std::make_shared<ControlLoopSync>();
    sync->fn = &fn;
    sync->slot = slot;
    for (int attempt = 0; attempt < 64; ++attempt) {
        auto holder = std::make_unique<SyncHolder>(sync);
        SyncHolder* raw = holder.release();
        if (quantap_control_post_run_detached_owned(
                slot->control, runSyncOnLoop, releaseSyncOnLoop, raw) != 0) {
            std::unique_lock<std::mutex> lock(sync->mu);
            sync->cv.wait(lock, [&sync] { return sync->done; });
            return sync->ran;
        }
        holder.reset(raw);
        if (halQuitCloseStarted()) {
            return false;
        }
        if (attempt < 16) {
            sched_yield();
        } else {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    }
    quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentDAC,
                            "control-queue full; dropped synchronous slot op to avoid cross-thread Slot race");
    return false;
}

bool halConfigureDownstream(Slot* slot, const DownstreamConfigRequest& req) {
    if (slot == nullptr || req.sampleRate < quantap_pcm_min_rate() || req.channels <= 0) {
        quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentDAC, "downstream fail: invalid request slot=%d rate=%.0f ch=%d", slot != nullptr ? 1 : 0, req.sampleRate, req.channels);
        return false;
    }
    const int usesLocalDAC = quantap_http_idle_rearm_uses_local_dac_now();
    const uint32_t effectiveOut = req.outputDevice != 0 ? req.outputDevice : (slot->hal.output != 0 ? slot->hal.output : slot->settings.outputDevice);
    const uint32_t mixDevice = slot->hal.mixDevice != 0 ? slot->hal.mixDevice : slot->settings.loopbackDevice;
    if (quantap_sourcesink_local_dac_waiting_for_device(usesLocalDAC, effectiveOut, mixDevice) != 0) {
        quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentDAC,
                                "downstream fail: no Local DAC device (out=%u)", (unsigned)effectiveOut);
        return false;
    }

    QuantapPCMRing* egressRing = ensureHALRing(slot, &HAL::egressRing);
    if (egressRing == nullptr) {
        quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentDAC, "downstream fail: egress ring alloc");
        return false;
    }
    if (req.dspOn != 0) {
        if (ensureHALRing(slot, &HAL::ingressRing) == nullptr) {
            quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentDSP, "downstream fail: ingress ring alloc");
            return false;
        }
    }
    quantap_pcm_ring_storage_reset_generation(egressRing);
    if (QuantapPCMRing* ingressRing = copyHALPointer(slot, &HAL::ingressRing)) {
        quantap_pcm_ring_storage_reset_generation(ingressRing);
    }

    SlotJobState& ls = slotLoopState(slot);
    ls.parkHz = req.sampleRate;
    slot->facts.lockedHz = req.sampleRate;
    slot->facts.confirmBits = req.sourceBits;
    slot->facts.sourceBits = req.sourceBits;
    slot->facts.gridPhase = quantapTrackRatePhaseIdle;
    ls.playing = 0;
    ls.job = Job::kStart;
    slot->settings.outputDevice = effectiveOut;
    slot->settings.endpointBits = (req.endpointBits == 16) ? 16 : 24;
    slot->settings.dspOutputCeilingBits = (req.endpointBits == 32) ? 32 : 0;
    slot->settings.dspOn = req.dspOn;
    slot->settings.multiplier = req.multiplier > 0 ? req.multiplier : 1;
    slot->hal.dopPassthrough = req.dopPassthrough ? 1 : 0;
    updatePublishedState(slot, [req](PublishedSlotState& s) {
        s.lockedHz = req.sampleRate;
        s.gridPhase = quantapTrackRatePhaseIdle;
        s.slotPlaying = 0;
    });
    if (req.publishDirectLock) {
        quantap_audio_publish_direct_lock(req.sampleRate, static_cast<int>(req.sourceBits), static_cast<int>(req.channels), 1);
    }

    applyStagedDSPSettings(slot);
    slot->rateWaits = 0;
    slot->retargetClockWait = 0;
    bool configuredDSP = false;
    if (req.dspOn != 0) {
        if (halConfigureDSP(slot) == 0) {
            slot->hal.dopPassthrough = 0;
            quantap::dac::setUSBPassthrough(slot->hal.deadline, 0);
            ls.job = Job::kIdle;
            slot->rateWaits = 0;
            slot->retargetClockWait = 0;
            if (req.publishDirectLock) quantap_audio_publish_direct_lock(0, 0, 0, 0);
            quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentDSP, "downstream fail: dsp configure rate=%.0f bits=%d mult=%d", req.sampleRate, req.sourceBits, slot->settings.multiplier);
            return false;
        }
        configuredDSP = true;
    } else if (slot->hal.dspRun != nullptr) {
        halTeardownDSP(slot, true);
    }

    if (usesLocalDAC != 0) {
        slot->hal.output = effectiveOut;
        int opened = 2;
        for (int attempt = 0; attempt < 10; ++attempt) {
            opened = halOpenDAC(slot);
            if (opened != 2) break;
            slot->rateWaits += 1;
            if (attempt == 0 || attempt == 5) {
                quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentDAC, "downstream open DAC rate-wait attempt=%d device=%u rate=%.0f", attempt + 1, effectiveOut, req.sampleRate);
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(80));
        }
        slot->rateWaits = 0;
        slot->retargetClockWait = 0;
        if (opened != 0) {
            if (configuredDSP) halTeardownDSP(slot);
            slot->hal.dopPassthrough = 0;
            quantap::dac::setUSBPassthrough(slot->hal.deadline, 0);
            ls.job = Job::kIdle;
            if (req.publishDirectLock) quantap_audio_publish_direct_lock(0, 0, 0, 0);
            quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentDAC, "downstream fail: open DAC rc=%d device=%u rate=%.0f", opened, effectiveOut, req.sampleRate);
            return false;
        }
    } else if (slot->hal.deadline != nullptr || slot->hal.unit != nullptr) {
        halTeardownDACOutput(slot, true);
        quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentDAC, "downstream release Local DAC (output off)");
    }

    halPrepare(slot);
    if (req.dspOn != 0 && slot->hal.deadline != nullptr) {
        const auto snap = wantedDSPKernelSnap(slot);
        quantap_dac_deadline_set_egress_lead(slot->hal.deadline, quantap_dac_play_block_lead_frames(snap.blockFrames, appliedMultiplier(slot)), 0);
    }
    if (slot->hal.path != nullptr) (void)halEgressNewGeneration(slot, req.why);
    quantap_source_to_sink_arm_http_feed();
    ls.job = Job::kIdle;
    ls.playing = 1;
    updatePublishedState(slot, [](PublishedSlotState& s) { s.slotPlaying = 1; });
    if (req.dspOn != 0 && slot->hal.dspRun != nullptr) quantap_dsp_run_set_ingest(slot->hal.dspRun, 1);
    if (slot->hal.deadline != nullptr) {
        quantap_dac_deadline_reset_preroll(slot->hal.deadline);
        quantap_dac_deadline_set_live(slot->hal.deadline, 1);
        if (req.restoreGain) {
            halOutputRestoreGain(slot, req.why);
        } else {
            quantap_dac_deadline_snap_gain(slot->hal.deadline, 0.0f);
            quantap_dac_deadline_set_egress_accepting(slot->hal.deadline, 0);
        }
    }
    return true;
}

void halResetDownstreamBoundary(Slot* slot) {
    if (slot == nullptr) return;
    if (slot->waitToken != 0 && slot->control != nullptr) {
        quantap_control_cancel_wait(slot->control, slot->waitToken);
        slot->waitToken = 0;
    }
    if (slot->hal.dspRun != nullptr) {
        quantap_dsp_run_set_ingest(slot->hal.dspRun, 0);
        halTeardownDSP(slot, true);
    }
    if (slot->hal.deadline != nullptr) {
        quantap_dac_deadline_set_egress_accepting(slot->hal.deadline, 0);
        quantap_dac_deadline_snap_gain(slot->hal.deadline, 0.f);
        quantap_dac_deadline_set_live(slot->hal.deadline, 0);
    }
    if (slot->hal.egressRing != nullptr) quantap_pcm_ring_storage_reset_generation(slot->hal.egressRing);
    if (slot->hal.ingressRing != nullptr) quantap_pcm_ring_storage_reset_generation(slot->hal.ingressRing);
    // Clear DoP only after egress is closed and rings are reset so render cannot rescale DoP words.
    slot->hal.dopPassthrough = 0;
    quantap::dac::setUSBPassthrough(slot->hal.deadline, 0);
    quantap_audio_publish_direct_lock(0, 0, 0, 0);
    SlotJobState& ls = slotLoopState(slot);
    ls.parkHz = 0;
    slot->facts = Facts{};
    ls.playing = 0;
    setPendingKick(slot, 0);
    ls.pendingMonitor = 0;
    ls.job = Job::kIdle;
    if (MusicTapSourceState* music = musicStateIf(slot)) music->liveRateHandoff = 0;
    slot->rateWaits = 0;
    {
        std::lock_guard<std::mutex> lock(slot->vuMu);
        slot->vuPeakL = 0.f;
        slot->vuPeakR = 0.f;
        slot->vuEmptyL = 0;
        slot->vuEmptyR = 0;
    }
    slot->busy.store(0, std::memory_order_release);
    updatePublishedState(slot, [](PublishedSlotState& s) {
        s.lockedHz = 0;
        s.gridPhase = 0;
        s.slotPlaying = 0;
    });
    publishSourceChromeSnapshot(slot);
}

} // namespace sourcesink
} // namespace quantap
