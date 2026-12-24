#include "FilePlaybackFeeder.hpp"

#include "LockFreePCMRingBuffer.hpp"
#include "QuantapPCMWord.hpp"
#include "QuantapRTLog.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

namespace quantap::file {
namespace {

constexpr uint64_t kDecodeChunkFrames = 2048;
constexpr int kBackoffWaitMs = 4;
constexpr int kDrainPollWaitMs = 5;
constexpr int kDrainSafetyTimeoutMs = 2500;
constexpr double kMaxBufferSeconds = 0.60;
constexpr size_t kMinTargetFrames = 16384;

float sampleAbsNorm(int32_t s) {
    if (s == INT32_MIN) {
        return 1.0f;
    }
    const int32_t mag = s < 0 ? -s : s;
    return static_cast<float>(mag) / 2147483648.0f;
}

void updateAtomicMax(std::atomic<float>& dst, float value) {
    float cur = dst.load(std::memory_order_relaxed);
    while (value > cur && !dst.compare_exchange_weak(cur, value, std::memory_order_relaxed)) {
    }
}

size_t targetRingBytes(uint32_t sampleRate, int32_t bpf, size_t ringCapacity, size_t minTargetFrames) {
    const double sr = sampleRate > 0 ? static_cast<double>(sampleRate) : 44100.0;
    const size_t wantedFrames = std::max(
        std::max(kMinTargetFrames, minTargetFrames),
        static_cast<size_t>(std::llround(sr * kMaxBufferSeconds)));
    const size_t wantedBytes = wantedFrames * static_cast<size_t>(bpf);
    const size_t margin = std::max<size_t>(static_cast<size_t>(bpf) * 4u, ringCapacity / 8u);
    const size_t rawMax = ringCapacity > margin ? (ringCapacity - margin) : (ringCapacity / 2u);
    const size_t maxAllowed = bpf > 0 ? (rawMax - (rawMax % static_cast<size_t>(bpf))) : rawMax;
    return std::min(wantedBytes, maxAllowed);
}

size_t downstreamBufferedBytes(const FileFeederTarget& target) {
    if (target.pacingRing != nullptr || target.secondaryPacingRing != nullptr) {
        size_t total = 0;
        if (target.pacingRing != nullptr) {
            total += static_cast<LockFreePCMRingBuffer*>(target.pacingRing)->availableBytes();
        }
        if (target.secondaryPacingRing != nullptr && target.secondaryPacingRing != target.pacingRing) {
            total += static_cast<LockFreePCMRingBuffer*>(target.secondaryPacingRing)->availableBytes();
        }
        return total;
    }
    if (target.egressRing != nullptr) {
        return static_cast<LockFreePCMRingBuffer*>(target.egressRing)->availableBytes();
    }
    return 0;
}

size_t downstreamCapacityBytes(const FileFeederTarget& target) {
    if (target.pacingRing != nullptr || target.secondaryPacingRing != nullptr) {
        size_t total = 0;
        if (target.pacingRing != nullptr) {
            total += static_cast<LockFreePCMRingBuffer*>(target.pacingRing)->capacity();
        }
        if (target.secondaryPacingRing != nullptr && target.secondaryPacingRing != target.pacingRing) {
            total += static_cast<LockFreePCMRingBuffer*>(target.secondaryPacingRing)->capacity();
        }
        return total;
    }
    if (target.egressRing != nullptr) {
        return static_cast<LockFreePCMRingBuffer*>(target.egressRing)->capacity();
    }
    return 0;
}

bool shouldBackoffDSPIngress(
    const FileFeederTarget& target,
    const LockFreePCMRingBuffer* ingressRing,
    size_t* outBlockIn = nullptr,
    size_t* outIngressAvailFrames = nullptr) {
    if (target.egressCeilingBytes == 0 || ingressRing == nullptr) {
        return false;
    }
    const size_t mult = static_cast<size_t>(std::max<int32_t>(1, target.dspMultiplier));
    const size_t blockIn = static_cast<size_t>(std::max<int32_t>(1, target.dspBlockFrames));
    const size_t egressBpf = static_cast<size_t>(std::max<int32_t>(1, target.egressBytesPerFrame));
    const size_t egressCeilingFrames = target.egressCeilingBytes / egressBpf;
    const size_t blockOutFrames = blockIn * mult;
    const size_t egressTargetFrames =
        egressCeilingFrames > blockOutFrames
            ? (egressCeilingFrames - blockOutFrames)
            : (egressCeilingFrames / 2);
    // Leave room for one block in flight inside DSPRun plus the next block we are about to feed.
    const size_t safeEgressFrames =
        egressCeilingFrames > blockOutFrames * 2
            ? (egressCeilingFrames - blockOutFrames * 2)
            : egressTargetFrames;
    const size_t ingressAvailFrames = ingressRing->availableBytes() / 8u;
    const size_t egressAvailFrames = downstreamBufferedBytes(target) / egressBpf;
    const size_t excessIngressFrames =
        ingressAvailFrames > target.dspLeadFrames ? (ingressAvailFrames - target.dspLeadFrames) : 0u;
    const size_t inFlightEgressFrames = egressAvailFrames + excessIngressFrames * mult;
    if (outBlockIn != nullptr) {
        *outBlockIn = blockIn;
    }
    if (outIngressAvailFrames != nullptr) {
        *outIngressAvailFrames = ingressAvailFrames;
    }
    return ingressAvailFrames >= target.dspLeadFrames &&
           (egressAvailFrames >= safeEgressFrames ||
            (ingressAvailFrames >= target.dspLeadFrames + blockIn &&
             inFlightEgressFrames >= safeEgressFrames));
}

} // namespace

FilePlaybackFeeder::~FilePlaybackFeeder() {
    stop();
}

void FilePlaybackFeeder::packStereoS32ToLE(
    const int32_t* interleavedStereo,
    uint64_t frames,
    int32_t outBytesPerSample,
    uint8_t* outBytes) {
    if (interleavedStereo == nullptr || outBytes == nullptr || frames == 0) {
        return;
    }
    const uint64_t totalSamples = frames * 2;
    if (outBytesPerSample == 2 || outBytesPerSample == 3) {
        const quantap::pcm::WordGrid grid = quantap::pcm::sinkGrid(outBytesPerSample, outBytesPerSample * 8);
        for (uint64_t i = 0; i < totalSamples; ++i) {
            quantap::pcm::storeFromLJ(
                outBytes + i * static_cast<uint64_t>(outBytesPerSample),
                interleavedStereo[i],
                grid,
                nullptr,
                0);
        }
    } else {
        std::memcpy(outBytes, interleavedStereo, static_cast<size_t>(totalSamples) * sizeof(int32_t));
    }
}

void FilePlaybackFeeder::waitForWake(int ms) {
    std::unique_lock<std::mutex> lock(mWakeMu);
    if (mStopRequested.load(std::memory_order_acquire) ||
        mReconfiguring.load(std::memory_order_acquire)) {
        return;
    }
    mWakeCv.wait_for(lock, std::chrono::milliseconds(ms), [this] {
        return mStopRequested.load(std::memory_order_acquire) ||
               mReconfiguring.load(std::memory_order_acquire);
    });
}

void FilePlaybackFeeder::publishCurrentInfoLocked() {
    if (const auto* info = mStream.currentInfo()) {
        mSampleRate.store(info->sampleRate, std::memory_order_release);
        mBitsPerSample.store(info->bitsPerSample, std::memory_order_release);
        mChannels.store(info->channels, std::memory_order_release);
        mTotalFrames.store(info->totalFrames, std::memory_order_release);
    } else {
        mSampleRate.store(0, std::memory_order_release);
        mBitsPerSample.store(0, std::memory_order_release);
        mChannels.store(0, std::memory_order_release);
        mTotalFrames.store(0, std::memory_order_release);
        mCurrentFrame.store(0, std::memory_order_release);
    }
}

void FilePlaybackFeeder::updatePlayedFrame(
    uint64_t decodedFrame,
    const FileFeederTarget& target,
    bool useIngress,
    int32_t outBpf) {
    uint64_t queuedSourceFrames = 0;
    if (useIngress) {
        if (target.ingressRing != nullptr) {
            queuedSourceFrames += static_cast<LockFreePCMRingBuffer*>(target.ingressRing)->availableBytes() / 8u;
        }
        const uint64_t mult = static_cast<uint64_t>(std::max<int32_t>(1, target.dspMultiplier));
        const uint64_t egressBpf = static_cast<uint64_t>(std::max<int32_t>(1, target.egressBytesPerFrame));
        const uint64_t egressFrames = downstreamBufferedBytes(target) / egressBpf;
        queuedSourceFrames += egressFrames / mult;
        queuedSourceFrames += target.dspLatencyFrames;
    } else if (outBpf > 0) {
        queuedSourceFrames += downstreamBufferedBytes(target) / static_cast<uint64_t>(outBpf);
    }
    const uint64_t played = decodedFrame > queuedSourceFrames ? (decodedFrame - queuedSourceFrames) : 0;
    mCurrentFrame.store(played, std::memory_order_release);
}

bool FilePlaybackFeeder::start(
    const char* path, const char* nextPath, const FileFeederTarget& target, AudioFileInfo* openedInfoOut, FileFeederStart startPos) {
    return startWithConfigure(
        path, nextPath, [&target](const AudioFileInfo&, FileFeederTarget* outTarget) {
            *outTarget = target;
            return true;
        },
        openedInfoOut, startPos);
}

bool FilePlaybackFeeder::startWithConfigure(
    const char* path, const char* nextPath, const std::function<bool(const AudioFileInfo&, FileFeederTarget*)>& onConfigure, AudioFileInfo* openedInfoOut, FileFeederStart startPos) {
    stop();
    if (path == nullptr || path[0] == '\0' || !onConfigure) return false;
    {
        std::lock_guard<std::mutex> lock(mStreamMu);
        if (!mStream.open(path, false) || mStream.currentInfo() == nullptr) return false;
        const AudioFileInfo openedInfo = *mStream.currentInfo();
        uint64_t actualFrame = std::min(startPos.frame, openedInfo.totalFrames);
        if (actualFrame > 0 && !mStream.seekToFrame(actualFrame)) {
            mStream.close();
            if (!mStream.open(path, false) || mStream.currentInfo() == nullptr) return false;
            actualFrame = 0;
        }
        FileFeederTarget target{};
        if (!onConfigure(openedInfo, &target) || (target.ingressRing == nullptr && target.egressRing == nullptr)) {
            mStream.close();
            return false;
        }
        if (nextPath != nullptr && nextPath[0] != '\0') (void)mStream.setNext(nextPath, false);
        mTarget = target;
        if (mTarget.outBytesPerSample != 2 && mTarget.outBytesPerSample != 3 && mTarget.outBytesPerSample != 4) mTarget.outBytesPerSample = 4;
        publishCurrentInfoLocked();
        mCurrentFrame.store(actualFrame, std::memory_order_release);
        if (openedInfoOut != nullptr) *openedInfoOut = openedInfo;
    }
    mGeneration.fetch_add(1, std::memory_order_acq_rel);
    mStopRequested.store(false, std::memory_order_release);
    mReconfiguring.store(false, std::memory_order_release);
    {
        std::lock_guard<std::mutex> qlock(mQuiesceMu);
        mLoopQuiesced = false;
    }
    mPaused.store(startPos.paused, std::memory_order_release);
    mFormatSwitchPending.store(false, std::memory_order_release);
    mReachedEOF.store(false, std::memory_order_release);
    mPeakL.store(0.0f, std::memory_order_relaxed);
    mPeakR.store(0.0f, std::memory_order_relaxed);
    mActive.store(true, std::memory_order_release);
    mThread = std::thread([this] { runLoop(); });
    return true;
}

void FilePlaybackFeeder::stop() {
    mGeneration.fetch_add(1, std::memory_order_acq_rel);
    {
        std::lock_guard<std::mutex> wlock(mWakeMu);
        mStopRequested.store(true, std::memory_order_release);
    }
    mWakeCv.notify_all();
    {
        std::lock_guard<std::mutex> qlock(mQuiesceMu);
    }
    mQuiesceCv.notify_all();
    if (mThread.joinable()) {
        mThread.join();
    }
    mActive.store(false, std::memory_order_release);
    mPaused.store(false, std::memory_order_release);
    mFormatSwitchPending.store(false, std::memory_order_release);
    mPeakL.store(0.0f, std::memory_order_relaxed);
    mPeakR.store(0.0f, std::memory_order_relaxed);
    std::lock_guard<std::mutex> lock(mStreamMu);
    mStream.close();
    mTarget = FileFeederTarget{};
}

bool FilePlaybackFeeder::setNext(const char* path) {
    std::lock_guard<std::mutex> lock(mStreamMu);
    if (!mStream.isOpen()) {
        return false;
    }
    if (path == nullptr || path[0] == '\0') {
        mStream.clearNext();
        return true;
    }
    return mStream.setNext(path, false);
}

void FilePlaybackFeeder::clearNext() {
    std::lock_guard<std::mutex> lock(mStreamMu);
    mStream.clearNext();
}

void FilePlaybackFeeder::setPaused(bool paused) {
    {
        std::lock_guard<std::mutex> wlock(mWakeMu);
        mPaused.store(paused, std::memory_order_release);
    }
    if (!paused) {
        mWakeCv.notify_all();
    }
}

bool FilePlaybackFeeder::seek(uint64_t frame, const std::function<void()>& onFlush) {
    std::lock_guard<std::mutex> lock(mStreamMu);
    if (!mStream.isOpen()) {
        return false;
    }
    mGeneration.fetch_add(1, std::memory_order_acq_rel);
    if (!mStream.seekToFrame(frame)) {
        return false;
    }
    if (onFlush) {
        onFlush();
    }
    mCurrentFrame.store(mStream.currentFrame(), std::memory_order_release);
    {
        std::lock_guard<std::mutex> wlock(mWakeMu);
        mReachedEOF.store(false, std::memory_order_release);
        mFormatSwitchPending.store(false, std::memory_order_release);
    }
    mWakeCv.notify_all();
    return true;
}

bool FilePlaybackFeeder::reconfigure(
    const std::function<bool(const AudioFileInfo&, FileFeederTarget*)>& onReconfigure) {
    if (!mActive.load(std::memory_order_acquire) || !onReconfigure) {
        return false;
    }
    mGeneration.fetch_add(1, std::memory_order_acq_rel);
    {
        std::lock_guard<std::mutex> qlock(mQuiesceMu);
        mLoopQuiesced = false;
    }
    {
        std::lock_guard<std::mutex> wlock(mWakeMu);
        mReconfiguring.store(true, std::memory_order_release);
    }
    mWakeCv.notify_all();
    {
        std::unique_lock<std::mutex> qlock(mQuiesceMu);
        mQuiesceCv.wait(qlock, [this] {
            return mLoopQuiesced ||
                   mStopRequested.load(std::memory_order_acquire) ||
                   !mActive.load(std::memory_order_acquire);
        });
    }

    bool ok = false;
    {
        std::lock_guard<std::mutex> lock(mStreamMu);
        if (mStream.isOpen() && mStream.currentInfo() != nullptr) {
            const AudioFileInfo currentInfo = *mStream.currentInfo();
            const uint64_t playedFrame = mCurrentFrame.load(std::memory_order_acquire);
            FileFeederTarget nextTarget = mTarget;
            if (onReconfigure(currentInfo, &nextTarget) &&
                (nextTarget.ingressRing != nullptr || nextTarget.egressRing != nullptr)) {
                mTarget = nextTarget;
                if (mTarget.outBytesPerSample != 2 &&
                    mTarget.outBytesPerSample != 3 &&
                    mTarget.outBytesPerSample != 4) {
                    mTarget.outBytesPerSample = 4;
                }
                if (currentInfo.totalFrames == 0 || playedFrame < currentInfo.totalFrames) {
                    (void)mStream.seekToFrame(playedFrame);
                    mCurrentFrame.store(mStream.currentFrame(), std::memory_order_release);
                    mReachedEOF.store(false, std::memory_order_release);
                    mFormatSwitchPending.store(false, std::memory_order_release);
                }
                ok = true;
            }
        }
    }

    {
        std::lock_guard<std::mutex> qlock(mQuiesceMu);
        mLoopQuiesced = false;
    }
    {
        std::lock_guard<std::mutex> wlock(mWakeMu);
        mReconfiguring.store(false, std::memory_order_release);
    }
    mWakeCv.notify_all();
    return ok;
}

bool FilePlaybackFeeder::advanceAfterFormatSwitch(
    const std::function<bool(const AudioFileInfo&, FileFeederTarget*)>& onRetarget) {
    std::lock_guard<std::mutex> lock(mStreamMu);
    if (!mStream.hasNext()) {
        return false;
    }
    const AudioFileInfo* nextInfo = mStream.nextInfo();
    if (nextInfo == nullptr) {
        return false;
    }
    mGeneration.fetch_add(1, std::memory_order_acq_rel);
    const AudioFileInfo nextCopy = *nextInfo;
    FileFeederTarget nextTarget = mTarget;
    if (onRetarget && !onRetarget(nextCopy, &nextTarget)) {
        return false;
    }
    if (!mStream.advanceAfterFormatSwitch()) {
        return false;
    }
    mTarget = nextTarget;
    if (mTarget.outBytesPerSample != 2 && mTarget.outBytesPerSample != 3 && mTarget.outBytesPerSample != 4) {
        mTarget.outBytesPerSample = 4;
    }
    publishCurrentInfoLocked();
    mCurrentFrame.store(0, std::memory_order_release);
    {
        std::lock_guard<std::mutex> wlock(mWakeMu);
        mFormatSwitchPending.store(false, std::memory_order_release);
        mReachedEOF.store(false, std::memory_order_release);
    }
    mWakeCv.notify_all();
    return true;
}

void FilePlaybackFeeder::copyStatus(FileFeederStatus* out) const {
    if (out == nullptr) {
        return;
    }
    out->active = mActive.load(std::memory_order_acquire);
    out->paused = mPaused.load(std::memory_order_acquire);
    out->formatSwitchPending = mFormatSwitchPending.load(std::memory_order_acquire);
    out->reachedEOF = mReachedEOF.load(std::memory_order_acquire);
    out->sampleRate = mSampleRate.load(std::memory_order_acquire);
    out->bitsPerSample = mBitsPerSample.load(std::memory_order_acquire);
    out->channels = mChannels.load(std::memory_order_acquire);
    out->currentFrame = mCurrentFrame.load(std::memory_order_acquire);
    out->totalFrames = mTotalFrames.load(std::memory_order_acquire);
    out->transitionGen = mTransitionGen.load(std::memory_order_acquire);
    out->peakL = mPeakL.load(std::memory_order_relaxed);
    out->peakR = mPeakR.load(std::memory_order_relaxed);
}

bool FilePlaybackFeeder::takePeaks(float* peakL, float* peakR) {
    if (!mActive.load(std::memory_order_acquire)) {
        return false;
    }
    const float l = mPeakL.exchange(0.0f, std::memory_order_relaxed);
    const float r = mPeakR.exchange(0.0f, std::memory_order_relaxed);
    if (peakL != nullptr) {
        *peakL = l;
    }
    if (peakR != nullptr) {
        *peakR = r;
    }
    return true;
}

void FilePlaybackFeeder::runLoop() {
    std::vector<int32_t> rawBuf;
    std::vector<int32_t> stereoBuf(kDecodeChunkFrames * 2);
    std::vector<uint8_t> packBuf(kDecodeChunkFrames * 8);
    bool loggedFirstWrite = false;
    bool drainingEOF = false;
    bool drainingFormatSwitch = false;
    bool dspTailPushed = false;
    size_t dspTailRemaining = 0;
    uint64_t drainGen = 0;
    auto drainStart = std::chrono::steady_clock::now();

    while (!mStopRequested.load(std::memory_order_acquire)) {
        if (mReconfiguring.load(std::memory_order_acquire)) {
            {
                std::lock_guard<std::mutex> qlock(mQuiesceMu);
                mLoopQuiesced = true;
            }
            mQuiesceCv.notify_all();
            std::unique_lock<std::mutex> lock(mWakeMu);
            mWakeCv.wait_for(lock, std::chrono::milliseconds(50), [this] {
                return mStopRequested.load(std::memory_order_acquire) ||
                       !mReconfiguring.load(std::memory_order_acquire);
            });
            continue;
        }

        const uint64_t loopGen = mGeneration.load(std::memory_order_acquire);
        if ((drainingEOF || drainingFormatSwitch) && drainGen != loopGen) {
            drainingEOF = false;
            drainingFormatSwitch = false;
            dspTailPushed = false;
            dspTailRemaining = 0;
        }

        if (mPaused.load(std::memory_order_acquire) ||
            mFormatSwitchPending.load(std::memory_order_acquire) ||
            mReachedEOF.load(std::memory_order_acquire)) {
            std::unique_lock<std::mutex> lock(mWakeMu);
            mWakeCv.wait_for(lock, std::chrono::milliseconds(50), [this] {
                return mStopRequested.load(std::memory_order_acquire) ||
                       mReconfiguring.load(std::memory_order_acquire) ||
                       (!mPaused.load(std::memory_order_acquire) &&
                        !mFormatSwitchPending.load(std::memory_order_acquire) &&
                        !mReachedEOF.load(std::memory_order_acquire));
            });
            if (drainingEOF || drainingFormatSwitch) {
                drainStart = std::chrono::steady_clock::now();
            }
            continue;
        }

        FileFeederTarget target{};
        uint32_t sampleRate = 44100;
        uint16_t channels = 2;
        uint64_t decodedFrame = 0;
        bool useIngress = false;
        LockFreePCMRingBuffer* ring = nullptr;
        int32_t outBpf = 8;

        {
            std::lock_guard<std::mutex> lock(mStreamMu);
            if (!mStream.isOpen() || mStream.currentInfo() == nullptr) {
                mReachedEOF.store(true, std::memory_order_release);
                continue;
            }
            target = mTarget;
            sampleRate = mStream.currentInfo()->sampleRate;
            channels = mStream.currentInfo()->channels;
            decodedFrame = mStream.currentFrame();
            useIngress = target.ingressRing != nullptr;
            ring = static_cast<LockFreePCMRingBuffer*>(useIngress ? target.ingressRing : target.egressRing);
            outBpf = useIngress ? 8 : (target.outBytesPerSample * 2);
        }

        if (ring == nullptr || channels == 0 || outBpf <= 0) {
            waitForWake(kDrainPollWaitMs);
            continue;
        }

        updatePlayedFrame(decodedFrame, target, useIngress, outBpf);

        if (drainingEOF || drainingFormatSwitch) {
            if (useIngress && !dspTailPushed) {
                if (dspTailRemaining == 0) {
                    dspTailRemaining = target.dspLeadFrames + static_cast<size_t>(std::max<int32_t>(512, target.dspBlockFrames));
                }
                std::vector<int32_t> zeros(std::min<size_t>(dspTailRemaining, kDecodeChunkFrames) * 2, 0);
                while (dspTailRemaining > 0 &&
                       !mStopRequested.load(std::memory_order_acquire) &&
                       !mPaused.load(std::memory_order_acquire) &&
                       mGeneration.load(std::memory_order_acquire) == loopGen) {
                    const auto tailElapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                                                   std::chrono::steady_clock::now() - drainStart)
                                                   .count();
                    if (tailElapsedMs >= kDrainSafetyTimeoutMs) {
                        dspTailRemaining = 0;
                        break;
                    }
                    const size_t chunk = std::min<size_t>(dspTailRemaining, kDecodeChunkFrames);
                    const size_t nbytes = chunk * 8u;
                    if (shouldBackoffDSPIngress(target, ring) || ring->freeSpace() < nbytes) {
                        waitForWake(kBackoffWaitMs);
                        continue;
                    }
                    const size_t w = ring->write(zeros.data(), nbytes);
                    if (w > 0 && target.onIngressWrite) {
                        target.onIngressWrite(target.ingressRing);
                    }
                    dspTailRemaining -= (w / 8u);
                }
                if (mPaused.load(std::memory_order_acquire)) {
                    drainStart = std::chrono::steady_clock::now();
                    continue;
                }
                if (dspTailRemaining == 0) {
                    dspTailPushed = true;
                }
            }

            const size_t ingressBytes = useIngress ? ring->availableBytes() : 0;
            const size_t downBytes = downstreamBufferedBytes(target);
            const auto elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                                       std::chrono::steady_clock::now() - drainStart)
                                       .count();
            if ((ingressBytes == 0 && downBytes == 0) || elapsedMs >= kDrainSafetyTimeoutMs) {
                mCurrentFrame.store(decodedFrame, std::memory_order_release);
                if (drainingFormatSwitch) {
                    mFormatSwitchPending.store(true, std::memory_order_release);
                    quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentDAC, "file-play format-switch-pending");
                } else {
                    mReachedEOF.store(true, std::memory_order_release);
                    quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentDAC, "file-play eof");
                }
                drainingEOF = false;
                drainingFormatSwitch = false;
                dspTailPushed = false;
                dspTailRemaining = 0;
            } else {
                waitForWake(kDrainPollWaitMs);
            }
            continue;
        }

        size_t maxChunkFrames = kDecodeChunkFrames;
        if (useIngress && target.egressCeilingBytes > 0) {
            size_t blockIn = 0;
            size_t ingressAvailFrames = 0;
            if (shouldBackoffDSPIngress(target, ring, &blockIn, &ingressAvailFrames)) {
                waitForWake(kBackoffWaitMs);
                continue;
            }
            if (ingressAvailFrames >= target.dspLeadFrames &&
                ingressAvailFrames < target.dspLeadFrames + blockIn) {
                maxChunkFrames = std::min<size_t>(maxChunkFrames, (target.dspLeadFrames + blockIn) - ingressAvailFrames);
            } else {
                maxChunkFrames = std::min<size_t>(maxChunkFrames, blockIn);
            }
        }

        const bool useExternalPacing = !useIngress && (target.pacingRing != nullptr || target.secondaryPacingRing != nullptr);
        const size_t cap = useExternalPacing ? downstreamCapacityBytes(target) : ring->capacity();
        const size_t targetBytes = targetRingBytes(sampleRate, outBpf, cap, target.minTargetFrames);
        const size_t avail = useExternalPacing ? downstreamBufferedBytes(target) : ring->availableBytes();
        size_t freeBytes = useExternalPacing ? (cap > avail ? cap - avail : 0) : ring->freeSpace();
        if (useExternalPacing && target.pacingRing != nullptr) {
            freeBytes = std::min(freeBytes, static_cast<LockFreePCMRingBuffer*>(target.pacingRing)->freeSpace());
        }
        if (avail >= targetBytes || freeBytes < static_cast<size_t>(outBpf)) {
            waitForWake(kBackoffWaitMs);
            continue;
        }

        const size_t headroomBytes = std::min(targetBytes - avail, freeBytes);
        const uint64_t framesToRead = std::min<uint64_t>(
            maxChunkFrames,
            std::max<uint64_t>(1, static_cast<uint64_t>(headroomBytes / static_cast<size_t>(outBpf))));

        GaplessReadResult res{};
        {
            std::lock_guard<std::mutex> lock(mStreamMu);
            if (mGeneration.load(std::memory_order_acquire) != loopGen ||
                !mStream.isOpen() || mStream.currentInfo() == nullptr) {
                continue;
            }
            channels = mStream.currentInfo()->channels;
            if (channels == 2) {
                res = mStream.readFramesS32(stereoBuf.data(), framesToRead);
            } else {
                const size_t needed = static_cast<size_t>(framesToRead) * static_cast<size_t>(channels);
                if (rawBuf.size() < needed) {
                    rawBuf.resize(needed);
                }
                res = mStream.readFramesS32(rawBuf.data(), framesToRead);
                for (uint64_t f = 0; f < res.framesRead; ++f) {
                    const int32_t l = rawBuf[static_cast<size_t>(f) * channels];
                    const int32_t r = channels >= 2 ? rawBuf[static_cast<size_t>(f) * channels + 1] : l;
                    stereoBuf[static_cast<size_t>(f) * 2 + 0] = l;
                    stereoBuf[static_cast<size_t>(f) * 2 + 1] = r;
                }
            }
            publishCurrentInfoLocked();
            decodedFrame = mStream.currentFrame();
        }

        if (mGeneration.load(std::memory_order_acquire) != loopGen ||
            mStopRequested.load(std::memory_order_acquire)) {
            continue;
        }

        if (res.framesRead > 0) {
            float pL = 0.0f;
            float pR = 0.0f;
            for (uint64_t f = 0; f < res.framesRead; ++f) {
                const float l = sampleAbsNorm(stereoBuf[static_cast<size_t>(f) * 2 + 0]);
                const float r = sampleAbsNorm(stereoBuf[static_cast<size_t>(f) * 2 + 1]);
                if (l > pL) {
                    pL = l;
                }
                if (r > pR) {
                    pR = r;
                }
            }
            updateAtomicMax(mPeakL, pL);
            updateAtomicMax(mPeakR, pR);

            const size_t nbytes = static_cast<size_t>(res.framesRead) * static_cast<size_t>(outBpf);
            if (!loggedFirstWrite) {
                loggedFirstWrite = true;
                quantap_rt_log_notef_at(
                    quantapLogAmountGeneral,
                    quantapLogComponentDAC,
                    "file-play first-write frames=%llu bytes=%zu ring=%s peak=%.4f/%.4f",
                    static_cast<unsigned long long>(res.framesRead),
                    nbytes,
                    useIngress ? "ingress" : "egress",
                    static_cast<double>(pL),
                    static_cast<double>(pR));
            }
            if (useIngress) {
                const auto* src = reinterpret_cast<const uint8_t*>(stereoBuf.data());
                const size_t bpf = static_cast<size_t>(outBpf);
                size_t written = 0;
                while (written < nbytes &&
                       !mStopRequested.load(std::memory_order_acquire) &&
                       mGeneration.load(std::memory_order_acquire) == loopGen) {
                    const size_t want = (std::min(nbytes - written, ring->freeSpace()) / bpf) * bpf;
                    const size_t chunk = want > 0 ? ring->write(src + written, want) : 0;
                    if (chunk > 0) {
                        written += chunk;
                        if (target.onIngressWrite) {
                            target.onIngressWrite(target.ingressRing);
                        }
                    } else {
                        waitForWake(kBackoffWaitMs);
                    }
                }
            } else {
                packStereoS32ToLE(stereoBuf.data(), res.framesRead, target.outBytesPerSample, packBuf.data());
                if (target.egressDropOldest) {
                    const int ceiling = static_cast<int>(targetBytes);
                    (void)ring->writeDropOldest(packBuf.data(), nbytes, outBpf, ceiling);
                    if (target.onEgressWrite) {
                        target.onEgressWrite(target.egressRing, packBuf.data(), static_cast<int>(nbytes), outBpf, ceiling);
                    }
                } else {
                    const size_t bpf = static_cast<size_t>(outBpf);
                    size_t written = 0;
                    const int ceiling = static_cast<int>(targetBytes);
                    while (written < nbytes &&
                           !mStopRequested.load(std::memory_order_acquire) &&
                           mGeneration.load(std::memory_order_acquire) == loopGen) {
                        const size_t want = (std::min(nbytes - written, ring->freeSpace()) / bpf) * bpf;
                        const size_t chunk = want > 0 ? ring->write(packBuf.data() + written, want) : 0;
                        if (chunk > 0) {
                            if (target.onEgressWrite) {
                                target.onEgressWrite(
                                    target.egressRing,
                                    packBuf.data() + written,
                                    static_cast<int>(chunk),
                                    outBpf,
                                    ceiling);
                            }
                            written += chunk;
                        } else {
                            waitForWake(kBackoffWaitMs);
                        }
                    }
                }
            }
            updatePlayedFrame(decodedFrame, target, useIngress, outBpf);
        }

        if (mGeneration.load(std::memory_order_acquire) != loopGen) {
            continue;
        }

        if (res.gaplessTransition) {
            mTransitionGen.fetch_add(1, std::memory_order_release);
            quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentDAC, "file-play gapless-transition");
        }
        if (res.formatSwitchPending) {
            if (target.waitForDrainBeforeEOF) {
                drainingFormatSwitch = true;
                dspTailPushed = false;
                drainGen = loopGen;
                drainStart = std::chrono::steady_clock::now();
            } else {
                mFormatSwitchPending.store(true, std::memory_order_release);
                quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentDAC, "file-play format-switch-pending");
            }
        }
        if (res.reachedEOF) {
            if (target.waitForDrainBeforeEOF) {
                drainingEOF = true;
                dspTailPushed = false;
                drainGen = loopGen;
                drainStart = std::chrono::steady_clock::now();
            } else {
                mReachedEOF.store(true, std::memory_order_release);
                quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentDAC, "file-play eof");
            }
        }
    }
    {
        std::lock_guard<std::mutex> qlock(mQuiesceMu);
        mLoopQuiesced = true;
    }
    mQuiesceCv.notify_all();
}

} // namespace quantap::file
