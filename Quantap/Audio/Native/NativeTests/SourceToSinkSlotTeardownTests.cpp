#include "AudioDecoder.hpp"
#include "DSPBlockXInternal.h"
#include "Control.h"
#include "DACControl.h"
#include "DACDeadline.h"
#include "DACDeadlineInternal.hpp"
#include "DSPBlock.h"
#include "DSPBlockInternal.hpp"
#include "File/FilePlaybackFeeder.hpp"
#include "FilePlaybackBridge.h"
#include "LockFreePCMRingBuffer.hpp"
#include "GridHuntListen.h"
#include "LocalDACProgramTest.h"
#include "MixClockControl.h"
#include "NativeTestAssert.hpp"
#include "PCMFanoutRT.h"
#include "PCMRingBridge.h"
#include "ReadyOutputSession.h"
#include "SessionExecutionPlayPath.h"
#include "SourceToSink.h"
#include "SourceToSinkAB.hpp"
#include "SourceToSinkInternal.hpp"
#include "TapPath.h"
#include "TrackRateNotify.h"

#include <atomic>
#include <chrono>
#include <cstring>
#include <memory>
#include <thread>
#include <vector>

namespace {

using namespace quantap::sourcesink;

struct TestFileDecoder final : quantap::file::AudioDecoder {
    explicit TestFileDecoder(uint32_t rate) {
        mInfo.sampleRate = rate;
        mInfo.bitsPerSample = 24;
        mInfo.channels = 2;
        mInfo.totalFrames = 4096;
        std::strncpy(mInfo.codec, "MOCK", sizeof(mInfo.codec) - 1);
    }
    const quantap::file::AudioFileInfo& info() const override { return mInfo; }
    const quantap::file::AudioFileMetadata& metadata() const override { return mMeta; }
    uint64_t readFramesS32(int32_t* out, uint64_t frames) override {
        if (mFrame >= mInfo.totalFrames) return 0;
        const uint64_t n = std::min(frames, mInfo.totalFrames - mFrame);
        std::memset(out, 0, static_cast<size_t>(n * mInfo.channels * sizeof(int32_t)));
        mFrame += n;
        return n;
    }
    bool seekToFrame(uint64_t frame) override {
        if (frame > mInfo.totalFrames) return false;
        mFrame = frame;
        return true;
    }
    uint64_t currentFrame() const override { return mFrame; }

