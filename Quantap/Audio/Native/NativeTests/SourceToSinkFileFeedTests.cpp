#include "AudioDecoder.hpp"
#include "DACControl.h"
#include "DACDeadline.h"
#include "FilePlaybackDoor.h"
#include "FilePlaybackFeeder.hpp"
#include "GridHuntListen.h"
#include "HTTPIdleRearm.h"
#include "LockFreePCMRingBuffer.hpp"
#include "NativeTestAssert.hpp"
#include "PCMFanoutRT.h"
#include "PCMRingDoor.h"
#include "SourceToSinkInternal.hpp"
#include "TapPathTestSupport.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstring>
#include <memory>
#include <string>
#include <thread>
#include <vector>

namespace {

using quantap::file::AudioDecoder;
using quantap::file::AudioDecoderBackend;
using quantap::file::AudioDecoderRegistry;
using quantap::file::AudioFileInfo;
using quantap::file::AudioFileMetadata;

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
    return ext != nullptr && std::strcmp(ext, "qpcmtest") == 0;
}

std::unique_ptr<AudioDecoder> openMockPath(const char* path, bool, bool) {
    if (path == nullptr) return nullptr;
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

QUANTAP_NATIVE_BELT_VOID(testDirectLockTogglesHuntGateAndPublishesFormat) {
    quantap_audio_publish_direct_lock(44100.0, 16, 2, 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_audio_hunt_egress_gated(), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_audio_locked_hz(), 44100.0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_audio_locked_bits(), 16);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_audio_locked_channels(), 2);

    quantap_audio_publish_direct_lock(0.0, 0, 0, 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_audio_hunt_egress_gated(), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_audio_locked_hz(), 0.0);
}

