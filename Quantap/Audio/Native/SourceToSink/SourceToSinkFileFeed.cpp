#include "SourceToSinkInternal.hpp"
#include "DSPBlockXInternal.h"
#include "SourceToSinkHTTPFeed.hpp"
#include "FileDecoderBridge.h"
#include "FilePlaybackBridge.h"
#include "FilePlaybackFeeder.hpp"

#include "DACControl.h"
#include "DACDeadline.h"
#include "DACDeadlineInternal.hpp"
#include "DSPBlock.h"
#include "DSPBlockX.h"
#include "GridHuntListen.h"
#include "HTTPIdleRearm.h"
#include "PCMFanoutRT.h"
#include "PCMRingBridge.h"
#include "PolicyTables.h"
#include "QuantapPCMSplice.hpp"
#include "QuantapRTLog.h"
#include "QuiescedGlobal.hpp"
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
quantap::support::QuiescedGlobal<QuantapDSPRun> gFileDSPRun;
std::atomic<int32_t> gPreferredUpstreamSource{static_cast<int32_t>(UpstreamSource::kMusicTap)};
std::atomic<int32_t> gFileDSPOn{0};
float gFileVUPeakL = 0.0f;
float gFileVUPeakR = 0.0f;
int gFileVUEmptyL = 0;
int gFileVUEmptyR = 0;

void resetFileVUState() {
    std::lock_guard<std::mutex> lock(gFileVUMu);
    gFileVUPeakL = 0.0f;
    gFileVUPeakR = 0.0f;
    gFileVUEmptyL = 0;
    gFileVUEmptyR = 0;
}

void stopFileFeederLocked() {
    gFileFeeder.stop();
    halClearNextTrackPreGain();
    resetFileVUState();
    gFileDSPOn.store(0, std::memory_order_release);
    gFileDSPRun.clearAndWait();
    quantap_audio_publish_direct_lock(0, 0, 0, 0);
}

bool allowDoPNow(int32_t requested, int32_t dspOn) {
    return requested != 0 && dspOn == 0 && quantap_http_idle_rearm_uses_local_dac_now() != 0;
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
    if (prev == UpstreamSource::kFile && next != UpstreamSource::kFile) {
        halResetTrackPreGain();
    }
    if (prev == UpstreamSource::kFile || next == UpstreamSource::kFile) {
        halResetDownstreamBoundary(slot);
        resetSourceState(slot, next);
    }
}

int32_t resolveEndpointBits(const quantap::file::AudioFileInfo& info, int32_t requested) {
    if (info.isDoP) return (requested == 32) ? 32 : 24;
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
        gFileDSPRun.publish(slot->hal.dspRun);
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
        target.onGaplessIngressBoundary = [](uint64_t boundaryByte) {
            halPromoteNextTrackPreGainAt(boundaryByte);
        };
    } else {
        target.egressRing = quantap_pcm_ring_storage_raw(slot->hal.egressRing);
        target.outBytesPerSample = outBytesForFile(slot, info);
        target.minTargetFrames = static_cast<size_t>(std::max(0, quantap_clock_domain_dac_frames(sr, 4096)) + 4096);
        target.onEgressWrite = [](void* egressRing, const void* data, int length, int bpf, int ceiling) {
            quantap_source_to_sink_http_feed_from_ring(egressRing, data, length, bpf, ceiling);
        };
    }
    target.onGaplessTransition = [slot]() {
        halPromoteNextTrackPreGain();
        nudgeSlotMain(slot);
    };
    target.onFormatSwitchPending = [slot]() { nudgeSlotMain(slot); };
    target.onReachedEOF = [slot]() { nudgeSlotMain(slot); };
    return target;
}