    quantap::file::AudioFileInfo mInfo{};
    quantap::file::AudioFileMetadata mMeta{};
    uint64_t mFrame = 0;
};

bool supportsS2STeardownExt(const char* ext) {
    return ext != nullptr && std::strcmp(ext, "qs2stest") == 0;
}

std::unique_ptr<quantap::file::AudioDecoder> openS2STeardownDecoder(const char* path, bool, bool) {
    if (path != nullptr && std::strstr(path, "96k") != nullptr) {
        return std::make_unique<TestFileDecoder>(96000);
    }
    return std::make_unique<TestFileDecoder>(44100);
}

void ensureS2STeardownBackend() {
    static std::atomic<bool> registered{false};
    bool expected = false;
    if (registered.compare_exchange_strong(expected, true)) {
        quantap::file::AudioDecoderBackend backend{};
        backend.name = "s2s-teardown-mock";
        backend.supportsExtension = supportsS2STeardownExt;
        backend.open = openS2STeardownDecoder;
        quantap::file::AudioDecoderRegistry::registerBackend(backend);
    }
}

void testConcurrentVUPollingAndReset() {
    QuantapControl* control = quantap_control_create(quantapControlModeThreaded, quantapControlClockSteady);
    QUANTAP_NATIVE_EXPECT(control != nullptr);
    Slot* slot = claim(control);
    QUANTAP_NATIVE_EXPECT(slot != nullptr);

    std::atomic<bool> stop{false};
    std::thread vuThread([&] {
        for (int i = 0; i < 400 && !stop.load(std::memory_order_acquire); ++i) {
            float tl = 0.f, tr = 0.f, dl = 0.f, dr = 0.f;
            int32_t dspOn = 0;
            (void)quantap_source_to_sink_take_vu_peaks(&tl, &tr, &dl, &dr, &dspOn);
        }
    });
    for (int i = 0; i < 100; ++i) {
        (void)runOnSlotControlLoop(slot, [slot] {
            {
                std::lock_guard<std::mutex> lock(slot->vuMu);
                slot->vuPeakL = 0.5f;
                slot->vuPeakR = 0.25f;
                slot->vuEmptyL = 1;
                slot->vuEmptyR = 2;
            }
            halResetDownstreamBoundary(slot);
        });
    }
    stop.store(true, std::memory_order_release);
    vuThread.join();

    unbindSlot(control);
    quantap_control_destroy(control);
}

void testConcurrentSourceChromeReadersAndRefresh() {
    QuantapControl* control = quantap_control_create(quantapControlModeThreaded, quantapControlClockSteady);
    QUANTAP_NATIVE_EXPECT(control != nullptr);
    Slot* slot = claim(control);
    QUANTAP_NATIVE_EXPECT(slot != nullptr);

    std::atomic<bool> stop{false};
    auto readerFn = [&] {
        QuantapSourceToSinkSourceChrome chrome{};
        while (!stop.load(std::memory_order_acquire)) {
            (void)quantap_source_to_sink_copy_source_chrome(&chrome);
        }
    };
    std::thread r1(readerFn);
    std::thread r2(readerFn);

    for (int i = 0; i < 80; ++i) {
        (void)runOnSlotControlLoop(slot, [slot, i] {
            slot->facts.lockedHz = (i & 1) ? 44100.0 : 48000.0;
            slot->facts.sourceBits = (i & 1) ? 24 : 16;
            slot->facts.gridPhase = (i & 1) ? quantapTrackRatePhasePlaying : quantapTrackRatePhaseIdle;
            quantap::sourcesink::slotLoopState(slot).parkHz = slot->facts.lockedHz;
            quantap::sourcesink::slotLoopState(slot).playing = (i & 1);
            halPublishSourceFacts(slot);
            publishSourceChromeSnapshot(slot);
            if ((i % 25) == 0) {
                halResetDownstreamBoundary(slot);
            }
        });
    }

    stop.store(true, std::memory_order_release);
    r1.join();
    r2.join();

    unbindSlot(control);
    quantap_control_destroy(control);
}

void testConcurrentMixClockSetRouteAndReadyOutputFacts() {
    QuantapControl* control = quantap_control_create(quantapControlModeManual, quantapControlClockVirtual);
    QUANTAP_NATIVE_EXPECT(control != nullptr);

    std::atomic<bool> stop{false};
    auto routeWriter = [&](uint32_t base) {
        for (uint32_t i = 0; i < 2000; ++i) {
            QuantapMixClockRoute route{};
            route.loopback = base + (i & 7u);
            route.outputDevice = 100u + (i & 3u);
            route.tapIOStartArmed = static_cast<int32_t>(i & 1u);
            quantap_control_mix_clock_set_route(control, &route);
        }
    };
    std::thread w1(routeWriter, 10u);
    std::thread w2(routeWriter, 20u);
    std::thread r1([&] {
        while (!stop.load(std::memory_order_acquire)) {
            (void)control->loop.mixClock().readSnapshot();
        }
    });
    w1.join();
    w2.join();
    stop.store(true, std::memory_order_release);
    r1.join();

    stop.store(false, std::memory_order_release);
    std::thread fPub([&] {
        for (int i = 0; i < 4000; ++i) {
            QuantapReadyOutputFacts facts{};
            facts.readyHz = (i & 1) ? 44100.0 : 96000.0;
            facts.readyBits = (i & 1) ? 24 : 32;
            facts.readyChannels = 2;
            quantap_ready_output_facts_publish(&facts);
        }
    });
    std::thread fRead([&] {
        QuantapReadyOutputFacts out{};
        while (!stop.load(std::memory_order_acquire)) {
            QUANTAP_NATIVE_EXPECT_EQ(quantap_ready_output_facts_copy(&out), 1);
        }
    });
    fPub.join();
    stop.store(true, std::memory_order_release);
    fRead.join();
    quantap_ready_output_facts_publish(nullptr);

    quantap_control_destroy(control);
}

void testResetSlotLockedClearsAllFields() {
    QuantapControl* control = quantap_control_create(quantapControlModeManual, quantapControlClockVirtual);
    QUANTAP_NATIVE_EXPECT(control != nullptr);
    Slot* slot = claim(control);
    QUANTAP_NATIVE_EXPECT(slot != nullptr);

    slot->power.enterSleep();
    slot->power.markStopPosted();
    slot->power.markStopRan();
    slot->resumeAfterDeviceChange.store(1, std::memory_order_release);
    slot->restartAfterUnplug.store(1, std::memory_order_release);
    slot->unplugRecoveryDevice.store(99u, std::memory_order_release);
    slot->pauseHoldPhase.store(static_cast<int32_t>(PauseHoldPhase::kQueued), std::memory_order_release);
    slot->pauseHoldFIRFrozen = 1;
    slot->pauseHoldFreezeQueued.store(1, std::memory_order_release);
    slot->pauseHoldFreezeWant.store(1, std::memory_order_release);
    slot->huntWaitAudio.store(1, std::memory_order_release);
    slot->spectrumArmedPathID = 0x1234u;
    slot->spectrumLogged = 1;
    slot->dspSpectrumLoggedRunID = 0x5678u;
    slot->dspSpectrumLoggedRunBID = 0x9abcu;
    slot->dspSpectrumSyncRunID = 0xdef0u;
    slot->vuPeakL = 0.9f;
    slot->vuPeakR = 0.8f;
    slot->vuEmptyL = 4;
    slot->vuEmptyR = 5;
    quantap::sourcesink::musicState(slot).postLockClockArmed = 1;
    quantap::sourcesink::musicState(slot).postLockSeekTries = 3;
    quantap::sourcesink::musicState(slot).postLockSpliceStep = 2;
    quantap::sourcesink::musicState(slot).postLockPreSeekSec = 1.5;
    quantap::sourcesink::musicState(slot).postLockRestartNs = 111;
    quantap::sourcesink::musicState(slot).postLockSeekNs = 222;
    quantap::sourcesink::musicState(slot).trackStartNs = 333;
    quantap::sourcesink::musicState(slot).huntSeekLeftoverWipe = 1;
    quantap::sourcesink::musicState(slot).powerHoldPolls = 7;
    slot->silence.kind = 2;
    slot->chromePathID = 42;
    slot->chromeLastCallbacks = 10;
    slot->chromeLastCallbackNs = 20;
    slot->chromeSnap.parkHz = 96000.0;
    slot->chromeSnapValid = true;
    slot->dspKernel.multiplier = 8;
    slot->dspLive.crossfeedCode = 3;
    slot->dspLive.limitCeilingDb = -2.0;
    slot->dspKernelStaged = 1;
    quantap::sourcesink::musicState(slot).lastSilentNudgeNs = 55;
    quantap::sourcesink::musicState(slot).silentNudgeCount = 4;
    slot->silentNudgeQueued.store(1, std::memory_order_release);
    slot->silentNudgePeak.store(0.25f, std::memory_order_release);
    slot->pendingTrackHz.store(48000.0, std::memory_order_release);

    unbindSlot(control);
    Slot* reused = claim(control);
    QUANTAP_NATIVE_EXPECT(reused == slot);
    QUANTAP_NATIVE_EXPECT_EQ(reused->power.asleep(), 0);
    QUANTAP_NATIVE_EXPECT_EQ(reused->power.stopped(), 0);
    QUANTAP_NATIVE_EXPECT_EQ(reused->power.stopPosted(), 0);
    QUANTAP_NATIVE_EXPECT_EQ(reused->power.stopRan(), 0);
    QUANTAP_NATIVE_EXPECT_EQ(reused->resumeAfterDeviceChange.load(), 0);
    QUANTAP_NATIVE_EXPECT_EQ(reused->restartAfterUnplug.load(), 0);
    QUANTAP_NATIVE_EXPECT_EQ(reused->unplugRecoveryDevice.load(), 0u);
    QUANTAP_NATIVE_EXPECT_EQ(reused->pauseHoldPhase.load(), static_cast<int32_t>(PauseHoldPhase::kIdle));
    QUANTAP_NATIVE_EXPECT_EQ(reused->pauseHoldFIRFrozen, 0);
    QUANTAP_NATIVE_EXPECT_EQ(reused->pauseHoldFreezeQueued.load(), 0);
    QUANTAP_NATIVE_EXPECT_EQ(reused->huntWaitAudio.load(), 0);
    QUANTAP_NATIVE_EXPECT_EQ(reused->spectrumArmedPathID, 0u);
    QUANTAP_NATIVE_EXPECT_EQ(reused->spectrumLogged, 0);
    QUANTAP_NATIVE_EXPECT_EQ(reused->dspSpectrumLoggedRunID, 0u);
    QUANTAP_NATIVE_EXPECT_EQ(reused->dspSpectrumLoggedRunBID, 0u);
    QUANTAP_NATIVE_EXPECT_EQ(reused->dspSpectrumSyncRunID, 0u);
    QUANTAP_NATIVE_EXPECT_DBL(static_cast<double>(reused->vuPeakL), 0.0);
    QUANTAP_NATIVE_EXPECT_DBL(static_cast<double>(reused->vuPeakR), 0.0);
    QUANTAP_NATIVE_EXPECT_EQ(reused->vuEmptyL, 0);
    QUANTAP_NATIVE_EXPECT_EQ(reused->vuEmptyR, 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(reused).postLockClockArmed, 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(reused).postLockSeekTries, 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(reused).postLockSpliceStep, 0);
    QUANTAP_NATIVE_EXPECT_DBL(quantap::sourcesink::musicState(reused).postLockPreSeekSec, 0.0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(reused).postLockRestartNs, 0u);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(reused).postLockSeekNs, 0u);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(reused).trackStartNs, 0u);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(reused).huntSeekLeftoverWipe, 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(reused).powerHoldPolls, 0);
    QUANTAP_NATIVE_EXPECT_EQ(reused->silence.kind, 0);
    QUANTAP_NATIVE_EXPECT_EQ(reused->chromePathID, 0u);
    QUANTAP_NATIVE_EXPECT_EQ(reused->chromeLastCallbacks, 0u);
    QUANTAP_NATIVE_EXPECT_EQ(reused->chromeLastCallbackNs, 0u);
    QUANTAP_NATIVE_EXPECT_DBL(reused->chromeSnap.parkHz, 0.0);
    QUANTAP_NATIVE_EXPECT_EQ(reused->chromeSnap.facts.gridPhase, 0);
    QUANTAP_NATIVE_EXPECT_EQ(reused->dspKernel.multiplier, 0);
    QUANTAP_NATIVE_EXPECT_EQ(reused->dspLive.crossfeedCode, 0);
    QUANTAP_NATIVE_EXPECT_DBL(reused->dspLive.limitCeilingDb, -1.0);
    QUANTAP_NATIVE_EXPECT_EQ(reused->dspKernelStaged, 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(reused).lastSilentNudgeNs, 0u);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(reused).silentNudgeCount, 0);
    QUANTAP_NATIVE_EXPECT_EQ(reused->silentNudgeQueued.load(), 0);
    QUANTAP_NATIVE_EXPECT_DBL(reused->pendingTrackHz.load(), 0.0);

    unbindSlot(control);
    quantap_control_destroy(control);
}

