#include "SourceToSinkInternal.hpp"
#include "SourceToSinkHTTPFeed.hpp"
#include "FileDecoderDoor.h"
#include "FilePlaybackDoor.h"
#include "FilePlaybackFeeder.hpp"

#include "DACControl.h"
#include "DACDeadline.h"
#include "DSPBlock.h"
#include "DSPBlockX.h"
#include "GridHuntListen.h"
#include "HTTPIdleRearm.h"
#include "PCMFanoutRT.h"
#include "PCMRingDoor.h"
#include "PolicyTables.h"
#include "QuantapPCMSplice.hpp"
#include "QuantapRTLog.h"
#include "SessionExecutionPlayPath.h"
#include "TapPath.h"
#include "TrackRateNotify.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <functional>
#include <mutex>
#include <thread>

namespace quantap {
namespace sourcesink {
namespace {

std::mutex gFileFeederMu;
std::mutex gFileVUMu;
quantap::file::FilePlaybackFeeder gFileFeeder;
std::atomic<int32_t> gPreferredUpstreamSource{static_cast<int32_t>(UpstreamSource::kMusicTap)};
uint32_t gFileOutputDevice = 0;
int32_t gFileEndpointBits = 24;
std::atomic<int32_t> gFileDSPOn{0};
int32_t gFileMultiplier = 1;
float gFileVUPeakL = 0.0f;
float gFileVUPeakR = 0.0f;
int gFileVUEmptyL = 0;
int gFileVUEmptyR = 0;

struct ControlLoopSync {
    const std::function<void()>* fn = nullptr;
    std::mutex mu;
    std::condition_variable cv;
    bool ran = false;
    bool done = false;
};

int32_t runSyncOnLoop(void* raw) {
    auto* ctx = static_cast<ControlLoopSync*>(raw);
    if (ctx->fn != nullptr && *ctx->fn) (*ctx->fn)();
    {
        std::lock_guard<std::mutex> lock(ctx->mu);
        ctx->ran = true;
    }
    return 0;
}

void releaseSyncOnLoop(void* raw) {
    auto* ctx = static_cast<ControlLoopSync*>(raw);
    {
        std::lock_guard<std::mutex> lock(ctx->mu);
        ctx->done = true;
    }
    ctx->cv.notify_one();
}

void runOnSlotControlLoop(Slot* slot, const std::function<void()>& fn) {
    if (halQuitCloseStarted()) {
        return;
    }
    const bool marshal = slot != nullptr && slot->control != nullptr && !slot->control->isVirtual() &&
                         slot->control->loop.mode() == quantap::control::ControlLoop::Mode::kThreaded &&
                         quantap_control_is_loop_thread(slot->control) == 0;
    if (!marshal) {
        fn();
        return;
    }
    ControlLoopSync sync{};
    sync.fn = &fn;
    if (quantap_control_post_run_detached_owned(slot->control, runSyncOnLoop, releaseSyncOnLoop, &sync) != 0) {
        std::unique_lock<std::mutex> lock(sync.mu);
        sync.cv.wait(lock, [&sync] { return sync.done; });
        if (sync.ran) return;
    }
    if (halQuitCloseStarted()) {
        return;
    }
    fn();
}

void resetFileVUState() {
    std::lock_guard<std::mutex> lock(gFileVUMu);
    gFileVUPeakL = 0.0f;
    gFileVUPeakR = 0.0f;
    gFileVUEmptyL = 0;
    gFileVUEmptyR = 0;
}

void stopFileFeederLocked() {
    gFileFeeder.stop();
    resetFileVUState();
    gFileDSPOn.store(0, std::memory_order_release);
    quantap_audio_publish_direct_lock(0, 0, 0, 0);
}

void halApplyUpstreamSourceTransition(
    Slot* slot, UpstreamSource prev, UpstreamSource next, bool holdsFileFeederMu, bool fileFeederAlreadyStopped = false) {
    if (prev == UpstreamSource::kFile && !fileFeederAlreadyStopped) {
        halOutputFadeOut(slot, true);
        if (holdsFileFeederMu) {
            stopFileFeederLocked();
        } else {
            std::lock_guard<std::mutex> lock(gFileFeederMu);
            stopFileFeederLocked();
        }
    } else if (prev == UpstreamSource::kSyntheticTest) {
        halStopSyntheticFeed(slot);
    } else if (prev == UpstreamSource::kMusicTap && next == UpstreamSource::kFile) {
        (void)halTeardownMusicTapUpstream(slot);
    }
    if (prev == UpstreamSource::kFile || next == UpstreamSource::kFile) halResetDownstreamBoundary(slot);
}

int32_t resolveEndpointBits(const quantap::file::AudioFileInfo& info, int32_t requested) {
    if (requested == 16 || requested == 24 || requested == 32) return requested;
    return info.bitsPerSample > 24 ? 32 : 24;
}

int32_t outBytesForFile(const Slot* slot, const quantap::file::AudioFileInfo& info) {
    const int musicBits = info.bitsPerSample >= 16 ? static_cast<int>(info.bitsPerSample) : 24;
    const int parkEndpointBits = quantap_sourcesink_park_endpoint_bits(
        slot->settings.endpointBits, slot->settings.dspOutputCeilingBits);
    const int packedBpf = quantap_sourcesink_park_play_ring_bytes_per_frame(musicBits, parkEndpointBits);
    return std::max(packedBpf / 2, 2);
}

quantap::file::FileFeederTarget makeFeederTarget(
    Slot* slot, const quantap::file::AudioFileInfo& info, int32_t dspOn) {
    quantap::file::FileFeederTarget target{};
    target.waitForDrainBeforeEOF = true;
    const double sr = static_cast<double>(info.sampleRate);
    if (quantap_http_idle_rearm_uses_local_dac_now() == 0) {
        QuantapSessionExecutionPlayBindings path{};
        if (quantap_play_path_copy(&path) != 0) {
            if (path.packRing != nullptr) target.pacingRing = quantap_pcm_ring_storage_raw(path.packRing);
            if (path.httpRing != nullptr) target.secondaryPacingRing = quantap_pcm_ring_storage_raw(path.httpRing);
        }
        target.egressDropOldest = true;
    }
    if (dspOn != 0 && slot->hal.dspRun != nullptr && slot->hal.ingressRing != nullptr) {
        const auto snap = wantedDSPKernelSnap(slot);
        const int blockFrames = snap.blockFrames > 0 ? snap.blockFrames : 4096;
        const int mult = appliedMultiplier(slot);
        const int ringBpf = std::max(slot->hal.dspRingBpf, 8);
        const int egressCeiling = quantap_sourcesink_dsp_egress_ring_ceiling_bytes(mult, ringBpf, blockFrames, sr);
        const size_t dspLeadFrames = static_cast<size_t>(std::max(0, quantap_dsp_run_ingress_preroll_frames(sr)));
        target.ingressRing = quantap_pcm_ring_storage_raw(slot->hal.ingressRing);
        target.egressRing = quantap_pcm_ring_storage_raw(slot->hal.egressRing);
        target.outBytesPerSample = 4;
        target.dspMultiplier = std::max(1, mult);
        target.dspBlockFrames = blockFrames;
        target.dspLeadFrames = dspLeadFrames;
        target.dspLatencyFrames = dspLeadFrames / 2;
        target.egressBytesPerFrame = ringBpf;
        target.egressCeilingBytes = static_cast<size_t>(std::max(65536, egressCeiling));
        target.minTargetFrames = dspLeadFrames + static_cast<size_t>(std::max(512, blockFrames * 2));
        target.onIngressWrite = [](void* ingressRing) { quantap_dsp_run_kick_ingress(ingressRing); };
    } else {
        target.egressRing = quantap_pcm_ring_storage_raw(slot->hal.egressRing);
        target.outBytesPerSample = outBytesForFile(slot, info);
        target.minTargetFrames = static_cast<size_t>(std::max(0, quantap_clock_domain_dac_frames(sr, 4096)) + 4096);
        target.onEgressWrite = [](void* egressRing, const void* data, int length, int bpf, int ceiling) {
            quantap_source_to_sink_http_feed_from_ring(egressRing, data, length, bpf, ceiling);
        };
    }
    return target;
}

bool configureSlotForFile(
    Slot* slot, const quantap::file::AudioFileInfo& info, uint32_t outputDevice, int32_t endpointBits, int32_t dspOn, int32_t multiplier, const char* why, bool restoreGain = true) {
    if (slot == nullptr || info.sampleRate < 44100 || info.channels == 0) {
        quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentDAC, "file-play fail: invalid info slot=%d rate=%u ch=%u", slot != nullptr ? 1 : 0, info.sampleRate, info.channels);
        return false;
    }
    const int32_t resolvedBits = resolveEndpointBits(info, endpointBits);
    if (slotUpstreamSource(slot) != UpstreamSource::kFile) {
        gPreferredUpstreamSource.store(static_cast<int32_t>(UpstreamSource::kFile), std::memory_order_release);
        const UpstreamSource prev = slotUpstreamSource(slot);
        slot->upstreamSource.store(static_cast<int32_t>(UpstreamSource::kFile), std::memory_order_release);
        slot->cancel.store(1, std::memory_order_release);
        halApplyUpstreamSourceTransition(slot, prev, UpstreamSource::kFile, true);
    }
    if (slot->hal.path != nullptr) {
        (void)quantap_tap_path_set_input_source(slot->hal.path, 1);
        quantap_tap_path_disarm_egress_hold(slot->hal.path);
    }