bool configureSlotForFile(
    Slot* slot, const quantap::file::AudioFileInfo& info, uint32_t outputDevice, int32_t endpointBits, int32_t dspOn, int32_t multiplier, const char* why, bool restoreGain = true) {
    if (slot == nullptr || info.sampleRate < 44100 || info.channels == 0) {
        quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentFile, "file-play fail: invalid info slot=%d rate=%u ch=%u", slot != nullptr ? 1 : 0, info.sampleRate, info.channels);
        return false;
    }
    if (info.isDoP && (dspOn != 0 || quantap_http_idle_rearm_uses_local_dac_now() == 0)) {
        return false;
    }
    const int32_t resolvedBits = resolveEndpointBits(info, endpointBits);
    if (slotUpstreamSource(slot) != UpstreamSource::kFile) {
        gPreferredUpstreamSource.store(static_cast<int32_t>(UpstreamSource::kFile), std::memory_order_release);
        const UpstreamSource prev = slotUpstreamSource(slot);
        slot->upstreamSource.store(static_cast<int32_t>(UpstreamSource::kFile), std::memory_order_release);
        updatePublishedState(slot, [](PublishedSlotState& s) { s.upstreamSource = static_cast<int32_t>(UpstreamSource::kFile); });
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
    req.dopPassthrough = info.isDoP;
    req.why = why;
    return halConfigureDownstream(slot, req);
}

} // namespace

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

void halPublishFileDSPRun(QuantapDSPRun* run) {
    gFileDSPRun.publish(run);
}

void halUnpublishFileDSPRun(QuantapDSPRun* run) {
    gFileDSPRun.unpublishAndWait(run);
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
    slotLoopState(slot).playing = 0;
    updatePublishedState(slot, [](PublishedSlotState& s) { s.slotPlaying = 0; });
    quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentFile, "file-play stopped on %s", logTag);
}

void halStopFileOnDeviceChange(Slot* slot) {
    halStopFileOutput(slot, "device-change");
}

void halStopFileForPowerSleep(Slot* slot) {
    halStopFileOutput(slot, "sleep");
}

void halSetUpstreamSource(Slot* slot, UpstreamSource next) {
    if (next != UpstreamSource::kSyntheticTest) gPreferredUpstreamSource.store(static_cast<int32_t>(next), std::memory_order_release);
    if (slot == nullptr) return;
    const UpstreamSource prev = slotUpstreamSource(slot);
    if (prev == next) return;
    if (prev == UpstreamSource::kFile || next == UpstreamSource::kFile) slot->cancel.store(1, std::memory_order_release);
    (void)runOnSlotControlLoop(slot, [slot, prev, next] {
        halApplyUpstreamSourceTransition(slot, prev, next, false, false);
        slot->upstreamSource.store(static_cast<int32_t>(next), std::memory_order_release);
        updatePublishedState(slot, [next](PublishedSlotState& s) { s.upstreamSource = static_cast<int32_t>(next); });
    });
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
        gFileDSPRun.withBorrowed([&](QuantapDSPRun* run) {
            quantap_dsp_run_take_peaks(run, &dl, &dr);
        });
    }
    if (dspL != nullptr) *dspL = dl;
    if (dspR != nullptr) *dspR = dr;
    return 1;
}

void flushFileOutput(Slot* slot, const char* why) {
    if (slot == nullptr) return;
    if (slot->hal.dspRun != nullptr) quantap_dsp_run_request_reset(slot->hal.dspRun);
    if (slot->hal.ingressRing != nullptr) quantap_pcm_ring_storage_wipe(slot->hal.ingressRing);
    if (slot->hal.egressRing != nullptr) quantap_pcm_ring_storage_wipe(slot->hal.egressRing);
    halWipeHTTPFeed();
    if (slot->hal.path != nullptr) (void)halEgressNewGeneration(slot, why);
    if (slot->hal.deadline != nullptr) quantap_dac_deadline_reset_preroll(slot->hal.deadline);
}

