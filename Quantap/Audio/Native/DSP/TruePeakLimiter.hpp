#pragma once

#include "DSPTruePeakLimiter.h"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <vector>
#include "AudioDeadlineShared.h"

/// Symmetric look-ahead true-peak limiter on a >= kMinDetectRate grid via tapered Kaiser half-band cascade (255/47/23/19).
/// Caller runs L, feeder runs R; integer-aligned delay + 3-box C² sliding-min gain with dual-TC release. Allocates only in prepare().
class TruePeakLimiter {
  public:
    static constexpr int kMaxStages = 4;
    static constexpr int kOSMin = 2;
    static constexpr int kOSMax = 1 << kMaxStages;
    static constexpr double kMinDetectRate = 1.4e6;
    static constexpr int kStageTaps[kMaxStages] = {255, 47, 23, 19};
    static constexpr int kHalfbandTaps = kStageTaps[0];
    /// 8192 samples is where 128-tap half-band convolution reaches full vDSP speed.
    static constexpr int kChunk = 8192;
    static constexpr int kNmax = 65536;
    static constexpr double kLookAheadSeconds = 0.004;
    /// Cascaded moving-average boxes for C² B-spline gain ramp.
    static constexpr int kBoxes = 3;
    static constexpr double kFastRelease = 0.020;
    static constexpr double kSlowRelease = 0.150;
    static constexpr double kQuietRelease = 0.010;
    static constexpr double kQuietFraction = 0.08;
    /// slow/fast envelope ratio below which signal counts as quiet.
    static constexpr double kQuietMix = 0.25;
    static constexpr double kDefaultCeilingDb = -0.1;
    static constexpr double kKaiserBeta = 10.0;

    TruePeakLimiter();

    TruePeakLimiter(const TruePeakLimiter&) = delete;
    TruePeakLimiter& operator=(const TruePeakLimiter&) = delete;

    void prepare(double outputRate, int maxBlock, int multiplier);
    void setRate(double outputRate, int multiplier);
    void setCeilingDb(double db);
    void setEnabled(bool on);
    void reset();
    void processPlanar(double* left, double* right, int frames);
    /// Right-channel half-band (called by feeder thread).
    static void runRightCascade(int kind, TruePeakLimiter* self, const double* in, double* out, int n);

    /// Smallest OS in {2, 4, 8, 16} reaching `kMinDetectRate` (16 fallback).
    static int oversamplingFor(double outputRate);
    /// Integer cascade group delay in input samples after phase alignment.
    static int cascadeDelaySamples(int os);
    static int stageTaps(int stage);

    int oversampling() const { return mOS; }
    double detectionRate() const { return mOutputRate * static_cast<double>(mOS); }
    int stages() const { return mStages; }
    int cascadeDelay() const { return mCascadeDelay; }
    int lookAheadSamples() const { return mOutputDelay; }
    int lookAheadTapFrames() const { return mTapDelay.load(std::memory_order_acquire); }
    float lastGain() const { return mLastGain; }
    float truePeakIn() const { return mTruePeakIn; }
    int delayCapacity() const { return (int)mDelayL.capacity(); }
    int workCapacity() const { return (int)mOSL.capacity(); }
    bool enabled() const { return mEnabled; }
    double ceilingDb() const { return mCeilingDb; }
    float overshoot() const { return (float)mOvershoot; }
#if QUANTAP_TEST_HOOKS
    void setTestDisableUnityFastPath(bool off) { mDisableUnityFastPath = off; }
    void setTestSerialCascade(bool on) { mSerialCascade = on; }
    bool serialCascadeForTest() const { return mSerialCascade; }
    static int cascadeWorkerLiveForTest();
#endif

  private:
    static void makeHalfband(double* h, int taps);
    static double cascadePassbandPeak(const std::vector<double>* kernels, int stages);
    static double stageOvershoot(int stages);
    /// Even-indexed polyphase taps, `(taps + 1) / 2`.
    static int polyTaps(int taps);
    /// Centre-tap branch delay, `(taps + 1) / 4`.
    static int polyDelay(int taps);
    static void branchConv(
        const double* work,
        int n,
        const double* poly,
        int polyN,
        double* out,
        int outStride);

