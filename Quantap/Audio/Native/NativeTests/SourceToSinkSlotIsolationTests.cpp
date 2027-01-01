#include "AudioDecoder.hpp"
#include "Control.h"
#include "DACControl.h"
#include "DACDeadline.h"
#include "DACDeadlineInternal.hpp"
#include "FilePlaybackBridge.h"
#include "HTTPIdleRearm.h"
#include "HTTPWireBridge.h"
#include "LockFreePCMRingBuffer.h"
#include "LoopOwned.hpp"
#include "NativeTestAssert.hpp"
#include "PCMFanoutRT.h"
#include "SessionExecutionPlayPath.h"
#include "SourceToSink.h"
#include "SourceToSinkHTTPFeed.hpp"
#include "SourceToSinkInternal.hpp"

#include <atomic>
#include <cstdint>
#include <cstring>
#include <memory>
#include <thread>
#include <vector>

namespace {

using namespace quantap::sourcesink;

void testLoopOwnedAccessRules() {
    quantap::support::LoopOwned<int32_t> owned(11);
    QUANTAP_NATIVE_EXPECT_EQ(owned.get(nullptr), 11);
    owned.get(nullptr) = 23;
    QUANTAP_NATIVE_EXPECT_EQ(owned.getUnchecked(), 23);

    QuantapControl* manual = quantap_control_create(quantapControlModeManual, quantapControlClockVirtual);
    QUANTAP_NATIVE_EXPECT(manual != nullptr);
    Slot* manualSlot = claim(manual);
    QUANTAP_NATIVE_EXPECT(manualSlot != nullptr);
    slotLoopState(manualSlot).parkHz = 96000.0;
    QUANTAP_NATIVE_EXPECT_DBL(slotLoopState(static_cast<const Slot*>(manualSlot)).parkHz, 96000.0);
    unbindSlot(manual);
    quantap_control_destroy(manual);

    QuantapControl* threaded = quantap_control_create(quantapControlModeThreaded, quantapControlClockSteady);
    QUANTAP_NATIVE_EXPECT(threaded != nullptr);
    Slot* threadedSlot = claim(threaded);
    QUANTAP_NATIVE_EXPECT(threadedSlot != nullptr);
    const bool ran = runOnSlotControlLoop(threadedSlot, [threadedSlot] {
        slotLoopState(threadedSlot).playing = 1;
        slotLoopState(threadedSlot).parkHz = 192000.0;
        QUANTAP_NATIVE_EXPECT_EQ(slotLoopState(static_cast<const Slot*>(threadedSlot)).playing, 1);
    });
    QUANTAP_NATIVE_EXPECT(ran);
    quantap_control_destroy(threaded);
    quantap_source_to_sink_test_clear_slots();
}

void testPublishedSlotStateSeqlockCoherence() {
    Slot slot{};
    std::atomic<bool> stop{false};
    std::atomic<int32_t> tornCount{0};
    constexpr int32_t kIterations = 20000;
    constexpr double kRates[4] = {44100.0, 48000.0, 88200.0, 96000.0};

    std::vector<std::thread> readers;
    readers.reserve(3);
    for (int r = 0; r < 3; ++r) {
        readers.emplace_back([&] {
            while (!stop.load(std::memory_order_acquire)) {
                const PublishedSlotState snap = copyPublishedState(&slot);
                if (snap.occupied == 0) {
                    continue;
                }
                const int32_t idx = snap.gridPhase;
                if (idx < 0 || idx >= 4) {
                    tornCount.fetch_add(1, std::memory_order_relaxed);
                    continue;
                }
                const int32_t wantPlaying = (idx & 1);
                const uint32_t wantOutput = static_cast<uint32_t>(100 + idx);
                const int32_t wantSource = (idx % 3);
                if (snap.slotPlaying != wantPlaying ||
                    snap.slotPlaying != wantPlaying ||
                    snap.executionPlaying != wantPlaying ||
                    snap.lockedHz != kRates[idx] ||
                    snap.outputDevice != wantOutput ||
                    snap.upstreamSource != wantSource) {
                    tornCount.fetch_add(1, std::memory_order_relaxed);
                }
            }
        });
    }

    std::thread writerA([&] {
        for (int32_t i = 0; i < kIterations; ++i) {
            const int32_t idx = i & 3;
            updatePublishedState(&slot, [=](PublishedSlotState& s) {
                s.occupied = 1;
                s.gridPhase = idx;
                s.slotPlaying = idx & 1;
                s.slotPlaying = idx & 1;
                s.executionPlaying = idx & 1;
                s.lockedHz = kRates[idx];
                s.outputDevice = static_cast<uint32_t>(100 + idx);
                s.upstreamSource = idx % 3;
            });
        }
    });

    std::thread writerB([&] {
        for (int32_t i = 0; i < kIterations; ++i) {
            const int32_t idx = (i + 2) & 3;
            updatePublishedState(&slot, [=](PublishedSlotState& s) {
                s.occupied = 1;
                s.gridPhase = idx;
                s.slotPlaying = idx & 1;
                s.slotPlaying = idx & 1;
                s.executionPlaying = idx & 1;
                s.lockedHz = kRates[idx];
                s.outputDevice = static_cast<uint32_t>(100 + idx);
                s.upstreamSource = idx % 3;
            });
        }
    });

    writerA.join();
    writerB.join();
    stop.store(true, std::memory_order_release);
    for (std::thread& t : readers) {
        t.join();
    }

    QUANTAP_NATIVE_EXPECT_EQ(tornCount.load(std::memory_order_acquire), 0);
}

void testSourceVariantResetsMusicTransientState() {
    Slot slot{};
    QUANTAP_NATIVE_EXPECT(musicStateIf(&slot) != nullptr);
    QUANTAP_NATIVE_EXPECT(fileStateIf(&slot) == nullptr);
    QUANTAP_NATIVE_EXPECT(syntheticStateIf(&slot) == nullptr);

    MusicTapSourceState& before = musicState(&slot);
    before.listenEgressPolls = 17;
    before.listenHoldPolls = 9;
    before.listenEgressWaitArmed = 1;
    before.listenHoldFaded = 1;
    before.liveRateHandoff = 1;
    before.playFromZeroCause = 1;
    before.postLockClockArmed = 1;
    before.postLockSeekTries = 4;
    before.postLockSpliceStep = 2;
    before.openingFillArmed = 1;
    before.openingFillHz = 96000.0;
    before.huntSeekLeftoverWipe = 1;
    before.powerHoldPolls = 6;
    before.postLockPreSeekSec = 12.5;
    before.postLockRestartNs = 111u;
    before.postLockSeekNs = 222u;
    before.trackStartNs = 333u;
    before.lastMusicIOProbeNs = 444u;
    before.lastSilentNudgeNs = 555u;
    before.silentNudgeCount = 3;
    before.huntSweeps = 5;

    halSetUpstreamSource(&slot, UpstreamSource::kFile);
    QUANTAP_NATIVE_EXPECT(musicStateIf(&slot) == nullptr);
    QUANTAP_NATIVE_EXPECT(fileStateIf(&slot) != nullptr);
    QUANTAP_NATIVE_EXPECT_EQ(slotKeepsOpeningFill(&slot), 0);

    halSetUpstreamSource(&slot, UpstreamSource::kMusicTap);
    const MusicTapSourceState* after = musicStateIf(&slot);
    QUANTAP_NATIVE_EXPECT(after != nullptr);
    if (after != nullptr) {
        QUANTAP_NATIVE_EXPECT_EQ(after->listenEgressPolls, 0);
        QUANTAP_NATIVE_EXPECT_EQ(after->listenHoldPolls, 0);
        QUANTAP_NATIVE_EXPECT_EQ(after->listenEgressWaitArmed, 0);
        QUANTAP_NATIVE_EXPECT_EQ(after->listenHoldFaded, 0);
        QUANTAP_NATIVE_EXPECT_EQ(after->liveRateHandoff, 0);
        QUANTAP_NATIVE_EXPECT_EQ(after->playFromZeroCause, 0);
        QUANTAP_NATIVE_EXPECT_EQ(after->postLockClockArmed, 0);
        QUANTAP_NATIVE_EXPECT_EQ(after->postLockSeekTries, 0);
        QUANTAP_NATIVE_EXPECT_EQ(after->postLockSpliceStep, 0);
        QUANTAP_NATIVE_EXPECT_EQ(after->openingFillArmed, 0);
        QUANTAP_NATIVE_EXPECT_DBL(after->openingFillHz, 0.0);
        QUANTAP_NATIVE_EXPECT_EQ(after->huntSeekLeftoverWipe, 0);
        QUANTAP_NATIVE_EXPECT_EQ(after->powerHoldPolls, 0);
        QUANTAP_NATIVE_EXPECT_DBL(after->postLockPreSeekSec, 0.0);
        QUANTAP_NATIVE_EXPECT_EQ(after->postLockRestartNs, 0u);
        QUANTAP_NATIVE_EXPECT_EQ(after->postLockSeekNs, 0u);
        QUANTAP_NATIVE_EXPECT_EQ(after->trackStartNs, 0u);
        QUANTAP_NATIVE_EXPECT_EQ(after->lastMusicIOProbeNs, 0u);
        QUANTAP_NATIVE_EXPECT_EQ(after->lastSilentNudgeNs, 0u);
        QUANTAP_NATIVE_EXPECT_EQ(after->silentNudgeCount, 0);
        QUANTAP_NATIVE_EXPECT_EQ(after->huntSweeps, 0);
    }
}

void testStagedDSPIsolationAcrossSlotsAndTeardown() {
    quantap_source_to_sink_test_clear_slots();

    QuantapControl* first = quantap_control_create(quantapControlModeManual, quantapControlClockVirtual);
    QUANTAP_NATIVE_EXPECT(first != nullptr);
    Slot* slotA = claim(first);
    QUANTAP_NATIVE_EXPECT(slotA != nullptr);

    QuantapLivePipelineKernelSnap kernelA{};
    kernelA.multiplier = 8;
    kernelA.filterLength = 2048;
    kernelA.blockFrames = 512;
    QuantapSourceToSinkLiveRun liveA = defaultLiveRun();
    liveA.crossfeedCode = 3;
    liveA.limitCeilingDb = -2.5;
    quantap_source_to_sink_stage_dsp_kernel(&kernelA, liveA);
    applyStagedDSPSettings(slotA);
    QUANTAP_NATIVE_EXPECT_EQ(slotA->dspKernelStaged, 1);
    QUANTAP_NATIVE_EXPECT_EQ(slotA->dspKernel.multiplier, 8);
    QUANTAP_NATIVE_EXPECT_EQ(slotA->dspLive.crossfeedCode, 3);
    QUANTAP_NATIVE_EXPECT_DBL(slotA->dspLive.limitCeilingDb, -2.5);

    unbindSlot(first);
    quantap_control_destroy(first);

    QuantapControl* second = quantap_control_create(quantapControlModeManual, quantapControlClockVirtual);
    QUANTAP_NATIVE_EXPECT(second != nullptr);
    Slot* slotB = claim(second);
    QUANTAP_NATIVE_EXPECT(slotB != nullptr);
    applyStagedDSPSettings(slotB);
    QUANTAP_NATIVE_EXPECT_EQ(slotB->dspKernelStaged, 0);
    QUANTAP_NATIVE_EXPECT_EQ(slotB->dspKernel.multiplier, 0);
    QUANTAP_NATIVE_EXPECT_EQ(slotB->dspLive.crossfeedCode, 0);
    QUANTAP_NATIVE_EXPECT_DBL(slotB->dspLive.limitCeilingDb, -1.0);

    // Pre-claim staging moves into the next claimed slot once and clears on teardown.
    unbindSlot(second);
    quantap_control_destroy(second);
    QuantapLivePipelineKernelSnap preKernel{};
    preKernel.multiplier = 4;
    QuantapSourceToSinkLiveRun preLive = defaultLiveRun();
    preLive.crossfeedCode = 2;
    quantap_source_to_sink_stage_dsp_kernel(&preKernel, preLive);

    QuantapControl* third = quantap_control_create(quantapControlModeManual, quantapControlClockVirtual);
    QUANTAP_NATIVE_EXPECT(third != nullptr);
    Slot* slotC = claim(third);
    QUANTAP_NATIVE_EXPECT(slotC != nullptr);
    applyStagedDSPSettings(slotC);
    QUANTAP_NATIVE_EXPECT_EQ(slotC->dspKernelStaged, 1);
    QUANTAP_NATIVE_EXPECT_EQ(slotC->dspKernel.multiplier, 4);
    QUANTAP_NATIVE_EXPECT_EQ(slotC->dspLive.crossfeedCode, 2);

    unbindSlot(third);
    quantap_control_destroy(third);
    quantap_source_to_sink_test_clear_slots();
}

void testRestoreGainUsesUnityWhenDSPOwnsSoftwareVolumeAndRejectDoPPreservesMusicTap() {
    using quantap::file::AudioDecoder;
    using quantap::file::AudioDecoderBackend;
    using quantap::file::AudioDecoderRegistry;
    using quantap::file::AudioFileInfo;
    using quantap::file::AudioFileMetadata;

    QuantapControl* control = quantap_control_create(quantapControlModeManual, quantapControlClockVirtual);
    QuantapDACDeadline* deadline = quantap_dac_deadline_create();
    QuantapDSPRun* dspRun = quantap_dsp_run_create();
    QUANTAP_NATIVE_EXPECT(control != nullptr && deadline != nullptr && dspRun != nullptr);

    Slot slot{};
    slot.control = control;
    slotLoopState(&slot).parkHz = 48000.0;
    slot.hal.deadline = deadline;
    slot.hal.dspRun = dspRun;
    slot.settings.dspOn = 1;
    slot.dspLive.loudnessCode = (uint64_t{40000} << 32) | (uint64_t{100} << 20);
    deadline->softBalance.store(-25, std::memory_order_release);

    quantap_control_dac_bind(control, nullptr, 0);
    quantap_control_pump(control, UINT32_MAX);
    QuantapDACVolumeRequest staleReq{};
    staleReq.mode = quantapDACVolumeSoftware;
    staleReq.pcmGain = 0.25f;
    staleReq.scalar = 0.5f;
    staleReq.muted = 0;
    quantap_control_dac_set_volume(control, &staleReq);
    quantap_control_pump(control, UINT32_MAX);

    halOutputRestoreGain(&slot, "test-dsp-softvol-unity");
    quantap_control_pump(control, UINT32_MAX);
    int egressAccepting = 0;
    float postedGain = -1.0f;
    quantap_dac_deadline_posted_output(deadline, &egressAccepting, &postedGain);
    QUANTAP_NATIVE_EXPECT_EQ(egressAccepting, 1);
    QUANTAP_NATIVE_EXPECT_DBL(static_cast<double>(postedGain), 1.0);
    QUANTAP_NATIVE_EXPECT_EQ(deadline->softBalance.load(std::memory_order_acquire), 0);

    staleReq.muted = 1;
    quantap_control_dac_set_volume(control, &staleReq);
    quantap_control_pump(control, UINT32_MAX);
    halOutputRestoreGain(&slot, "test-dsp-softvol-muted");
    quantap_control_pump(control, UINT32_MAX);
    quantap_dac_deadline_posted_output(deadline, &egressAccepting, &postedGain);
    QUANTAP_NATIVE_EXPECT_DBL(static_cast<double>(postedGain), 0.0);

    // 0% slider detent (unmuted, softVolCode == 1) must also restore 0.0 rather than 1.0,
    // and concurrent stageDSPLoudness updates must stay race-free under TSan.
    staleReq.muted = 0;
    quantap_control_dac_set_volume(control, &staleReq);
    quantap_control_pump(control, UINT32_MAX);
    stageDSPLoudness(&slot, uint64_t{1} << 32);
    halOutputRestoreGain(&slot, "test-dsp-softvol-zero-detent");
    quantap_control_pump(control, UINT32_MAX);
    quantap_dac_deadline_posted_output(deadline, &egressAccepting, &postedGain);
    QUANTAP_NATIVE_EXPECT_DBL(static_cast<double>(postedGain), 0.0);

    std::atomic<bool> stopWriter{false};
    std::thread loudnessWriter([&]() {
        uint64_t toggle = 0;
        while (!stopWriter.load(std::memory_order_acquire)) {
            const uint64_t code = ((toggle++ & 1u) == 0 ? uint64_t{40000} : uint64_t{1}) << 32;
            stageDSPLoudness(&slot, code);
        }
    });
    for (int i = 0; i < 64; ++i) {
        halOutputRestoreGain(&slot, "test-dsp-softvol-concurrent");
    }
    stopWriter.store(true, std::memory_order_release);
    loudnessWriter.join();
    quantap_control_pump(control, UINT32_MAX);

    slot.hal.deadline = nullptr;
    slot.hal.dspRun = nullptr;
    slot.control = nullptr;
    quantap_dsp_run_destroy(dspRun);
    quantap_dac_deadline_destroy(deadline);
    quantap_control_destroy(control);

    class ForcedDoPDecoder final : public AudioDecoder {
      public:
        ForcedDoPDecoder() {
            mInfo.sampleRate = 176400;
            mInfo.bitsPerSample = 24;
            mInfo.channels = 2;
            mInfo.totalFrames = 1024;
            std::strncpy(mInfo.codec, "DSD64", sizeof(mInfo.codec) - 1);
            mInfo.isDoP = true;
        }
        const AudioFileInfo& info() const override { return mInfo; }
        const AudioFileMetadata& metadata() const override { return mMeta; }
        uint64_t readFramesS32(int32_t*, uint64_t) override { return 0; }
        bool seekToFrame(uint64_t) override { return true; }
        uint64_t currentFrame() const override { return 0; }

      private:
        AudioFileInfo mInfo{};
        AudioFileMetadata mMeta{};
    };
    AudioDecoderBackend b{};
    b.name = "mock-forced-dop";
    b.supportsExtension = [](const char* ext) { return ext != nullptr && std::strcmp(ext, "qforceddop") == 0; };
    b.open = [](const char*, bool, bool) -> std::unique_ptr<AudioDecoder> { return std::make_unique<ForcedDoPDecoder>(); };
    AudioDecoderRegistry::registerBackend(b);

    quantap_source_to_sink_test_clear_slots();
    quantap_http_idle_rearm_note_output(2, 0, 1);
    QuantapControl* dopCtrl = quantap_control_create(quantapControlModeManual, quantapControlClockVirtual);
    Slot* dopSlot = claim(dopCtrl);
    QUANTAP_NATIVE_EXPECT(dopSlot != nullptr);
    storeHALPointer(dopSlot, &HAL::path, quantap_tap_path_create());
    dopSlot->upstreamSource.store(static_cast<int32_t>(UpstreamSource::kMusicTap), std::memory_order_release);
    (void)quantap_tap_path_set_input_source(dopSlot->hal.path, 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_source_to_sink_file_start(dopCtrl, "track.qforceddop", nullptr, 0, 24, 1, 2, 0, 0, 0, 0, 0, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(dopSlot->upstreamSource.load(std::memory_order_acquire), static_cast<int32_t>(UpstreamSource::kMusicTap));
    unbindSlot(dopCtrl);
    quantap_control_destroy(dopCtrl);
    quantap_source_to_sink_test_clear_slots();
    quantap_http_idle_rearm_reset_facts();
    AudioDecoderRegistry::resetToDefaults();
}

void testPlayPathPublishClearAndArmHTTPFeedOrdering() {
    quantap_source_to_sink_test_clear_slots();
    quantap_play_path_clear();

    QuantapControl* ctrl = quantap_control_create(quantapControlModeManual, quantapControlClockVirtual);
    Slot* slot = claim(ctrl);
    QUANTAP_NATIVE_EXPECT(slot != nullptr);

    QuantapPCMRing* egressRing = quantap_pcm_ring_storage_create(4096);
    QuantapPCMRing* packA = quantap_pcm_ring_storage_create(4096);
    QuantapPCMRing* httpA = quantap_pcm_ring_storage_create(4096);
    QuantapFanout* fanA = quantap_fanout_create(packA, httpA);
    QuantapPCMRing* packB = quantap_pcm_ring_storage_create(4096);
    QuantapPCMRing* httpB = quantap_pcm_ring_storage_create(4096);
    QuantapFanout* fanB = quantap_fanout_create(packB, httpB);
    QUANTAP_NATIVE_EXPECT(egressRing != nullptr && packA != nullptr && httpA != nullptr && fanA != nullptr);
    QUANTAP_NATIVE_EXPECT(packB != nullptr && httpB != nullptr && fanB != nullptr);

    slot->hal.egressRing = egressRing;
    slot->facts.confirmBits = 24;
    slot->hal.dspRingBpf = 8;
    slotLoopState(slot).parkHz = 44100.0;
    slot->settings.endpointBits = 24;
    publishSourceChromeSnapshot(slot);

    void* egress = quantap_pcm_ring_storage_raw(egressRing);
    QUANTAP_NATIVE_EXPECT(egress != nullptr);

    int ownerA = 1;
    int ownerB = 2;
    QuantapSessionExecutionPlayBindings bindA{};
    bindA.hostSession = &ownerA;
    bindA.fanout = fanA;
    bindA.packRing = packA;
    bindA.httpRing = httpA;

    QuantapSessionExecutionPlayBindings bindB{};
    bindB.hostSession = &ownerB;
    bindB.fanout = fanB;
    bindB.packRing = packB;
    bindB.httpRing = httpB;

    const uint8_t payload[64] = {0x5A};

    // Stack order: publish A -> publish B -> clear owner B restores A -> clear owner A disarms.
    quantap_play_path_publish(&bindA);
    quantap_pcm_ring_storage_wipe(packA);
    quantap_pcm_ring_storage_wipe(packB);
    quantap_source_to_sink_http_feed_from_ring(egress, payload, sizeof(payload), 8, 4096);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_pcm_ring_storage_available(packA), sizeof(payload));
    QUANTAP_NATIVE_EXPECT_EQ(quantap_pcm_ring_storage_available(packB), 0u);

    quantap_play_path_publish(&bindB);
    quantap_pcm_ring_storage_wipe(packA);
    quantap_pcm_ring_storage_wipe(packB);
    quantap_source_to_sink_http_feed_from_ring(egress, payload, sizeof(payload), 8, 4096);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_pcm_ring_storage_available(packA), 0u);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_pcm_ring_storage_available(packB), sizeof(payload));

