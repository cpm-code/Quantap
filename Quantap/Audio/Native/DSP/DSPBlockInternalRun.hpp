#pragma once

#include "AudioTimingAcc.hpp"
#include "QuantapHeap.hpp"
#include "RTHandoff.hpp"

#include <condition_variable>
#include <cstdlib>
#include <memory>
#include <mutex>

template <typename Sample>
struct FrameDelay {
    int cap = 0;
    int w = 0;
    std::vector<Sample> storage;
    void reset(int delayFrames, int blockFrames) {
        cap = std::max(delayFrames, 0) + std::max(blockFrames, 1);
        storage.assign((size_t)cap * 2, Sample{});
        w = 0;
    }
    void clear() {
        w = 0;
        std::fill(storage.begin(), storage.end(), Sample{});
    }
    void swapFrom(FrameDelay& o) {
        std::swap(cap, o.cap);
        std::swap(w, o.w);
        storage.swap(o.storage);
    }
    void push(const Sample* src, int frames) {
        if (cap <= 0 || frames <= 0 || src == nullptr) return;
        int remaining = frames;
        const Sample* p = src;
        while (remaining > 0) {
            int chunk = std::min(remaining, cap - w);
            memcpy(storage.data() + w * 2, p, (size_t)chunk * 2 * sizeof(Sample));
            w += chunk;
            if (w >= cap) w = 0;
            p += chunk * 2;
            remaining -= chunk;
        }
    }
    void read(Sample* dest, int frames, int delayFrames) {
        int n = std::max(frames, 0);
        if (n <= 0 || dest == nullptr) return;
        // Read from zero-initialized storage at full `delayFrames` during warm-up rather than clamping to `filled`.
        int usable = std::min(std::max(delayFrames, 0), std::max(cap - n, 0));
        int readAt = w - usable - n;
        while (readAt < 0) readAt += cap;
        int remaining = n;
        Sample* d = dest;
        while (remaining > 0) {
            int chunk = std::min(remaining, cap - readAt);
            memcpy(d, storage.data() + readAt * 2, (size_t)chunk * 2 * sizeof(Sample));
            readAt += chunk;
            if (readAt >= cap) readAt = 0;
            d += chunk * 2;
            remaining -= chunk;
        }
    }
};

using FloatDelay = FrameDelay<float>;
using WordDelay = FrameDelay<int32_t>;

struct PlanarDoubleDelay {
    int cap = 0;
    int w = 0;
    std::vector<double> storageL;
    std::vector<double> storageR;
    void reset(int delayFrames, int blockOutFrames) {
        cap = std::max(delayFrames, 0) + std::max(blockOutFrames, 1);
        storageL.assign((size_t)cap, 0.0);
        storageR.assign((size_t)cap, 0.0);
        w = 0;
    }
    void clear() {
        w = 0;
        std::fill(storageL.begin(), storageL.end(), 0.0);
        std::fill(storageR.begin(), storageR.end(), 0.0);
    }
    void swapFrom(PlanarDoubleDelay& o) {
        std::swap(cap, o.cap);
        std::swap(w, o.w);
        storageL.swap(o.storageL);
        storageR.swap(o.storageR);
    }
    void push(const double* srcL, const double* srcR, int frames) QUANTAP_RT {
        if (cap <= 0 || frames <= 0 || srcL == nullptr || srcR == nullptr) return;
        int remaining = frames;
        int offset = 0;
        while (remaining > 0) {
            int chunk = std::min(remaining, cap - w);
            memcpy(storageL.data() + w, srcL + offset, (size_t)chunk * sizeof(double));
            memcpy(storageR.data() + w, srcR + offset, (size_t)chunk * sizeof(double));
            w += chunk;
            if (w >= cap) w = 0;
            offset += chunk;
            remaining -= chunk;
        }
    }
    void read(double* destL, double* destR, int frames, int delayFrames) QUANTAP_RT {
        int n = std::max(frames, 0);
        if (n <= 0 || destL == nullptr || destR == nullptr) return;
        int usable = std::min(std::max(delayFrames, 0), std::max(cap - n, 0));
        int readAt = w - usable - n;
        while (readAt < 0) readAt += cap;
        int remaining = n;
        int offset = 0;
        while (remaining > 0) {
            int chunk = std::min(remaining, cap - readAt);
            memcpy(destL + offset, storageL.data() + readAt, (size_t)chunk * sizeof(double));
            memcpy(destR + offset, storageR.data() + readAt, (size_t)chunk * sizeof(double));
            readAt += chunk;
            if (readAt >= cap) readAt = 0;
            offset += chunk;
            remaining -= chunk;
        }
    }
};

