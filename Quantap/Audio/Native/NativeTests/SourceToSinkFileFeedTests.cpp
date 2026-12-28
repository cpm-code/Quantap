#include "AudioDecoder.hpp"
#include "DACControl.h"
#include "DACDeadline.h"
#include "FilePlaybackBridge.h"
#include "FilePlaybackFeeder.hpp"
#include "GridHuntListen.h"
#include "HTTPIdleRearm.h"
#include "LockFreePCMRingBuffer.hpp"
#include "NativeTestAssert.hpp"
#include "PCMFanoutRT.h"
#include "PCMRingBridge.h"
#include "SourceToSinkInternal.hpp"
#include "TapPathTestSupport.hpp"

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <chrono>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace {

using quantap::file::AudioDecoder;
using quantap::file::AudioDecoderBackend;
using quantap::file::AudioDecoderRegistry;
using quantap::file::AudioFileInfo;
using quantap::file::AudioFileMetadata;

void waitIfReadHeld();

class MockS2SFileDecoder final : public AudioDecoder {
  public:
    explicit MockS2SFileDecoder(const std::string& label, bool failSeek = false) : mFailSeek(failSeek) {
        mInfo.sampleRate = 44100;
        mInfo.bitsPerSample = 24;
        mInfo.channels = 2;
        mInfo.totalFrames = 32768;
        std::strncpy(mInfo.codec, "MOCK", sizeof(mInfo.codec) - 1);
        mMeta.title = label;
    }

    const AudioFileInfo& info() const override { return mInfo; }
    const AudioFileMetadata& metadata() const override { return mMeta; }

    uint64_t readFramesS32(int32_t* outInterleaved, uint64_t frames) override {
        waitIfReadHeld();
        if (mFrame >= mInfo.totalFrames) {
            return 0;
        }
        const uint64_t toRead = std::min(mInfo.totalFrames - mFrame, frames);
        for (uint64_t f = 0; f < toRead; ++f) {
            const int32_t v = static_cast<int32_t>(mFrame + f);
            for (uint16_t c = 0; c < mInfo.channels; ++c) {
                outInterleaved[f * mInfo.channels + c] = mRampMode ? v : (0x20000000 + static_cast<int32_t>(c));
            }
        }
        mFrame += toRead;
        return toRead;
    }

    bool seekToFrame(uint64_t frame) override {
        if (mFailSeek || frame > mInfo.totalFrames) {
            return false;
        }
        mFrame = frame;
        return true;
    }

    uint64_t currentFrame() const override { return mFrame; }

    void setRampMode(bool on) { mRampMode = on; }

  private:
    AudioFileInfo mInfo{};
    AudioFileMetadata mMeta{};
    uint64_t mFrame = 0;
    bool mFailSeek = false;
    bool mRampMode = false;
};

bool supportsMockExt(const char* ext) {
    return ext != nullptr && std::strcmp(ext, "qpcms2s") == 0;
}

struct MockDecodeGate {
    std::mutex mu;
    std::condition_variable cv;
    bool holdOpen = false;
    bool openEntered = false;
    bool releaseOpen = false;
    bool holdRead = false;
    bool readEntered = false;
    bool releaseRead = false;
};

MockDecodeGate gMockDecodeGate;

void waitIfReadHeld() {
    std::unique_lock<std::mutex> lock(gMockDecodeGate.mu);
    if (!gMockDecodeGate.holdRead) {
        return;
    }
    gMockDecodeGate.readEntered = true;
    gMockDecodeGate.cv.notify_all();
    gMockDecodeGate.cv.wait(lock, [] { return gMockDecodeGate.releaseRead; });
}

void waitIfOpenHeld() {
    std::unique_lock<std::mutex> lock(gMockDecodeGate.mu);
    if (!gMockDecodeGate.holdOpen) {
        return;
    }
    gMockDecodeGate.openEntered = true;
    gMockDecodeGate.cv.notify_all();
    gMockDecodeGate.cv.wait(lock, [] { return gMockDecodeGate.releaseOpen; });
}

std::unique_ptr<AudioDecoder> openMockPath(const char* path, bool, bool) {
    if (path == nullptr) return nullptr;
    waitIfOpenHeld();
    const std::string p(path);
    if (p.find("ramp_failseek") != std::string::npos) {
        auto d = std::make_unique<MockS2SFileDecoder>(p, true);
        d->setRampMode(true);
        return d;
    }
    if (p.find("ramp_44") != std::string::npos) {
        auto d = std::make_unique<MockS2SFileDecoder>(p, false);
        d->setRampMode(true);
        return d;
    }
    if (p.find("s44_24") != std::string::npos) {
        return std::make_unique<MockS2SFileDecoder>(p);
    }
    return nullptr;
}

void ensureMockRegistered() {
    static std::atomic<bool> registered{false};
    bool expected = false;
    if (registered.compare_exchange_strong(expected, true)) {
        AudioDecoderBackend backend{};
        backend.name = "mock-qpcm-s2s";
        backend.supportsExtension = supportsMockExt;
        backend.open = openMockPath;
        AudioDecoderRegistry::registerBackend(backend);
    }
}

QUANTAP_NATIVE_TEST_VOID(testDirectLockTogglesHuntGateAndPublishesFormat) {
    quantap_audio_publish_direct_lock(44100.0, 16, 2, 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_audio_hunt_egress_gated(), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_audio_locked_hz(), 44100.0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_audio_locked_bits(), 16);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_audio_locked_channels(), 2);

    quantap_audio_publish_direct_lock(0.0, 0, 0, 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_audio_hunt_egress_gated(), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_audio_locked_hz(), 0.0);
}