    DownstreamConfigRequest req{};
    req.sampleRate = static_cast<double>(info.sampleRate);
    req.sourceBits = static_cast<int32_t>(info.bitsPerSample);
    req.channels = static_cast<int32_t>(info.channels);
    req.outputDevice = outputDevice;
    req.endpointBits = resolvedBits;
    req.dspOn = dspOn;
    req.multiplier = multiplier > 0 ? multiplier : 1;
    req.restoreGain = restoreGain;
    req.publishDirectLock = true;
    req.why = why;
    if (!halConfigureDownstream(slot, req)) {
        return false;
    }
    gFileOutputDevice = slot->settings.outputDevice;
    gFileEndpointBits = resolvedBits;
    return true;
}

} // namespace

bool halConfigureDownstream(Slot* slot, const DownstreamConfigRequest& req) {
    if (slot == nullptr || req.sampleRate < quantap_pcm_min_rate() || req.channels <= 0) {
        quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentDAC, "downstream fail: invalid request slot=%d rate=%.0f ch=%d", slot != nullptr ? 1 : 0, req.sampleRate, req.channels);
        return false;
    }
    const int usesLocalDAC = quantap_http_idle_rearm_uses_local_dac_now();
    const uint32_t effectiveOut = req.outputDevice != 0 ? req.outputDevice : (slot->hal.output != 0 ? slot->hal.output : slot->settings.outputDevice);
    if (usesLocalDAC != 0 && effectiveOut == 0) {
        quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentDAC, "downstream fail: no Local DAC device (out=0)");
        return false;
    }

    slot->hal.egressRing = halEnsureRing(slot->hal.egressRing);
    if (slot->hal.egressRing == nullptr) {
        quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentDAC, "downstream fail: egress ring alloc");
        return false;
    }
    if (req.dspOn != 0) {
        slot->hal.ingressRing = halEnsureRing(slot->hal.ingressRing);
        if (slot->hal.ingressRing == nullptr) {
            quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentDSP, "downstream fail: ingress ring alloc");
            return false;
        }
    }
    quantap_pcm_ring_storage_reset_generation(slot->hal.egressRing);
    if (slot->hal.ingressRing != nullptr) quantap_pcm_ring_storage_reset_generation(slot->hal.ingressRing);

    slot->parkHz = req.sampleRate;
    slot->facts.lockedHz = req.sampleRate;
    slot->facts.confirmBits = req.sourceBits;
    slot->facts.sourceBits = req.sourceBits;
    slot->facts.gridPhase = quantapTrackRatePhaseIdle;
    slot->playing = 0;
    slot->job = Job::kStart;
    slot->settings.outputDevice = effectiveOut;
    slot->settings.endpointBits = (req.endpointBits == 16) ? 16 : 24;
    slot->settings.dspOutputCeilingBits = (req.endpointBits == 32) ? 32 : 0;
    slot->settings.dspOn = req.dspOn;
    slot->settings.multiplier = req.multiplier > 0 ? req.multiplier : 1;
    slot->pubLockedHz.store(slot->facts.lockedHz, std::memory_order_release);
    slot->pubGridPhase.store(quantapTrackRatePhaseIdle, std::memory_order_release);
    slot->pubPlaying.store(0, std::memory_order_release);
    if (req.publishDirectLock) {
        quantap_audio_publish_direct_lock(req.sampleRate, static_cast<int>(req.sourceBits), static_cast<int>(req.channels), 1);
    }

    applyStagedDSPSettings(slot);
    slot->rateWaits = 0;
    slot->retargetClockWait = 0;
    if (req.dspOn != 0) {
        if (halConfigureDSP(slot) == 0) {
            slot->job = Job::kIdle;
            slot->rateWaits = 0;
            slot->retargetClockWait = 0;
            if (req.publishDirectLock) quantap_audio_publish_direct_lock(0, 0, 0, 0);
            quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentDSP, "downstream fail: dsp configure rate=%.0f bits=%d mult=%d", req.sampleRate, req.sourceBits, slot->settings.multiplier);
            return false;
        }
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
            slot->job = Job::kIdle;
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
    slot->job = Job::kIdle;
    slot->playing = 1;
    slot->pubPlaying.store(1, std::memory_order_release);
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