void cleanupFailedFileOp(Slot* slot, bool stopFeeder, bool clearDirectLock, bool restoreTapInput) {
    if (stopFeeder) stopFileFeederLocked();
    if (slot != nullptr) {
        if (slot->hal.deadline != nullptr) {
            quantap_dac_deadline_set_egress_accepting(slot->hal.deadline, 0);
            quantap_dac_deadline_set_live(slot->hal.deadline, 0);
            quantap::dac::setUSBPassthrough(slot->hal.deadline, 0);
        }
        slot->hal.dopPassthrough = 0;
        if (restoreTapInput && slot->hal.path != nullptr && slotUpstreamSource(slot) == UpstreamSource::kMusicTap) {
            (void)quantap_tap_path_set_input_source(slot->hal.path, 0);
        }
        slotLoopState(slot).playing = 0;
        updatePublishedState(slot, [](PublishedSlotState& s) { s.slotPlaying = 0; });
    }
    if (clearDirectLock) quantap_audio_publish_direct_lock(0, 0, 0, 0);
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
    Slot* slot = live();
    if (slot == nullptr) slot = sourceToSinkSlotForMixSet();
    halSetUpstreamSource(slot, next);
}

int32_t quantap_source_to_sink_upstream_source(void) {
    using namespace quantap::sourcesink;
    Slot* slot = live();
    if (slot == nullptr) slot = sourceToSinkSlotForMixSet();
    return static_cast<int32_t>(slotUpstreamSource(slot));
}

int32_t quantap_source_to_sink_file_start(
    struct QuantapControl* control, const char* path, const char* nextPath, uint32_t outputDevice, int32_t endpointBits, int32_t dspOn, int32_t multiplier, uint64_t startFrame, int32_t startPaused, int32_t dopEnabled, int32_t nextDopEnabled, int32_t dsdLowPassHz, int32_t dsdGainDb) {
    using namespace quantap::sourcesink;
    if (path == nullptr || path[0] == '\0') {
        quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentFile, "file-play fail: empty path");
        return 0;
    }
    quantap_source_to_sink_end_synthetic_tap();
    Slot* slot = live();
    if (slot == nullptr) slot = sourceToSinkSlotForMixSet();
    if (slot == nullptr && control != nullptr) slot = claim(control);
    if (slot == nullptr) {
        quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentFile, "file-play fail: no slot control=%d", control != nullptr ? 1 : 0);
        return 0;
    }
    quantap_sourcesink_install_system_power_notify();

    int32_t result = 0;
    runOnSlotControlLoop(slot, [&] {
        // Fade out before taking gFileFeederMu so fade sleeps never stall file_set_next.
        halOutputFadeOut(slot, gFileFeeder.isActive());
        std::lock_guard<std::mutex> lock(gFileFeederMu);
        slot->power.clearSleepStop();
        clearDeviceChangeResumeOnStop(slot);
        gFileFeeder.stop();
        gFileDSPOn.store(dspOn, std::memory_order_release);
        const int32_t initialMult = multiplier > 0 ? multiplier : 1;
        int32_t resolvedStartBits = 24;
        resetFileVUState();

        const bool allowDoP = allowDoPNow(dopEnabled, dspOn);
        const bool allowNextDoP = allowDoPNow(nextDopEnabled, dspOn);
        quantap::file::setDSDPCMConfig(dsdLowPassHz, dsdGainDb);
        quantap::file::AudioFileInfo openedInfo{};
        const bool paused = startPaused != 0;
        const bool started = gFileFeeder.startWithConfigure(
            path, nextPath,
            [&](const quantap::file::AudioFileInfo& info, quantap::file::FileFeederTarget* outTarget) {
                resolvedStartBits = resolveEndpointBits(info, endpointBits);
                if (!configureSlotForFile(slot, info, outputDevice, resolvedStartBits, dspOn, initialMult, "file-play-start", !paused)) {
                    if (slot->hal.path != nullptr && slotUpstreamSource(slot) == UpstreamSource::kMusicTap) (void)quantap_tap_path_set_input_source(slot->hal.path, 0);
                    return false;
                }
                if (startFrame > 0) flushFileOutput(slot, "file-play-start-seek");
                *outTarget = makeFeederTarget(slot, info, dspOn);
                return true;
            },
            &openedInfo,
            quantap::file::FileFeederStart{startFrame, paused},
            allowDoP,
            allowNextDoP);
        if (!started) {
            quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentFile, "file-play fail: start failed path=%s", path);
            cleanupFailedFileOp(slot, false, true, true);
            return;
        }
        quantap_rt_log_notef_at(
            quantapLogAmountGeneral, quantapLogComponentFile,
            "file-play started rate=%u bits=%u ch=%u dsp=%d mult=%d endpointBits=%d out=%u usesDAC=%d deadline=%d unitRun=%d",
            openedInfo.sampleRate, openedInfo.bitsPerSample, openedInfo.channels, dspOn, initialMult,
            resolvedStartBits, outputDevice, quantap_http_idle_rearm_uses_local_dac_now(),
            slot->hal.deadline != nullptr ? 1 : 0, slot->hal.unitRunning);
        result = 1;
    });
    return result;
}