struct LaneDither : quantap::HPTPDF {
    constexpr LaneDither() : HPTPDF(QUANTAP_DSP_LANE_DITHER_SEED) {}
};

struct ChromeSlot {
    std::vector<double> outL, outR;
    std::vector<float> tone;
    std::vector<float> hold;
    std::vector<float> dry;
    std::vector<uint8_t> packed;
    QuantapDSPChrome view{};
};

/// Control-staged rate bundle swapped lock-free on the run thread and retired back to control.
struct RateBundle {
    static constexpr int kCrossoverTaps = 255;
    double rate = 0;
    double xo[kCrossoverTaps] = {};
    bool explicitCrossover = false;
    /// Owned until the tone EQ takes it.
    std::unique_ptr<ToneStage> tone;
};

struct QuantapDSPRun {
    pthread_t thread{};
    std::atomic<int> started{0};
    std::atomic<int> running{0};
    std::atomic<int> cancel{0};
    std::atomic<int> reset{0};
    std::atomic<int> ingest{1};
    std::atomic<int> toneAB{0};
    std::atomic<int> solo{0};
    std::atomic<int> crossfeed{0};
    std::atomic<int> binaural{0};
    std::atomic<uint64_t> loudness{0};
    std::atomic<int> compareCrossfeed{-1};
    std::atomic<int> dither{0};
    std::atomic<int> outputBits{24};
    std::atomic<uint64_t> ceilingBits{0};
    std::atomic<uint64_t> ceilingEpoch{0};
    std::atomic<int> abHold{0};
    std::atomic<int> holdArmed{0};
    std::atomic<int> holdDry{0};
    std::atomic<int> hearCompare{0};
    std::atomic<int> packedBpf{6};
    /// Minimum unread frames retained on `ingressRing` as pre-roll (0 when fanout holds pre-roll).
    std::atomic<int> egressLeadFrames{0};
    std::atomic<int> packedCeiling{0};
    alignas(kQuantapCacheLineBytes) std::atomic<float> peakL{0};
    std::atomic<float> peakR{0};
    std::atomic<float> peakHeldL{0};
    std::atomic<float> peakHeldR{0};
    std::atomic<int> peakNoted{0};
    /// Short output peaks, one meter tick each. The card drains these the way Source drains ingress.
    static constexpr int kMeterWindowCap = 64;
    struct MeterWindow {
        float l = 0;
        float r = 0;
    };
    MeterWindow meterWindows[kMeterWindowCap]{};
    alignas(kQuantapCacheLineBytes) std::atomic<uint32_t> meterWrite{0};
    alignas(kQuantapCacheLineBytes) std::atomic<uint32_t> meterRead{0};
    std::atomic<uint32_t> meterEpoch{0};
    uint32_t meterSeenEpoch = 0;
    std::atomic<int> meterWindowsLive{0};
    std::atomic<float> meterHoldL{0};
    std::atomic<float> meterHoldR{0};
    alignas(kQuantapCacheLineBytes) std::atomic<uint64_t> tapFrames{0};
    std::atomic<uint64_t> diagBlocks{0};
    std::atomic<uint64_t> diagEgressBytes{0};
    std::atomic<uint64_t> diagEgressGated{0};
    std::atomic<uint64_t> diagEgressMiss{0};
    std::atomic<uint64_t> diagIngressStarve{0};
    uint64_t ingressFedNs = 0;
    uint64_t ingressStarveNotedNs = 0;
    std::atomic<uint64_t> diagResetDiscard{0};
    std::atomic<uint64_t> diagIngestOff{0};
    std::atomic<uint64_t> diagResetRequests{0};
    std::atomic<uint64_t> diagIngestOffWipes{0};
    QuantapDSPBlock* block = nullptr;
    /// `seq_cst` Dekker pair with `compareBusy` so control never retires a compare block in use by the run thread.
    std::atomic<QuantapDSPBlock*> compare{nullptr};
    alignas(kQuantapCacheLineBytes) std::atomic<int> compareBusy{0};
    QuantapWake compareIdle;
    std::atomic<int> compareWaiters{0};
    /// ABA guard so a new block allocated at a retired block's address still triggers reset.
    std::atomic<uint32_t> compareEpoch{0};
    std::atomic<int> comparePadA{0};
    std::atomic<int> comparePadB{0};
    std::atomic<double> compareGainB{1.0};
    std::atomic<int> compareNeed{0};
    std::atomic<int> compareBypass{0};
    std::atomic<LockFreePCMRingBuffer*> ingressRing{nullptr};
    std::atomic<LockFreePCMRingBuffer*> egressRing{nullptr};
    /// Egress ring generation this run writes under (0 = untagged).
    std::atomic<uint32_t> egressGen{0};
    /// Acknowledged into `ringsSeen` at loop top before ring loads so control knows old rings are quiescent.
    std::atomic<uint64_t> ringsEpoch{0};
    std::atomic<uint64_t> ringsSeen{0};
    QuantapWake wake;
    /// Analyser chrome drains. Destroy waits until this is 0.
    std::atomic<int> readers{0};
    std::atomic<int> readerWaiters{0};
    std::mutex readerMutex;
    std::condition_variable readerCv;
    static constexpr int kChromeSlots = 8;
    ChromeSlot slots[kChromeSlots];
    alignas(kQuantapCacheLineBytes) std::atomic<uint32_t> chromeWrite{0};
    alignas(kQuantapCacheLineBytes) std::atomic<uint32_t> chromeRead{0};
    /// Bitmask of armed spectrum feeds (`quantapDSPChromeMask*`). Snapshots are not copied when 0.
    std::atomic<uint32_t> chromeMask{0};
    /// 1 while the worker is about to wait for ingress. The pack thread signals then.
    alignas(kQuantapCacheLineBytes) std::atomic<int> asleep{0};
    /// Compare (B) blocks queue like A's, so the Analyser sees every B block.
    ChromeSlot compareSlots[kChromeSlots];
    alignas(kQuantapCacheLineBytes) std::atomic<uint32_t> compareWrite{0};
    alignas(kQuantapCacheLineBytes) std::atomic<uint32_t> compareRead{0};
    std::atomic<int> compareChromeOn{0};
    RTMailbox<RateBundle> rateBox;
    /// Taken but not yet applied: the tone EQ had no retire room this block.
    RateBundle* heldRate = nullptr;
    RTMailbox<FloatDelay> tapDelayBox;
    RTMailbox<FloatDelay> dryDelayBox;
    RTMailbox<WordDelay> dryWordsDelayBox;
    RTMailbox<PlanarDoubleDelay> egressDelayABox;
    RTMailbox<PlanarDoubleDelay> egressDelayBBox;
    QuantapToneEQ* attachedTone = nullptr;
    int lane = 0;
    int lanePrimed = 0;
    uint64_t holdMeterBlock = 0;
    LaneDither laneDither;
    FloatDelay tapDelay;
    /// Pre-PEQ TAP delayed like `tapDelay` (the Analyser's original Source).
    FloatDelay dryDelay;
    WordDelay dryWordsDelay;
    PlanarDoubleDelay egressDelayA;
    int egressDelayAFill = 0;
    PlanarDoubleDelay egressDelayB;
    std::atomic<int> holdDelay{0};
    std::atomic<int> dryHoldDelay{0};
    uint64_t seenCeiling = 0;
    uint64_t seenCompareCeiling = 0;
    uint64_t compareFrames = 0;
    void* seenCompare = nullptr;
    uint32_t seenCompareEpoch = 0;
    std::atomic<float> lastTonePeak{0};
    std::atomic<float> lastDeltaPeak{0};
    std::atomic<float> lastLimitGain{1};
    std::atomic<float> lastOutGainL{1};
    std::atomic<float> lastOutGainR{1};
    std::atomic<int> lastOutGainActive{0};
    std::atomic<float> lastLimitTruePeakIn{0};
    std::atomic<int32_t> lastLimitOversampling{0};
    std::atomic<double> lastLimitDetectionRate{0};
    std::atomic<int32_t> lastLoudnessActive{0};
    std::atomic<int32_t> lastPEQDelaySamples{0};
    std::atomic<int32_t> lastLimitDelaySamples{0};
    std::atomic<double> lastTapRate{0};
    std::atomic<double> lastPipeRate{0};
    std::atomic<uint64_t> lastWidenNs{0};
    std::atomic<uint64_t> lastPEQNs{0};
    std::atomic<uint64_t> lastXfeedNs{0};
    std::atomic<uint64_t> lastRenderNs{0};
    std::atomic<uint64_t> lastLimitNs{0};
    std::atomic<uint64_t> lastPackNs{0};
    std::atomic<uint64_t> lastTotalNs{0};
    std::atomic<uint64_t> lastCompareFrames{0};
    std::atomic<int> lastLaneHold{0};
    std::atomic<int> lastLaneCompare{0};
    std::atomic<int> lastCompareReady{0};
    std::atomic<int> lastBlockFrames{0};
    std::atomic<int> lastOutputBits{0};
    QuantapTimingAcc timing;
};