void testCopyDSPChromeUsesFallbackLiveSlot() {
    QuantapControl* liveCtrl = quantap_control_create(quantapControlModeManual, quantapControlClockVirtual);
    QuantapControl* pathCtrl = quantap_control_create(quantapControlModeManual, quantapControlClockVirtual);
    QUANTAP_NATIVE_EXPECT(liveCtrl != nullptr && pathCtrl != nullptr);

    Slot* liveSlot = claim(liveCtrl);
    Slot* pathSlot = claim(pathCtrl);
    QUANTAP_NATIVE_EXPECT(liveSlot != nullptr && pathSlot != nullptr);

    QuantapDSPRun* run = quantap_dsp_run_create();
    QuantapDSPChrome disp{};
    disp.tapRate = 48000.0;
    dspRunNoteDisplay(run, disp);
    QuantapPCMRing* ring = quantap_pcm_ring_storage_create(4096);
    const uint8_t payload[64] = {};
    (void)quantap_pcm_ring_storage_write(ring, payload, sizeof(payload));
    storeHALPointer(liveSlot, &HAL::dspRun, run);
    storeHALPointer(liveSlot, &HAL::ingressRing, ring);

    QuantapSessionExecutionPlayBindings bindings{};
    bindings.control = pathCtrl;
    quantap_play_path_publish(&bindings);

    QuantapSourceToSinkDSPChrome chrome{};
    QUANTAP_NATIVE_EXPECT_EQ(quantap_source_to_sink_copy_dsp_chrome(&chrome), 1);
    QUANTAP_NATIVE_EXPECT_EQ(chrome.dspLive, 1);
    QUANTAP_NATIVE_EXPECT(chrome.inputCapSeconds > 0.0);

    quantap_play_path_clear();
    storeHALPointer(liveSlot, &HAL::dspRun, static_cast<QuantapDSPRun*>(nullptr));
    storeHALPointer(liveSlot, &HAL::ingressRing, static_cast<QuantapPCMRing*>(nullptr));
    quantap_dsp_run_release(run);
    quantap_pcm_ring_storage_destroy(ring);
    unbindSlot(pathCtrl);
    unbindSlot(liveCtrl);
    quantap_control_destroy(pathCtrl);
    quantap_control_destroy(liveCtrl);
}

