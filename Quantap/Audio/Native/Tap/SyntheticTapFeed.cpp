#include "SyntheticTapFeed.h"

#include "AudioDeadlinePolicy.h"
#include "QuantapThreadPolicy.hpp"
#include "SyntheticPatternBridge.h"
#include "TapGridBins.h"
#include "TapPath.h"

#include <CoreAudio/CoreAudioTypes.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <mach/mach_time.h>
#include <memory>
#include <new>
#include <pthread.h>

namespace {

struct PlanarStereoABL {
    UInt32 mNumberBuffers;
    AudioBuffer mBuffers[2];
};

uint64_t nanosToMachAbs(uint64_t ns) {
    static const mach_timebase_info_data_t kTimebase = [] {
        mach_timebase_info_data_t tb = {0, 0};
        (void)mach_timebase_info(&tb);
        return tb;
    }();
    if (kTimebase.numer == 0) return ns;
    return static_cast<uint64_t>((static_cast<__uint128_t>(ns) * kTimebase.denom) / kTimebase.numer);
}

} // namespace

struct QuantapSyntheticTapFeed {
    std::unique_ptr<float[]> loopL;
    std::unique_ptr<float[]> loopR;
    std::unique_ptr<float[]> wrapL;
    std::unique_ptr<float[]> wrapR;
    PlanarStereoABL abl{};
    int32_t maxLoopFrames = 0;
    int32_t maxCallbackFrames = 0;
    int32_t loopFrames = 0;
    int32_t readPos = 0;
    int32_t framesPerCallback = 0;
    double sampleRate = 0;
    QuantapTapPath* path = nullptr;
    std::atomic<bool> stop{false};
    std::atomic<bool> running{false};
    std::atomic<bool> loaded{false};
    std::atomic<uint64_t> framesPushed{0};
    int manual = 0;
    pthread_t thread{};
    int threadLive = 0;

    ~QuantapSyntheticTapFeed() {
        quantap_synthetic_tap_feed_stop(this);
    }
};

namespace {

int32_t pushOne(QuantapSyntheticTapFeed& feed) QUANTAP_RT {
    if (feed.path == nullptr || feed.loopFrames <= 0 || feed.framesPerCallback <= 0) {
        return 0;
    }
    const int32_t n = feed.framesPerCallback;
    const float* loopLPtr = feed.loopL.get();
    const float* loopRPtr = feed.loopR.get();
    float* wrapLPtr = feed.wrapL.get();
    float* wrapRPtr = feed.wrapR.get();
    const float* srcL = nullptr;
    const float* srcR = nullptr;
    if (feed.readPos + n <= feed.loopFrames) {
        srcL = loopLPtr + feed.readPos;
        srcR = loopRPtr + feed.readPos;
        feed.readPos += n;
        if (feed.readPos >= feed.loopFrames) {
            feed.readPos = 0;
        }
    } else {
        int32_t rem = n;
        int32_t dstOff = 0;
        int32_t pos = feed.readPos;
        while (rem > 0) {
            const int32_t chunk = std::min(rem, feed.loopFrames - pos);
            std::memcpy(wrapLPtr + dstOff, loopLPtr + pos, static_cast<size_t>(chunk) * sizeof(float));
            std::memcpy(wrapRPtr + dstOff, loopRPtr + pos, static_cast<size_t>(chunk) * sizeof(float));
            dstOff += chunk;
            rem -= chunk;
            pos += chunk;
            if (pos >= feed.loopFrames) {
                pos = 0;
            }
        }
        feed.readPos = pos;
        srcL = wrapLPtr;
        srcR = wrapRPtr;
    }
    const UInt32 byteSize = static_cast<UInt32>(n) * static_cast<UInt32>(sizeof(float));
    feed.abl.mNumberBuffers = 2;
    feed.abl.mBuffers[0].mNumberChannels = 1;
    feed.abl.mBuffers[0].mDataByteSize = byteSize;
    feed.abl.mBuffers[0].mData = const_cast<float*>(srcL);
    feed.abl.mBuffers[1].mNumberChannels = 1;
    feed.abl.mBuffers[1].mDataByteSize = byteSize;
    feed.abl.mBuffers[1].mData = const_cast<float*>(srcR);
    quantap_tap_path_on_buffer(feed.path, reinterpret_cast<const AudioBufferList*>(&feed.abl), 1);
    feed.framesPushed.fetch_add(static_cast<uint64_t>(n), std::memory_order_relaxed);
    return n;
}

void* synthFeedMain(void* ctx) {
    auto* feed = static_cast<QuantapSyntheticTapFeed*>(ctx);
    pthread_setname_np("Quantap.SyntheticTap");
    (void)quantap_prefer_feeder();
    const double periodNsF = (static_cast<double>(feed->framesPerCallback) / feed->sampleRate) * 1.0e9;
    const uint64_t periodAbs = std::max<uint64_t>(1, nanosToMachAbs(static_cast<uint64_t>(std::llround(periodNsF))));
    uint64_t deadline = mach_absolute_time();
    while (!feed->stop.load(std::memory_order_acquire)) {
        (void)pushOne(*feed);
        const uint64_t now = mach_absolute_time();
        deadline = synthFeedNextDeadline(deadline, now, periodAbs);
        if (!feed->stop.load(std::memory_order_relaxed)) {
            // Paces a synthetic IOProc clock: the deadline is the event.
            (void)mach_wait_until(deadline);
        }
    }
    return nullptr;
}

} // namespace

