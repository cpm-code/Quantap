#include "FilePlaybackFeeder.hpp"

#include "QuantapPCMWord.hpp"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstring>

namespace quantap::file {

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
    const int bps = (outBytesPerSample == 2 || outBytesPerSample == 3) ? outBytesPerSample : 4;
    quantap::pcm::packLJToLE(interleavedStereo, static_cast<size_t>(frames * 2), bps, outBytes);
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

void FilePlaybackFeeder::waitForWriteSpaceOrUnpause(int ms) {
    std::unique_lock<std::mutex> lock(mWakeMu);
    if (mStopRequested.load(std::memory_order_acquire) ||
        mReconfiguring.load(std::memory_order_acquire)) {
        return;
    }
    if (mPaused.load(std::memory_order_acquire)) {
        mWakeCv.wait(lock, [this] {
            return mStopRequested.load(std::memory_order_acquire) ||
                   mReconfiguring.load(std::memory_order_acquire) ||
                   !mPaused.load(std::memory_order_acquire);
        });
        return;
    }
    mWakeCv.wait_for(lock, std::chrono::milliseconds(ms), [this] {
        return mStopRequested.load(std::memory_order_acquire) ||
               mReconfiguring.load(std::memory_order_acquire);
    });
}

void FilePlaybackFeeder::writeSnapshot(const AudioFileInfo* info, uint64_t currentFrame, bool bumpTransitionGen) {
    FileFeederSnapshot next = mSnapshot.writerView();
    if (info != nullptr) {
        next.sampleRate = info->sampleRate;
        next.bitsPerSample = info->bitsPerSample;
        next.channels = info->channels;
        next.totalFrames = info->totalFrames;
        next.isDoP = info->isDoP;
        next.currentFrame = currentFrame;
    } else {
        next.sampleRate = 0;
        next.bitsPerSample = 0;
        next.channels = 0;
        next.currentFrame = 0;
        next.totalFrames = 0;
        next.isDoP = false;
    }
    if (bumpTransitionGen) {
        next.transitionGen += 1;
    }
    mSnapshot.write(next);
}

bool FilePlaybackFeeder::start(
    const char* path, const char* nextPath, const FileFeederTarget& target, AudioFileInfo* openedInfoOut, FileFeederStart startPos, bool dopEnabled, bool nextDopEnabled) {
    return startWithConfigure(
        path, nextPath, [&target](const AudioFileInfo&, FileFeederTarget* outTarget) {
            *outTarget = target;
            return true;
        },
        openedInfoOut, startPos, dopEnabled, nextDopEnabled);
}

bool FilePlaybackFeeder::startWithConfigure(
    const char* path, const char* nextPath, const std::function<bool(const AudioFileInfo&, FileFeederTarget*)>& onConfigure, AudioFileInfo* openedInfoOut, FileFeederStart startPos, bool dopEnabled, bool nextDopEnabled) {
    stop();
    if (path == nullptr || path[0] == '\0' || !onConfigure) return false;
    {
        std::lock_guard<std::mutex> lock(mStreamMu);
        mDoPEnabled = dopEnabled;
        if (!mStream.open(path, false, dopEnabled) || mStream.currentInfo() == nullptr) return false;
        const AudioFileInfo openedInfo = *mStream.currentInfo();
        uint64_t actualFrame = std::min(startPos.frame, openedInfo.totalFrames);
        if (actualFrame > 0 && !mStream.seekToFrame(actualFrame)) {
            mStream.close();
            if (!mStream.open(path, false, dopEnabled) || mStream.currentInfo() == nullptr) return false;
            actualFrame = 0;
        }
        FileFeederTarget target{};
        if (!onConfigure(openedInfo, &target) || (target.ingressRing == nullptr && target.egressRing == nullptr)) {
            mStream.close();
            return false;
        }
        if (nextPath != nullptr && nextPath[0] != '\0') (void)mStream.setNext(nextPath, false, nextDopEnabled);
        mTarget = target;
        if (mTarget.outBytesPerSample != 2 && mTarget.outBytesPerSample != 3 && mTarget.outBytesPerSample != 4) mTarget.outBytesPerSample = 4;
        writeSnapshot(&openedInfo, actualFrame, false);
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
    {
        FileFeederSnapshot next = mSnapshot.writerView();
        next.isDoP = false;
        mSnapshot.write(next);
    }
    std::lock_guard<std::mutex> lock(mStreamMu);
    mStream.close();
    mDoPEnabled = false;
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
    return mStream.setNext(path, false, mDoPEnabled);
}

bool FilePlaybackFeeder::setNext(const char* path, bool dopEnabled) {
    std::lock_guard<std::mutex> lock(mStreamMu);
    if (!mStream.isOpen()) {
        return false;
    }
    if (path == nullptr || path[0] == '\0') {
        mStream.clearNext();
        return true;
    }
    return mStream.setNext(path, false, dopEnabled);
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
    mGeneration.fetch_add(1, std::memory_order_acq_rel);
    const LoopQuiesce quiesce(*this);
    std::lock_guard<std::mutex> lock(mStreamMu);
    if (!mStream.isOpen()) {
        return false;
    }
    if (!mStream.seekToFrame(frame)) {
        return false;
    }
    if (onFlush) {
        onFlush();
    }
    writeSnapshot(mStream.currentInfo(), mStream.currentFrame(), false);
    {
        std::lock_guard<std::mutex> wlock(mWakeMu);
        mReachedEOF.store(false, std::memory_order_release);
        mFormatSwitchPending.store(false, std::memory_order_release);
    }
    mWakeCv.notify_all();
    return true;
}

bool FilePlaybackFeeder::reconfigure(
    const std::function<bool(const AudioFileInfo&, FileFeederTarget*)>& onReconfigure,
    bool dopEnabled) {
    if (!mActive.load(std::memory_order_acquire) || !onReconfigure) {
        return false;
    }
    mGeneration.fetch_add(1, std::memory_order_acq_rel);
    const LoopQuiesce quiesce(*this);

    bool ok = false;
    {
        std::lock_guard<std::mutex> lock(mStreamMu);
        if (mStream.isOpen() && mStream.currentInfo() != nullptr) {
            const AudioFileInfo currentInfo = *mStream.currentInfo();
            const bool isDSD = std::strncmp(currentInfo.codec, "DSD", 3) == 0;
            if (currentInfo.isDoP != dopEnabled && (currentInfo.isDoP || isDSD)) {
                return false;
            }
            const uint64_t playedFrame = mSnapshot.writerView().currentFrame;
            FileFeederTarget nextTarget = mTarget;
            if (onReconfigure(currentInfo, &nextTarget) &&
                (nextTarget.ingressRing != nullptr || nextTarget.egressRing != nullptr)) {
                if (nextTarget.outBytesPerSample != 2 &&
                    nextTarget.outBytesPerSample != 3 &&
                    nextTarget.outBytesPerSample != 4) {
                    nextTarget.outBytesPerSample = 4;
                }
                const bool needsSeek = currentInfo.totalFrames == 0 || playedFrame < currentInfo.totalFrames;
                if (needsSeek && !mStream.seekToFrame(playedFrame)) {
                    ok = false;
                } else {
                    mTarget = nextTarget;
                    mDoPEnabled = dopEnabled;
                    if (needsSeek) {
                        writeSnapshot(mStream.currentInfo(), mStream.currentFrame(), false);
                        mReachedEOF.store(false, std::memory_order_release);
                        mFormatSwitchPending.store(false, std::memory_order_release);
                    }
                    ok = true;
                }
            }
        }
    }

    return ok;
}

bool FilePlaybackFeeder::advanceAfterFormatSwitch(
    const std::function<bool(const AudioFileInfo&, FileFeederTarget*)>& onRetarget,
    bool dopEnabled) {
    mGeneration.fetch_add(1, std::memory_order_acq_rel);
    const LoopQuiesce quiesce(*this);
    std::lock_guard<std::mutex> lock(mStreamMu);
    if (!mStream.hasNext()) {
        return false;
    }
    if (!mStream.ensureNextDoPMode(dopEnabled)) {
        return false;
    }
    const AudioFileInfo* nextInfo = mStream.nextInfo();
    if (nextInfo == nullptr || (!dopEnabled && nextInfo->isDoP)) {
        return false;
    }
    const AudioFileInfo nextCopy = *nextInfo;
    FileFeederTarget nextTarget = mTarget;
    if (onRetarget && !onRetarget(nextCopy, &nextTarget)) {
        return false;
    }
    if (!mStream.advanceAfterFormatSwitch(dopEnabled)) {
        return false;
    }
    mTarget = nextTarget;
    mDoPEnabled = dopEnabled;
    if (mTarget.outBytesPerSample != 2 && mTarget.outBytesPerSample != 3 && mTarget.outBytesPerSample != 4) {
        mTarget.outBytesPerSample = 4;
    }
    writeSnapshot(mStream.currentInfo(), 0, false);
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
    FileFeederSnapshot snap{};
    if (!mSnapshot.tryRead(snap)) {
        snap = mSnapshot.read();
    }
    out->active = mActive.load(std::memory_order_acquire);
    out->paused = mPaused.load(std::memory_order_acquire);
    out->formatSwitchPending = mFormatSwitchPending.load(std::memory_order_acquire);
    out->reachedEOF = mReachedEOF.load(std::memory_order_acquire);
    out->sampleRate = snap.sampleRate;
    out->bitsPerSample = snap.bitsPerSample;
    out->channels = snap.channels;
    out->currentFrame = snap.currentFrame;
    out->totalFrames = snap.totalFrames;
    out->transitionGen = snap.transitionGen;
    out->peakL = mPeakL.load(std::memory_order_relaxed);
    out->peakR = mPeakR.load(std::memory_order_relaxed);
    out->isDoP = snap.isDoP;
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

} // namespace quantap::file