QUANTAP_NATIVE_TEST_VOID(testFilePlaybackRestoreGainPreservesSoftwareVolumeAndMute) {
    quantap::sourcesink::Slot slot{};
    QuantapControl* control = quantap_control_create(quantapControlModeManual, quantapControlClockVirtual);
    QuantapDACDeadline* deadline = quantap_dac_deadline_create();
    QUANTAP_NATIVE_EXPECT(control != nullptr);
    QUANTAP_NATIVE_EXPECT(deadline != nullptr);

    slot.control = control;
    quantap::sourcesink::slotLoopState(&slot).parkHz = 48000.0;
    slot.hal.deadline = deadline;
    quantap_control_dac_bind(control, nullptr, 0);
    quantap_control_pump(control, UINT32_MAX);

    QuantapDACVolumeRequest swReq{};
    swReq.mode = quantapDACVolumeSoftware;
    swReq.pcmGain = 0.25f;
    swReq.scalar = 0.5f;
    swReq.mutesDigitalGain = 0;
    quantap_control_dac_set_volume(control, &swReq);
    quantap_control_pump(control, UINT32_MAX);

    quantap::sourcesink::halOutputRestoreGain(&slot, "test-sw-vol");
    quantap_control_pump(control, UINT32_MAX);

    int egressAccepting = 0;
    float postedGain = -1.0f;
    quantap_dac_deadline_posted_output(deadline, &egressAccepting, &postedGain);
    QUANTAP_NATIVE_EXPECT_EQ(egressAccepting, 1);
    QUANTAP_NATIVE_EXPECT_DBL(static_cast<double>(postedGain), 0.25);

    QuantapDACControlSnapshot snap{};
    quantap_control_dac_snapshot(control, &snap);
    QUANTAP_NATIVE_EXPECT_DBL(static_cast<double>(snap.gainTarget), 0.25);

    QuantapDACVolumeRequest muteReq = swReq;
    muteReq.muted = 1;
    quantap_control_dac_set_volume(control, &muteReq);
    quantap_control_pump(control, UINT32_MAX);

    quantap::sourcesink::halOutputRestoreGain(&slot, "test-mute");
    quantap_control_pump(control, UINT32_MAX);

    quantap_dac_deadline_posted_output(deadline, &egressAccepting, &postedGain);
    QUANTAP_NATIVE_EXPECT_EQ(egressAccepting, 1);
    QUANTAP_NATIVE_EXPECT_DBL(static_cast<double>(postedGain), 0.0);

    quantap_control_dac_snapshot(control, &snap);
    QUANTAP_NATIVE_EXPECT_DBL(static_cast<double>(snap.gainTarget), 0.0);

    slot.hal.deadline = nullptr;
    slot.control = nullptr;
    quantap_dac_deadline_destroy(deadline);
    quantap_control_destroy(control);
}

