#include "AudioDecoder.hpp"
#include "Control.h"
#include "DACDeadline.h"
#include "DSPABBridge.h"
#include "DSPBlock.h"
#include "DSPCrossfeed.h"
#include "DSPLoudness.h"
#include "FilePlaybackBridge.h"
#include "HTTPIdleRearm.h"
#include "NativeTestAssert.hpp"
#include "OutputPolicyBridge.h"
#include "QuantapPCMSplice.hpp"
#include "SourceToSink.h"
#include "SourceToSinkInternal.hpp"
#include "SourceToSinkLiveDSP.h"
#include "SourceToSinkSessionPathTestSupport.hpp"
#include "TapPath.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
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
using quantap::sourcesink::claim;
using quantap::sourcesink::HAL;
using quantap::sourcesink::halRelease;
using quantap::sourcesink::runOnSlotControlLoop;
using quantap::sourcesink::Slot;
using quantap::sourcesink::storeHALPointer;
using quantap::sourcesink::takeHALPointer;
using quantap::sourcesink::unbindSlot;
using quantap::sourcesink::UpstreamSource;
using quantap::sourcesink::session_path_test::disableHarness;
using quantap::sourcesink::session_path_test::enableHarness;
using quantap::sourcesink::session_path_test::kOut;

constexpr uint32_t kSeedCount = 8;
constexpr uint32_t kActionsPerSeed = 120;
constexpr uint64_t kMockTotalFrames = 32768;

class SplitMix64 {
  public:
    explicit SplitMix64(uint64_t seed) : mState(seed) {}

    uint64_t next() {
        uint64_t z = (mState += 0x9e3779b97f4a7c15ULL);
        z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
        z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
        return z ^ (z >> 31);
    }

    uint32_t range(uint32_t limit) {
        return limit > 0 ? static_cast<uint32_t>(next() % limit) : 0u;
    }

    bool chance(uint32_t num, uint32_t den) {
        return den > 0 && range(den) < num;
    }

  private:
    uint64_t mState = 0;
};