void testSyntheticTapMarshalsOntoControlLoop() {
    QuantapControl* control = quantap_control_create(quantapControlModeThreaded, quantapControlClockSteady);
    QUANTAP_NATIVE_EXPECT(control != nullptr);
    Slot* slot = claim(control);
    QUANTAP_NATIVE_EXPECT(slot != nullptr);

    QuantapTapPath* path = quantap_tap_path_create();
    QUANTAP_NATIVE_EXPECT(path != nullptr);
    storeHALPointer(slot, &HAL::path, path);

    std::vector<float> left(512, 0.25f);
    std::vector<float> right(512, -0.25f);
    const int32_t started = quantap_source_to_sink_begin_synthetic_tap(left.data(), right.data(), 512, 48000.0);
    QUANTAP_NATIVE_EXPECT_EQ(started, 1);
    quantap_source_to_sink_end_synthetic_tap();

    storeHALPointer(slot, &HAL::path, static_cast<QuantapTapPath*>(nullptr));
    quantap_tap_path_release(path);
    unbindSlot(control);
    quantap_control_destroy(control);
}

void testAppleMusicRestorePlaybackGainHonorsMute() {
    QuantapControl* control = quantap_control_create(quantapControlModeManual, quantapControlClockVirtual);
    QUANTAP_NATIVE_EXPECT(control != nullptr);
    Slot* slot = claim(control);
    QUANTAP_NATIVE_EXPECT(slot != nullptr);

    QuantapDACDeadline* deadline = quantap_dac_deadline_create();
    QUANTAP_NATIVE_EXPECT(deadline != nullptr);
    quantap::sourcesink::slotLoopState(slot).parkHz = 48000.0;
    quantap::sourcesink::slotLoopState(slot).playing = 1;
    slot->facts.lockedHz = 48000.0;
    slot->facts.gridPhase = quantapTrackRatePhasePlaying;
    slot->hal.deadline = deadline;
    quantap_control_dac_bind(control, nullptr, 0);
    quantap_control_pump(control, UINT32_MAX);

    QuantapDACVolumeRequest muteReq{};
    muteReq.mode = quantapDACVolumeSoftware;
    muteReq.pcmGain = 0.75f;
    muteReq.scalar = 0.75f;
    muteReq.muted = 1;
    quantap_control_dac_set_volume(control, &muteReq);
    quantap_control_pump(control, UINT32_MAX);

    quantap_audio_publish_direct_lock(48000.0, 24, 2, 1);
    halRestorePlaybackGain(slot, "s2s-mute-test");
    quantap_control_pump(control, UINT32_MAX);

    int egressAccepting = 0;
    float postedGain = -1.0f;
    quantap_dac_deadline_posted_output(deadline, &egressAccepting, &postedGain);
    QUANTAP_NATIVE_EXPECT_DBL(static_cast<double>(postedGain), 0.0);

    QuantapDACControlSnapshot snap{};
    quantap_control_dac_snapshot(control, &snap);
    QUANTAP_NATIVE_EXPECT_DBL(static_cast<double>(snap.gainTarget), 0.0);

    // Clearing user mute while stale mutesDigitalGain=1 remains must still restore playback gain.
    muteReq.muted = 0;
    muteReq.mutesDigitalGain = 1;
    quantap_control_dac_set_volume(control, &muteReq);
    quantap_control_pump(control, UINT32_MAX);
    halRestorePlaybackGain(slot, "s2s-stale-reclock-guard-test");
    quantap_control_pump(control, UINT32_MAX);
    quantap_dac_deadline_posted_output(deadline, &egressAccepting, &postedGain);
    QUANTAP_NATIVE_EXPECT_NEAR_FLOAT(postedGain, 0.75f);
    quantap_control_dac_snapshot(control, &snap);
    QUANTAP_NATIVE_EXPECT_NEAR_FLOAT(snap.gainTarget, 0.75f);

    quantap_audio_publish_direct_lock(0.0, 0, 0, 0);
    slot->hal.deadline = nullptr;
    quantap_dac_deadline_release(deadline);
    unbindSlot(control);
    quantap_control_destroy(control);
}