QUANTAP_NATIVE_TEST_VOID(testOutputFadeDurationClampingAndZeroMsSnap) {
    const int prevRemove = quantap_pcm_splice_fade_remove_get();
    const int prevIn = quantap_pcm_output_fade_in_ms_get();
    const int prevOut = quantap_pcm_output_fade_out_ms_get();

    QUANTAP_NATIVE_EXPECT_EQ(prevIn, 12);
    QUANTAP_NATIVE_EXPECT_EQ(prevOut, 12);

    quantap_pcm_output_fade_in_ms_set(-50);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_pcm_output_fade_in_ms_get(), 0);
    quantap_pcm_output_fade_in_ms_set(500);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_pcm_output_fade_in_ms_get(), 200);
    quantap_pcm_output_fade_in_ms_set(45);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_pcm_output_fade_in_ms_get(), 45);

    quantap_pcm_output_fade_out_ms_set(-1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_pcm_output_fade_out_ms_get(), 0);
    quantap_pcm_output_fade_out_ms_set(999);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_pcm_output_fade_out_ms_get(), 200);
    quantap_pcm_output_fade_out_ms_set(80);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_pcm_output_fade_out_ms_get(), 80);

    QUANTAP_NATIVE_EXPECT_EQ(quantap_pcm_output_fade_frames_for_ms(0, 48000.0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_pcm_output_fade_frames_for_ms(-10, 48000.0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_pcm_output_fade_frames_for_ms(12, 44100.0), 529);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_pcm_output_fade_frames_for_ms(12, 48000.0), 576);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_pcm_output_fade_frames_for_ms(100, 96000.0), 9600);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_pcm_output_fade_frames_for_ms(10, 0.0), 480);

    quantap_pcm_splice_fade_remove_set(0);
    quantap::sourcesink::Slot slot{};
    QuantapControl* control = quantap_control_create(quantapControlModeManual, quantapControlClockVirtual);
    QuantapDACDeadline* deadline = quantap_dac_deadline_create();
    QUANTAP_NATIVE_EXPECT(control != nullptr);
    QUANTAP_NATIVE_EXPECT(deadline != nullptr);
    slot.control = control;
    quantap::sourcesink::slotLoopState(&slot).parkHz = 48000.0;
    slot.hal.deadline = deadline;
    quantap_control_dac_bind(control, deadline, 0);
    quantap_control_pump(control, UINT32_MAX);

    QuantapDACVolumeRequest swReq{};
    swReq.mode = quantapDACVolumeSoftware;
    swReq.pcmGain = 0.5f;
    swReq.scalar = 0.5f;
    swReq.mutesDigitalGain = 0;
    quantap_control_dac_set_volume(control, &swReq);
    quantap_control_pump(control, UINT32_MAX);

    quantap_dac_deadline_set_transport(deadline, nullptr, 48000.0, 2, 8, 1, 4, 32, 0, 1, 1, 0);
    quantap_pcm_output_fade_in_ms_set(0);
    quantap::sourcesink::halOutputRestoreGain(&slot, "test-zero-ms-snap");
    quantap_control_pump(control, UINT32_MAX);
    int egressAccepting = 0;
    float postedGain = -1.0f;
    quantap_dac_deadline_posted_output(deadline, &egressAccepting, &postedGain);
    QUANTAP_NATIVE_EXPECT_EQ(egressAccepting, 1);
    QUANTAP_NATIVE_EXPECT_DBL(static_cast<double>(postedGain), 0.5);
    float samples[2] = {0.0f, 0.0f};
    auto abl = quantap::native_test::makeStereoABL(samples, static_cast<UInt32>(sizeof(samples)));
    QUANTAP_NATIVE_EXPECT_EQ(static_cast<int>(quantapLocalDACAURender(deadline, nullptr, nullptr, 0, 1, &abl)), 0);
    float renderedGain = -1.0f;
    int32_t fadeLeft = -1;
    quantap_dac_deadline_gain_snapshot(deadline, &renderedGain, nullptr, nullptr, nullptr, &fadeLeft);
    QUANTAP_NATIVE_EXPECT_NEAR_FLOAT(renderedGain, 0.5f);
    QUANTAP_NATIVE_EXPECT_EQ(fadeLeft, 0);

    quantap_pcm_output_fade_in_ms_set(50);
    quantap::sourcesink::halOutputRestoreGain(&slot, "test-50ms-ramp");
    quantap_control_pump(control, UINT32_MAX);
    QUANTAP_NATIVE_EXPECT_EQ(static_cast<int>(quantapLocalDACAURender(deadline, nullptr, nullptr, 0, 1, &abl)), 0);
    quantap_dac_deadline_gain_snapshot(deadline, &renderedGain, nullptr, nullptr, nullptr, &fadeLeft);
    QUANTAP_NATIVE_EXPECT_EQ(fadeLeft, 2399);
    QUANTAP_NATIVE_EXPECT(renderedGain < 0.05f);

    slot.hal.deadline = nullptr;
    slot.control = nullptr;
    quantap_dac_deadline_destroy(deadline);
    quantap_control_destroy(control);

    quantap_pcm_splice_fade_remove_set(prevRemove);
    quantap_pcm_output_fade_in_ms_set(prevIn);
    quantap_pcm_output_fade_out_ms_set(prevOut);
}

QUANTAP_NATIVE_TEST_VOID(testStoppedThreadedControlLoopRejectsPostAndFileStopDoesNotHang) {
    QuantapControl* control = quantap_control_create(quantapControlModeThreaded, quantapControlClockSteady);
    QUANTAP_NATIVE_EXPECT(control != nullptr);

    std::atomic<int> ran{0};
    std::atomic<int> released{0};
    struct Ctx {
        std::atomic<int>* ran;
        std::atomic<int>* released;
    } ctx{&ran, &released};
    auto runFn = [](void* raw) -> int32_t {
        static_cast<Ctx*>(raw)->ran->fetch_add(1, std::memory_order_acq_rel);
        return 0;
    };
    auto relFn = [](void* raw) {
        static_cast<Ctx*>(raw)->released->fetch_add(1, std::memory_order_acq_rel);
    };

    QUANTAP_NATIVE_EXPECT_EQ(quantap_control_post_run_detached_owned(control, runFn, relFn, &ctx), 1);
    quantap_control_stop(control);
    QUANTAP_NATIVE_EXPECT_EQ(released.load(std::memory_order_acquire), 1);

    QUANTAP_NATIVE_EXPECT_EQ(quantap_control_post_run_detached_owned(control, runFn, relFn, &ctx), 0);

    quantap::sourcesink::Slot* slot = quantap::sourcesink::claim(control);
    QUANTAP_NATIVE_EXPECT(slot != nullptr);
    quantap_source_to_sink_file_stop();
    quantap::sourcesink::unbindSlot(control);

    quantap_control_destroy(control);
}

