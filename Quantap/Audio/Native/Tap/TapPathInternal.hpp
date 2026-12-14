#pragma once

#include "QuantapAtomic.h"
#include "QuantapHeap.hpp"
#include "RTHandoff.hpp"
#include "TapPathHandoff.h"
#include "AudioDeadline.h"
#include "AudioDeadlineShared.h"
#include "QuantapWake.hpp"
#include "QuantapTestHooks.h"

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <pthread.h>

constexpr int kTapSlots = 8;
constexpr int kTapBuffers = 8;
constexpr int kTapSlotBytes = quantapTapMaxIOFrames * quantapTapMaxChannels * 4;

enum SlotState : int {
    kSlotEmpty = 0,
    kSlotFilling = 1,
    kSlotReady = 2,
    kSlotPacking = 3,
    kSlotProbeHold = 4,
};

struct alignas(kQuantapCacheLineBytes) TapSlot {
    std::atomic<int> state{kSlotEmpty};
    std::atomic<uint64_t> seq{0};
    /// Owners of a Packing/ProbeHold slot; last release stores Empty.
    std::atomic<int> holders{0};
    bool borrowed = false;
    UInt32 numberBuffers = 0;
    AudioBuffer buffers[kTapBuffers]{};
    QuantapHeapPtr<uint8_t> storage;
    int offsets[kTapBuffers]{};
    int sizes[kTapBuffers]{};
    uint64_t stampNs = 0, captureNs = 0;
};

struct QuantapTapHandoff {
    QuantapTapIngestFn fn = nullptr;
    void* ctx = nullptr;
    TapSlot slots[kTapSlots]{};
    std::atomic<int> running{0};
    std::atomic<int> retired{0};
    std::atomic<uint32_t> retireEpoch{0};
    std::atomic<uint32_t> ioInflight{0};
    std::atomic<int> pending{0};
    std::atomic<uint64_t> dropped{0};
    /// Atomic because HAL may move IOProc to a new thread across device restarts.
    std::atomic<uint64_t> publishSeq{0};
    int packingSlot = -1;
    QuantapWake wake;
    pthread_t thread{};
    bool threadLive = false;
};

struct TapFullList {
    UInt32 mNumberBuffers;
    AudioBuffer mBuffers[kTapBuffers];
};

void tapPathBindPack(QuantapTapHandoff* handoff, int slotIndex);
void tapPathDetachProbeBorrows(QuantapTapHandoff* handoff);
void releaseSlotHold(TapSlot& slot);

#include "TapPath.h"
#include "TapGridConvert.hpp"
#include "PCMRateConverter.h"
#include "LockFreePCMRingBuffer.hpp"
#include "GridHuntListen.h"
#include "TapSlidingGrid.h"
#include "TapGridBins.h"
#include "SpectrumFFT.h"
#include "QuantapAtomic.h"
#include "AudioTimingAcc.hpp"

#include <Accelerate/Accelerate.h>
#include <cmath>
#include <cstring>
#include <algorithm>

inline constexpr int kPathFrames = 8192;
inline constexpr int kProbeScratch = 32768;
inline constexpr double kPathCadenceTol = 0.02;
inline constexpr uint64_t kCadenceMilliMask = (1ull << 40) - 1;
inline constexpr uint64_t kCadenceLostBit = 1ull << 40;
inline constexpr int kEgressHoldMask = 0xff;
inline constexpr int kEgressScrubBit = 0x100;

struct ProbeSlot {
    std::atomic<int> state{0};
    UInt32 numberBuffers = 0;
    AudioBuffer buffers[8]{};
    QuantapHeapPtr<uint8_t> storage;
    const uint8_t* classifyBase = nullptr;
    QuantapTapHandoff* borrowHandoff = nullptr;
    int borrowSlotIndex = -1;
    int isFloat = 0;
    int planar = 0;
    int bits = 0;
    int channels = 0;
    int containerBytes = 0;
    int alignedHigh = 0;
    int frames = 0;
};