void testFailedFileAdvanceFormatSwitchCleansUpState() {
    ensureS2STeardownBackend();
    quantap_local_dac_program_test_reset();
    quantap_local_dac_program_test_enable(1);
    quantap_local_dac_program_test_set_nominal(1, 44100.0);
    quantap_local_dac_program_test_set_physical(1, 44100.0, 24);
    const double rates[] = {44100.0, 48000.0};
    quantap_local_dac_program_test_set_rates(rates, 2);

    QuantapControl* control = quantap_control_create(quantapControlModeManual, quantapControlClockVirtual);
    QUANTAP_NATIVE_EXPECT(control != nullptr);
    Slot* slot = claim(control);
    QUANTAP_NATIVE_EXPECT(slot != nullptr);

    QuantapDACDeadline* deadline = quantap_dac_deadline_create();
    QUANTAP_NATIVE_EXPECT(deadline != nullptr);
    storeHALPointer(slot, &HAL::deadline, deadline);
    slotLoopState(slot).playing = 1;
    updatePublishedState(slot, [](PublishedSlotState& s) { s.slotPlaying = 1; });
    quantap_dac_deadline_set_live(deadline, 1);
    quantap_dac_deadline_set_egress_accepting(deadline, 1);

    const int32_t switched = quantap_source_to_sink_file_advance_format_switch(24, 1, 0);
    QUANTAP_NATIVE_EXPECT_EQ(switched, 0);
    QUANTAP_NATIVE_EXPECT_EQ(slotLoopState(slot).playing, 0);
    QUANTAP_NATIVE_EXPECT_EQ(copyPublishedState(slot).slotPlaying, 0);
    int egressAccepting = 1;
    float postedGain = 1.0f;
    quantap_dac_deadline_posted_output(deadline, &egressAccepting, &postedGain);
    QUANTAP_NATIVE_EXPECT_EQ(egressAccepting, 0);

    quantap_source_to_sink_file_stop();
    storeHALPointer(slot, &HAL::deadline, static_cast<QuantapDACDeadline*>(nullptr));
    quantap_dac_deadline_release(deadline);
    unbindSlot(control);
    quantap_control_destroy(control);
    quantap_local_dac_program_test_reset();
}

void testRunOnSlotControlLoopDoesNotRunInlineWhenThreadedLoopStalled() {
    QuantapControl* control = quantap_control_create(quantapControlModeThreaded, quantapControlClockSteady);
    QUANTAP_NATIVE_EXPECT(control != nullptr);
    Slot* slot = claim(control);
    QUANTAP_NATIVE_EXPECT(slot != nullptr);

    struct BlockFlags {
        std::atomic<bool> entered{false};
        std::atomic<bool> release{false};
    } flags;
    QUANTAP_NATIVE_EXPECT(quantap_control_post_run_detached(
                              control,
                              [](void* raw) -> int32_t {
                                  auto* f = static_cast<BlockFlags*>(raw);
                                  f->entered.store(true, std::memory_order_release);
                                  while (!f->release.load(std::memory_order_acquire)) {
                                      std::this_thread::yield();
                                  }
                                  return 0;
                              },
                              &flags) != 0);

    while (!flags.entered.load(std::memory_order_acquire)) {
        std::this_thread::yield();
    }

    auto noop = [](void*) -> int32_t { return 0; };
    while (quantap_control_post_run_detached(control, noop, nullptr) != 0) {
    }

    std::atomic<bool> ranInline{false};
    const bool ok = runOnSlotControlLoop(slot, [&] {
        ranInline.store(true, std::memory_order_release);
    });
    QUANTAP_NATIVE_EXPECT(!ok);
    QUANTAP_NATIVE_EXPECT(!ranInline.load(std::memory_order_acquire));

    flags.release.store(true, std::memory_order_release);
    unbindSlot(control);
    quantap_control_destroy(control);
}