inline void dspRunCompareDone(QuantapDSPRun* run) QUANTAP_RT {
    run->compareBusy.store(0, std::memory_order_seq_cst);
    if (run->compareWaiters.load(std::memory_order_seq_cst) != 0) run->compareIdle.signal();
}

inline void dspRunAckRingsRT(QuantapDSPRun* run) QUANTAP_RT {
    uint64_t e = run->ringsEpoch.load(std::memory_order_seq_cst);
    if (e == run->ringsSeen.load(std::memory_order_relaxed)) return;
    run->ringsSeen.store(e, std::memory_order_seq_cst);
    if (run->compareWaiters.load(std::memory_order_seq_cst) != 0) run->compareIdle.signal();
}

/// Ingest off: drop queued input. Counts only wipes that discarded bytes (`ioff+`).
inline void dspRunIngestOffWipeRT(QuantapDSPRun* run, LockFreePCMRingBuffer* ring) QUANTAP_RT {
    if (ring->availableBytes() == 0) return;
    ring->wipe();
    run->diagIngestOffWipes.fetch_add(1, std::memory_order_relaxed);
}

void quantap_dsp_run_wait_readers(QuantapDSPRun* run);
void dspRunQuiesceKick(QuantapDSPRun* run);
void* runMain(void* arg);
void dspRunApplyHandoffsRT(QuantapDSPRun* run, QuantapDSPBlock* b, bool didReset) QUANTAP_RT;
int dspRunMeterPop(QuantapDSPRun* run, float* l, float* r);
void dspRunClearMeterWindows(QuantapDSPRun* run);
void dspRunAttachTones(QuantapDSPRun* run);
void dspRunDetachTones(QuantapDSPRun* run);
void dspRunPublishCompareChromeRT(
    QuantapDSPRun* run,
    const QuantapDSPBlock* cmp,
    const double* outL = nullptr,
    const double* outR = nullptr,
    double gainB = 1.0) QUANTAP_RT;