UpstreamSource halPreferredUpstreamSource() {
    const int32_t raw = gPreferredUpstreamSource.load(std::memory_order_acquire);
    if (raw == static_cast<int32_t>(UpstreamSource::kFile)) return UpstreamSource::kFile;
    if (raw == static_cast<int32_t>(UpstreamSource::kSyntheticTest)) return UpstreamSource::kSyntheticTest;
    return UpstreamSource::kMusicTap;
}

UpstreamSource slotUpstreamSource(const Slot* slot) {
    if (slot == nullptr) return halPreferredUpstreamSource();
    const int32_t raw = slot->upstreamSource.load(std::memory_order_acquire);
    if (raw == static_cast<int32_t>(UpstreamSource::kFile)) return UpstreamSource::kFile;
    if (raw == static_cast<int32_t>(UpstreamSource::kSyntheticTest)) return UpstreamSource::kSyntheticTest;
    return UpstreamSource::kMusicTap;
}

void halStopFileFeeder() {
    std::lock_guard<std::mutex> lock(gFileFeederMu);
    stopFileFeederLocked();
}

void halStopFileOutput(Slot* slot, const char* logTag) {
    if (slot == nullptr) return;
    {
        std::lock_guard<std::mutex> lock(gFileFeederMu);
        stopFileFeederLocked();
    }
    if (slot->hal.dspRun != nullptr) quantap_dsp_run_set_ingest(slot->hal.dspRun, 0);
    halTeardownDACOutput(slot, true);
    if (slot->hal.egressRing != nullptr) quantap_pcm_ring_storage_wipe(slot->hal.egressRing);
    if (slot->hal.ingressRing != nullptr) quantap_pcm_ring_storage_wipe(slot->hal.ingressRing);
    halWipeHTTPFeed();
    slot->playing = 0;
    slot->pubPlaying.store(0, std::memory_order_release);
    quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentDAC, "file-play stopped on %s", logTag);
}