void testDoPRestoreGainHonorsMuteAndPanicMute() {
    Slot slot{};
    QuantapControl* control = quantap_control_create(quantapControlModeManual, quantapControlClockVirtual);
    QuantapDACDeadline* deadline = quantap_dac_deadline_create();
    QUANTAP_NATIVE_EXPECT(control != nullptr && deadline != nullptr);

    slot.control = control;
    slotLoopState(&slot).parkHz = 176400.0;
    slot.hal.deadline = deadline;
    slot.hal.dopPassthrough = 1;
    quantap_control_dac_bind(control, deadline, 0);
    quantap_control_pump(control, UINT32_MAX);
    quantap_dac_deadline_set_transport(deadline, nullptr, 176400.0, 2, 6, 0, 3, 24, 0, 1, 1, quantapDACTransportPassDoP);

    auto check = [&](const QuantapDACVolumeRequest& req, bool expectMute, float expectedGain) {
        quantap_control_dac_set_volume(control, &req);
        quantap_control_pump(control, UINT32_MAX);
        QUANTAP_NATIVE_EXPECT_EQ(halDoPShouldMute(&slot), expectMute);
        halOutputRestoreGain(&slot, "test-dop-mute");
        int egressAccepting = 0;
        float postedGain = -1.0f;
        quantap_dac_deadline_posted_output(deadline, &egressAccepting, &postedGain);
        QUANTAP_NATIVE_EXPECT_EQ(egressAccepting, 1);
        QUANTAP_NATIVE_EXPECT_NEAR_FLOAT(postedGain, expectedGain);
    };

    QuantapDACVolumeRequest req{};
    req.mode = quantapDACVolumeSoftware;
    req.pcmGain = 0.25f;
    check(req, false, 1.0f);

    req.muted = 1;
    check(req, true, 0.0f);

    req.muted = 0;
    req.mutesDigitalGain = 1;
    check(req, false, 1.0f);

    req.mode = quantapDACVolumeHardware;
    req.mutesDigitalGain = 0;
    check(req, true, 0.0f);

    req.scalar = 0.5f;
    check(req, false, 1.0f);

    // Software 0%-slider with muted=0 and mutesDigitalGain=0 must still mute DoP.
    req.mode = quantapDACVolumeSoftware;
    req.pcmGain = 0.0f;
    req.muted = 0;
    req.mutesDigitalGain = 0;
    check(req, true, 0.0f);

    // Calling resumeGain with software 0%-slider must also snap 0.0f.
    quantap_control_dac_resume(control, 0.0f);
    quantap_control_pump(control, UINT32_MAX);
    float gainAfterResume = -1.0f;
    quantap_dac_deadline_gain_snapshot(deadline, &gainAfterResume, nullptr, nullptr, nullptr, nullptr);
    QUANTAP_NATIVE_EXPECT_NEAR_FLOAT(gainAfterResume, 0.0f);

    // halResetDownstreamBoundary clears dopPassthrough and deadline usbPassthrough.
    halResetDownstreamBoundary(&slot);
    QUANTAP_NATIVE_EXPECT_EQ(slot.hal.dopPassthrough, 0);
    QUANTAP_NATIVE_EXPECT(!quantap::dac::isDoPPassthrough(deadline));

    slot.hal.deadline = nullptr;
    slot.control = nullptr;
    quantap_dac_deadline_destroy(deadline);
    quantap_control_destroy(control);
}

