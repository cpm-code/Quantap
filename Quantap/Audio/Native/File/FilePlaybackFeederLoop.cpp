#include "FilePlaybackFeeder.hpp"

#include "LockFreePCMRingBuffer.hpp"
#include "QuantapPCMWord.hpp"
#include "QuantapRTLog.h"

#include <algorithm>
#include <arm_neon.h>
#include <chrono>
#include <climits>
#include <cmath>
#include <cstdint>
#include <pthread.h>
#include <pthread/qos.h>
#include <vector>

namespace quantap::file {
namespace {

constexpr uint64_t kDecodeChunkFrames = 2048;
constexpr int kBackoffWaitMs = 4;
constexpr int kDrainPollWaitMs = 5;
constexpr int64_t kDrainMinTimeoutMs = 2500;
constexpr int64_t kDrainMaxTimeoutMs = 10000;
constexpr double kDrainTimeoutSlackMs = 1000.0;
constexpr double kMaxBufferSeconds = 0.60;
constexpr size_t kMinTargetFrames = 16384;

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

int64_t FilePlaybackFeeder::computeDSPDrainTimeoutMs(
    size_t dspTailFrames,
    size_t ingressBytes,
    size_t downstreamBytes,
    int32_t egressBpf,
    int32_t multiplier,
    uint32_t sampleRate) {
    const double sr = sampleRate > 0 ? static_cast<double>(sampleRate) : 44100.0;
    const double mult = static_cast<double>(std::max<int32_t>(1, multiplier));
    const double bpf = static_cast<double>(std::max<int32_t>(1, egressBpf));
    const double bufferedFrames = static_cast<double>(dspTailFrames) +
                                  (static_cast<double>(ingressBytes) / 8.0) +
                                  (static_cast<double>(downstreamBytes) / bpf) / mult;
    return std::clamp<int64_t>(
        static_cast<int64_t>(std::llround((bufferedFrames / sr) * 1000.0 + kDrainTimeoutSlackMs)),
        kDrainMinTimeoutMs,
        kDrainMaxTimeoutMs);
}

uint64_t FilePlaybackFeeder::computePlayedFrame(
    uint64_t decodedFrame,
    const FileFeederTarget& target,
    bool useIngress,
    int32_t outBpf) const {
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
    return decodedFrame > queuedSourceFrames ? (decodedFrame - queuedSourceFrames) : 0;
}

void FilePlaybackFeeder::updatePlayedFrame(
    uint64_t decodedFrame,
    const FileFeederTarget& target,
    bool useIngress,
    int32_t outBpf) {
    FileFeederSnapshot next = mSnapshot.writerView();
    next.currentFrame = computePlayedFrame(decodedFrame, target, useIngress, outBpf);
    mSnapshot.write(next);
}

void FilePlaybackFeeder::runLoop() {
    pthread_setname_np("Quantap.FileFeeder");
    (void)pthread_set_qos_class_self_np(QOS_CLASS_USER_INITIATED, 0);
    std::vector<int32_t> rawBuf;
    std::vector<int32_t> stereoBuf(kDecodeChunkFrames * 2);
    std::vector<uint8_t> packBuf(kDecodeChunkFrames * 8);
    bool loggedFirstWrite = false;
    bool drainingEOF = false;
    bool drainingFormatSwitch = false;
    bool dspTailPushed = false;
    size_t dspTailRemaining = 0;
    int64_t drainTimeoutMs = kDrainMinTimeoutMs;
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
                    dspTailRemaining = target.dspLeadFrames + target.dspLatencyFrames +
                                       static_cast<size_t>(std::max<int32_t>(512, target.dspBlockFrames));
                }
                drainTimeoutMs = computeDSPDrainTimeoutMs(
                    dspTailRemaining,
                    ring->availableBytes(),
                    downstreamBufferedBytes(target),
                    target.egressBytesPerFrame,
                    target.dspMultiplier,
                    sampleRate);
                std::vector<int32_t> zeros(std::min<size_t>(dspTailRemaining, kDecodeChunkFrames) * 2, 0);
                while (dspTailRemaining > 0 &&
                       !mStopRequested.load(std::memory_order_acquire) &&
                       !mReconfiguring.load(std::memory_order_acquire) &&
                       !mPaused.load(std::memory_order_acquire) &&
                       mGeneration.load(std::memory_order_acquire) == loopGen) {
                    const auto tailElapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                                                   std::chrono::steady_clock::now() - drainStart)
                                                   .count();
                    if (tailElapsedMs >= drainTimeoutMs) {
                        dspTailRemaining = 0;
                        break;
                    }
                    const size_t chunk = std::min<size_t>(dspTailRemaining, kDecodeChunkFrames);
                    const size_t nbytes = chunk * 8u;
                    if (shouldBackoffDSPIngress(target, ring)) {
                        waitForWake(kBackoffWaitMs);
                        continue;
                    }
                    const size_t want = (std::min(nbytes, ring->freeSpace()) / 8u) * 8u;
                    if (want == 0) {
                        waitForWake(kBackoffWaitMs);
                        continue;
                    }
                    const size_t w = ring->write(zeros.data(), want);
                    if (w > 0 && target.onIngressWrite) {
                        target.onIngressWrite(target.ingressRing);
                    }
                    dspTailRemaining -= (w / 8u);
                }
                if (mReconfiguring.load(std::memory_order_acquire) ||
                    mGeneration.load(std::memory_order_acquire) != loopGen) {
                    continue;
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
            const size_t minConsumeBytes =
                useIngress
                    ? (target.dspLeadFrames + static_cast<size_t>(std::max<int32_t>(1, target.dspBlockFrames))) * 8u
                    : 0;
            const bool ingressDrained = useIngress ? (ingressBytes < minConsumeBytes) : (ingressBytes == 0);
            const size_t downBytes = downstreamBufferedBytes(target);
            const auto elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                                       std::chrono::steady_clock::now() - drainStart)
                                       .count();
            if ((ingressDrained && downBytes == 0) || elapsedMs >= drainTimeoutMs) {
                FileFeederSnapshot next = mSnapshot.writerView();
                next.currentFrame = decodedFrame;
                mSnapshot.write(next);
                if (drainingFormatSwitch) {
                    mFormatSwitchPending.store(true, std::memory_order_release);
                    quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentDAC, "file-play format-switch-pending");
                    if (target.onFormatSwitchPending) {
                        target.onFormatSwitchPending();
                    }
                } else {
                    mReachedEOF.store(true, std::memory_order_release);
                    quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentDAC, "file-play eof");
                    if (target.onReachedEOF) {
                        target.onReachedEOF();
                    }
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
        if (useExternalPacing) {
            if (target.pacingRing != nullptr) {
                freeBytes = std::min(freeBytes, static_cast<LockFreePCMRingBuffer*>(target.pacingRing)->freeSpace());
            }
            if (target.secondaryPacingRing != nullptr) {
                freeBytes = std::min(
                    freeBytes, static_cast<LockFreePCMRingBuffer*>(target.secondaryPacingRing)->freeSpace());
            }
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
        AudioFileInfo decodedInfo{};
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
            // Defer publishing Track B metadata until after the ring write commits so readers never see torn state.
            if (mStream.currentInfo() != nullptr) {
                decodedInfo = *mStream.currentInfo();
            }
            decodedFrame = mStream.currentFrame();
        }