void halStopFileOnDeviceChange(Slot* slot) {
    halStopFileOutput(slot, "device-change");
}

void halStopFileForPowerSleep(Slot* slot) {
    halStopFileOutput(slot, "sleep");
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
        quantap_dac_deadline_snap_gain(slot->hal.deadline, 0.f);
        quantap_dac_deadline_set_egress_accepting(slot->hal.deadline, 0);
        quantap_dac_deadline_set_live(slot->hal.deadline, 0);
    }
    if (slot->hal.egressRing != nullptr) quantap_pcm_ring_storage_reset_generation(slot->hal.egressRing);
    if (slot->hal.ingressRing != nullptr) quantap_pcm_ring_storage_reset_generation(slot->hal.ingressRing);
    slot->parkHz = 0;
    slot->facts = Facts{};
    slot->playing = 0;
    slot->pendingKick = 0;
    slot->pendingMonitor = 0;
    slot->job = Job::kIdle;
    slot->liveRateHandoff = 0;
    slot->rateWaits = 0;
    slot->vuPeakL = 0.f;
    slot->vuPeakR = 0.f;
    slot->vuEmptyL = 0;
    slot->vuEmptyR = 0;
    slot->busy.store(0, std::memory_order_release);
    slot->pubLockedHz.store(0, std::memory_order_release);
    slot->pubGridPhase.store(0, std::memory_order_release);
    slot->pubPlaying.store(0, std::memory_order_release);
}