void dspRunNoteDisplay(QuantapDSPRun* run, const QuantapDSPChrome& src) QUANTAP_RT;
void dspRunNoteTimingRT(QuantapDSPRun* run, QuantapDSPBlock* b, QuantapDSPNanos* nanos, uint64_t totalNs, int64_t inFrames) QUANTAP_RT;
void dspRunPublishBlockChromeRT(
    QuantapDSPRun* run,
    QuantapDSPBlock* b,
    const double* effAL,
    const double* effAR,
    const QuantapDSPNanos& nanos,
    float pL,
    float pR,
    float* tone,
    float* holdFloat,
    float* dryHold,
    uint8_t* packed,
    int frames,
    int container,
    int toneOn,
    int chromeOn,
    int meterTap,
    int lane,
    QuantapDSPBlock* cmp,
    int compareNeed,
    uint64_t totalNs) QUANTAP_RT;

inline int dspChromeSlotPeek(
    const std::atomic<uint32_t>& read,
    const std::atomic<uint32_t>& write,
    const ChromeSlot* slots,
    QuantapDSPChrome* chrome) {
    const uint32_t r = read.load(std::memory_order_relaxed);
    const uint32_t w = write.load(std::memory_order_acquire);
    if (r == w) return 0;
    *chrome = slots[r % (uint32_t)QuantapDSPRun::kChromeSlots].view;
    return 1;
}