class FuzzFileDecoder final : public AudioDecoder {
  public:
    FuzzFileDecoder(uint32_t rate, const std::string& label, bool failSeek) : mFailSeek(failSeek) {
        mInfo.sampleRate = rate;
        mInfo.bitsPerSample = 24;
        mInfo.channels = 2;
        mInfo.totalFrames = kMockTotalFrames;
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
        std::memset(outInterleaved, 0, static_cast<size_t>(toRead * mInfo.channels * sizeof(int32_t)));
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

  private:
    AudioFileInfo mInfo{};
    AudioFileMetadata mMeta{};
    uint64_t mFrame = 0;
    bool mFailSeek = false;
};

bool supportsFuzzExt(const char* ext) {
    return ext != nullptr && std::strcmp(ext, "qfuzzs2s") == 0;
}

std::unique_ptr<AudioDecoder> openFuzzPath(const char* path, bool, bool) {
    if (path == nullptr) {
        return nullptr;
    }
    const std::string p(path);
    uint32_t rate = 44100;
    if (p.find("96k") != std::string::npos) {
        rate = 96000;
    } else if (p.find("48k") != std::string::npos) {
        rate = 48000;
    }
    const bool failSeek = p.find("failseek") != std::string::npos;
    return std::make_unique<FuzzFileDecoder>(rate, p, failSeek);
}

struct FuzzBackendGuard {
    FuzzBackendGuard() {
        AudioDecoderBackend backend{};
        backend.name = "mock-s2s-transition-fuzz";
        backend.supportsExtension = supportsFuzzExt;
        backend.open = openFuzzPath;
        AudioDecoderRegistry::registerBackend(backend);
    }
    ~FuzzBackendGuard() { AudioDecoderRegistry::resetToDefaults(); }
    FuzzBackendGuard(const FuzzBackendGuard&) = delete;
    FuzzBackendGuard& operator=(const FuzzBackendGuard&) = delete;
};

bool validBitDepth(int32_t bits) {
    return bits == 0 || bits == 16 || bits == 24 || bits == 32;
}

bool validBoolInt(int32_t value) {
    return value == 0 || value == 1;
}

int checkChromePayload(
    const QuantapSourceToSinkSourceChrome& src,
    const QuantapSourceToSinkDSPChrome& dsp,
    const QuantapFilePlaybackStatus& file,
    int32_t isPlaying) {
    if (!validBoolInt(isPlaying)) {
        return 1;
    }
    if (!std::isfinite(src.rate) || !std::isfinite(src.lockedHz) || !std::isfinite(src.egressHz)) {
        return 2;
    }
    if (src.rate < 0.0 || src.lockedHz < 0.0 || src.egressHz < 0.0) {
        return 3;
    }
    if (!validBitDepth(src.bits) || !validBoolInt(src.playing) || src.multiplier < 0) {
        return 4;
    }
    if (!std::isfinite(dsp.tapRate) || !std::isfinite(dsp.pipeRate) ||
        !std::isfinite(dsp.inputSeconds) || !std::isfinite(dsp.inputCapSeconds)) {
        return 5;
    }
    if (dsp.tapRate < 0.0 || dsp.pipeRate < 0.0 || dsp.inputSeconds < 0.0 || dsp.inputCapSeconds < 0.0) {
        return 6;
    }
    if (!validBoolInt(file.active) || !validBoolInt(file.paused) || !validBoolInt(file.reachedEOF)) {
        return 7;
    }
    if (!std::isfinite(file.peakL) || !std::isfinite(file.peakR)) {
        return 8;
    }
    if (file.active != 0 && file.totalFrames > 0 && file.currentFrame > file.totalFrames) {
        return 9;
    }
    return 0;
}

QuantapSourceToSinkLiveRun defaultLiveRun() {
    QuantapSourceToSinkLiveRun live{};
    live.limitCeilingDb = -1.0;
    return live;
}

void setOutputModeHTTP(bool useHTTP) {
    if (useHTTP) {
        quantap_http_idle_rearm_note_output(quantapOutputModeRemoteRenderer, 0, 1);
    } else {
        quantap_http_idle_rearm_note_output(quantapOutputModeLocalDAC, 1, 0);
    }
}

void drainControlLoop(Slot* slot) {
    QUANTAP_NATIVE_EXPECT(runOnSlotControlLoop(slot, [] {}));
}

struct FadeRestoreGuard {
    int prevIn = 0;
    int prevOut = 0;
    FadeRestoreGuard() : prevIn(quantap_pcm_output_fade_in_ms_get()), prevOut(quantap_pcm_output_fade_out_ms_get()) {
        // Snap fades during fuzzing so 960 transitions do not sleep 12 ms per stop/seek.
        quantap_pcm_output_fade_in_ms_set(0);
        quantap_pcm_output_fade_out_ms_set(0);
    }
    ~FadeRestoreGuard() {
        quantap_pcm_output_fade_in_ms_set(prevIn);
        quantap_pcm_output_fade_out_ms_set(prevOut);
    }
};

struct FuzzModel {
    UpstreamSource source = UpstreamSource::kMusicTap;
    bool fileActive = false;
    bool filePaused = false;
    bool syntheticActive = false;
    bool useHTTP = true;
    bool asleep = false;
    int32_t dspOn = 0;
    int32_t multiplier = 1;
    int32_t endpointBits = 24;
    uint32_t compareToneGen = 0;
    bool abArmed = false;
};

void assertSnapshotInvariants(QuantapControl* control, Slot* slot, bool expectStopped, bool expectFileStopped) {
    QuantapSourceToSinkSourceChrome src{};
    QuantapSourceToSinkDSPChrome dsp{};
    QuantapFilePlaybackStatus file{};
    const int32_t playing = quantap_sourcesink_is_playing_for(control);
    const int32_t gotSrc = quantap_source_to_sink_copy_source_chrome(&src);
    const int32_t gotDSP = quantap_source_to_sink_copy_dsp_chrome(&dsp);
    (void)quantap_source_to_sink_file_status(&file);

    QUANTAP_NATIVE_EXPECT_EQ(gotSrc, 1);
    QUANTAP_NATIVE_EXPECT_EQ(gotDSP, 1);
    QUANTAP_NATIVE_EXPECT_EQ(checkChromePayload(src, dsp, file, playing), 0);

    if (expectFileStopped) {
        QUANTAP_NATIVE_EXPECT_EQ(file.active, 0);
    }
    if (expectStopped) {
        QUANTAP_NATIVE_EXPECT_EQ(file.active, 0);
        QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::copyPublishedState(slot).slotPlaying, 0);
        QUANTAP_NATIVE_EXPECT_EQ(playing, 0);
        QUANTAP_NATIVE_EXPECT_EQ(src.playing, 0);
    }
}