    /// Ring-buffer shift delay via memcpy segments.
    static void shiftDelay(
        double* ring,
        int nDel,
        int w,
        const double* in,
        double* out,
        int n);

    void configureCascade();
    void recomputeWindow();
    void resetEnvelope();
    void clearCascadeHistory();
    void upsample(const double* in, int n, double* out, int ch);
    void downsample(const double* in, int nOS, double* out, int ch);
    void upsampleStereo(const double* inL, const double* inR, int n, double* outL, double* outR);
    void downsampleStereo(const double* inL, const double* inR, int nOS, double* outL, double* outR);
    static void ensureCascadeWorker();
    /// Returns chunk detection-grid true peak; updates `minG` across block.
    double limitOS(double* left, double* right, int nOS, double& minG);
    double releaseCoeff(double mix) const;
    /// Memoized `releaseCoeff` (mix pins at 0 or 1 for long grid runs).
    double releaseCoeffFor(double mix);
    /// Sliding-min + `kBoxes` running averages + attack/release over `[t-n, t]`.
    double envelopeGains(double* gain, int nOS, double brick);

    bool mEnabled = true;
    bool mPrepared = false;
#if QUANTAP_TEST_HOOKS
    bool mDisableUnityFastPath = false;
    bool mSerialCascade = false;
#endif
    int mL = 4;
    int mOS = 4;
    int mStages = 2;
    int mCascadeDelay = 0;
    int mDecimPhase[kMaxStages] = {0, 0, 0, 0};
    int mN = 0;
    int mBox = 0;
    int mDequeHead = 0;
    int mDequeCount = 0;
    int mBoxIndex[kBoxes] = {0, 0, 0};
    double mBoxSum[kBoxes] = {0.0, 0.0, 0.0};
    int mOutputDelay = 0;
    std::atomic<int> mTapDelay{0};
    int mWrite = 0;
    int64_t mT = 0;
    int64_t mUnitySamples = 0;
    double mOutputRate = kPCMMinRate;
    double mCeilingDb = kDefaultCeilingDb;
    double mCeiling = 0.988553094656;
    double mOvershoot = 1.0;
    double mStageOvershoot[kMaxStages] = {1.0, 1.0, 1.0, 1.0};
    double mBrick = 0.988553094656;
    double mBrickCurrent = 0.988553094656;
    double mBrickStep = 0.0;
    double mG = 1.0;
    double mFastPeak = 0.0;
    double mSlowPeak = 0.0;
    double mFastDecay = 0.0;
    double mSlowDecay = 0.0;
    /// Memo for `releaseCoeffFor` (-1 = empty).
    double mReleaseMix = -1.0;
    double mReleaseCoeff = 0.0;
    float mLastGain = 1.0f;
    float mTruePeakIn = 0.0f;

    std::vector<double> mKernel[kMaxStages];
    std::vector<double> mDelayL;
    std::vector<double> mDelayR;
    std::vector<int64_t> mDequeTime;
    std::vector<double> mDequeValue;
    std::vector<double> mBoxRing[kBoxes];
    std::vector<double> mOSL;
    std::vector<double> mOSR;
    /// Detection-grid scratch: stereo peak -> gain, and delayed channels.
    std::vector<double> mPeakOS;
    std::vector<double> mDelayedL;
    std::vector<double> mDelayedR;
    /// Per channel, then stage parity (`k & 1`), so L/R cascades write concurrently.
    std::vector<double> mStage[2][2];
    std::vector<double> mPoly[kMaxStages];
    /// Per channel: [0] = [history | low-rate phase], [1] = stride-1 / other decim phase.
    std::vector<double> mConvWork[2][2];
    /// Up: last `polyTaps - 1` inputs; Down: same for both input phases.
    std::vector<double> mHistUp[2][kMaxStages];
    std::vector<double> mHistDown[2][kMaxStages];
};