inline void dspChromeSlotPop(
    std::atomic<uint32_t>& read,
    const std::atomic<uint32_t>& write) {
    const uint32_t r = read.load(std::memory_order_relaxed);
    const uint32_t w = write.load(std::memory_order_acquire);
    if (r != w) read.store(r + 1, std::memory_order_release);
}

inline void dspRunSetHoldArmed(QuantapDSPRun* run, int armed) {
    if (run == nullptr) return;
    run->holdArmed.store(armed != 0 ? 1 : 0, std::memory_order_release);
}

inline void dspRunSetDryHoldDelay(QuantapDSPRun* run, int delayFrames) {
    if (run == nullptr) return;
    const int delay = std::max(delayFrames, 0);
    run->dryHoldDelay.store(delay, std::memory_order_release);
    const int block = run->block != nullptr ? run->block->blockFrames : 4096;
    if (!run->started) {
        run->dryDelay.reset(delay, block);
        run->dryWordsDelay.reset(delay, block);
        return;
    }
    auto stagedDry = std::make_unique<FloatDelay>();
    stagedDry->reset(delay, block);
    auto stagedDryWords = std::make_unique<WordDelay>();
    stagedDryWords->reset(delay, block);
    run->dryDelayBox.post(stagedDry.release());
    run->dryWordsDelayBox.post(stagedDryWords.release());
    run->wake.signal();
}

/// One contiguous, zeroed, prefaulted block holds every per-block buffer the DSP thread
/// uses, sized once for the block and output frame counts; allocation failure fails closed.
struct RunScratch {
    int32_t* words = nullptr;
    int32_t* dryWords = nullptr;
    float *tone = nullptr, *holdFloat = nullptr, *dryIn = nullptr, *dryHold = nullptr;
    double *aL = nullptr, *aR = nullptr, *bL = nullptr, *bR = nullptr, *mixL = nullptr, *mixR = nullptr;
    uint8_t *packed = nullptr, *comparePacked = nullptr, *holdPacked = nullptr;
    QuantapHeapPtr<void> base;

    static size_t aligned(size_t bytes) { return (bytes + 63) & ~static_cast<size_t>(63); }