void runStageAction(SplitMix64& rng, FuzzModel& model) {
    static constexpr std::array<int, 4> kMultipliers = {1, 2, 4, 8};
    static constexpr std::array<int, 3> kBlockFrames = {256, 512, 1024};
    static constexpr std::array<double, 4> kCeilings = {-3.0, -1.0, -0.5, -0.1};
    static constexpr std::array<double, 4> kCompareIR = {1.0, 0.0, 0.0, 0.0};
    static constexpr std::array<double, 3> kRates = {44100.0, 48000.0, 96000.0};

    QuantapLivePipelineKernelSnap kernel{};
    kernel.multiplier = kMultipliers[rng.range(static_cast<uint32_t>(kMultipliers.size()))];
    kernel.blockFrames = kBlockFrames[rng.range(static_cast<uint32_t>(kBlockFrames.size()))];
    kernel.filterLength = rng.chance(1, 2) ? 127 : 255;

    QuantapSourceToSinkLiveRun live = defaultLiveRun();
    live.limitCeilingDb = kCeilings[rng.range(static_cast<uint32_t>(kCeilings.size()))];
    live.soloDelta = rng.chance(1, 3) ? 1 : 0;
    live.crossfeedCode = static_cast<int32_t>(rng.range(4));
    live.loudnessCode = static_cast<uint64_t>(rng.range(16));

    const bool armAB = rng.chance(1, 2);
    model.abArmed = armAB;
    if (armAB) {
        live.abOutput = rng.chance(1, 2) ? quantapDSPABOutputDual : quantapDSPABOutputHold;
        live.abKind = static_cast<int32_t>(1 + rng.range(3));
        live.abHoldArmed = live.abOutput == quantapDSPABOutputHold ? 1 : 0;
        live.compare = kernel;
        live.compare.filterLength = rng.chance(1, 2) ? 127 : 255;
        live.compareToneGen = ++model.compareToneGen;

        QuantapToneBlob blob{};
        blob.ir = kCompareIR.data();
        blob.nTaps = static_cast<int>(kCompareIR.size());
        blob.trimGain = 1.0;
        blob.bypass = 0;
        blob.kind = "fuzz";
        quantap_source_to_sink_stage_compare_tone(&blob, kRates[rng.range(static_cast<uint32_t>(kRates.size()))]);
    } else {
        live.abOutput = quantapDSPABOutputLiveFIR;
        live.abKind = quantapDSPABKindNone;
        live.abHoldArmed = 0;
        quantap_source_to_sink_stage_compare_tone(nullptr, 0.0);
    }

    quantap_source_to_sink_stage_dsp_kernel(rng.chance(4, 5) ? &kernel : nullptr, live);
    if (rng.chance(1, 2)) {
        quantap_source_to_sink_set_loudness(live.loudnessCode);
        quantap_source_to_sink_set_crossfeed(live.crossfeedCode);
        quantap_source_to_sink_set_limit_ceiling(live.limitCeilingDb);
    }
}