QUANTAP_NATIVE_TEST_VOID(testSourceToSinkFileLiveReconfigureDSPMultiplierAndOutputSwitch) {
    ensureMockRegistered();
    quantap_http_idle_rearm_note_output(2, 0, 1);

    QuantapControl* control = quantap_control_create(quantapControlModeManual, quantapControlClockVirtual);
    QUANTAP_NATIVE_EXPECT(control != nullptr);
    quantap::sourcesink::Slot* slot = quantap::sourcesink::claim(control);
    QUANTAP_NATIVE_EXPECT(slot != nullptr);

    QUANTAP_NATIVE_EXPECT_EQ(quantap_source_to_sink_file_start(control, "s44_24.qpcms2s", nullptr, 0, 24, 0, 1, 0, 0, 0, 0, 0, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(slot->settings.dspOn, 0);
    QUANTAP_NATIVE_EXPECT_EQ(slot->settings.multiplier, 1);
    QUANTAP_NATIVE_EXPECT(slot->hal.dspRun == nullptr);

    QuantapFilePlaybackStatus st{};
    QUANTAP_NATIVE_EXPECT_EQ(quantap_source_to_sink_file_status(&st), 1);
    QUANTAP_NATIVE_EXPECT_EQ(st.sampleRate, 44100u);

    QUANTAP_NATIVE_EXPECT_EQ(quantap_source_to_sink_file_reconfigure(0, 24, 1, 2, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(slot->settings.dspOn, 1);
    QUANTAP_NATIVE_EXPECT_EQ(slot->settings.multiplier, 2);
    QUANTAP_NATIVE_EXPECT(slot->hal.dspRun != nullptr);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_source_to_sink_file_status(&st), 1);

    QUANTAP_NATIVE_EXPECT_EQ(quantap_source_to_sink_file_reconfigure(0, 32, 1, 4, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(slot->settings.dspOn, 1);
    QUANTAP_NATIVE_EXPECT_EQ(slot->settings.multiplier, 4);
    QUANTAP_NATIVE_EXPECT_EQ(slot->settings.dspOutputCeilingBits, 32);
    QUANTAP_NATIVE_EXPECT(slot->hal.dspRun != nullptr);

    slot->hal.deadline = quantap_dac_deadline_create();
    QUANTAP_NATIVE_EXPECT(slot->hal.deadline != nullptr);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_source_to_sink_file_reconfigure(0, 24, 0, 1, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(slot->settings.dspOn, 0);
    QUANTAP_NATIVE_EXPECT(slot->hal.dspRun == nullptr);
    QUANTAP_NATIVE_EXPECT(slot->hal.deadline == nullptr);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_source_to_sink_file_status(&st), 1);

    quantap_source_to_sink_file_stop();
    quantap::sourcesink::unbindSlot(control);
    quantap_control_destroy(control);
    quantap_http_idle_rearm_reset_facts();
}

QUANTAP_NATIVE_TEST_VOID(testSourceToSinkFileLiveReconfigureFailureStopsFeederCleanly) {
    ensureMockRegistered();
    quantap_http_idle_rearm_note_output(2, 0, 1);

    QuantapControl* control = quantap_control_create(quantapControlModeManual, quantapControlClockVirtual);
    QUANTAP_NATIVE_EXPECT(control != nullptr);
    quantap::sourcesink::Slot* slot = quantap::sourcesink::claim(control);
    QUANTAP_NATIVE_EXPECT(slot != nullptr);

    QUANTAP_NATIVE_EXPECT_EQ(quantap_source_to_sink_file_start(control, "s44_24.qpcms2s", nullptr, 0, 24, 0, 1, 0, 0, 0, 0, 0, 0), 1);
    QuantapFilePlaybackStatus st{};
    QUANTAP_NATIVE_EXPECT_EQ(quantap_source_to_sink_file_status(&st), 1);

    quantap_http_idle_rearm_note_output(0, 0, 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_source_to_sink_file_reconfigure(0, 24, 0, 1, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_source_to_sink_file_status(&st), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::slotLoopState(slot).playing, 0);

    quantap::sourcesink::unbindSlot(control);
    quantap_control_destroy(control);
    quantap_http_idle_rearm_reset_facts();
}

QUANTAP_NATIVE_TEST_VOID(testFileStartAtFrameSkipsFrameZeroOnRing) {
    ensureMockRegistered();
    quantap_http_idle_rearm_note_output(2, 0, 1);

    QuantapControl* control = quantap_control_create(quantapControlModeManual, quantapControlClockVirtual);
    quantap::sourcesink::Slot* slot = quantap::sourcesink::claim(control);
    QUANTAP_NATIVE_EXPECT(slot != nullptr);

    constexpr uint64_t kStartFrame = 12000;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_source_to_sink_file_start(control, "ramp_44.qpcms2s", nullptr, 0, 32, 0, 1, kStartFrame, 0, 0, 0, 0, 0), 1);
    auto* ring = static_cast<LockFreePCMRingBuffer*>(quantap_pcm_ring_storage_raw(slot->hal.egressRing));
    QUANTAP_NATIVE_EXPECT(ring != nullptr);

    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(1000);
    while (ring->availableBytes() < 8u && std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    QUANTAP_NATIVE_EXPECT(ring->availableBytes() >= 8u);
    int32_t first[2] = {-1, -1};
    QUANTAP_NATIVE_EXPECT_EQ(ring->read(reinterpret_cast<uint8_t*>(first), sizeof(first)), sizeof(first));
    QUANTAP_NATIVE_EXPECT_EQ(first[0], static_cast<int32_t>(kStartFrame));
    QUANTAP_NATIVE_EXPECT_EQ(first[1], static_cast<int32_t>(kStartFrame));

    quantap_source_to_sink_file_stop();
    quantap::sourcesink::unbindSlot(control);
    quantap_control_destroy(control);
    quantap_http_idle_rearm_reset_facts();
}

QUANTAP_NATIVE_TEST_VOID(testFileStartPausedLeavesGainClosedAndFeedsNothing) {
    ensureMockRegistered();
    quantap_http_idle_rearm_note_output(2, 0, 1);

    QuantapControl* control = quantap_control_create(quantapControlModeManual, quantapControlClockVirtual);
    quantap::sourcesink::Slot* slot = quantap::sourcesink::claim(control);
    QUANTAP_NATIVE_EXPECT(slot != nullptr);

    constexpr uint64_t kStartFrame = 12000;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_source_to_sink_file_start(control, "ramp_44.qpcms2s", nullptr, 0, 32, 0, 1, kStartFrame, 1, 0, 0, 0, 0), 1);
    std::this_thread::sleep_for(std::chrono::milliseconds(30));

    QuantapFilePlaybackStatus st{};
    QUANTAP_NATIVE_EXPECT_EQ(quantap_source_to_sink_file_status(&st), 1);
    QUANTAP_NATIVE_EXPECT_EQ(st.paused, 1);
    QUANTAP_NATIVE_EXPECT_EQ(st.currentFrame, kStartFrame);
    auto* ring = static_cast<LockFreePCMRingBuffer*>(quantap_pcm_ring_storage_raw(slot->hal.egressRing));
    QUANTAP_NATIVE_EXPECT_EQ(ring->availableBytes(), static_cast<size_t>(0));

    quantap_source_to_sink_file_stop();
    quantap::sourcesink::unbindSlot(control);
    quantap_control_destroy(control);
    quantap_http_idle_rearm_reset_facts();
}

QUANTAP_NATIVE_TEST_VOID(testFileStartClampsPastEndAndFallsBackOnFailedSeek) {
    ensureMockRegistered();
    quantap_http_idle_rearm_note_output(2, 0, 1);

    QuantapControl* control = quantap_control_create(quantapControlModeManual, quantapControlClockVirtual);
    quantap::sourcesink::Slot* slot = quantap::sourcesink::claim(control);
    QUANTAP_NATIVE_EXPECT(slot != nullptr);

    // Starting past EOF clamps cleanly to totalFrames (32768).
    QUANTAP_NATIVE_EXPECT_EQ(quantap_source_to_sink_file_start(control, "ramp_44.qpcms2s", nullptr, 0, 32, 0, 1, 999999, 1, 0, 0, 0, 0), 1);
    QuantapFilePlaybackStatus st{};
    QUANTAP_NATIVE_EXPECT_EQ(quantap_source_to_sink_file_status(&st), 1);
    QUANTAP_NATIVE_EXPECT_EQ(st.currentFrame, 32768u);
    quantap_source_to_sink_file_stop();

    // Failed seek reopens the file and starts cleanly at frame 0.
    QUANTAP_NATIVE_EXPECT_EQ(quantap_source_to_sink_file_start(control, "ramp_failseek.qpcms2s", nullptr, 0, 32, 0, 1, 12000, 1, 0, 0, 0, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_source_to_sink_file_status(&st), 1);
    QUANTAP_NATIVE_EXPECT_EQ(st.currentFrame, 0u);
    quantap_source_to_sink_file_stop();

    quantap::sourcesink::unbindSlot(control);
    quantap_control_destroy(control);
    quantap_http_idle_rearm_reset_facts();
}

struct LoopHold {
    std::mutex mu;
    std::condition_variable cv;
    bool entered = false;
    bool release = false;
};

int32_t holdLoop(void* raw) {
    auto* hold = static_cast<LoopHold*>(raw);
    std::unique_lock<std::mutex> lock(hold->mu);
    hold->entered = true;
    hold->cv.notify_all();
    hold->cv.wait(lock, [hold] { return hold->release; });
    return 0;
}

void waitFlag(std::mutex& mu, std::condition_variable& cv, const bool& flag) {
    std::unique_lock<std::mutex> lock(mu);
    cv.wait(lock, [&flag] { return flag; });
}

int32_t chromePlaying() {
    QuantapSourceToSinkSourceChrome chrome{};
    if (quantap_source_to_sink_copy_source_chrome(&chrome) == 0) {
        return -1;
    }
    return chrome.playing;
}

QUANTAP_NATIVE_TEST_VOID(testSyncFileStartAndStopPublishPlayingBeforeReturn) {
    using namespace quantap::sourcesink;
    ensureMockRegistered();
    quantap_source_to_sink_test_clear_slots();
    quantap_http_idle_rearm_note_output(2, 0, 1);

    QuantapControl* control = quantap_control_create(quantapControlModeThreaded, quantapControlClockSteady);
    QUANTAP_NATIVE_EXPECT(control != nullptr);
    Slot* slot = claim(control);
    QUANTAP_NATIVE_EXPECT(slot != nullptr);

    {
        std::lock_guard<std::mutex> lock(gMockDecodeGate.mu);
        gMockDecodeGate.holdOpen = true;
        gMockDecodeGate.openEntered = false;
        gMockDecodeGate.releaseOpen = false;
        gMockDecodeGate.holdRead = true;
        gMockDecodeGate.readEntered = false;
        gMockDecodeGate.releaseRead = false;
    }
    std::atomic<int32_t> startResult{0};
    std::thread starter([&] {
        startResult.store(
            quantap_source_to_sink_file_start(control, "s44_24.qpcms2s", nullptr, 0, 24, 0, 1, 0, 0, 0, 0, 0, 0),
            std::memory_order_release);
    });
    {
        std::unique_lock<std::mutex> lock(gMockDecodeGate.mu);
        gMockDecodeGate.cv.wait(lock, [] { return gMockDecodeGate.openEntered; });
    }
    LoopHold afterStart;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_control_post_run_detached(control, holdLoop, &afterStart), 1);
    {
        std::lock_guard<std::mutex> lock(gMockDecodeGate.mu);
        gMockDecodeGate.releaseOpen = true;
    }
    gMockDecodeGate.cv.notify_all();
    starter.join();
    waitFlag(afterStart.mu, afterStart.cv, afterStart.entered);
    QUANTAP_NATIVE_EXPECT_EQ(startResult.load(std::memory_order_acquire), 1);
    QUANTAP_NATIVE_EXPECT_EQ(copyPublishedState(slot).slotPlaying, 1);
    QUANTAP_NATIVE_EXPECT_EQ(chromePlaying(), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_is_playing_for(control), 1);
    {
        std::lock_guard<std::mutex> lock(afterStart.mu);
        afterStart.release = true;
    }
    afterStart.cv.notify_all();

    bool readHeld = false;
    {
        std::unique_lock<std::mutex> lock(gMockDecodeGate.mu);
        readHeld = gMockDecodeGate.cv.wait_for(lock, std::chrono::seconds(2), [] { return gMockDecodeGate.readEntered; });
    }
    LoopHold beforeStop;
    LoopHold afterStop;
    if (readHeld) {
        QUANTAP_NATIVE_EXPECT_EQ(quantap_control_post_run_detached(control, holdLoop, &beforeStop), 1);
        waitFlag(beforeStop.mu, beforeStop.cv, beforeStop.entered);
    }
    std::atomic<bool> stopDone{false};
    std::thread stopper([&] {
        quantap_source_to_sink_file_stop();
        stopDone.store(true, std::memory_order_release);
    });
    if (readHeld) {
        {
            std::lock_guard<std::mutex> lock(beforeStop.mu);
            beforeStop.release = true;
        }
        beforeStop.cv.notify_all();
        const auto waitStop = std::chrono::steady_clock::now() + std::chrono::milliseconds(50);
        while (!stopDone.load(std::memory_order_acquire) && std::chrono::steady_clock::now() < waitStop) {
            std::this_thread::yield();
        }
        {
            std::lock_guard<std::mutex> lock(gMockDecodeGate.mu);
            gMockDecodeGate.releaseRead = true;
        }
        gMockDecodeGate.cv.notify_all();
    }
    stopper.join();
    if (readHeld) {
        QUANTAP_NATIVE_EXPECT_EQ(quantap_control_post_run_detached(control, holdLoop, &afterStop), 1);
        waitFlag(afterStop.mu, afterStop.cv, afterStop.entered);
    }
    QUANTAP_NATIVE_EXPECT_EQ(copyPublishedState(slot).slotPlaying, 0);
    QUANTAP_NATIVE_EXPECT_EQ(chromePlaying(), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_is_playing_for(control), 0);
    if (readHeld) {
        std::lock_guard<std::mutex> lock(afterStop.mu);
        afterStop.release = true;
        afterStop.cv.notify_all();
    }
    QUANTAP_NATIVE_EXPECT(readHeld);

    {
        std::lock_guard<std::mutex> lock(gMockDecodeGate.mu);
        gMockDecodeGate.holdOpen = false;
        gMockDecodeGate.holdRead = false;
    }
    quantap_source_to_sink_file_stop();
    unbindSlot(control);
    quantap_control_destroy(control);
    quantap_source_to_sink_test_clear_slots();
    quantap_http_idle_rearm_reset_facts();
}

QUANTAP_NATIVE_TEST_VOID(testReusedSlotDoesNotKeepPreviousPlayingSnapshot) {
    using namespace quantap::sourcesink;
    quantap_source_to_sink_test_clear_slots();

    QuantapControl* first = quantap_control_create(quantapControlModeThreaded, quantapControlClockSteady);
    QUANTAP_NATIVE_EXPECT(first != nullptr);
    Slot* slot = claim(first);
    QUANTAP_NATIVE_EXPECT(slot != nullptr);
    QUANTAP_NATIVE_EXPECT(runOnSlotControlLoop(slot, [slot] { quantap::sourcesink::slotLoopState(slot).playing = 1; }));
    LoopHold drain;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_control_post_run_detached(first, holdLoop, &drain), 1);
    waitFlag(drain.mu, drain.cv, drain.entered);
    {
        std::lock_guard<std::mutex> lock(drain.mu);
        drain.release = true;
    }
    drain.cv.notify_all();
    quantap_control_destroy(first);
    QUANTAP_NATIVE_EXPECT_EQ(copyPublishedState(slot).slotPlaying, 0);

    QuantapControl* second = quantap_control_create(quantapControlModeThreaded, quantapControlClockSteady);
    QUANTAP_NATIVE_EXPECT(second != nullptr);
    LoopHold idle;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_control_post_run_detached(second, holdLoop, &idle), 1);
    waitFlag(idle.mu, idle.cv, idle.entered);
    Slot* reused = claim(second);
    QUANTAP_NATIVE_EXPECT(reused != nullptr);
    QUANTAP_NATIVE_EXPECT_EQ(copyPublishedState(reused).slotPlaying, 0);
    QUANTAP_NATIVE_EXPECT_EQ(chromePlaying(), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_is_playing_for(second), 0);

    {
        std::lock_guard<std::mutex> lock(idle.mu);
        idle.release = true;
    }
    idle.cv.notify_all();
    unbindSlot(second);
    quantap_control_destroy(second);
    quantap_source_to_sink_test_clear_slots();
}

QUANTAP_NATIVE_TEST_VOID(testQueuedStartIsVisibleBeforeDrainEnd) {
    using namespace quantap::sourcesink;
    quantap_source_to_sink_test_clear_slots();
    QuantapControl* control = quantap_control_create(quantapControlModeThreaded, quantapControlClockSteady);
    QUANTAP_NATIVE_EXPECT(control != nullptr);
    Slot* slot = claim(control);
    QUANTAP_NATIVE_EXPECT(slot != nullptr);
    LoopHold hold;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_control_post_run_detached(control, holdLoop, &hold), 1);
    waitFlag(hold.mu, hold.cv, hold.entered);
    QuantapControlSessionPayload start{};
    start.op = quantapControlSessionStart;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_control_post_session(control, &start), 1);
    QUANTAP_NATIVE_EXPECT_EQ(copyPublishedState(slot).pendingKick, 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_is_playing_for(control), 1);
    {
        std::lock_guard<std::mutex> lock(hold.mu);
        hold.release = true;
    }
    hold.cv.notify_all();
    quantap_control_destroy(control);
    quantap_source_to_sink_test_clear_slots();
}

QUANTAP_NATIVE_TEST_VOID(testSyntheticSwitchFromFilePublishesPlayingBeforeReturn) {
    using namespace quantap::sourcesink;
    quantap_source_to_sink_test_clear_slots();
    QuantapControl* control = quantap_control_create(quantapControlModeThreaded, quantapControlClockSteady);
    QUANTAP_NATIVE_EXPECT(control != nullptr);
    Slot* slot = claim(control);
    QUANTAP_NATIVE_EXPECT(slot != nullptr);
    QUANTAP_NATIVE_EXPECT(runOnSlotControlLoop(slot, [slot] {
        if (slot->hal.path == nullptr) {
            storeHALPointer(slot, &HAL::path, quantap_tap_path_create());
        }
        slot->upstreamSource.store(static_cast<int32_t>(UpstreamSource::kFile), std::memory_order_release);
        quantap::sourcesink::slotLoopState(slot).playing = 1;
    }));
    QUANTAP_NATIVE_EXPECT(copyHALPointer(slot, &HAL::path) != nullptr);
    QUANTAP_NATIVE_EXPECT_EQ(copyPublishedState(slot).slotPlaying, 1);

    LoopHold hold;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_control_post_run_detached(control, holdLoop, &hold), 1);
    waitFlag(hold.mu, hold.cv, hold.entered);

    float sample = 0.f;
    std::atomic<int32_t> began{-1};
    std::thread beginner([&] {
        began.store(quantap_source_to_sink_begin_synthetic_tap(&sample, &sample, 1, 48000.0), std::memory_order_release);
    });
    const auto beginDeadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(300);
    while (began.load(std::memory_order_acquire) < 0 && std::chrono::steady_clock::now() < beginDeadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    {
        std::lock_guard<std::mutex> lock(hold.mu);
        hold.release = true;
    }
    hold.cv.notify_all();
    beginner.join();
    const int32_t livePlaying = copyPublishedState(slot).slotPlaying;
    const int32_t chrome = chromePlaying();
    const int32_t execution = quantap_sourcesink_is_playing_for(control);

    quantap_source_to_sink_end_synthetic_tap();
    unbindSlot(control);
    quantap_control_destroy(control);
    quantap_source_to_sink_test_clear_slots();

    QUANTAP_NATIVE_EXPECT_EQ(began.load(std::memory_order_acquire), 1);
    QUANTAP_NATIVE_EXPECT_EQ(livePlaying, 0);
    QUANTAP_NATIVE_EXPECT_EQ(chrome, 0);
    QUANTAP_NATIVE_EXPECT_EQ(execution, 0);
}

QUANTAP_NATIVE_TEST_VOID(testFailedSeekRestoresGainWhenNotPaused) {
    ensureMockRegistered();
    quantap_http_idle_rearm_note_output(2, 0, 1);
    QuantapControl* control = quantap_control_create(quantapControlModeManual, quantapControlClockVirtual);
    QuantapDACDeadline* deadline = quantap_dac_deadline_create();
    QUANTAP_NATIVE_EXPECT(control != nullptr && deadline != nullptr);
    quantap::sourcesink::Slot* slot = quantap::sourcesink::claim(control);
    QUANTAP_NATIVE_EXPECT(slot != nullptr);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_source_to_sink_file_start(control, "ramp_failseek.qpcms2s", nullptr, 0, 32, 0, 1, 0, 0, 0, 0, 0, 0), 1);
    slot->hal.deadline = deadline;
    quantap_control_dac_bind(control, nullptr, 0);
    quantap_control_pump(control, UINT32_MAX);
    QuantapDACVolumeRequest swReq{};
    swReq.mode = quantapDACVolumeSoftware;
    swReq.pcmGain = 0.5f;
    swReq.scalar = 0.5f;
    swReq.mutesDigitalGain = 0;
    quantap_control_dac_set_volume(control, &swReq);
    quantap_control_pump(control, UINT32_MAX);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_source_to_sink_file_seek(12000), 0);
    quantap_control_pump(control, UINT32_MAX);
    int egressAccepting = 0;
    float postedGain = -1.0f;
    quantap_dac_deadline_posted_output(deadline, &egressAccepting, &postedGain);
    QUANTAP_NATIVE_EXPECT_EQ(egressAccepting, 1);
    QUANTAP_NATIVE_EXPECT_DBL(static_cast<double>(postedGain), 0.5);
    slot->hal.deadline = nullptr;
    quantap_source_to_sink_file_stop();
    quantap::sourcesink::unbindSlot(control);
    quantap_dac_deadline_destroy(deadline);
    quantap_control_destroy(control);
    quantap_http_idle_rearm_reset_facts();
}