    bool carve(int blockFrames, int outFrames) {
        const size_t wordBytes = static_cast<size_t>(std::max(blockFrames, 0)) * 2 * sizeof(int32_t);
        const size_t floatBytes = static_cast<size_t>(std::max(blockFrames, 0)) * 2 * sizeof(float);
        const size_t doubleOutBytes = static_cast<size_t>(std::max(outFrames, 0)) * sizeof(double);
        const size_t packBytes = static_cast<size_t>(std::max(outFrames, 0)) * 8;
        const size_t total =
            aligned(wordBytes) * 2 + 4 * aligned(floatBytes) + 6 * aligned(doubleOutBytes) + 3 * aligned(packBytes);
        if (total == 0) return true;
        base.reset(std::calloc(total, 1));
        if (base == nullptr) return false;
        auto* at = static_cast<uint8_t*>(base.get());
        const auto take = [&at](size_t bytes) {
            uint8_t* p = at;
            at += aligned(bytes);
            return p;
        };
        words = reinterpret_cast<int32_t*>(take(wordBytes));
        dryWords = reinterpret_cast<int32_t*>(take(wordBytes));
        tone = reinterpret_cast<float*>(take(floatBytes));
        holdFloat = reinterpret_cast<float*>(take(floatBytes));
        dryIn = reinterpret_cast<float*>(take(floatBytes));
        dryHold = reinterpret_cast<float*>(take(floatBytes));
        aL = reinterpret_cast<double*>(take(doubleOutBytes));
        aR = reinterpret_cast<double*>(take(doubleOutBytes));
        bL = reinterpret_cast<double*>(take(doubleOutBytes));
        bR = reinterpret_cast<double*>(take(doubleOutBytes));
        mixL = reinterpret_cast<double*>(take(doubleOutBytes));
        mixR = reinterpret_cast<double*>(take(doubleOutBytes));
        packed = take(packBytes);
        comparePacked = take(packBytes);
        holdPacked = take(packBytes);
        prefaultBytes(base.get(), total);
        return true;
    }
};

struct CompareBusyGuard {
    QuantapDSPRun* run;
    bool active = false;
    ~CompareBusyGuard() {
        if (active) dspRunCompareDone(run);
    }
};

struct CompareStepState {
    QuantapDSPBlock* cmp = nullptr;
    const uint8_t* comparePtr = nullptr;
    int compareNeed = 0;
    const double* effAL = nullptr;
    const double* effAR = nullptr;
    const double* effBL = nullptr;
    const double* effBR = nullptr;
    int padAOut = 0;
    double postGainB = 1.0;
};

inline int toneShapesRT(const QuantapDSPBlock* b, int toneABBypass) QUANTAP_RT {
    if (b == nullptr || b->tone == nullptr || toneABBypass != 0) return 0;
    const ToneStage* stage = b->tone->incoming != nullptr ? b->tone->incoming : b->tone->current;
    return stage != nullptr && !stage->bypass ? 1 : 0;
}

void dspRunProcessCompare(
    QuantapDSPRun* run,
    QuantapDSPBlock* b,
    const RunScratch& scratch,
    uint64_t blockStartByte,
    uint64_t cEpoch,
    uint32_t chromeMask,
    int frames,
    bool hearingHold,
    bool leavingHold,
    CompareBusyGuard& compareGuard,
    CompareStepState& st,
    float* pL,
    float* pR) noexcept;

void dspRunPrepareHold(
    QuantapDSPRun* run,
    QuantapDSPBlock* b,
    const RunScratch& scratch,
    int toneABBypass,
    int container,
    int dryDue,
    bool hearingHold,
    bool leavingHold,
    int abHoldSnap,
    const float** outHoldSrc,
    const uint8_t** outHoldPtr,
    int* outWantHold,
    float* pL,
    float* pR) noexcept;

int dspRunMixAndSelectLane(
    QuantapDSPRun* run,
    QuantapDSPBlock* b,
    const RunScratch& scratch,
    const CompareStepState& st,
    bool deferPackA,
    const uint8_t* holdPtr,
    int abHoldSnap,
    int frames,
    int container,
    const double** outMeterL,
    const double** outMeterR,
    float* pL,
    float* pR) noexcept;