struct QuantapTapPath {
    Seqlock<QuantapTapPathPlan> plan;
    QuantapTapPathPlan lastPlan{};
    QuantapTapPathPlan lastIOPlan{};
    std::mutex planGate;
    std::atomic<uint32_t> planGen{0};
    PathDither dither;
    QuantapSRC* src = nullptr;
    uint32_t srcDitherState = 0x5C5C2424u;
    double srcPrevL = 0;
    double srcPrevR = 0;
    QuantapHeapPtr<float> srcInterleaved;
    QuantapHeapPtr<uint8_t> srcPacked;
    QuantapHeapPtr<float> scratch;
    QuantapHeapPtr<int16_t> i16L;
    QuantapHeapPtr<int16_t> i16R;
    QuantapHeapPtr<int32_t> i32L;
    QuantapHeapPtr<int32_t> i32R;
    QuantapHeapPtr<uint8_t> packed;
    QuantapHeapPtr<float> spectrumPCM;
    QuantapHeapPtr<float> gridFloatScratch;
    std::unique_ptr<LockFreePCMRingBuffer> spectrumRing;
    std::atomic<double> spectrumRate{0};
    std::atomic<int> spectrumGridBits{24};
    std::atomic<int> spectrumRingPlanar{0};
    std::atomic<int> readers{0};
    std::atomic<int> readerWaiters{0};
    std::mutex readerMutex;
    std::condition_variable readerCv;
    int spectrumLastFeedPlanar = -1;
    uint64_t cadenceHostNs = 0;
    int cadenceFrames = 0;
    int cadenceCallbacks = 0;
    int cadenceRateKey = 0;
    std::atomic<int> clockStampedFromMix{0};
    QuantapSpectrumTapFn spectrumFn = nullptr;
    void* spectrumCtx = nullptr;
    uint32_t* spectrumArmed = nullptr;
    QuantapGridHunt* gridHunt = nullptr;
    uint64_t* cadenceWindowSeq = nullptr;
    /// Ctx stored before fn (release) and read after fn (acquire).
    std::atomic<QuantapGridHuntWakeFn> huntWake{nullptr};
    std::atomic<void*> huntWakeCtx{nullptr};
    QuantapWake sideWake;
    pthread_t sideThread{};
    std::atomic<int> sideThreadLive{0};
    std::atomic<int> packThreadsLive{0};
    std::atomic<int> gridHuntLeaseHeld{0};
    std::atomic<int> sideRunning{0};
    alignas(kQuantapCacheLineBytes) std::atomic<int> sidePending{0};
    std::atomic<uint64_t> sideSeq{0};
    alignas(kQuantapCacheLineBytes) std::atomic<uint64_t> sideSeen{0};
#if QUANTAP_TEST_HOOKS
    std::atomic<int> testSideParkWakes{0};
    std::atomic<int> testSideApplyWakes{0};
#endif
    static constexpr int kHealthSlots = 32; // Drop-newest when full.
    struct HealthSample {
        int frames = 0;
        double rate = 0;
        uint64_t totalNs = 0;
        uint64_t gridNs = 0;
        uint64_t huntNs = 0;
        uint64_t convertNs = 0;
        uint64_t stereoNs = 0;
        uint64_t writeNs = 0;
        int ingestOn = 0;
    };
    HealthSample healthSlots[kHealthSlots]{};
    alignas(kQuantapCacheLineBytes) std::atomic<int> healthWrite{0};
    alignas(kQuantapCacheLineBytes) std::atomic<int> healthRead{0};
    std::atomic<int> huntModified24{0};
    std::atomic<int> huntSilent{0};
    std::atomic<float> huntMessyRate{0.f};
    std::atomic<float> huntMeanBest{0.f};
    std::atomic<int> huntMusicIO{0};
    std::atomic<int> huntProve{0};
    std::atomic<int> huntSoftFeed{0};
    std::atomic<double> huntTapNativeHz{0};
    std::atomic<float> huntTapPeak{0.f};