void runSeed(uint32_t seedIndex) {
    static constexpr std::array<const char*, 4> kPaths = {
        "fuzz_44k.qfuzzs2s",
        "fuzz_48k.qfuzzs2s",
        "fuzz_96k.qfuzzs2s",
        "fuzz_44k_failseek.qfuzzs2s",
    };
    static constexpr std::array<int32_t, 4> kMultipliers = {1, 2, 4, 8};
    static constexpr std::array<int32_t, 3> kBits = {16, 24, 32};
    static constexpr std::array<uint64_t, 4> kFrames = {0, 2048, 12000, 999999};
    static constexpr std::array<int32_t, 3> kSources = {
        quantapUpstreamSourceMusicTap,
        quantapUpstreamSourceFile,
        quantapUpstreamSourceSyntheticTest,
    };

    const uint64_t seed = 0x517cc1b727220a95ULL ^ (static_cast<uint64_t>(seedIndex + 1) * 0x9e3779b97f4a7c15ULL);
    SplitMix64 rng(seed);
    FuzzModel model{};

    quantap_source_to_sink_test_clear_slots();
    setOutputModeHTTP(model.useHTTP);

    QuantapControl* control = quantap_control_create(quantapControlModeThreaded, quantapControlClockSteady);
    QUANTAP_NATIVE_EXPECT(control != nullptr);
    Slot* slot = claim(control);
    QUANTAP_NATIVE_EXPECT(slot != nullptr);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::copyPublishedState(slot).slotPlaying, 0);
    QUANTAP_NATIVE_EXPECT_EQ(slot->power.asleep(), 0);
    QUANTAP_NATIVE_EXPECT_EQ(slot->power.stopped(), 0);
    QUANTAP_NATIVE_EXPECT(slot->hal.dspRun == nullptr);
    QUANTAP_NATIVE_EXPECT(slot->hal.deadline == nullptr);

    QuantapTapPath* tapPath = quantap_tap_path_create();
    QUANTAP_NATIVE_EXPECT(tapPath != nullptr);
    storeHALPointer(slot, &HAL::path, tapPath);

    std::vector<float> synthL(256, 0.1f);
    std::vector<float> synthR(256, -0.1f);

    std::atomic<bool> stopReader{false};
    std::atomic<bool> readerStarted{false};
    std::atomic<int> readerFailure{0};
    std::atomic<uint64_t> readerPolls{0};
    std::thread reader([&] {
        QuantapSourceToSinkSourceChrome src{};
        QuantapSourceToSinkDSPChrome dsp{};
        QuantapFilePlaybackStatus file{};
        readerStarted.store(true, std::memory_order_release);
        while (!stopReader.load(std::memory_order_acquire)) {
            const int32_t playing = quantap_sourcesink_is_playing_for(control);
            const int32_t gotSrc = quantap_source_to_sink_copy_source_chrome(&src);
            const int32_t gotDSP = quantap_source_to_sink_copy_dsp_chrome(&dsp);
            (void)quantap_source_to_sink_file_status(&file);
            if (gotSrc != 0 && gotDSP != 0) {
                const int err = checkChromePayload(src, dsp, file, playing);
                if (err != 0) {
                    int expected = 0;
                    readerFailure.compare_exchange_strong(expected, err, std::memory_order_release);
                    break;
                }
            }
            readerPolls.fetch_add(1, std::memory_order_relaxed);
            std::this_thread::yield();
        }
    });
    while (!readerStarted.load(std::memory_order_acquire)) {
        std::this_thread::yield();
    }

    for (uint32_t step = 0; step < kActionsPerSeed; ++step) {
        const uint32_t action = rng.range(100);
        bool expectStopped = false;
        bool expectFileStopped = false;

        if (action < 16) {
            const int32_t nextRaw = kSources[rng.range(static_cast<uint32_t>(kSources.size()))];
            quantap_source_to_sink_set_upstream_source(nextRaw);
            const auto nextSource = static_cast<UpstreamSource>(nextRaw);
            if (nextSource != UpstreamSource::kFile && model.source == UpstreamSource::kFile) {
                model.fileActive = false;
                model.filePaused = false;
                expectStopped = true;
                expectFileStopped = true;
            }
            if (nextSource != UpstreamSource::kSyntheticTest) {
                model.syntheticActive = false;
            }
            model.source = nextSource;
            QUANTAP_NATIVE_EXPECT_EQ(quantap_source_to_sink_upstream_source(), nextRaw);
        } else if (action < 36) {
            model.useHTTP = rng.chance(1, 2);
            setOutputModeHTTP(model.useHTTP);
            model.endpointBits = kBits[rng.range(static_cast<uint32_t>(kBits.size()))];
            model.dspOn = rng.chance(1, 2) ? 1 : 0;
            model.multiplier = kMultipliers[rng.range(static_cast<uint32_t>(kMultipliers.size()))];
            const char* path = kPaths[rng.range(static_cast<uint32_t>(kPaths.size()))];
            const uint64_t startFrame = kFrames[rng.range(static_cast<uint32_t>(kFrames.size()))];
            const int32_t startPaused = rng.chance(1, 3) ? 1 : 0;
            const uint32_t outDev = model.useHTTP ? 0u : kOut;
            model.syntheticActive = false;
            model.asleep = false;
            const int32_t started = quantap_source_to_sink_file_start(
                control, path, nullptr, outDev, model.endpointBits, model.dspOn, model.multiplier, startFrame, startPaused, 0, 0, 0, 0);
            model.source = UpstreamSource::kFile;
            if (started != 0) {
                model.fileActive = true;
                model.filePaused = startPaused != 0;
            } else {
                model.fileActive = false;
                model.filePaused = false;
                expectStopped = true;
                expectFileStopped = true;
            }
        } else if (action < 46) {
            const bool pause = rng.chance(1, 2);
            quantap_source_to_sink_file_set_paused(pause ? 1 : 0);
            if (model.fileActive) {
                model.filePaused = pause;
            }
        } else if (action < 56) {
            const uint64_t frame = kFrames[rng.range(static_cast<uint32_t>(kFrames.size()))];
            (void)quantap_source_to_sink_file_seek(frame);
        } else if (action < 70) {
            model.useHTTP = rng.chance(1, 2);
            setOutputModeHTTP(model.useHTTP);
            model.endpointBits = kBits[rng.range(static_cast<uint32_t>(kBits.size()))];
            model.dspOn = rng.chance(1, 2) ? 1 : 0;
            model.multiplier = kMultipliers[rng.range(static_cast<uint32_t>(kMultipliers.size()))];
            const uint32_t outDev = model.useHTTP ? 0u : kOut;
            const int32_t ok = quantap_source_to_sink_file_reconfigure(
                outDev, model.endpointBits, model.dspOn, model.multiplier, 0);
            if (ok == 0) {
                model.fileActive = false;
                expectFileStopped = true;
            }
        } else if (action < 80) {
            quantap_source_to_sink_file_stop();
            model.fileActive = false;
            model.filePaused = false;
            expectStopped = true;
            expectFileStopped = true;
        } else if (action < 88) {
            const bool goSleep = !model.asleep || rng.chance(1, 2);
            quantap_sourcesink_note_system_power(goSleep ? 1 : 0);
            drainControlLoop(slot);
            model.asleep = goSleep;
            if (model.source == UpstreamSource::kFile && goSleep) {
                model.fileActive = false;
                model.filePaused = false;
                expectStopped = true;
                expectFileStopped = true;
            }
        } else if (action < 95) {
            runStageAction(rng, model);
        } else if (action < 98) {
            if (!model.syntheticActive) {
                const int32_t began = quantap_source_to_sink_begin_synthetic_tap(
                    synthL.data(), synthR.data(), static_cast<int32_t>(synthL.size()), 48000.0);
                if (began != 0) {
                    model.syntheticActive = true;
                    model.source = UpstreamSource::kSyntheticTest;
                    model.fileActive = false;
                    expectFileStopped = true;
                }
            } else {
                quantap_source_to_sink_end_synthetic_tap();
                model.syntheticActive = false;
            }
        } else {
            float tl = 0.0f;
            float tr = 0.0f;
            float dl = 0.0f;
            float dr = 0.0f;
            int32_t dspFlag = 0;
            (void)quantap_source_to_sink_take_vu_peaks(&tl, &tr, &dl, &dr, &dspFlag);
            QuantapSourceToSinkDACChrome dac{};
            (void)quantap_source_to_sink_copy_dac_chrome(&dac);
            QUANTAP_NATIVE_EXPECT(std::isfinite(dac.physicalHz) && std::isfinite(dac.clientHz));
            QUANTAP_NATIVE_EXPECT(std::isfinite(tl) && std::isfinite(tr) && std::isfinite(dl) && std::isfinite(dr));
        }

        if (quantap_source_to_sink_upstream_source() != quantapUpstreamSourceFile) {
            expectFileStopped = true;
        }
        assertSnapshotInvariants(control, slot, expectStopped, expectFileStopped);
    }

    stopReader.store(true, std::memory_order_release);
    reader.join();
    QUANTAP_NATIVE_EXPECT_EQ(readerFailure.load(std::memory_order_acquire), 0);
    QUANTAP_NATIVE_EXPECT(readerPolls.load(std::memory_order_relaxed) > 0u);

    quantap_source_to_sink_end_synthetic_tap();
    quantap_source_to_sink_file_stop();
    if (model.asleep) {
        quantap_sourcesink_note_system_power(0);
    }
    quantap_source_to_sink_set_upstream_source(quantapUpstreamSourceMusicTap);
    drainControlLoop(slot);
    assertSnapshotInvariants(control, slot, true, true);

    QUANTAP_NATIVE_EXPECT(runOnSlotControlLoop(slot, [slot] { halRelease(slot); }));
    QuantapTapPath* ownedPath = takeHALPointer(slot, &HAL::path);
    if (ownedPath != nullptr) {
        quantap_tap_path_release(ownedPath);
    }
    QUANTAP_NATIVE_EXPECT(slot->hal.dspRun == nullptr);
    QUANTAP_NATIVE_EXPECT(slot->hal.deadline == nullptr);
    QUANTAP_NATIVE_EXPECT(slot->hal.egressRing == nullptr);
    QUANTAP_NATIVE_EXPECT(slot->hal.ingressRing == nullptr);

    unbindSlot(control);
    quantap_control_destroy(control);
    quantap_source_to_sink_test_clear_slots();
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(SourceToSinkTransitionFuzzTests) {
    FuzzBackendGuard backendGuard;
    enableHarness();
    FadeRestoreGuard fadeGuard;

    for (uint32_t seedIndex = 0; seedIndex < kSeedCount; ++seedIndex) {
        runSeed(seedIndex);
    }

    quantap_source_to_sink_stage_compare_tone(nullptr, 0.0);
    quantap_source_to_sink_stage_dsp_kernel(nullptr, defaultLiveRun());
    quantap::sourcesink::resetPreClaimDSPStaging();
    quantap_http_idle_rearm_reset_facts();
    quantap_source_to_sink_test_clear_slots();
    disableHarness();
}