void testDACControlSoftwareZeroSliderAndHandoffDuringDoP() {
    QuantapControl* control = quantap_control_create(quantapControlModeManual, quantapControlClockVirtual);
    QuantapDACDeadline* deadline = quantap_dac_deadline_create();
    QUANTAP_NATIVE_EXPECT(control != nullptr && deadline != nullptr);

    LockFreePCMRingBuffer ring(16384);
    quantap_dac_deadline_set_transport(deadline, &ring, 176400.0, 2, 6, 0, 3, 24, 0, 1, 1, quantapDACTransportPassDoP);
    quantap_control_dac_bind(control, deadline, 0);
    quantap_control_pump(control, UINT32_MAX);

    uint8_t buf[6 * 4]{};
    AudioBufferList abl{};
    abl.mNumberBuffers = 1;
    abl.mBuffers[0].mNumberChannels = 2;
    abl.mBuffers[0].mDataByteSize = static_cast<UInt32>(sizeof(buf));
    abl.mBuffers[0].mData = buf;

    QuantapDACVolumeRequest swZero{};
    swZero.mode = quantapDACVolumeSoftware;
    swZero.pcmGain = 0.0f;
    swZero.scalar = 0.5f;
    quantap_control_dac_set_volume(control, &swZero);
    quantap_control_pump(control, UINT32_MAX);
    QUANTAP_NATIVE_EXPECT_EQ(static_cast<int>(quantapLocalDACAURender(deadline, nullptr, nullptr, 0, 4, &abl)), 0);
    float gain = -1.0f;
    quantap_dac_deadline_gain_snapshot(deadline, &gain, nullptr, nullptr, nullptr, nullptr);
    QUANTAP_NATIVE_EXPECT_NEAR_FLOAT(gain, 0.0f);

    // startHandoff during DoP must abort stepping and snap binary 1.0f / 0.0f immediately.
    QuantapDACVolumeRequest handoff{};
    handoff.mode = quantapDACVolumeSoftware;
    handoff.pcmGain = 0.4f;
    handoff.scalar = 0.4f;
    quantap_control_dac_handoff(control, &handoff);
    quantap_control_pump(control, UINT32_MAX);
    QuantapDACControlSnapshot snap{};
    quantap_control_dac_snapshot(control, &snap);
    QUANTAP_NATIVE_EXPECT_EQ(snap.handoffPhase, quantapDACHandoffPhaseIdle);
    QUANTAP_NATIVE_EXPECT_NEAR_FLOAT(snap.gainTarget, 1.0f);

    handoff.pcmGain = 0.0f;
    quantap_control_dac_handoff(control, &handoff);
    quantap_control_pump(control, UINT32_MAX);
    quantap_control_dac_snapshot(control, &snap);
    QUANTAP_NATIVE_EXPECT_EQ(snap.handoffPhase, quantapDACHandoffPhaseIdle);
    QUANTAP_NATIVE_EXPECT_NEAR_FLOAT(snap.gainTarget, 0.0f);

    // Re-check servicePCMRelease guards directly.
    auto& dac = control->loop.dac();
    dac.apply(QuantapControlCommand{});
    QUANTAP_NATIVE_EXPECT_EQ(snap.pcmReleaseAttempts, 0);

    quantap_dac_deadline_destroy(deadline);
    quantap_control_destroy(control);
}

