#include "AudioDecoder.hpp"
#include "FilePlaybackFeeder.hpp"
#include "LockFreePCMRingBuffer.hpp"
#include "NativeTestAssert.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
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
using quantap::file::FileFeederStatus;
using quantap::file::FileFeederTarget;
using quantap::file::FilePlaybackFeeder;

class DrainTestDecoder final : public AudioDecoder {
  public:
    explicit DrainTestDecoder(uint64_t totalFrames) {
        mInfo.sampleRate = 48000;
        mInfo.bitsPerSample = 24;
        mInfo.channels = 2;
        mInfo.totalFrames = totalFrames;
        std::strncpy(mInfo.codec, "DRN", sizeof(mInfo.codec) - 1);
    }

    const AudioFileInfo& info() const override { return mInfo; }
    const AudioFileMetadata& metadata() const override { return mMeta; }

    uint64_t readFramesS32(int32_t* outInterleaved, uint64_t frames) override {
        if (mFrame >= mInfo.totalFrames) {
            return 0;
        }
        const uint64_t toRead = std::min(mInfo.totalFrames - mFrame, frames);
        std::memset(outInterleaved, 0, static_cast<size_t>(toRead) * 2u * sizeof(int32_t));
        mFrame += toRead;
        return toRead;
    }

    bool seekToFrame(uint64_t frame) override {
        if (frame > mInfo.totalFrames) {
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
};

bool supportsDrainExt(const char* ext) {
    return ext != nullptr && std::strcmp(ext, "qpcm_drain") == 0;
}

std::unique_ptr<AudioDecoder> openDrainPath(const char*, bool, bool) {
    return std::make_unique<DrainTestDecoder>(1024);
}

void ensureDrainBackendRegistered() {
    static bool registered = false;
    if (!registered) {
        registered = true;
        AudioDecoderBackend backend{};
        backend.name = "drain-test";
        backend.supportsExtension = supportsDrainExt;
        backend.open = openDrainPath;
        AudioDecoderRegistry::registerBackend(backend);
    }
}

QUANTAP_NATIVE_TEST_VOID(testFilePlaybackFeederDSPOnEOFDrainCompletesWithoutStall) {
    ensureDrainBackendRegistered();

    constexpr size_t kLeadFrames = 512;
    constexpr int32_t kBlockFrames = 512;
    constexpr size_t kBlockBytes = static_cast<size_t>(kBlockFrames) * 8u;
    constexpr size_t kMinConsumeBytes = (kLeadFrames + static_cast<size_t>(kBlockFrames)) * 8u;

    LockFreePCMRingBuffer ingress(65536);
    LockFreePCMRingBuffer egress(65536);

    FileFeederTarget target{};
    target.ingressRing = &ingress;
    target.egressRing = &egress;
    target.outBytesPerSample = 4;
    target.dspMultiplier = 1;
    target.dspBlockFrames = kBlockFrames;
    target.dspLeadFrames = kLeadFrames;
    target.egressBytesPerFrame = 8;
    target.egressCeilingBytes = 65536;
    target.waitForDrainBeforeEOF = true;

    FilePlaybackFeeder feeder;
    QUANTAP_NATIVE_EXPECT_EQ(feeder.start("track.qpcm_drain", nullptr, target, nullptr), true);

    std::atomic<size_t> totalIngressReadBytes{0};
    std::vector<uint8_t> discard(kBlockBytes);
    const auto start = std::chrono::steady_clock::now();
    bool reachedEOF = false;
    while (std::chrono::steady_clock::now() - start < std::chrono::milliseconds(1500)) {
        // Mirror DSPRun's hold: consume only when a full block exists above dspLeadFrames.
        while (ingress.availableBytes() >= kMinConsumeBytes) {
            totalIngressReadBytes.fetch_add(ingress.read(discard.data(), kBlockBytes), std::memory_order_relaxed);
        }
        FileFeederStatus st{};
        feeder.copyStatus(&st);
        if (st.reachedEOF) {
            reachedEOF = true;
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    const auto elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                               std::chrono::steady_clock::now() - start)
                               .count();
    feeder.stop();

    QUANTAP_NATIVE_EXPECT_EQ(reachedEOF, true);
    QUANTAP_NATIVE_EXPECT(elapsedMs < 500);
    QUANTAP_NATIVE_EXPECT(ingress.availableBytes() < kMinConsumeBytes);
    // Track is 1024 frames (8192 bytes); draining must push tail zeros past that boundary.
    QUANTAP_NATIVE_EXPECT(totalIngressReadBytes.load(std::memory_order_relaxed) + ingress.availableBytes() > 1024u * 8u);
}

QUANTAP_NATIVE_TEST_VOID(testDynamicDSPDrainTimeoutMathAndClamping) {
    QUANTAP_NATIVE_EXPECT_EQ(
        FilePlaybackFeeder::computeDSPDrainTimeoutMs(1024, 0, 0, 8, 1, 48000),
        2500);
    QUANTAP_NATIVE_EXPECT_EQ(
        FilePlaybackFeeder::computeDSPDrainTimeoutMs(240000, 0, 0, 8, 1, 48000),
        6000);
    QUANTAP_NATIVE_EXPECT_EQ(
        FilePlaybackFeeder::computeDSPDrainTimeoutMs(48000, 48000 * 8, 96000 * 8, 8, 2, 48000),
        4000);
    QUANTAP_NATIVE_EXPECT_EQ(
        FilePlaybackFeeder::computeDSPDrainTimeoutMs(1000000, 0, 0, 8, 1, 44100),
        10000);
}

QUANTAP_NATIVE_TEST_VOID(testFilePlaybackFeederPauseResumeMidDSPTailDrain) {
    ensureDrainBackendRegistered();

    constexpr size_t kLeadFrames = 512;
    constexpr int32_t kBlockFrames = 512;
    constexpr size_t kBlockBytes = static_cast<size_t>(kBlockFrames) * 8u;
    constexpr size_t kMinConsumeBytes = (kLeadFrames + static_cast<size_t>(kBlockFrames)) * 8u;

    LockFreePCMRingBuffer ingress(65536);
    LockFreePCMRingBuffer egress(65536);

    FileFeederTarget target{};
    target.ingressRing = &ingress;
    target.egressRing = &egress;
    target.outBytesPerSample = 4;
    target.dspMultiplier = 1;
    target.dspBlockFrames = kBlockFrames;
    target.dspLeadFrames = kLeadFrames;
    target.egressBytesPerFrame = 8;
    target.egressCeilingBytes = 65536;
    target.waitForDrainBeforeEOF = true;

    FilePlaybackFeeder feeder;
    QUANTAP_NATIVE_EXPECT_EQ(feeder.start("track.qpcm_drain", nullptr, target, nullptr), true);

    const auto waitStart = std::chrono::steady_clock::now();
    while (ingress.availableBytes() < kMinConsumeBytes &&
           std::chrono::steady_clock::now() - waitStart < std::chrono::milliseconds(500)) {
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    feeder.setPaused(true);
    std::this_thread::sleep_for(std::chrono::milliseconds(30));

    FileFeederStatus pausedStatus{};
    feeder.copyStatus(&pausedStatus);
    QUANTAP_NATIVE_EXPECT_EQ(pausedStatus.reachedEOF, false);

    feeder.setPaused(false);
    std::atomic<size_t> totalIngressReadBytes{0};
    std::vector<uint8_t> discard(kBlockBytes);
    const auto resumeStart = std::chrono::steady_clock::now();
    bool reachedEOF = false;
    while (std::chrono::steady_clock::now() - resumeStart < std::chrono::milliseconds(1500)) {
        while (ingress.availableBytes() >= kMinConsumeBytes) {
            totalIngressReadBytes.fetch_add(ingress.read(discard.data(), kBlockBytes), std::memory_order_relaxed);
        }
        FileFeederStatus st{};
        feeder.copyStatus(&st);
        if (st.reachedEOF) {
            reachedEOF = true;
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    feeder.stop();

    QUANTAP_NATIVE_EXPECT_EQ(reachedEOF, true);
    QUANTAP_NATIVE_EXPECT(ingress.availableBytes() < kMinConsumeBytes);
    QUANTAP_NATIVE_EXPECT(totalIngressReadBytes.load(std::memory_order_relaxed) + ingress.availableBytes() > 1024u * 8u);
}

class FormatRateDecoder final : public AudioDecoder {
  public:
    FormatRateDecoder(uint32_t sampleRate, uint64_t totalFrames) {
        mInfo.sampleRate = sampleRate;
        mInfo.bitsPerSample = 24;
        mInfo.channels = 2;
        mInfo.totalFrames = totalFrames;
        std::strncpy(mInfo.codec, "FMT", sizeof(mInfo.codec) - 1);
    }

    const AudioFileInfo& info() const override { return mInfo; }
    const AudioFileMetadata& metadata() const override { return mMeta; }

    uint64_t readFramesS32(int32_t* outInterleaved, uint64_t frames) override {
        if (mFrame >= mInfo.totalFrames) {
            return 0;
        }
        const uint64_t toRead = std::min(mInfo.totalFrames - mFrame, frames);
        std::memset(outInterleaved, 0, static_cast<size_t>(toRead) * 2u * sizeof(int32_t));
        mFrame += toRead;
        return toRead;
    }

    bool seekToFrame(uint64_t frame) override {
        if (frame > mInfo.totalFrames) return false;
        mFrame = frame;
        return true;
    }

    uint64_t currentFrame() const override { return mFrame; }

  private:
    AudioFileInfo mInfo{};
    AudioFileMetadata mMeta{};
    uint64_t mFrame = 0;
};

struct ReconfigureRaceGate {
    std::mutex mu;
    std::condition_variable cv;
    bool arm = false;
    bool entered = false;
    bool release = false;
};

ReconfigureRaceGate gRaceGate;

class RaceTestDecoder final : public AudioDecoder {
  public:
    RaceTestDecoder(uint64_t totalFrames, bool pauseAfterEOF)
        : mPauseAfterEOF(pauseAfterEOF) {
        mInfo.sampleRate = 48000;
        mInfo.bitsPerSample = 24;
        mInfo.channels = 2;
        mInfo.totalFrames = totalFrames;
        std::strncpy(mInfo.codec, "RCE", sizeof(mInfo.codec) - 1);
    }

    const AudioFileInfo& info() const override { return mInfo; }
    const AudioFileMetadata& metadata() const override { return mMeta; }

    uint64_t readFramesS32(int32_t* outInterleaved, uint64_t frames) override {
        if (mFrame >= mInfo.totalFrames) {
            return 0;
        }
        const uint64_t toRead = std::min(mInfo.totalFrames - mFrame, frames);
        std::memset(outInterleaved, 0, static_cast<size_t>(toRead) * 2u * sizeof(int32_t));
        mFrame += toRead;
        if (mPauseAfterEOF && mFrame >= mInfo.totalFrames) {
            std::unique_lock<std::mutex> lock(gRaceGate.mu);
            if (gRaceGate.arm) {
                gRaceGate.entered = true;
                gRaceGate.cv.notify_all();
                gRaceGate.cv.wait(lock, [] { return gRaceGate.release; });
            }
        }
        return toRead;
    }

    bool seekToFrame(uint64_t frame) override {
        if (frame > mInfo.totalFrames) return false;
        mFrame = frame;
        return true;
    }

    uint64_t currentFrame() const override { return mFrame; }

  private:
    AudioFileInfo mInfo{};
    AudioFileMetadata mMeta{};
    uint64_t mFrame = 0;
    bool mPauseAfterEOF = false;
};

void ensureExtraBackendsRegistered() {
    static bool registered = false;
    if (registered) return;
    registered = true;

    AudioDecoderBackend fmtBackend{};
    fmtBackend.name = "drain-fmt-test";
    fmtBackend.supportsExtension = [](const char* ext) {
        return ext != nullptr && (std::strcmp(ext, "qpcm_fmt44") == 0 || std::strcmp(ext, "qpcm_fmt96") == 0);
    };
    fmtBackend.open = [](const char* path, bool, bool) -> std::unique_ptr<AudioDecoder> {
        const uint32_t rate = (path != nullptr && std::strstr(path, "96") != nullptr) ? 96000u : 44100u;
        return std::make_unique<FormatRateDecoder>(rate, 1024u);
    };
    AudioDecoderRegistry::registerBackend(fmtBackend);

    AudioDecoderBackend raceBackend{};
    raceBackend.name = "drain-race-test";
    raceBackend.supportsExtension = [](const char* ext) {
        return ext != nullptr && (std::strcmp(ext, "qpcm_race_a") == 0 || std::strcmp(ext, "qpcm_race_b") == 0);
    };
    raceBackend.open = [](const char* path, bool, bool) -> std::unique_ptr<AudioDecoder> {
        if (path != nullptr && std::strstr(path, "race_b") != nullptr) {
            return std::make_unique<RaceTestDecoder>(256u, false);
        }
        return std::make_unique<RaceTestDecoder>(1024u, true);
    };
    AudioDecoderRegistry::registerBackend(raceBackend);
}

QUANTAP_NATIVE_TEST_VOID(testDSPFormatSwitchDrainPushesTailBeforePending) {
    ensureExtraBackendsRegistered();

    constexpr size_t kLeadFrames = 512;
    constexpr int32_t kBlockFrames = 512;
    constexpr size_t kBlockBytes = static_cast<size_t>(kBlockFrames) * 8u;
    constexpr size_t kMinConsumeBytes = (kLeadFrames + static_cast<size_t>(kBlockFrames)) * 8u;

    LockFreePCMRingBuffer ingress(65536);
    LockFreePCMRingBuffer egress(65536);

    FileFeederTarget target{};
    target.ingressRing = &ingress;
    target.egressRing = &egress;
    target.outBytesPerSample = 4;
    target.dspMultiplier = 1;
    target.dspBlockFrames = kBlockFrames;
    target.dspLeadFrames = kLeadFrames;
    target.egressBytesPerFrame = 8;
    target.egressCeilingBytes = 65536;
    target.waitForDrainBeforeEOF = true;

    FilePlaybackFeeder feeder;
    QUANTAP_NATIVE_EXPECT(feeder.start("a.qpcm_fmt44", "b.qpcm_fmt96", target, nullptr));

    size_t consumedBytes = 0;
    std::vector<uint8_t> discard(kBlockBytes);
    bool pending = false;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(1500);
    while (std::chrono::steady_clock::now() < deadline) {
        while (ingress.availableBytes() >= kMinConsumeBytes) {
            consumedBytes += ingress.read(discard.data(), kBlockBytes);
        }
        FileFeederStatus st{};
        feeder.copyStatus(&st);
        if (st.formatSwitchPending) {
            pending = true;
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    feeder.stop();

    QUANTAP_NATIVE_EXPECT(pending);
    QUANTAP_NATIVE_EXPECT(ingress.availableBytes() < kMinConsumeBytes);
    QUANTAP_NATIVE_EXPECT(consumedBytes + ingress.availableBytes() > 1024u * 8u);
}

QUANTAP_NATIVE_TEST_VOID(testReconfigureRacingGaplessTransitionPublishesTrackBAndResetsFrame) {
    ensureExtraBackendsRegistered();
    {
        std::lock_guard<std::mutex> lock(gRaceGate.mu);
        gRaceGate.arm = true;
        gRaceGate.entered = false;
        gRaceGate.release = false;
    }

    LockFreePCMRingBuffer egressA(65536);
    LockFreePCMRingBuffer egressB(65536);
    FileFeederTarget targetA{};
    targetA.egressRing = &egressA;
    targetA.outBytesPerSample = 4;
    FileFeederTarget targetB{};
    targetB.egressRing = &egressB;
    targetB.outBytesPerSample = 4;

    FilePlaybackFeeder feeder;
    QUANTAP_NATIVE_EXPECT(feeder.start("a.qpcm_race_a", "b.qpcm_race_b", targetA, nullptr));

    {
        std::unique_lock<std::mutex> lock(gRaceGate.mu);
        const bool ok = gRaceGate.cv.wait_for(lock, std::chrono::milliseconds(1000), [] {
            return gRaceGate.entered;
        });
        QUANTAP_NATIVE_EXPECT(ok);
    }

    std::atomic<bool> reconfigDone{false};
    std::atomic<bool> reconfigOk{false};
    std::thread reconfigThread([&] {
        reconfigOk.store(
            feeder.reconfigure(
                [&](const AudioFileInfo&, FileFeederTarget* out) {
                    *out = targetB;
                    return true;
                },
                false),
            std::memory_order_release);
        reconfigDone.store(true, std::memory_order_release);
    });

    std::this_thread::sleep_for(std::chrono::milliseconds(15));
    {
        std::lock_guard<std::mutex> lock(gRaceGate.mu);
        gRaceGate.arm = false;
        gRaceGate.release = true;
    }
    gRaceGate.cv.notify_all();
    reconfigThread.join();

    QUANTAP_NATIVE_EXPECT(reconfigDone.load(std::memory_order_acquire));
    QUANTAP_NATIVE_EXPECT(reconfigOk.load(std::memory_order_acquire));

    FileFeederStatus st{};
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(1000);
    while (std::chrono::steady_clock::now() < deadline) {
        feeder.copyStatus(&st);
        if (st.transitionGen >= 1u && st.totalFrames == 256u) {
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    feeder.stop();

    QUANTAP_NATIVE_EXPECT_EQ(st.transitionGen, 1u);
    QUANTAP_NATIVE_EXPECT_EQ(st.totalFrames, 256u);
    QUANTAP_NATIVE_EXPECT_EQ(st.currentFrame, 0u);
}

class EventCallbackDecoder final : public AudioDecoder {
  public:
    EventCallbackDecoder(uint32_t sampleRate, uint64_t totalFrames) {
        mInfo.sampleRate = sampleRate;
        mInfo.bitsPerSample = 24;
        mInfo.channels = 2;
        mInfo.totalFrames = totalFrames;
        std::strncpy(mInfo.codec, "EVT", sizeof(mInfo.codec) - 1);
    }

    const AudioFileInfo& info() const override { return mInfo; }
    const AudioFileMetadata& metadata() const override { return mMeta; }
    uint64_t currentFrame() const override { return mPos; }

    uint64_t readFramesS32(int32_t* outInterleaved, uint64_t frames) override {
        if (mPos >= mInfo.totalFrames) return 0;
        const uint64_t take = std::min(frames, mInfo.totalFrames - mPos);
        std::memset(outInterleaved, 0, static_cast<size_t>(take * 2) * sizeof(int32_t));
        mPos += take;
        return take;
    }

    bool seekToFrame(uint64_t frame) override {
        mPos = std::min(frame, mInfo.totalFrames);
        return true;
    }

  private:
    AudioFileInfo mInfo{};
    AudioFileMetadata mMeta{};
    uint64_t mPos = 0;
};

bool supportsEventExt(const char* ext) {
    return ext != nullptr && std::strcmp(ext, "qpcm_evt") == 0;
}

std::unique_ptr<AudioDecoder> openEventPath(const char* path, bool, bool) {
    const uint32_t rate = (path != nullptr && std::strstr(path, "96k") != nullptr) ? 96000u : 48000u;
    return std::make_unique<EventCallbackDecoder>(rate, 256u);
}

void ensureEventBackendRegistered() {
    static bool registered = false;
    if (!registered) {
        registered = true;
        AudioDecoderBackend backend{};
        backend.name = "event-callback-test";
        backend.supportsExtension = supportsEventExt;
        backend.open = openEventPath;
        AudioDecoderRegistry::registerBackend(backend);
    }
}

QUANTAP_NATIVE_TEST_VOID(testFilePlaybackFeederFiresImmediateTransitionFormatSwitchAndEOFCallbacks) {
    ensureEventBackendRegistered();

    // 1. Same-rate gapless transition fires onGaplessTransition immediately, then onReachedEOF at end.
    {
        LockFreePCMRingBuffer egress(65536);
        std::atomic<int> gaplessCount{0};
        std::atomic<int> formatSwitchCount{0};
        std::atomic<int> eofCount{0};

        FileFeederTarget target{};
        target.egressRing = &egress;
        target.outBytesPerSample = 4;
        target.waitForDrainBeforeEOF = false;
        target.onGaplessTransition = [&] { gaplessCount.fetch_add(1, std::memory_order_release); };
        target.onFormatSwitchPending = [&] { formatSwitchCount.fetch_add(1, std::memory_order_release); };
        target.onReachedEOF = [&] { eofCount.fetch_add(1, std::memory_order_release); };

        FilePlaybackFeeder feeder;
        QUANTAP_NATIVE_EXPECT_EQ(feeder.start("a_48k.qpcm_evt", "b_48k.qpcm_evt", target, nullptr), true);
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(1000);
        while (std::chrono::steady_clock::now() < deadline && eofCount.load(std::memory_order_acquire) == 0) {
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        feeder.stop();
        QUANTAP_NATIVE_EXPECT_EQ(gaplessCount.load(std::memory_order_acquire), 1);
        QUANTAP_NATIVE_EXPECT_EQ(formatSwitchCount.load(std::memory_order_acquire), 0);
        QUANTAP_NATIVE_EXPECT_EQ(eofCount.load(std::memory_order_acquire), 1);
    }

    // 2. Rate-changing boundary fires onFormatSwitchPending immediately without polling, both with and without drain.
    for (bool waitDrain : {false, true}) {
        LockFreePCMRingBuffer egress(65536);
        std::atomic<int> gaplessCount{0};
        std::atomic<int> formatSwitchCount{0};
        std::atomic<int> eofCount{0};

        FileFeederTarget target{};
        target.egressRing = &egress;
        target.outBytesPerSample = 4;
        target.waitForDrainBeforeEOF = waitDrain;
        target.onGaplessTransition = [&] { gaplessCount.fetch_add(1, std::memory_order_release); };
        target.onFormatSwitchPending = [&] { formatSwitchCount.fetch_add(1, std::memory_order_release); };
        target.onReachedEOF = [&] { eofCount.fetch_add(1, std::memory_order_release); };

        FilePlaybackFeeder feeder;
        QUANTAP_NATIVE_EXPECT_EQ(feeder.start("a_48k.qpcm_evt", "b_96k.qpcm_evt", target, nullptr), true);
        std::vector<uint8_t> sink(4096);
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(1000);
        while (std::chrono::steady_clock::now() < deadline && formatSwitchCount.load(std::memory_order_acquire) == 0) {
            if (waitDrain) {
                (void)egress.read(sink.data(), sink.size());
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        FileFeederStatus st{};
        feeder.copyStatus(&st);
        feeder.stop();
        QUANTAP_NATIVE_EXPECT_EQ(gaplessCount.load(std::memory_order_acquire), 0);
        QUANTAP_NATIVE_EXPECT_EQ(formatSwitchCount.load(std::memory_order_acquire), 1);
        QUANTAP_NATIVE_EXPECT_EQ(st.formatSwitchPending, true);
        QUANTAP_NATIVE_EXPECT_EQ(eofCount.load(std::memory_order_acquire), 0);
    }
}

} // namespace