        if (mGeneration.load(std::memory_order_acquire) != loopGen ||
            mStopRequested.load(std::memory_order_acquire)) {
            if (res.gaplessTransition && !mStopRequested.load(std::memory_order_acquire)) {
                writeSnapshot(&decodedInfo, 0, true);
                if (target.onGaplessTransition) {
                    target.onGaplessTransition();
                }
            }
            continue;
        }

        if (res.framesRead > 0) {
            float pL = 0.0f;
            float pR = 0.0f;
            if (!decodedInfo.isDoP) {
                const int32_t* samples = stereoBuf.data();
                const uint64_t frames = res.framesRead;
                uint32x4_t accL = vdupq_n_u32(0);
                uint32x4_t accR = vdupq_n_u32(0);
                uint64_t f = 0;
                for (; f + 4 <= frames; f += 4) {
                    const int32x4x2_t z = vld2q_s32(samples + f * 2);
                    // Wrapping abs as uint32 preserves INT32_MIN magnitude (2147483648u).
                    accL = vmaxq_u32(accL, vreinterpretq_u32_s32(vabsq_s32(z.val[0])));
                    accR = vmaxq_u32(accR, vreinterpretq_u32_s32(vabsq_s32(z.val[1])));
                }
                uint32_t maxL = vmaxvq_u32(accL);
                uint32_t maxR = vmaxvq_u32(accR);
                for (; f < frames; ++f) {
                    const int32_t sl = samples[static_cast<size_t>(f) * 2 + 0];
                    const int32_t sr = samples[static_cast<size_t>(f) * 2 + 1];
                    const uint32_t ml = sl == quantap::pcm::kInt32Min ? quantap::pcm::kInt32FullScaleU : static_cast<uint32_t>(sl < 0 ? -sl : sl);
                    const uint32_t mr = sr == quantap::pcm::kInt32Min ? quantap::pcm::kInt32FullScaleU : static_cast<uint32_t>(sr < 0 ? -sr : sr);
                    if (ml > maxL) maxL = ml;
                    if (mr > maxR) maxR = mr;
                }
                pL = static_cast<float>(maxL) / quantap::pcm::kInt32FullScaleF;
                pR = static_cast<float>(maxR) / quantap::pcm::kInt32FullScaleF;
                updateAtomicMax(mPeakL, pL);
                updateAtomicMax(mPeakR, pR);
            }

            const size_t nbytes = static_cast<size_t>(res.framesRead) * static_cast<size_t>(outBpf);
            if (!loggedFirstWrite) {
                loggedFirstWrite = true;
                quantap_rt_log_notef_at(
                    quantapLogAmountGeneral,
                    quantapLogComponentFile,
                    "file-play first-write frames=%llu bytes=%zu ring=%s peak=%.4f/%.4f",
                    static_cast<unsigned long long>(res.framesRead),
                    nbytes,
                    useIngress ? "ingress" : "egress",
                    static_cast<double>(pL),
                    static_cast<double>(pR));
            }
            if (useIngress) {
                if (res.gaplessTransition && target.onGaplessIngressBoundary &&
                    !mReconfiguring.load(std::memory_order_acquire) &&
                    mGeneration.load(std::memory_order_acquire) == loopGen) {
                    const uint64_t boundaryByte = ring->totalWritten() + res.gaplessBoundaryOffset * 8u;
                    target.onGaplessIngressBoundary(boundaryByte);
                }
                const auto* src = reinterpret_cast<const uint8_t*>(stereoBuf.data());
                const size_t bpf = static_cast<size_t>(outBpf);
                size_t written = 0;
                while (written < nbytes &&
                       !mStopRequested.load(std::memory_order_acquire) &&
                       !mReconfiguring.load(std::memory_order_acquire) &&
                       mGeneration.load(std::memory_order_acquire) == loopGen) {
                    const size_t want = (std::min(nbytes - written, ring->freeSpace()) / bpf) * bpf;
                    const size_t chunk = want > 0 ? ring->write(src + written, want) : 0;
                    if (chunk > 0) {
                        written += chunk;
                        if (target.onIngressWrite) {
                            target.onIngressWrite(target.ingressRing);
                        }
                    } else {
                        waitForWriteSpaceOrUnpause(kBackoffWaitMs);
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
                           !mReconfiguring.load(std::memory_order_acquire) &&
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
                            waitForWriteSpaceOrUnpause(kBackoffWaitMs);
                        }
                    }
                }
            }
            const uint64_t played = computePlayedFrame(decodedFrame, target, useIngress, outBpf);
            if (!mReconfiguring.load(std::memory_order_acquire) &&
                mGeneration.load(std::memory_order_acquire) == loopGen) {
                writeSnapshot(&decodedInfo, played, res.gaplessTransition);
            }
        }

        if (mReconfiguring.load(std::memory_order_acquire) ||
            mGeneration.load(std::memory_order_acquire) != loopGen) {
            if (res.gaplessTransition && !mStopRequested.load(std::memory_order_acquire)) {
                writeSnapshot(&decodedInfo, 0, true);
                if (target.onGaplessTransition) {
                    target.onGaplessTransition();
                }
            }
            continue;
        }

        if (res.gaplessTransition) {
            if (res.framesRead == 0) {
                if (useIngress && target.onGaplessIngressBoundary) {
                    target.onGaplessIngressBoundary(ring->totalWritten());
                }
                writeSnapshot(&decodedInfo, decodedFrame, true);
            }
            quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentDAC, "file-play gapless-transition");
            if (target.onGaplessTransition) {
                target.onGaplessTransition();
            }
        }
        if (res.formatSwitchPending) {
            if (target.waitForDrainBeforeEOF) {
                drainingFormatSwitch = true;
                dspTailPushed = false;
                drainTimeoutMs = kDrainMinTimeoutMs;
                drainGen = loopGen;
                drainStart = std::chrono::steady_clock::now();
            } else {
                mFormatSwitchPending.store(true, std::memory_order_release);
                quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentDAC, "file-play format-switch-pending");
                if (target.onFormatSwitchPending) {
                    target.onFormatSwitchPending();
                }
            }
        }
        if (res.reachedEOF) {
            if (target.waitForDrainBeforeEOF) {
                drainingEOF = true;
                dspTailPushed = false;
                drainTimeoutMs = kDrainMinTimeoutMs;
                drainGen = loopGen;
                drainStart = std::chrono::steady_clock::now();
            } else {
                mReachedEOF.store(true, std::memory_order_release);
                quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentDAC, "file-play eof");
                if (target.onReachedEOF) {
                    target.onReachedEOF();
                }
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