int32_t quantap_source_to_sink_file_set_next(
    const char* nextPath, int32_t nextDopEnabled, int32_t dsdLowPassHz, int32_t dsdGainDb) {
    using namespace quantap::sourcesink;
    // FilePlaybackFeeder::setNext synchronizes via mStreamMu; avoid blocking on gFileFeederMu.
    // Do not clear next-track pre-gain here: this runs asynchronously on fileControlQueue and can
    // execute after MainActor has already staged a replacement next track's pre-gain.
    quantap::file::setDSDPCMConfig(dsdLowPassHz, dsdGainDb);
    const int32_t dspOnNow = gFileDSPOn.load(std::memory_order_acquire);
    const bool allowNextDoP = allowDoPNow(nextDopEnabled, dspOnNow);
    return gFileFeeder.isActive() && gFileFeeder.setNext(nextPath, allowNextDoP) ? 1 : 0;
}

void quantap_source_to_sink_file_set_paused(int32_t paused) {
    using namespace quantap::sourcesink;
    Slot* slot = live();
    if (slot == nullptr) slot = sourceToSinkSlotForMixSet();
    runOnSlotControlLoop(slot, [slot, paused] {
        {
            std::lock_guard<std::mutex> lock(gFileFeederMu);
            gFileFeeder.setPaused(paused != 0);
        }
        if (slot != nullptr && slot->hal.deadline != nullptr) {
            if (paused != 0) {
                halOutputFadeOut(slot, true);
                quantap_dac_deadline_set_egress_accepting(slot->hal.deadline, 0);
            } else {
                halOutputRestoreGain(slot, "file-play-resume");
            }
        }
        quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentFile, "file-play paused=%d", paused != 0 ? 1 : 0);
    });
}

int32_t quantap_source_to_sink_file_seek(uint64_t frame) {
    using namespace quantap::sourcesink;
    Slot* slot = live();
    if (slot == nullptr) slot = sourceToSinkSlotForMixSet();
    int32_t result = 0;
    runOnSlotControlLoop(slot, [slot, frame, &result] {
        quantap::file::FileFeederStatus st{};
        gFileFeeder.copyStatus(&st);
        const bool wasPaused = st.paused;
        if (!wasPaused) halOutputFadeOut(slot, true);
        bool ok = false;
        {
            std::lock_guard<std::mutex> lock(gFileFeederMu);
            ok = gFileFeeder.seek(frame, [slot] { flushFileOutput(slot, "file-play-seek"); });
        }
        if (ok && !wasPaused && slot != nullptr && slot->hal.deadline != nullptr) {
            halOutputRestoreGain(slot, "file-play-seek");
        } else if (!ok && !wasPaused && gFileFeeder.isActive() && slot != nullptr && slot->hal.deadline != nullptr) {
            halOutputRestoreGain(slot, "file-play-seek-fail");
        }
        quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentFile, "file-play seek frame=%llu ok=%d", static_cast<unsigned long long>(frame), ok ? 1 : 0);
        result = ok ? 1 : 0;
    });
    return result;
}

