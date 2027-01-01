#pragma once

#include "GaplessFileStream.hpp"
#include "RTHandoff.hpp"

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <mutex>
#include <thread>
#include <type_traits>

namespace quantap::file {

struct FileFeederTarget {
    /// Non-null when DSP is enabled: receives interleaved left-justified int32 stereo (8 B/frame).
    void* ingressRing = nullptr;
    /// Non-null when DSP is bypassed (or as DSP egress reference): receives packed LE PCM.
    void* egressRing = nullptr;
    /// Optional downstream pacing ring when local DAC is inactive (e.g. packRing).
    void* pacingRing = nullptr;
    /// Optional secondary downstream pacing ring (e.g. httpRing paired with packRing).
    void* secondaryPacingRing = nullptr;
    /// When true (local DAC off), egressRing writes use writeDropOldest so undrained egressRing never stalls.
    bool egressDropOldest = false;
    /// When true, flush DSP tail and wait for downstream rings to drain before signaling EOF or format-switch.
    bool waitForDrainBeforeEOF = false;
    /// 2, 3, or 4 bytes per sample when writing directly to egressRing.
    int32_t outBytesPerSample = 4;
    /// Policy-derived minimum ring target (frames) to satisfy preroll for every format.
    size_t minTargetFrames = 0;
    /// DSP pacing parameters (used when ingressRing != nullptr) so file decoding never overflows egressCeiling.
    int32_t dspMultiplier = 1;
    int32_t dspBlockFrames = 512;
    size_t dspLeadFrames = 0;
    /// Optional DSP filter latency (source frames) subtracted from reported played position.
    size_t dspLatencyFrames = 0;
    int32_t egressBytesPerFrame = 8;
    size_t egressCeilingBytes = 0;
    /// Optional callback invoked after writing to ingressRing.
    std::function<void(void* ingressRing)> onIngressWrite;
    /// Optional callback invoked after writing to egressRing.
    std::function<void(void* egressRing, const void* data, int length, int bpf, int ceiling)> onEgressWrite;
    /// Optional callback invoked on the feeder thread before writing a chunk that crosses a gapless boundary into ingressRing.
    std::function<void(uint64_t ingressBoundaryByte)> onGaplessIngressBoundary;
    /// Optional callbacks invoked on track-boundary state transitions (off-RT feeder thread).
    std::function<void()> onGaplessTransition;
    std::function<void()> onFormatSwitchPending;
    std::function<void()> onReachedEOF;
};

struct FileFeederStart {
    uint64_t frame = 0;
    bool paused = false;
};

struct FileFeederStatus {
    bool active = false;
    bool paused = false;
    bool formatSwitchPending = false;
    bool reachedEOF = false;
    uint32_t sampleRate = 0;
    uint16_t bitsPerSample = 0;
    uint16_t channels = 0;
    uint64_t currentFrame = 0;
    uint64_t totalFrames = 0;
    uint64_t transitionGen = 0;
    float peakL = 0.0f;
    float peakR = 0.0f;
    bool isDoP = false;
};

struct FileFeederSnapshot {
    uint32_t sampleRate = 0;
    uint16_t bitsPerSample = 0;
    uint16_t channels = 0;
    uint64_t currentFrame = 0;
    uint64_t totalFrames = 0;
    uint64_t transitionGen = 0;
    bool isDoP = false;
};
static_assert(std::is_trivially_copyable<FileFeederSnapshot>::value, "FileFeederSnapshot must be POD");

/// Non-RT producer thread that decodes from a GaplessFileStream into either
/// DSP ingress (int32 stereo) or direct egress (packed 16/24/32-bit LE stereo).
class FilePlaybackFeeder {
  public:
    FilePlaybackFeeder() = default;
    ~FilePlaybackFeeder();

    FilePlaybackFeeder(const FilePlaybackFeeder&) = delete;
    FilePlaybackFeeder& operator=(const FilePlaybackFeeder&) = delete;

    bool start(const char* path, const char* nextPath, const FileFeederTarget& target, AudioFileInfo* openedInfoOut = nullptr, FileFeederStart startPos = {}, bool dopEnabled = false, bool nextDopEnabled = false);
    /// Single-open variant: opens `path` once, invokes `onConfigure` with the decoded info to build `target`, then starts streaming.
    bool startWithConfigure(
        const char* path,
        const char* nextPath,
        const std::function<bool(const AudioFileInfo&, FileFeederTarget*)>& onConfigure,
        AudioFileInfo* openedInfoOut = nullptr,
        FileFeederStart startPos = {},
        bool dopEnabled = false,
        bool nextDopEnabled = false);
    void stop();
    bool setNext(const char* path);
    bool setNext(const char* path, bool dopEnabled);
    void clearNext();
    void setPaused(bool paused);
    bool seek(uint64_t frame, const std::function<void()>& onFlush);
    bool reconfigure(const std::function<bool(const AudioFileInfo&, FileFeederTarget*)>& onReconfigure, bool dopEnabled = false);
    bool advanceAfterFormatSwitch(const std::function<bool(const AudioFileInfo&, FileFeederTarget*)>& onRetarget, bool dopEnabled = false);
    void copyStatus(FileFeederStatus* out) const;
    bool isActive() const { return mActive.load(std::memory_order_acquire); }
    bool takePeaks(float* peakL, float* peakR);