void testFilePlaybackFeederSeqlockStatusConsistency() {
    ensureS2STeardownBackend();
    LockFreePCMRingBuffer ring(65536);
    quantap::file::FileFeederTarget target{};
    target.egressRing = &ring;
    target.outBytesPerSample = 3;

    quantap::file::FilePlaybackFeeder feeder;
    QUANTAP_NATIVE_EXPECT(feeder.start("track_a.qs2stest", "track_b.qs2stest", target));

    std::atomic<bool> stop{false};
    std::atomic<uint64_t> reads{0};
    std::thread reader([&] {
        uint64_t lastGen = 0;
        quantap::file::FileFeederStatus st{};
        while (!stop.load(std::memory_order_acquire)) {
            feeder.copyStatus(&st);
            if (st.active && st.sampleRate != 0u) {
                QUANTAP_NATIVE_EXPECT_EQ(st.sampleRate, 44100u);
                QUANTAP_NATIVE_EXPECT_EQ(st.bitsPerSample, 24u);
                QUANTAP_NATIVE_EXPECT_EQ(st.channels, 2u);
                QUANTAP_NATIVE_EXPECT(st.currentFrame <= st.totalFrames);
                QUANTAP_NATIVE_EXPECT(st.transitionGen >= lastGen);
                lastGen = st.transitionGen;
                reads.fetch_add(1, std::memory_order_relaxed);
            }
        }
    });

    const auto dl = std::chrono::steady_clock::now() + std::chrono::milliseconds(500);
    quantap::file::FileFeederStatus st{};
    while (std::chrono::steady_clock::now() < dl) {
        feeder.copyStatus(&st);
        if (st.transitionGen > 0 || st.reachedEOF) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    stop.store(true, std::memory_order_release);
    reader.join();
    feeder.stop();
    QUANTAP_NATIVE_EXPECT(reads.load(std::memory_order_relaxed) > 0u);
}

void testCompareToneDoesNotFallbackToLiveWhenUnstaged() {
    QuantapToneSpec liveSpec{};
    liveSpec.on = 1;
    liveSpec.trimDb = 6.0;
    quantap_source_to_sink_stage_tone_spec(0, &liveSpec);
    quantap_source_to_sink_stage_tone_spec(1, nullptr);

    QuantapToneEQ* eq = quantap::sourcesink::halCompareTone(48000.0, false, true);
    QUANTAP_NATIVE_EXPECT(eq != nullptr);
    double l = 1.0;
    double r = 1.0;
    quantap_tone_eq_process(eq, &l, &r, 1);
    QUANTAP_NATIVE_EXPECT(std::abs(l - 1.0) < 1e-6);
    quantap::sourcesink::halDetachCompareTone(eq);
    QuantapToneSpec off{};
    quantap_source_to_sink_stage_tone_spec(0, &off);
}

void testDSPRunDisplayPreservesLimiterLoudnessAndDelayFields() {
    QuantapControl* liveCtrl = quantap_control_create(quantapControlModeManual, quantapControlClockVirtual);
    QUANTAP_NATIVE_EXPECT(liveCtrl != nullptr);
    Slot* liveSlot = claim(liveCtrl);
    QUANTAP_NATIVE_EXPECT(liveSlot != nullptr);

    QuantapDSPRun* run = quantap_dsp_run_create();
    QUANTAP_NATIVE_EXPECT(run != nullptr);
    QuantapDSPChrome disp{};
    disp.tapRate = 96000.0;
    disp.pipeRate = 384000.0;
    disp.limitGain = 0.85f;
    disp.limitTruePeakIn = 1.125f;
    disp.limitOversampling = 4;
    disp.limitDetectionRate = 1536000.0;
    disp.loudnessActive = 1;
    disp.peqDelaySamples = 8191;
    disp.limitDelaySamples = 384;
    dspRunNoteDisplay(run, disp);

    QuantapDSPChrome copied{};
    quantap_dsp_run_copy_display(run, &copied);
    QUANTAP_NATIVE_EXPECT_NEAR(double(copied.limitTruePeakIn), 1.125);
    QUANTAP_NATIVE_EXPECT_EQ(copied.limitOversampling, 4);
    QUANTAP_NATIVE_EXPECT_NEAR(copied.limitDetectionRate, 1536000.0);
    QUANTAP_NATIVE_EXPECT_EQ(copied.loudnessActive, 1);
    QUANTAP_NATIVE_EXPECT_EQ(copied.peqDelaySamples, 8191);
    QUANTAP_NATIVE_EXPECT_EQ(copied.limitDelaySamples, 384);

    storeHALPointer(liveSlot, &HAL::dspRun, run);
    QuantapSessionExecutionPlayBindings bindings{};
    bindings.control = liveCtrl;
    quantap_play_path_publish(&bindings);

    QuantapSourceToSinkDSPChrome chrome{};
    QUANTAP_NATIVE_EXPECT_EQ(quantap_source_to_sink_copy_dsp_chrome(&chrome), 1);
    QUANTAP_NATIVE_EXPECT_NEAR(double(chrome.limitTruePeakIn), 1.125);
    QUANTAP_NATIVE_EXPECT_EQ(chrome.limitOversampling, 4);
    QUANTAP_NATIVE_EXPECT_NEAR(chrome.limitDetectionRate, 1536000.0);
    QUANTAP_NATIVE_EXPECT_EQ(chrome.loudnessActive, 1);
    QUANTAP_NATIVE_EXPECT_EQ(chrome.peqDelaySamples, 8191);
    QUANTAP_NATIVE_EXPECT_EQ(chrome.limitDelaySamples, 384);

    QuantapDSPChrome cleared{};
    dspRunNoteDisplay(run, cleared);
    quantap_dsp_run_copy_display(run, &copied);
    QUANTAP_NATIVE_EXPECT_NEAR(double(copied.limitTruePeakIn), 0.0);
    QUANTAP_NATIVE_EXPECT_EQ(copied.limitOversampling, 0);
    QUANTAP_NATIVE_EXPECT_NEAR(copied.limitDetectionRate, 0.0);
    QUANTAP_NATIVE_EXPECT_EQ(copied.loudnessActive, 0);
    QUANTAP_NATIVE_EXPECT_EQ(copied.peqDelaySamples, 0);
    QUANTAP_NATIVE_EXPECT_EQ(copied.limitDelaySamples, 0);

    quantap_play_path_clear();
    storeHALPointer(liveSlot, &HAL::dspRun, static_cast<QuantapDSPRun*>(nullptr));
    quantap_dsp_run_release(run);
    unbindSlot(liveCtrl);
    quantap_control_destroy(liveCtrl);
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(SourceToSinkSlotTeardownTests) {
    testConcurrentVUPollingAndReset();
    testConcurrentSourceChromeReadersAndRefresh();
    testConcurrentMixClockSetRouteAndReadyOutputFacts();
    testResetSlotLockedClearsAllFields();
    testCopyDSPChromeUsesFallbackLiveSlot();
    testSyntheticTapMarshalsOntoControlLoop();
    testAppleMusicRestorePlaybackGainHonorsMute();
    testFailedFileAdvanceFormatSwitchCleansUpState();
    testRunOnSlotControlLoopDoesNotRunInlineWhenThreadedLoopStalled();
    testDoPRestoreGainHonorsMuteAndPanicMute();
    testDACControlSoftwareZeroSliderAndHandoffDuringDoP();
    testFilePlaybackFeederSeqlockStatusConsistency();
    testCompareToneDoesNotFallbackToLiveWhenUnstaged();
    testDSPRunDisplayPreservesLimiterLoudnessAndDelayFields();
}
