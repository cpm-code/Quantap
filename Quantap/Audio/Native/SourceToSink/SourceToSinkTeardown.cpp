#include "SourceToSinkInternal.hpp"
#include "SourceToSink.h"
#include "AudioTimingAcc.hpp"
#include "DACDeadline.h"
#include "DSPBlock.h"
#include "DSPBlockXInternal.h"
#include "GridHuntListen.h"
#include "PCMRingBridge.h"
#include "PolicyTables.h"
#include "SyntheticTapFeed.h"
#include "TapHALBridge.h"
#include "TapPath.h"
#include "TapPathHandoff.h"
#include "TrackRateNotify.h"

#include <CoreAudio/CoreAudio.h>
#include <CoreFoundation/CoreFoundation.h>
#include <atomic>
#include <cmath>
#include <mutex>

static bool stopAndDestroySyntheticFeed(quantap::sourcesink::Slot* slot) {
    QuantapSyntheticTapFeed* prev = nullptr;
    {
        std::lock_guard<std::mutex> lock(quantap::sourcesink::gTapPathMu);
        prev = slot->hal.syntheticFeed;
        slot->hal.syntheticFeed = nullptr;
        slot->hal.syntheticSampleRate = 0;
    }
    if (prev == nullptr) return false;
    quantap_synthetic_tap_feed_stop(prev);
    quantap_synthetic_tap_feed_destroy(prev);
    return true;
}

static void restorePreSyntheticUpstreamSource(quantap::sourcesink::Slot* slot) {
    using namespace quantap::sourcesink;
    if (slot == nullptr || slotUpstreamSource(slot) != UpstreamSource::kSyntheticTest) return;
    const auto prev = slot->preSyntheticUpstreamSource.load(std::memory_order_acquire);
    halSetUpstreamSource(slot, prev == static_cast<int32_t>(UpstreamSource::kFile)
                                   ? UpstreamSource::kFile
                                   : UpstreamSource::kMusicTap);
}

int32_t quantap_source_to_sink_begin_synthetic_tap(
    const float* left, const float* right, int32_t frames, double sampleRate) {
    using namespace quantap::sourcesink;
    if (left == nullptr || right == nullptr || frames <= 0 ||
        !std::isfinite(sampleRate) || sampleRate < quantap_pcm_min_rate()) return 0;
    Slot* slot = live();
    if (slot == nullptr) slot = sourceToSinkSlotForMixSet();
    if (slot == nullptr) return 0;
    constexpr int32_t kCallbackFrames = 512;
    QuantapSyntheticTapFeed* feed = quantap_synthetic_tap_feed_create(frames, kCallbackFrames);
    if (feed == nullptr) return 0;
    if (quantap_synthetic_tap_feed_load(feed, left, right, frames) == 0) {
        quantap_synthetic_tap_feed_destroy(feed);
        return 0;
    }
    int32_t ok = 0;
    if (!runOnSlotControlLoop(slot, [slot, feed, sampleRate, &ok] {
            auto path = retainHALPointer<QuantapTapPath, quantap_tap_path_retain, quantap_tap_path_release>(slot, &HAL::path);
            if (!path) {
                quantap_synthetic_tap_feed_destroy(feed);
                return;
            }
            (void)stopAndDestroySyntheticFeed(slot);
            if (const auto prev = slotUpstreamSource(slot); prev != UpstreamSource::kSyntheticTest) {
                slot->preSyntheticUpstreamSource.store(static_cast<int32_t>(prev), std::memory_order_release);
            }
            halSetUpstreamSource(slot, UpstreamSource::kSyntheticTest);
            {
                std::lock_guard<std::mutex> lock(gTapPathMu);
                slot->hal.syntheticFeed = feed;
                slot->hal.syntheticSampleRate = sampleRate;
            }
            if (quantap_tap_path_set_input_source(path.get(), 1) != 0) {
                {
                    std::lock_guard<std::mutex> lock(gTapPathMu);
                    slot->hal.syntheticFeed = nullptr;
                    slot->hal.syntheticSampleRate = 0;
                }
                quantap_synthetic_tap_feed_destroy(feed);
                restorePreSyntheticUpstreamSource(slot);
                return;
            }
            quantap_tap_path_disarm_egress_hold(path.get());
            (void)halEgressNewGeneration(slot, "synthetic-tap-begin");
            halPublish(slot);
            auto run = retainHALPointer<QuantapDSPRun, quantap_dsp_run_retain, quantap_dsp_run_release>(slot, &HAL::dspRun);
            auto dead = retainHALPointer<QuantapDACDeadline, quantap_dac_deadline_retain, quantap_dac_deadline_release>(slot, &HAL::deadline);
            if (run) quantap_dsp_run_set_ingest(run.get(), 1);
            if (dead) {
                quantap_dac_deadline_set_live(dead.get(), 1);
                quantap_dac_deadline_set_egress_accepting(dead.get(), halMayAcceptEgress(slot));
            }
            if (quantap_synthetic_tap_feed_start(feed, path.get(), sampleRate, kCallbackFrames, 0) == 0) {
                {
                    std::lock_guard<std::mutex> lock(gTapPathMu);
                    slot->hal.syntheticFeed = nullptr;
                    slot->hal.syntheticSampleRate = 0;
                }
                (void)quantap_tap_path_set_input_source(path.get(), 0);
                if (run) quantap_dsp_run_set_ingest(run.get(), 0);
                if (dead) {
                    quantap_dac_deadline_set_live(dead.get(), 0);
                    quantap_dac_deadline_set_egress_accepting(dead.get(), 0);
                }
                halPublish(slot);
                quantap_synthetic_tap_feed_destroy(feed);
                restorePreSyntheticUpstreamSource(slot);
                return;
            }
            ok = 1;
        })) {
        quantap_synthetic_tap_feed_destroy(feed);
        return 0;
    }
    return ok;
}