    quantap_play_path_clear_owner(&ownerB);
    quantap_pcm_ring_storage_wipe(packA);
    quantap_pcm_ring_storage_wipe(packB);
    quantap_source_to_sink_http_feed_from_ring(egress, payload, sizeof(payload), 8, 4096);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_pcm_ring_storage_available(packA), sizeof(payload));
    QUANTAP_NATIVE_EXPECT_EQ(quantap_pcm_ring_storage_available(packB), 0u);

    quantap_play_path_clear_owner(&ownerA);
    quantap_pcm_ring_storage_wipe(packA);
    quantap_pcm_ring_storage_wipe(packB);
    quantap_source_to_sink_http_feed_from_ring(egress, payload, sizeof(payload), 8, 4096);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_pcm_ring_storage_available(packA), 0u);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_pcm_ring_storage_available(packB), 0u);

    // Concurrent arm calls must never re-arm a stale path after clear or owner removal.
    std::atomic<bool> stopArming{false};
    std::thread armer([&] {
        while (!stopArming.load(std::memory_order_relaxed)) {
            quantap_source_to_sink_arm_http_feed();
        }
    });

    for (int i = 0; i < 200; ++i) {
        quantap_play_path_publish(&bindA);
        quantap_play_path_clear();
        quantap_pcm_ring_storage_wipe(packA);
        quantap_source_to_sink_http_feed_from_ring(egress, payload, sizeof(payload), 8, 4096);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_pcm_ring_storage_available(packA), 0u);

        quantap_play_path_publish(&bindA);
        quantap_play_path_publish(&bindB);
        quantap_play_path_clear_owner(&ownerB);
        quantap_pcm_ring_storage_wipe(packA);
        quantap_pcm_ring_storage_wipe(packB);
        quantap_source_to_sink_http_feed_from_ring(egress, payload, sizeof(payload), 8, 4096);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_pcm_ring_storage_available(packB), 0u);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_pcm_ring_storage_available(packA), sizeof(payload));
        quantap_play_path_clear();
    }

    stopArming.store(true, std::memory_order_relaxed);
    armer.join();
    quantap_play_path_clear();
    quantap_http_packed_pipe_note(0.0, 0, 0, 0);
    slot->hal.egressRing = nullptr;
    quantap_fanout_destroy(fanB);
    quantap_pcm_ring_storage_destroy(httpB);
    quantap_pcm_ring_storage_destroy(packB);
    quantap_fanout_destroy(fanA);
    quantap_pcm_ring_storage_destroy(httpA);
    quantap_pcm_ring_storage_destroy(packA);
    quantap_pcm_ring_storage_destroy(egressRing);
    unbindSlot(ctrl);
    quantap_control_destroy(ctrl);
    quantap_source_to_sink_test_clear_slots();
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(SourceToSinkSlotIsolationTests) {
    testLoopOwnedAccessRules();
    testPublishedSlotStateSeqlockCoherence();
    testSourceVariantResetsMusicTransientState();
    testStagedDSPIsolationAcrossSlotsAndTeardown();
    testRestoreGainUsesUnityWhenDSPOwnsSoftwareVolumeAndRejectDoPPreservesMusicTap();
    testPlayPathPublishClearAndArmHTTPFeedOrdering();
}