extern "C" {

QuantapSyntheticTapFeed* quantap_synthetic_tap_feed_create(int32_t maxLoopFrames, int32_t maxCallbackFrames) {
    if (maxLoopFrames <= 0 || maxCallbackFrames <= 0) return nullptr;
    auto feed = std::unique_ptr<QuantapSyntheticTapFeed>(new (std::nothrow) QuantapSyntheticTapFeed());
    if (!feed) return nullptr;
    feed->maxLoopFrames = maxLoopFrames;
    feed->maxCallbackFrames = maxCallbackFrames;
    feed->loopL.reset(new (std::nothrow) float[static_cast<size_t>(maxLoopFrames)]);
    feed->loopR.reset(new (std::nothrow) float[static_cast<size_t>(maxLoopFrames)]);
    feed->wrapL.reset(new (std::nothrow) float[static_cast<size_t>(maxCallbackFrames)]);
    feed->wrapR.reset(new (std::nothrow) float[static_cast<size_t>(maxCallbackFrames)]);
    if (!feed->loopL || !feed->loopR || !feed->wrapL || !feed->wrapR) {
        return nullptr;
    }
    return feed.release();
}

void quantap_synthetic_tap_feed_destroy(QuantapSyntheticTapFeed* feed) {
    auto owned = std::unique_ptr<QuantapSyntheticTapFeed>(feed);
}

void quantap_synthetic_tap_feed_stop(QuantapSyntheticTapFeed* feed) {
    if (feed == nullptr) return;
    if (!feed->running.load(std::memory_order_acquire)) return;
    feed->stop.store(true, std::memory_order_release);
    if (feed->threadLive != 0) {
        pthread_join(feed->thread, nullptr);
        feed->threadLive = 0;
    }
    feed->manual = 0;
    feed->running.store(false, std::memory_order_release);
    feed->path = nullptr;
}

int32_t quantap_synthetic_tap_feed_load(
    QuantapSyntheticTapFeed* feed,
    const float* left,
    const float* right,
    int32_t frames) {
    if (feed == nullptr || left == nullptr || right == nullptr) return 0;
    if (feed->running.load(std::memory_order_acquire)) return 0;
    if (frames <= 0 || frames > feed->maxLoopFrames) return 0;
    std::memcpy(feed->loopL.get(), left, static_cast<size_t>(frames) * sizeof(float));
    std::memcpy(feed->loopR.get(), right, static_cast<size_t>(frames) * sizeof(float));
    feed->loopFrames = frames;
    feed->readPos = 0;
    feed->loaded.store(true, std::memory_order_release);
    return 1;
}

int32_t quantap_synthetic_tap_feed_start(
    QuantapSyntheticTapFeed* feed,
    QuantapTapPath* path,
    double sampleRate,
    int32_t framesPerCallback,
    int32_t manual) {
    if (feed == nullptr || path == nullptr) return 0;
    if (feed->running.load(std::memory_order_acquire)) return 0;
    if (!feed->loaded.load(std::memory_order_acquire) || feed->loopFrames <= 0) return 0;
    if (!std::isfinite(sampleRate) || sampleRate < quantap_pcm_min_rate()) return 0;
    if (framesPerCallback <= 0 || framesPerCallback > feed->maxCallbackFrames) return 0;
    feed->path = path;
    feed->sampleRate = sampleRate;
    feed->framesPerCallback = framesPerCallback;
    feed->readPos = 0;
    feed->manual = manual != 0 ? 1 : 0;
    feed->framesPushed.store(0, std::memory_order_relaxed);
    feed->stop.store(false, std::memory_order_release);
    feed->running.store(true, std::memory_order_release);
    if (feed->manual != 0) {
        return 1;
    }
    if (pthread_create(&feed->thread, nullptr, synthFeedMain, feed) != 0) {
        feed->running.store(false, std::memory_order_release);
        feed->path = nullptr;
        return 0;
    }
    feed->threadLive = 1;
    return 1;
}

int32_t quantap_synthetic_tap_feed_step_manual(QuantapSyntheticTapFeed* feed) {
    if (feed == nullptr) return 0;
    if (!feed->running.load(std::memory_order_acquire) || feed->manual == 0) return 0;
    return pushOne(*feed);
}

uint64_t quantap_synthetic_tap_feed_frames_pushed(const QuantapSyntheticTapFeed* feed) {
    if (feed == nullptr) return 0;
    return feed->framesPushed.load(std::memory_order_relaxed);
}

uint64_t synthFeedNextDeadline(uint64_t deadline, uint64_t now, uint64_t period) {
    const uint64_t advanced = deadline + period;
    if (now > advanced + 2 * period) {
        return now + period;
    }
    return advanced;
}

const char* quantap_synthetic_stereo_bit_test_label(int32_t stereo) {
    return stereo == quantapSyntheticStereoModeDecorrelated ? "L!=R" : "L=R";
}

void quantap_synthetic_generator_init(
    int32_t depthBits,
    double sampleRate,
    int32_t stereo,
    const int32_t* cycle,
    int32_t cycleLen,
    QuantapSyntheticTestPatternGenerator* out) {
    if (out == nullptr) return;
    *out = QuantapSyntheticTestPatternGenerator{};
    out->depthValue = depthBits;
    out->sampleRateValue = sampleRate;
    out->stereoValue = stereo;
    out->cursorValue = 0;
    if (cycle != nullptr && cycleLen > 0) {
        const int n = std::min(static_cast<int>(cycleLen), static_cast<int>(quantapSyntheticCycleCap));
        std::memcpy(out->cycleBuf, cycle, static_cast<size_t>(n) * sizeof(int32_t));
        std::memcpy(out->cycleRightBuf, cycle, static_cast<size_t>(n) * sizeof(int32_t));
        out->cycleCount = n;
        out->cycleRightCount = n;
        return;
    }
    out->cycleCount = quantap_synthetic_rme_cycle(
        depthBits, 0, out->cycleBuf, quantapSyntheticCycleCap);
    out->cycleRightCount = quantap_synthetic_rme_cycle(
        depthBits, 1, out->cycleRightBuf, quantapSyntheticCycleCap);
}

void quantap_synthetic_generator_reset(QuantapSyntheticTestPatternGenerator* gen) {
    if (gen == nullptr) return;
    gen->cursorValue = 0;
}

int32_t quantap_synthetic_generator_next_packed(
    QuantapSyntheticTestPatternGenerator* gen,
    int32_t frames,
    uint8_t* dest,
    int32_t destCap) {
    if (gen == nullptr || dest == nullptr || frames <= 0 || destCap <= 0) return 0;
    const int bpp = gen->depthValue / 8;
    if (bpp <= 0) return 0;
    const int n = static_cast<int>(frames);
    const int need = n * 2 * bpp;
    if (need > destCap) return 0;
    int cursor = static_cast<int>(gen->cursorValue);
    const int decorrelated = gen->stereoValue == quantapSyntheticStereoModeDecorrelated ? 1 : 0;
    quantap_synthetic_fill_packed(
        gen->cycleBuf,
        gen->cycleCount,
        gen->cycleRightBuf,
        gen->cycleRightCount,
        decorrelated,
        gen->depthValue,
        n,
        &cursor,
        dest);
    gen->cursorValue = cursor;
    return need;
}

int32_t quantap_synthetic_generator_next_integer(
    QuantapSyntheticTestPatternGenerator* gen,
    int32_t frames,
    int32_t* dest,
    int32_t destCap) {
    if (gen == nullptr || dest == nullptr || frames <= 0 || destCap <= 0) return 0;
    const int n = static_cast<int>(frames);
    const int need = n * 2;
    if (need > destCap) return 0;
    const int countL = gen->cycleCount;
    const int countR = gen->cycleRightCount;
    if (countL <= 0) return 0;
    const int decorrelated = gen->stereoValue == quantapSyntheticStereoModeDecorrelated ? 1 : 0;
    if (decorrelated && countR <= 0) return 0;
    int cursor = static_cast<int>(gen->cursorValue);
    for (int i = 0; i < n; ++i) {
        const int32_t left = gen->cycleBuf[cursor % countL];
        const int32_t right = decorrelated ? gen->cycleRightBuf[cursor % countR] : left;
        ++cursor;
        dest[i * 2] = left;
        dest[i * 2 + 1] = right;
    }
    gen->cursorValue = cursor;
    return need;
}

} // extern "C"