void quantap_source_to_sink_end_synthetic_tap(void) {
    using namespace quantap::sourcesink;
    Slot* slot = live();
    if (slot == nullptr) slot = sourceToSinkSlotForMixSet();
    if (slot == nullptr) return;
    (void)runOnSlotControlLoop(slot, [slot] {
        (void)stopAndDestroySyntheticFeed(slot);
        restorePreSyntheticUpstreamSource(slot);
        if (auto path = retainHALPointer<QuantapTapPath, quantap_tap_path_retain, quantap_tap_path_release>(slot, &HAL::path)) {
            if (slotUpstreamSource(slot) == UpstreamSource::kMusicTap) {
                (void)quantap_tap_path_set_input_source(path.get(), 0);
            }
            (void)halEgressNewGeneration(slot, "synthetic-tap-end");
            halPublish(slot);
        }
    });
}

namespace quantap {
namespace sourcesink {

void halStopSyntheticFeed(Slot* slot) {
    (void)stopAndDestroySyntheticFeed(slot);
}

static void muteHoldBeforeStop(Slot* slot) {
    if (slot->hal.deadline != nullptr) {
        auto* dead = slot->hal.deadline;
        quantap_dac_deadline_snap_gain(dead, 0.f);
        quantap_dac_deadline_set_egress_accepting(dead, 0);
    }
}

void halStopIngest(Slot* slot) {
    muteHoldBeforeStop(slot);
    slotLoopState(slot).playing = 0;
    publishPlayingSnapshots(slot);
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
        QuantapTapHandoff* handoff = takeHALPointer(slot, &HAL::handoff);
        quantap_tap_handoff_retire(handoff);
        if (halStopTapIO(slot) == 0) {
            storeHALPointer(slot, &HAL::handoff, handoff);
            tapStopped = false;
        } else {
            quantap_tap_handoff_finish_destroy(handoff);
        }
    }
    if (!tapStopped) {
        if (slot->loop != nullptr) {
            (void)slot->loop->dac().systemOutput().restore();
        }
        halRestoreDefault(slot);
        return false;
    }
    // The handoff (and its pack thread, which reads the path) exists from install, before arm creates proc.
    if (QuantapTapHandoff* handoff = takeHALPointer(slot, &HAL::handoff)) {
        quantap_tap_handoff_retire(handoff);
        quantap_tap_handoff_finish_destroy(handoff);
    }
    if (slot->hal.path != nullptr) {
        quantap_tap_path_set_grid_hunt(
            slot->hal.path, nullptr, nullptr, nullptr, nullptr);
        QuantapTapPath* path = nullptr;
        {
            std::lock_guard<std::mutex> lock(gTapPathMu);
            path = slot->hal.path;
            slot->hal.path = nullptr;
            slot->hal.pathID = 0;
            slot->spectrumArmedPathID = 0;
            slot->spectrumArmedWord = nullptr;
        }
        quantap_tap_path_destroy(path);
    }
    quantap_grid_hunt_destroy(takeHALPointer(slot, &HAL::hunt));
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
    updatePublishedState(slot, [](PublishedSlotState& s) {
        s.lockedHz = 0;
        s.gridPhase = 0;
    });
    if (slot->loop != nullptr) {
        (void)slot->loop->dac().systemOutput().restore();
    }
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
        if (slot->loop != nullptr) {
            (void)slot->loop->dac().systemOutput().restore();
        }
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
    if (slot->loop != nullptr) {
        (void)slot->loop->dac().systemOutput().restore();
    }
    halRestoreDefault(slot);
}

} // namespace sourcesink
} // namespace quantap