    ProbeSlot probe[2]{};
    QuantapHeapPtr<float> probeScaled;
    QuantapHeapPtr<float> probeRounded;
    QuantapHeapPtr<float> probeResidual;
    QuantapHeapPtr<int32_t> probeFixed;
    intptr_t probeLSB[256]{};
    int silenceAcc = 0;
    std::atomic<float> ingressL{0};
    std::atomic<float> ingressR{0};
    /// Low 8 bits = hold 0..4; bit 8 = seek-scrub; advanced via CAS so control stores are never clobbered.
    std::atomic<int> egressHold{0};
    QuantapSlidingGrid* slidingGrid = nullptr;
    std::atomic<uint32_t> slidingReset{0};
    std::atomic<int32_t> inputSource{0};
    std::atomic<int32_t> musicInFlight{0};
    QuantapTapHandoff* packHandoff = nullptr;
    int packHandoffSlot = -1;
    int huntListenDone = 0;
    uint64_t huntNsThisBuffer = 0;
    std::atomic<QuantapTapIOHealthFn> ioHealthFn{nullptr};
    std::atomic<void*> ioHealthCtx{nullptr};
    int slideProbeValid = 0;
    int slideProbeToken = 0; // 0 build, 1 on, 2 off
    int slideProbeGoodRun = 0;
    int slideProbeDepthZ = 0;
    int slideProbeDepthM = 0;
    int slideProbeBurst = 0;
    int slideProbeHard = 0;
    int slideProbeFirstOff = 0;
    int slideProbeIoprocBad = 0;
    QuantapTimingAcc timingIO;
    QuantapTimingAcc timingPack;
    QuantapTimingTapDisplay ioTiming;
    std::atomic<uint64_t> ioCallbacks{0};
    std::atomic<int> ioIngestOn{0};
    std::atomic<int> ioBufferFrames{0};
    std::atomic<int> ioWriteSkip{0};
    std::atomic<int> ioProcessHop{0};
    std::atomic<int> ioIsFloat{0};
    std::atomic<int> ioContainerBytes{0};
    std::atomic<uint32_t> ingressZeroRunFrames{0};
};

double inputRate(double mix, double tap, int armed);
struct TapIOHealthStages {
    uint64_t totalNs = 0, gridNs = 0, huntNs = 0;
    uint64_t convertNs = 0, stereoNs = 0, writeNs = 0;
};

void postSideHealth(QuantapTapPath* path, int frames, double rate, const TapIOHealthStages& stages, int ingestOn, uint64_t nowNs = 0);

struct TapIOHealthEmit {
    QuantapTapPath* path = nullptr;
    const QuantapTapPathPlan* plan = nullptr;
    int frames = 0;
    uint64_t bufStart = 0, gridNs = 0;
    bool active = false;
    uint64_t convertNs = 0, stereoNs = 0, writeNs = 0;
    int writeSkip = -1;
    uint64_t ingressW0 = plan != nullptr && plan->ingressRing != nullptr ? static_cast<LockFreePCMRingBuffer*>(plan->ingressRing)->totalWritten() : 0;
    uint64_t egressW0 = plan != nullptr && plan->egressRing != nullptr ? static_cast<LockFreePCMRingBuffer*>(plan->egressRing)->totalWritten() : 0;
    ~TapIOHealthEmit();
};

uint64_t cadenceWord(double hz, int lost);
double huntPackHz(const QuantapTapPathPlan& plan);
bool cadenceAllows(double measured, double packHz, int lost);
bool ringWrite(LockFreePCMRingBuffer* ring, const void* bytes, int length, int bpf, int ceiling, uint32_t gen);
void markIngestDiscontinuity(const QuantapTapPathPlan& plan);
bool healthEmpty(const QuantapTapPath* path);
void startSide(QuantapTapPath* path);
void stopSide(QuantapTapPath* path);
void postSideHunt(QuantapTapPath* path, int kind);
QuantapTapPathPlan loadPlan(QuantapTapPath* path) QUANTAP_RT;
extern "C" void quantap_tap_path_test_swap_plan(QuantapTapPathPlan* plan); // test hooks only

void huntListenOnCadenceWindow(QuantapTapPath* path, const QuantapTapPathPlan& plan, double measuredHz, int lost, uint64_t nowNs, int ioprocFrames, int closeCadenceWindow = 1);
void noteCadence(QuantapTapPath* path, const QuantapTapPathPlan& plan, int frames, uint64_t hostNs);
QuantapGridHuntSensors gatherHuntSensors(QuantapTapPath* path, const QuantapTapPathPlan& plan, QuantapGridHunt* hunt, double measuredHz, int lost, uint64_t seq, uint64_t nowNs, int ioprocFrames);
bool packTapWords(QuantapTapPath* path, const AudioBufferList* abl, const QuantapTapPathPlan& plan, int frames, int outBPS, int outCh);
void packFloat(QuantapTapPath* path, const float* left, int leftStride, const float* right, int rightStride, int frames, int outBPS, uint8_t* out) QUANTAP_RT;
int ablFrames(const AudioBufferList* abl, const QuantapTapPathPlan& plan);