int32_t quantap_source_to_sink_file_reconfigure(
    uint32_t outputDevice, int32_t endpointBits, int32_t dspOn, int32_t multiplier, int32_t dopEnabled) {
    using namespace quantap::sourcesink;
    Slot* slot = live();
    if (slot == nullptr) slot = sourceToSinkSlotForMixSet();
    if (slot == nullptr) return 0;
    int32_t result = 0;
    runOnSlotControlLoop(slot, [slot, outputDevice, endpointBits, dspOn, multiplier, dopEnabled, &result] {
        if (!gFileFeeder.isActive()) return;
        quantap::file::FileFeederStatus st{};
        gFileFeeder.copyStatus(&st);
        const bool wasPaused = st.paused;
        if (!wasPaused) halOutputFadeOut(slot, true);
        std::lock_guard<std::mutex> lock(gFileFeederMu);
        if (!gFileFeeder.isActive()) return;

        const int32_t nextMult = multiplier > 0 ? multiplier : 1;
        const bool allowDoP = allowDoPNow(dopEnabled, dspOn);
        const bool ok = gFileFeeder.reconfigure(
            [slot, outputDevice, endpointBits, dspOn, nextMult, wasPaused](
                const quantap::file::AudioFileInfo& info, quantap::file::FileFeederTarget* nextTarget) {
                if (slot->hal.dspRun != nullptr) quantap_dsp_run_set_ingest(slot->hal.dspRun, 0);
                if (slot->hal.ingressRing != nullptr) quantap_pcm_ring_storage_wipe(slot->hal.ingressRing);
                if (slot->hal.egressRing != nullptr) quantap_pcm_ring_storage_wipe(slot->hal.egressRing);
                halWipeHTTPFeed();

                const int32_t currentBits = slot->settings.dspOutputCeilingBits == 32 ? 32 : slot->settings.endpointBits;
                const int32_t resolvedBits = resolveEndpointBits(info, endpointBits > 0 ? endpointBits : currentBits);
                if (!configureSlotForFile(slot, info, outputDevice, resolvedBits, dspOn, nextMult, "file-play-reconfigure", !wasPaused)) {
                    return false;
                }
                gFileDSPOn.store(dspOn, std::memory_order_release);
                *nextTarget = makeFeederTarget(slot, info, dspOn);
                return true;
            },
            allowDoP);
        if (!ok) {
            cleanupFailedFileOp(slot, true, false, false);
        }
        const int32_t loggedBits = slot->settings.dspOutputCeilingBits == 32 ? 32 : slot->settings.endpointBits;
        quantap_rt_log_notef_at(
            quantapLogAmountGeneral, quantapLogComponentFile,
            "file-play reconfigure ok=%d dsp=%d mult=%d endpointBits=%d out=%u usesDAC=%d paused=%d",
            ok ? 1 : 0, dspOn, slot->settings.multiplier, loggedBits, slot->settings.outputDevice,
            quantap_http_idle_rearm_uses_local_dac_now(), wasPaused ? 1 : 0);
        result = ok ? 1 : 0;
    });
    return result;
}