void halSetUpstreamSource(Slot* slot, UpstreamSource next) {
    if (next != UpstreamSource::kSyntheticTest) gPreferredUpstreamSource.store(static_cast<int32_t>(next), std::memory_order_release);
    if (slot == nullptr) return;
    const UpstreamSource prev = slotUpstreamSource(slot);
    if (prev == next) return;
    // Publish upstream source before teardown so concurrent ControlLoop steps abort immediately.
    slot->upstreamSource.store(static_cast<int32_t>(next), std::memory_order_release);
    if (prev == UpstreamSource::kFile || next == UpstreamSource::kFile) slot->cancel.store(1, std::memory_order_release);
    halApplyUpstreamSourceTransition(slot, prev, next, false);
}

int isFilePlaybackActive() { return gFileFeeder.isActive() ? 1 : 0; }

int takeFilePlaybackVUPeaks(float* tapL, float* tapR, float* dspL, float* dspR, int32_t* dspOn) {
    if (!gFileFeeder.isActive()) return 0;
    float fl = 0.0f;
    float fr = 0.0f;
    (void)gFileFeeder.takePeaks(&fl, &fr);
    {
        std::lock_guard<std::mutex> lock(gFileVUMu);
        fl = sourceVUHeldPeak(fl, &gFileVUPeakL, &gFileVUEmptyL, kSourceVUEmptyHoldTicks);
        fr = sourceVUHeldPeak(fr, &gFileVUPeakR, &gFileVUEmptyR, kSourceVUEmptyHoldTicks);
    }
    if (tapL != nullptr) *tapL = fl;
    if (tapR != nullptr) *tapR = fr;
    const int wantDSP = gFileDSPOn.load(std::memory_order_acquire) != 0 ? 1 : 0;
    if (dspOn != nullptr) *dspOn = wantDSP;
    float dl = fl;
    float dr = fr;
    if (wantDSP != 0) {
        Slot* slot = live();
        if (slot == nullptr) slot = sourceToSinkSlotForMixSet();
        if (slot != nullptr) {
            std::lock_guard<std::mutex> lock(gTapPathMu);
            if (slot->hal.dspRun != nullptr) quantap_dsp_run_take_peaks(slot->hal.dspRun, &dl, &dr);
        }
    }
    if (dspL != nullptr) *dspL = dl;
    if (dspR != nullptr) *dspR = dr;
    return 1;
}

} // namespace sourcesink
} // namespace quantap