    /// Packs left-justified int32 stereo into 2-, 3-, or 4-byte LE stereo PCM.
    static void packStereoS32ToLE(
        const int32_t* interleavedStereo,
        uint64_t frames,
        int32_t outBytesPerSample,
        uint8_t* outBytes);

    static int64_t computeDSPDrainTimeoutMs(
        size_t dspTailFrames,
        size_t ingressBytes,
        size_t downstreamBytes,
        int32_t egressBpf,
        int32_t multiplier,
        uint32_t sampleRate);

  private:
    void runLoop();
    void writeSnapshot(const AudioFileInfo* info, uint64_t currentFrame, bool bumpTransitionGen);
    uint64_t computePlayedFrame(uint64_t decodedFrame, const FileFeederTarget& target, bool useIngress, int32_t outBpf) const;
    void updatePlayedFrame(uint64_t decodedFrame, const FileFeederTarget& target, bool useIngress, int32_t outBpf);
    void waitForWake(int ms);
    void waitForWriteSpaceOrUnpause(int ms);

    class LoopQuiesce {
      public:
        explicit LoopQuiesce(FilePlaybackFeeder& feeder);
        ~LoopQuiesce();
        LoopQuiesce(const LoopQuiesce&) = delete;
        LoopQuiesce& operator=(const LoopQuiesce&) = delete;

      private:
        FilePlaybackFeeder& mFeeder;
        std::unique_lock<std::mutex> mOpLock;
        bool mHeld = false;
    };

    mutable std::mutex mStreamMu;
    std::mutex mQuiesceOpMu;
    std::mutex mWakeMu;
    std::condition_variable mWakeCv;
    std::mutex mQuiesceMu;
    std::condition_variable mQuiesceCv;
    GaplessFileStream mStream;
    FileFeederTarget mTarget{};
    std::thread mThread;

    std::atomic<uint64_t> mGeneration{0};
    std::atomic<bool> mStopRequested{false};
    std::atomic<bool> mReconfiguring{false};
    bool mLoopQuiesced = false;
    std::atomic<bool> mActive{false};
    std::atomic<bool> mPaused{false};
    std::atomic<bool> mFormatSwitchPending{false};
    std::atomic<bool> mReachedEOF{false};
    /// Single writer at a time (runLoop when unquiesced, callers under LoopQuiesce + mStreamMu otherwise).
    Seqlock<FileFeederSnapshot> mSnapshot;
    std::atomic<float> mPeakL{0.0f};
    std::atomic<float> mPeakR{0.0f};
    bool mDoPEnabled = false;
};

inline FilePlaybackFeeder::LoopQuiesce::LoopQuiesce(FilePlaybackFeeder& feeder)
    : mFeeder(feeder), mOpLock(feeder.mQuiesceOpMu) {
    if (!mFeeder.mActive.load(std::memory_order_acquire)) {
        return;
    }
    mHeld = true;
    {
        std::lock_guard<std::mutex> qlock(mFeeder.mQuiesceMu);
        mFeeder.mLoopQuiesced = false;
    }
    {
        std::lock_guard<std::mutex> wlock(mFeeder.mWakeMu);
        mFeeder.mReconfiguring.store(true, std::memory_order_release);
    }
    mFeeder.mWakeCv.notify_all();
    std::unique_lock<std::mutex> qlock(mFeeder.mQuiesceMu);
    mFeeder.mQuiesceCv.wait(qlock, [this] {
        return mFeeder.mLoopQuiesced || mFeeder.mStopRequested.load(std::memory_order_acquire) ||
               !mFeeder.mActive.load(std::memory_order_acquire);
    });
}

inline FilePlaybackFeeder::LoopQuiesce::~LoopQuiesce() {
    if (!mHeld) {
        return;
    }
    {
        std::lock_guard<std::mutex> qlock(mFeeder.mQuiesceMu);
        mFeeder.mLoopQuiesced = false;
    }
    {
        std::lock_guard<std::mutex> wlock(mFeeder.mWakeMu);
        mFeeder.mReconfiguring.store(false, std::memory_order_release);
    }
    mFeeder.mWakeCv.notify_all();
}

} // namespace quantap::file