QUANTAP_NATIVE_BELT_VOID(testFilePlaybackRestoreGainPreservesSoftwareVolumeAndMute) {
    quantap::sourcesink::Slot slot{};
    QuantapControl* control = quantap_control_create(quantapControlModeManual, quantapControlClockVirtual);
    QuantapDACDeadline* deadline = quantap_dac_deadline_create();
    QUANTAP_NATIVE_EXPECT(control != nullptr);
    QUANTAP_NATIVE_EXPECT(deadline != nullptr);

    slot.control = control;
    slot.parkHz = 48000.0;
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
    muteReq.mutesDigitalGain = 1;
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

QUANTAP_NATIVE_BELT_VOID(testOutputFadeDurationClampingAndZeroMsSnap) {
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
    slot.parkHz = 48000.0;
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

QUANTAP_NATIVE_BELT_VOID(testStoppedThreadedControlLoopRejectsPostAndFileStopDoesNotHang) {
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

QUANTAP_NATIVE_BELT_VOID(testSourceToSinkFileLiveReconfigureDSPMultiplierAndOutputSwitch) {
    ensureMockRegistered();
    quantap_http_idle_rearm_note_output(2, 0, 1);

    QuantapControl* control = quantap_control_create(quantapControlModeManual, quantapControlClockVirtual);
    QUANTAP_NATIVE_EXPECT(control != nullptr);
    quantap::sourcesink::Slot* slot = quantap::sourcesink::claim(control);
    QUANTAP_NATIVE_EXPECT(slot != nullptr);

    QUANTAP_NATIVE_EXPECT_EQ(quantap_source_to_sink_file_start(control, "s44_24.qpcmtest", nullptr, 0, 24, 0, 1, 0, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(slot->settings.dspOn, 0);
    QUANTAP_NATIVE_EXPECT_EQ(slot->settings.multiplier, 1);
    QUANTAP_NATIVE_EXPECT(slot->hal.dspRun == nullptr);

    QuantapFilePlaybackStatus st{};
    QUANTAP_NATIVE_EXPECT_EQ(quantap_source_to_sink_file_status(&st), 1);
    QUANTAP_NATIVE_EXPECT_EQ(st.sampleRate, 44100u);

    QUANTAP_NATIVE_EXPECT_EQ(quantap_source_to_sink_file_reconfigure(0, 24, 1, 2), 1);
    QUANTAP_NATIVE_EXPECT_EQ(slot->settings.dspOn, 1);
    QUANTAP_NATIVE_EXPECT_EQ(slot->settings.multiplier, 2);
    QUANTAP_NATIVE_EXPECT(slot->hal.dspRun != nullptr);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_source_to_sink_file_status(&st), 1);

    QUANTAP_NATIVE_EXPECT_EQ(quantap_source_to_sink_file_reconfigure(0, 32, 1, 4), 1);
    QUANTAP_NATIVE_EXPECT_EQ(slot->settings.dspOn, 1);
    QUANTAP_NATIVE_EXPECT_EQ(slot->settings.multiplier, 4);
    QUANTAP_NATIVE_EXPECT_EQ(slot->settings.dspOutputCeilingBits, 32);
    QUANTAP_NATIVE_EXPECT(slot->hal.dspRun != nullptr);

    slot->hal.deadline = quantap_dac_deadline_create();
    QUANTAP_NATIVE_EXPECT(slot->hal.deadline != nullptr);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_source_to_sink_file_reconfigure(0, 24, 0, 1), 1);
    QUANTAP_NATIVE_EXPECT_EQ(slot->settings.dspOn, 0);
    QUANTAP_NATIVE_EXPECT(slot->hal.dspRun == nullptr);
    QUANTAP_NATIVE_EXPECT(slot->hal.deadline == nullptr);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_source_to_sink_file_status(&st), 1);

    quantap_source_to_sink_file_stop();
    quantap::sourcesink::unbindSlot(control);
    quantap_control_destroy(control);
    quantap_http_idle_rearm_reset_facts();
}

QUANTAP_NATIVE_BELT_VOID(testSourceToSinkFileLiveReconfigureFailureStopsFeederCleanly) {
    ensureMockRegistered();
    quantap_http_idle_rearm_note_output(2, 0, 1);

    QuantapControl* control = quantap_control_create(quantapControlModeManual, quantapControlClockVirtual);
    QUANTAP_NATIVE_EXPECT(control != nullptr);
    quantap::sourcesink::Slot* slot = quantap::sourcesink::claim(control);
    QUANTAP_NATIVE_EXPECT(slot != nullptr);

    QUANTAP_NATIVE_EXPECT_EQ(quantap_source_to_sink_file_start(control, "s44_24.qpcmtest", nullptr, 0, 24, 0, 1, 0, 0), 1);
    QuantapFilePlaybackStatus st{};
    QUANTAP_NATIVE_EXPECT_EQ(quantap_source_to_sink_file_status(&st), 1);

    quantap_http_idle_rearm_note_output(0, 0, 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_source_to_sink_file_reconfigure(0, 24, 0, 1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_source_to_sink_file_status(&st), 0);
    QUANTAP_NATIVE_EXPECT_EQ(slot->playing, 0);

    quantap::sourcesink::unbindSlot(control);
    quantap_control_destroy(control);
    quantap_http_idle_rearm_reset_facts();
}

QUANTAP_NATIVE_BELT_VOID(testFileStartAtFrameSkipsFrameZeroOnRing) {
    ensureMockRegistered();
    quantap_http_idle_rearm_note_output(2, 0, 1);

    QuantapControl* control = quantap_control_create(quantapControlModeManual, quantapControlClockVirtual);
    quantap::sourcesink::Slot* slot = quantap::sourcesink::claim(control);
    QUANTAP_NATIVE_EXPECT(slot != nullptr);

    constexpr uint64_t kStartFrame = 12000;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_source_to_sink_file_start(control, "ramp_44.qpcmtest", nullptr, 0, 32, 0, 1, kStartFrame, 0), 1);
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

QUANTAP_NATIVE_BELT_VOID(testFileStartPausedLeavesGainClosedAndFeedsNothing) {
    ensureMockRegistered();
    quantap_http_idle_rearm_note_output(2, 0, 1);

    QuantapControl* control = quantap_control_create(quantapControlModeManual, quantapControlClockVirtual);
    quantap::sourcesink::Slot* slot = quantap::sourcesink::claim(control);
    QUANTAP_NATIVE_EXPECT(slot != nullptr);

    constexpr uint64_t kStartFrame = 12000;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_source_to_sink_file_start(control, "ramp_44.qpcmtest", nullptr, 0, 32, 0, 1, kStartFrame, 1), 1);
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

QUANTAP_NATIVE_BELT_VOID(testFileStartClampsPastEndAndFallsBackOnFailedSeek) {
    ensureMockRegistered();
    quantap_http_idle_rearm_note_output(2, 0, 1);

    QuantapControl* control = quantap_control_create(quantapControlModeManual, quantapControlClockVirtual);
    quantap::sourcesink::Slot* slot = quantap::sourcesink::claim(control);
    QUANTAP_NATIVE_EXPECT(slot != nullptr);

    // Starting past EOF clamps cleanly to totalFrames (32768).
    QUANTAP_NATIVE_EXPECT_EQ(quantap_source_to_sink_file_start(control, "ramp_44.qpcmtest", nullptr, 0, 32, 0, 1, 999999, 1), 1);
    QuantapFilePlaybackStatus st{};
    QUANTAP_NATIVE_EXPECT_EQ(quantap_source_to_sink_file_status(&st), 1);
    QUANTAP_NATIVE_EXPECT_EQ(st.currentFrame, 32768u);
    quantap_source_to_sink_file_stop();

    // Failed seek reopens the file and starts cleanly at frame 0.
    QUANTAP_NATIVE_EXPECT_EQ(quantap_source_to_sink_file_start(control, "ramp_failseek.qpcmtest", nullptr, 0, 32, 0, 1, 12000, 1), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_source_to_sink_file_status(&st), 1);
    QUANTAP_NATIVE_EXPECT_EQ(st.currentFrame, 0u);
    quantap_source_to_sink_file_stop();

    quantap::sourcesink::unbindSlot(control);
    quantap_control_destroy(control);
    quantap_http_idle_rearm_reset_facts();
}

} // namespace