int tapABLPlanar(const AudioBufferList* abl, int planPlanar);
int tapABLIsFloat(const AudioBufferList* abl, int planar, int channels, int frames, int containerBytes, int planIsFloat);
void applyTapABLLayout(const AudioBufferList* abl, QuantapTapPathPlan* plan, int* framesInOut);
bool widenTapIntegerABLToPlanarFloatNeon(const AudioBufferList* abl, const QuantapTapPathPlan& plan, int frames, float* dstL, float* dstR) QUANTAP_RT;

void releaseProbeBorrow(ProbeSlot* slot);

void copyProbe(QuantapTapPath* path, const AudioBufferList* abl, const QuantapTapPathPlan& plan);

void postSlidingReset(QuantapTapPath* path, uint32_t bits);
void applySlidingReset(QuantapTapPath* path);
int ioprocBudgetForRate(double hz);
int huntIOProcOffIfSettled(QuantapTapPath* path, const QuantapTapPathPlan& plan, double measuredHz, int lost, uint64_t hostNs, int frames, int cadenceGood);
void notePreRollRecovery(QuantapTapPath* path, const QuantapTapPathPlan& plan, double measuredHz, int lost, uint64_t hostNs, int frames, int cadenceGood);

int gaplessKeepMatches(double packHz);

void interleavePlanarStereo(const float* left, const float* right, float* dst, int frames);

int32_t loadPCMWord(const uint8_t* p, int container, int bits, int alignedHigh);

void considerWord(int32_t w, float* peak);

int egressHoldAllowsWrite(QuantapTapPath* path, const AudioBufferList* abl, const QuantapTapPathPlan* plan, int frames);

void noteIngress(QuantapTapPath* path, float l, float r);
void noteZeroRun(QuantapTapPath* path, float l, float r, int frames) QUANTAP_RT;
void ablPeaks(const AudioBufferList* abl, const QuantapTapPathPlan& plan, int frames, float* peakL, float* peakR);

bool packIntegerIngress(const AudioBufferList* abl, const QuantapTapPathPlan* plan, int frames, uint8_t* out, float* peakL, float* peakR);

int bufferHasSample(const AudioBufferList* abl, const QuantapTapPathPlan* plan, int frames);

int publishEgressHold(QuantapTapPath* path, int expect, int next);

void resampleNonMusic(QuantapTapPath* path, const QuantapTapPathPlan& plan, const AudioBufferList* abl, int frames, double inRate, uint64_t* convertNs = nullptr, uint64_t* writeNs = nullptr);

float probeMaxMag(const float* p, int stride, int n);

float gridSnapMag(float mag, int bits);

void probeOneFloat(QuantapTapPath* path, const float* buffer, int count, int havePeak, float knownPeak, QuantapGridVerdict* out);

void foldProbeLSB(const QuantapTapPath* path, const QuantapGridVerdict* v, QuantapTapProbeView* view);

void logTapClassifyDump(QuantapTapPath* path, const AudioBufferList* abl, const QuantapTapPathPlan& prePlan, const QuantapTapPathPlan& feedPlan, int frames);

bool feedSlidingGrid(QuantapTapPath* path, const AudioBufferList* abl, const QuantapTapPathPlan& plan, int frames, double measuredHz, int lost, uint64_t hostNs);

struct FloatStereoChannels {
    const float* left;
    const float* right;
    int leftStride;
    int rightStride;
};

static inline FloatStereoChannels resolveFloatChannels(
    const AudioBufferList* abl, const QuantapTapPathPlan& plan) QUANTAP_RT {
    const auto* base = static_cast<const float*>(abl->mBuffers[0].mData);
    if (plan.planar) {
        const float* right = base;
        if (plan.channels > 1 && abl->mNumberBuffers > 1 && abl->mBuffers[1].mData != nullptr) {
            right = static_cast<const float*>(abl->mBuffers[1].mData);
        }
        return {base, right, 1, 1};
    }
    const int stride = std::max(plan.channels, 1);
    return {base, plan.channels > 1 ? base + 1 : base, stride, stride};
}

void packReadySlots(QuantapTapHandoff* handoff) QUANTAP_RT;