extern "C" {

void quantap_source_to_sink_set_upstream_source(int32_t source) {
    using namespace quantap::sourcesink;
    UpstreamSource next = UpstreamSource::kMusicTap;
    if (source == quantapUpstreamSourceFile)
        next = UpstreamSource::kFile;
    else if (source == quantapUpstreamSourceSyntheticTest)
        next = UpstreamSource::kSyntheticTest;
    if (next != UpstreamSource::kSyntheticTest) gPreferredUpstreamSource.store(static_cast<int32_t>(next), std::memory_order_release);
    Slot* slot = live();
    if (slot == nullptr) slot = sourceToSinkSlotForMixSet();
    if (slot == nullptr) return;
    const UpstreamSource prev = slotUpstreamSource(slot);
    if (prev == next) return;
    slot->upstreamSource.store(static_cast<int32_t>(next), std::memory_order_release);
    if (prev == UpstreamSource::kFile || next == UpstreamSource::kFile) slot->cancel.store(1, std::memory_order_release);
    runOnSlotControlLoop(slot, [slot, prev, next] { halApplyUpstreamSourceTransition(slot, prev, next, false, false); });
}

int32_t quantap_source_to_sink_upstream_source(void) {
    using namespace quantap::sourcesink;
    Slot* slot = live();
    if (slot == nullptr) slot = sourceToSinkSlotForMixSet();
    return static_cast<int32_t>(slotUpstreamSource(slot));
}

void flushFileOutput(quantap::sourcesink::Slot* slot, const char* why) {
    if (slot == nullptr) return;
    if (slot->hal.dspRun != nullptr) quantap_dsp_run_request_reset(slot->hal.dspRun);
    if (slot->hal.ingressRing != nullptr) quantap_pcm_ring_storage_wipe(slot->hal.ingressRing);
    if (slot->hal.egressRing != nullptr) quantap_pcm_ring_storage_wipe(slot->hal.egressRing);
    quantap::sourcesink::halWipeHTTPFeed();
    if (slot->hal.path != nullptr) (void)quantap::sourcesink::halEgressNewGeneration(slot, why);
    if (slot->hal.deadline != nullptr) quantap_dac_deadline_reset_preroll(slot->hal.deadline);
}

int32_t quantap_source_to_sink_file_start(
    struct QuantapControl* control, const char* path, const char* nextPath, uint32_t outputDevice, int32_t endpointBits, int32_t dspOn, int32_t multiplier, uint64_t startFrame, int32_t startPaused) {
    using namespace quantap::sourcesink;
    if (path == nullptr || path[0] == '\0') {
        quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentDAC, "file-play fail: empty path");
        return 0;
    }
    quantap_source_to_sink_end_synthetic_tap();
    Slot* slot = live();
    if (slot == nullptr) slot = sourceToSinkSlotForMixSet();
    if (slot == nullptr && control != nullptr) slot = claim(control);
    if (slot == nullptr) {
        quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentDAC, "file-play fail: no slot control=%d", control != nullptr ? 1 : 0);
        return 0;
    }
    quantap_sourcesink_install_system_power_notify();

    int32_t result = 0;
    runOnSlotControlLoop(slot, [&] {
        std::lock_guard<std::mutex> lock(gFileFeederMu);
        slot->power.clearSleepStop();
        clearDeviceChangeResumeOnStop(slot);
        halOutputFadeOut(slot, gFileFeeder.isActive());
        gFileFeeder.stop();
        gFileOutputDevice = outputDevice;
        gFileDSPOn.store(dspOn, std::memory_order_release);
        gFileMultiplier = multiplier > 0 ? multiplier : 1;
        resetFileVUState();

        quantap::file::AudioFileInfo openedInfo{};
        const bool paused = startPaused != 0;
        const bool started = gFileFeeder.startWithConfigure(
            path, nextPath,
            [&](const quantap::file::AudioFileInfo& info, quantap::file::FileFeederTarget* outTarget) {
                gFileEndpointBits = resolveEndpointBits(info, endpointBits);
                if (!configureSlotForFile(slot, info, outputDevice, gFileEndpointBits, dspOn, gFileMultiplier, "file-play-start", !paused)) {
                    if (slot->hal.path != nullptr && slotUpstreamSource(slot) == UpstreamSource::kMusicTap) (void)quantap_tap_path_set_input_source(slot->hal.path, 0);
                    return false;
                }
                if (startFrame > 0) flushFileOutput(slot, "file-play-start-seek");
                *outTarget = makeFeederTarget(slot, info, dspOn);
                return true;
            },
            &openedInfo,
            quantap::file::FileFeederStart{startFrame, paused});
        if (!started) {
            quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentDAC, "file-play fail: start failed path=%s", path);
            if (slot->hal.deadline != nullptr) {
                quantap_dac_deadline_set_egress_accepting(slot->hal.deadline, 0);
                quantap_dac_deadline_set_live(slot->hal.deadline, 0);
            }
            if (slot->hal.path != nullptr && slotUpstreamSource(slot) == UpstreamSource::kMusicTap) (void)quantap_tap_path_set_input_source(slot->hal.path, 0);
            quantap_audio_publish_direct_lock(0, 0, 0, 0);
            slot->playing = 0;
            slot->pubPlaying.store(0, std::memory_order_release);
            return;
        }
        quantap_rt_log_notef_at(
            quantapLogAmountGeneral, quantapLogComponentDAC,
            "file-play started rate=%u bits=%u ch=%u dsp=%d mult=%d endpointBits=%d out=%u usesDAC=%d deadline=%d unitRun=%d",
            openedInfo.sampleRate, openedInfo.bitsPerSample, openedInfo.channels, dspOn, gFileMultiplier,
            gFileEndpointBits, gFileOutputDevice, quantap_http_idle_rearm_uses_local_dac_now(),
            slot->hal.deadline != nullptr ? 1 : 0, slot->hal.unitRunning);
        result = 1;
    });
    return result;
}

int32_t quantap_source_to_sink_file_set_next(const char* nextPath) {
    using namespace quantap::sourcesink;
    std::lock_guard<std::mutex> lock(gFileFeederMu);
    return gFileFeeder.isActive() && gFileFeeder.setNext(nextPath) ? 1 : 0;
}