int32_t quantap_source_to_sink_file_advance_format_switch(int32_t endpointBits, int32_t multiplier, int32_t dopEnabled) {
    using namespace quantap::sourcesink;
    Slot* slot = live();
    if (slot == nullptr) slot = sourceToSinkSlotForMixSet();
    if (slot == nullptr) return 0;
    int32_t result = 0;
    runOnSlotControlLoop(slot, [slot, endpointBits, multiplier, dopEnabled, &result] {
        quantap::file::FileFeederStatus st{};
        gFileFeeder.copyStatus(&st);
        const bool wasPaused = st.paused;
        if (!wasPaused) halOutputFadeOut(slot, true);
        std::lock_guard<std::mutex> lock(gFileFeederMu);
        const int32_t dspOnNow = gFileDSPOn.load(std::memory_order_acquire);
        const int32_t nextMult = multiplier > 0 ? multiplier : (slot->settings.multiplier > 0 ? slot->settings.multiplier : 1);
        const bool allowDoP = allowDoPNow(dopEnabled, dspOnNow);
        const bool ok = gFileFeeder.advanceAfterFormatSwitch(
            [slot, dspOnNow, endpointBits, nextMult, wasPaused](const quantap::file::AudioFileInfo& nextInfo, quantap::file::FileFeederTarget* nextTarget) {
                const int32_t currentBits = slot->settings.dspOutputCeilingBits == 32 ? 32 : slot->settings.endpointBits;
                const int32_t nextBits = resolveEndpointBits(nextInfo, endpointBits > 0 ? endpointBits : currentBits);
                if (!configureSlotForFile(slot, nextInfo, slot->settings.outputDevice, nextBits, dspOnNow, nextMult, "file-play-format-switch", !wasPaused)) return false;
                *nextTarget = makeFeederTarget(slot, nextInfo, dspOnNow);
                return true;
            },
            allowDoP);
        if (!ok) cleanupFailedFileOp(slot, true, true, false);
        const int32_t loggedBits = slot->settings.dspOutputCeilingBits == 32 ? 32 : slot->settings.endpointBits;
        quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentFile, "file-play format-switch ok=%d bits=%d mult=%d paused=%d", ok ? 1 : 0, loggedBits, slot->settings.multiplier, wasPaused ? 1 : 0);
        result = ok ? 1 : 0;
    });
    return result;
}

void quantap_source_to_sink_file_stop(void) {
    using namespace quantap::sourcesink;
    Slot* slot = live();
    if (slot == nullptr) slot = sourceToSinkSlotForMixSet();
    const bool ran = runOnSlotControlLoop(slot, [slot] {
        halOutputFadeOut(slot, true);
        std::lock_guard<std::mutex> lock(gFileFeederMu);
        clearDeviceChangeResumeOnStop(slot);
        stopFileFeederLocked();
        if (slot != nullptr) {
            if (slot->hal.dspRun != nullptr) quantap_dsp_run_set_ingest(slot->hal.dspRun, 0);
            if (slot->hal.deadline != nullptr) {
                quantap_dac_deadline_set_egress_accepting(slot->hal.deadline, 0);
                quantap_dac_deadline_snap_gain(slot->hal.deadline, 0.f);
                quantap_dac_deadline_set_live(slot->hal.deadline, 0);
            }
            if (slot->hal.egressRing != nullptr) quantap_pcm_ring_storage_wipe(slot->hal.egressRing);
            if (slot->hal.ingressRing != nullptr) quantap_pcm_ring_storage_wipe(slot->hal.ingressRing);
            halWipeHTTPFeed();
            // Clear DoP only after egress is closed and rings are wiped so render cannot rescale DoP words.
            slot->hal.dopPassthrough = 0;
            quantap::dac::setUSBPassthrough(slot->hal.deadline, 0);
            if (slot->hal.path != nullptr && slotUpstreamSource(slot) == UpstreamSource::kMusicTap) (void)quantap_tap_path_set_input_source(slot->hal.path, 0);
            slotLoopState(slot).playing = 0;
            updatePublishedState(slot, [](PublishedSlotState& s) { s.slotPlaying = 0; });
        }
        quantap_audio_publish_direct_lock(0, 0, 0, 0);
        quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentFile, "file-play stopped");
    });
    if (!ran) {
        std::lock_guard<std::mutex> lock(gFileFeederMu);
        stopFileFeederLocked();
    }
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
    out->isDoP = st.isDoP ? 1 : 0;
    return st.active ? 1 : 0;
}

} // extern "C"