QUANTAP_NATIVE_TEST_VOID(testFileStopFallbackStopsFeederWhenControlLoopUnavailable) {
    ensureMockRegistered();
    quantap_http_idle_rearm_note_output(2, 0, 1);
    QuantapControl* control = quantap_control_create(quantapControlModeThreaded, quantapControlClockSteady);
    QUANTAP_NATIVE_EXPECT(control != nullptr);
    quantap::sourcesink::Slot* slot = quantap::sourcesink::claim(control);
    QUANTAP_NATIVE_EXPECT(slot != nullptr);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_source_to_sink_file_start(control, "s44_24.qpcms2s", nullptr, 0, 24, 0, 1, 0, 0, 0, 0, 0, 0), 1);
    QuantapFilePlaybackStatus st{};
    QUANTAP_NATIVE_EXPECT_EQ(quantap_source_to_sink_file_status(&st), 1);
    quantap_control_stop(control);
    quantap_source_to_sink_file_stop();
    QUANTAP_NATIVE_EXPECT_EQ(quantap_source_to_sink_file_status(&st), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_audio_hunt_egress_gated(), 1);
    quantap::sourcesink::unbindSlot(control);
    quantap_control_destroy(control);
    quantap_http_idle_rearm_reset_facts();
}

} // namespace