void quantap_source_to_sink_file_set_paused(int32_t paused) {
    using namespace quantap::sourcesink;
    Slot* slot = live();
    if (slot == nullptr) slot = sourceToSinkSlotForMixSet();
    runOnSlotControlLoop(slot, [slot, paused] {
        std::lock_guard<std::mutex> lock(gFileFeederMu);
        gFileFeeder.setPaused(paused != 0);
        if (slot != nullptr && slot->hal.deadline != nullptr) {
            if (paused != 0) {
                halOutputFadeOut(slot, true);
                quantap_dac_deadline_set_egress_accepting(slot->hal.deadline, 0);
            } else {
                halOutputRestoreGain(slot, "file-play-resume");
            }
        }
        quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentDAC, "file-play paused=%d", paused != 0 ? 1 : 0);
    });
}

int32_t quantap_source_to_sink_file_seek(uint64_t frame) {
    using namespace quantap::sourcesink;
    Slot* slot = live();
    if (slot == nullptr) slot = sourceToSinkSlotForMixSet();
    int32_t result = 0;
    runOnSlotControlLoop(slot, [slot, frame, &result] {
        std::lock_guard<std::mutex> lock(gFileFeederMu);
        quantap::file::FileFeederStatus st{};
        gFileFeeder.copyStatus(&st);
        const bool wasPaused = st.paused;
        if (!wasPaused) halOutputFadeOut(slot, true);
        const bool ok = gFileFeeder.seek(frame, [slot] { flushFileOutput(slot, "file-play-seek"); });
        if (ok && !wasPaused && slot != nullptr && slot->hal.deadline != nullptr) halOutputRestoreGain(slot, "file-play-seek");
        quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentDAC, "file-play seek frame=%llu ok=%d", static_cast<unsigned long long>(frame), ok ? 1 : 0);
        result = ok ? 1 : 0;
    });
    return result;
}

int32_t quantap_source_to_sink_file_reconfigure(
    uint32_t outputDevice, int32_t endpointBits, int32_t dspOn, int32_t multiplier) {
    using namespace quantap::sourcesink;
    Slot* slot = live();
    if (slot == nullptr) slot = sourceToSinkSlotForMixSet();
    if (slot == nullptr) return 0;
    int32_t result = 0;
    runOnSlotControlLoop(slot, [slot, outputDevice, endpointBits, dspOn, multiplier, &result] {
        std::lock_guard<std::mutex> lock(gFileFeederMu);
        if (!gFileFeeder.isActive()) return;
        quantap::file::FileFeederStatus st{};
        gFileFeeder.copyStatus(&st);
        const bool wasPaused = st.paused;
        if (!wasPaused) halOutputFadeOut(slot, true);

        const int32_t nextMult = multiplier > 0 ? multiplier : 1;
        const bool ok = gFileFeeder.reconfigure(
            [slot, outputDevice, endpointBits, dspOn, nextMult, wasPaused](
                const quantap::file::AudioFileInfo& info, quantap::file::FileFeederTarget* nextTarget) {
                if (slot->hal.dspRun != nullptr) quantap_dsp_run_set_ingest(slot->hal.dspRun, 0);
                if (slot->hal.ingressRing != nullptr) quantap_pcm_ring_storage_wipe(slot->hal.ingressRing);
                if (slot->hal.egressRing != nullptr) quantap_pcm_ring_storage_wipe(slot->hal.egressRing);
                halWipeHTTPFeed();

                const int32_t resolvedBits = resolveEndpointBits(info, endpointBits > 0 ? endpointBits : gFileEndpointBits);
                if (!configureSlotForFile(slot, info, outputDevice, resolvedBits, dspOn, nextMult, "file-play-reconfigure", !wasPaused)) {
                    return false;
                }
                gFileDSPOn.store(dspOn, std::memory_order_release);
                gFileMultiplier = nextMult;
                *nextTarget = makeFeederTarget(slot, info, dspOn);
                return true;
            });
        if (!ok) {
            stopFileFeederLocked();
            if (slot->hal.deadline != nullptr) {
                quantap_dac_deadline_set_egress_accepting(slot->hal.deadline, 0);
                quantap_dac_deadline_set_live(slot->hal.deadline, 0);
            }
            slot->playing = 0;
            slot->pubPlaying.store(0, std::memory_order_release);
        }
        quantap_rt_log_notef_at(
            quantapLogAmountGeneral, quantapLogComponentDAC,
            "file-play reconfigure ok=%d dsp=%d mult=%d endpointBits=%d out=%u usesDAC=%d paused=%d",
            ok ? 1 : 0, dspOn, nextMult, gFileEndpointBits, gFileOutputDevice,
            quantap_http_idle_rearm_uses_local_dac_now(), wasPaused ? 1 : 0);
        result = ok ? 1 : 0;
    });
    return result;
}

