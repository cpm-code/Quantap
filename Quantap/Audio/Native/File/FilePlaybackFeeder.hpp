#pragma once

#include "GaplessFileStream.hpp"

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <mutex>
#include <thread>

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
};

/// Non-RT producer thread that decodes from a GaplessFileStream into either
/// DSP ingress (int32 stereo) or direct egress (packed 16/24/32-bit LE stereo).
class FilePlaybackFeeder {
  public:
    FilePlaybackFeeder() = default;
    ~FilePlaybackFeeder();

    FilePlaybackFeeder(const FilePlaybackFeeder&) = delete;
    FilePlaybackFeeder& operator=(const FilePlaybackFeeder&) = delete;

    bool start(const char* path, const char* nextPath, const FileFeederTarget& target, AudioFileInfo* openedInfoOut = nullptr, FileFeederStart startPos = {});
    /// Single-open variant: opens `path` once, invokes `onConfigure` with the decoded info to build `target`, then starts streaming.
    bool startWithConfigure(
        const char* path,
        const char* nextPath,
        const std::function<bool(const AudioFileInfo&, FileFeederTarget*)>& onConfigure,
        AudioFileInfo* openedInfoOut = nullptr,
        FileFeederStart startPos = {});
    void stop();
    bool setNext(const char* path);
    void clearNext();
    void setPaused(bool paused);
    bool seek(uint64_t frame, const std::function<void()>& onFlush);
    bool reconfigure(const std::function<bool(const AudioFileInfo&, FileFeederTarget*)>& onReconfigure);
    bool advanceAfterFormatSwitch(const std::function<bool(const AudioFileInfo&, FileFeederTarget*)>& onRetarget);
    void copyStatus(FileFeederStatus* out) const;
    bool isActive() const { return mActive.load(std::memory_order_acquire); }
    bool takePeaks(float* peakL, float* peakR);

    /// Packs left-justified int32 stereo into 2-, 3-, or 4-byte LE stereo PCM.
    static void packStereoS32ToLE(
        const int32_t* interleavedStereo,
        uint64_t frames,
        int32_t outBytesPerSample,
        uint8_t* outBytes);

  private:
    void runLoop();
    void publishCurrentInfoLocked();
    void updatePlayedFrame(uint64_t decodedFrame, const FileFeederTarget& target, bool useIngress, int32_t outBpf);
    void waitForWake(int ms);

    mutable std::mutex mStreamMu;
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
    std::atomic<uint32_t> mSampleRate{0};
    std::atomic<uint16_t> mBitsPerSample{0};
    std::atomic<uint16_t> mChannels{0};
    std::atomic<uint64_t> mCurrentFrame{0};
    std::atomic<uint64_t> mTotalFrames{0};
    std::atomic<uint64_t> mTransitionGen{0};
    std::atomic<float> mPeakL{0.0f};
    std::atomic<float> mPeakR{0.0f};
};

} // namespace quantap::file