int32_t quantap_source_to_sink_file_advance_format_switch(int32_t endpointBits, int32_t multiplier) {
    using namespace quantap::sourcesink;
    Slot* slot = live();
    if (slot == nullptr) slot = sourceToSinkSlotForMixSet();
    if (slot == nullptr) return 0;
    int32_t result = 0;
    runOnSlotControlLoop(slot, [slot, endpointBits, multiplier, &result] {
        std::lock_guard<std::mutex> lock(gFileFeederMu);
        halOutputFadeOut(slot, true);
        const int32_t dspOnNow = gFileDSPOn.load(std::memory_order_acquire);
        const int32_t nextMult = multiplier > 0 ? multiplier : gFileMultiplier;
        const bool ok = gFileFeeder.advanceAfterFormatSwitch(
            [slot, dspOnNow, endpointBits, nextMult](const quantap::file::AudioFileInfo& nextInfo, quantap::file::FileFeederTarget* nextTarget) {
                const int32_t nextBits = resolveEndpointBits(nextInfo, endpointBits > 0 ? endpointBits : gFileEndpointBits);
                gFileEndpointBits = nextBits;
                gFileMultiplier = nextMult;
                if (!configureSlotForFile(slot, nextInfo, gFileOutputDevice, nextBits, dspOnNow, nextMult, "file-play-format-switch")) return false;
                *nextTarget = makeFeederTarget(slot, nextInfo, dspOnNow);
                return true;
            });
        quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentDAC, "file-play format-switch ok=%d bits=%d mult=%d", ok ? 1 : 0, gFileEndpointBits, gFileMultiplier);
        result = ok ? 1 : 0;
    });
    return result;
}

void quantap_source_to_sink_file_stop(void) {
    using namespace quantap::sourcesink;
    Slot* slot = live();
    if (slot == nullptr) slot = sourceToSinkSlotForMixSet();
    runOnSlotControlLoop(slot, [slot] {
        std::lock_guard<std::mutex> lock(gFileFeederMu);
        clearDeviceChangeResumeOnStop(slot);
        halOutputFadeOut(slot, true);
        stopFileFeederLocked();
        if (slot != nullptr) {
            if (slot->hal.dspRun != nullptr) quantap_dsp_run_set_ingest(slot->hal.dspRun, 0);
            if (slot->hal.deadline != nullptr) {
                quantap_dac_deadline_set_egress_accepting(slot->hal.deadline, 0);
                quantap_dac_deadline_set_live(slot->hal.deadline, 0);
            }
            if (slot->hal.egressRing != nullptr) quantap_pcm_ring_storage_wipe(slot->hal.egressRing);
            if (slot->hal.ingressRing != nullptr) quantap_pcm_ring_storage_wipe(slot->hal.ingressRing);
            halWipeHTTPFeed();
            if (slot->hal.path != nullptr && slotUpstreamSource(slot) == UpstreamSource::kMusicTap) (void)quantap_tap_path_set_input_source(slot->hal.path, 0);
            slot->playing = 0;
            slot->pubPlaying.store(0, std::memory_order_release);
        }
        quantap_audio_publish_direct_lock(0, 0, 0, 0);
        quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentDAC, "file-play stopped");
    });
}

int32_t quantap_source_to_sink_file_status(QuantapFilePlaybackStatus* out) {
    using namespace quantap::sourcesink;
    if (out == nullptr) return 0;
    quantap::file::FileFeederStatus st{};
    gFileFeeder.copyStatus(&st);
    out->active = st.active ? 1 : 0;
    out->paused = st.paused ? 1 : 0;
    out->formatSwitchPending = st.formatSwitchPending ? 1 : 0;
    out->reachedEOF = st.reachedEOF ? 1 : 0;
    out->sampleRate = st.sampleRate;
    out->bitsPerSample = st.bitsPerSample;
    out->channels = st.channels;
    out->currentFrame = st.currentFrame;
    out->totalFrames = st.totalFrames;
    out->transitionGen = st.transitionGen;
    out->peakL = st.peakL;
    out->peakR = st.peakR;
    return st.active ? 1 : 0;
}

} // extern "C"
