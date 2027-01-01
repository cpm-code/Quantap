#include "TruePeakLimiter.hpp"
#include <memory>
#include "QuantapOverlapFeeder.hpp"
#include "TruePeakLimiterInternal.hpp"
#include <arm_neon.h>
#include <Accelerate/Accelerate.h>

// Right-channel half-band feeder thread (L runs on caller, R on worker; falls back to caller if missing/busy).
// Copies caller FTZ/DAZ so denormals match serial; no allocations on process path.

namespace {

struct CascadeJob {
    TruePeakLimiter* self = nullptr;
    const double* in = nullptr;
    double* out = nullptr;
    int n = 0;
    int kind = 0;
};

void runCascadeJob(const CascadeJob& job) {
    TruePeakLimiter::runRightCascade(job.kind, job.self, job.in, job.out, job.n);
}

quantapOverlap::Feeder<CascadeJob> feeder;

bool runSerial(const TruePeakLimiter* self) {
#if QUANTAP_TEST_HOOKS
    return self->serialCascadeForTest();
#else
    (void)self;
    return false;
#endif
}

double dequePushMin(
    int64_t* times,
    double* values,
    int& head,
    int& count,
    int cap,
    int nWin,
    int64_t t,
    double req) noexcept {
    while (count > 0 && times[head] < t - nWin) {
        head = head + 1 < cap ? head + 1 : 0;
        --count;
    }
    while (count > 0) {
        int back = head + count - 1;
        back = back >= cap ? back - cap : back;
        if (values[back] < req) {
            break;
        }
        --count;
    }
    // Window full: drop oldest before push so count never exceeds cap.
    if (count >= cap) {
        head = head + 1 < cap ? head + 1 : 0;
        --count;
    }
    int slot = head + count;
    slot = slot >= cap ? slot - cap : slot;
    times[slot] = t;
    values[slot] = req;
    ++count;
    return values[head];
}

double applyBoxSmooth(
    double* const ring[],
    int* idx,
    double* sum,
    double* lap,
    int box,
    double inv,
    double x) noexcept {
    for (int j = 0; j < 3; ++j) {
        double* r = ring[j];
        sum[j] += x - r[idx[j]];
        r[idx[j]] = x;
        lap[j] += x;
        if (++idx[j] >= box) {
            idx[j] = 0;
            sum[j] = lap[j];
            lap[j] = 0.0;
        }
        x = sum[j] * inv;
    }
    return x;
}

double computeStereoPeakAndEnvelopeOS(
    const double* left,
    const double* right,
    int nOS,
    double fd,
    double sd,
    double& fp,
    double& sp) noexcept {
    const double fd2 = fd * fd, fd3 = fd2 * fd, fd4 = fd2 * fd2;
    const double fd5 = fd4 * fd, fd6 = fd4 * fd2, fd7 = fd4 * fd3, fd8 = fd4 * fd4;
    const double sd2 = sd * sd, sd3 = sd2 * sd, sd4 = sd2 * sd2;
    const double sd5 = sd4 * sd, sd6 = sd4 * sd2, sd7 = sd4 * sd3, sd8 = sd4 * sd4;
    const float64x2_t vf0 = {fd7, fd6};
    const float64x2_t vf1 = {fd5, fd4};
    const float64x2_t vf2 = {fd3, fd2};
    const float64x2_t vf3 = {fd, 1.0};
    const float64x2_t vs0 = {sd7, sd6};
    const float64x2_t vs1 = {sd5, sd4};
    const float64x2_t vs2 = {sd3, sd2};
    const float64x2_t vs3 = {sd, 1.0};
    float64x2_t vmax0 = vdupq_n_f64(0.0);
    float64x2_t vmax1 = vdupq_n_f64(0.0);
    double fastP = fp;
    double slowP = sp;
    int i = 0;
    for (; i + 8 <= nOS; i += 8) {
        const float64x2_t p0 = vmaxq_f64(vabsq_f64(vld1q_f64(left + i)), vabsq_f64(vld1q_f64(right + i)));
        const float64x2_t p1 = vmaxq_f64(vabsq_f64(vld1q_f64(left + i + 2)), vabsq_f64(vld1q_f64(right + i + 2)));
        const float64x2_t p2 = vmaxq_f64(vabsq_f64(vld1q_f64(left + i + 4)), vabsq_f64(vld1q_f64(right + i + 4)));
        const float64x2_t p3 = vmaxq_f64(vabsq_f64(vld1q_f64(left + i + 6)), vabsq_f64(vld1q_f64(right + i + 6)));
        vmax0 = vmaxq_f64(vmax0, vmaxq_f64(p0, p1));
        vmax1 = vmaxq_f64(vmax1, vmaxq_f64(p2, p3));
        const float64x2_t mf = vmaxq_f64(
            vmaxq_f64(vmulq_f64(p0, vf0), vmulq_f64(p1, vf1)),
            vmaxq_f64(vmulq_f64(p2, vf2), vmulq_f64(p3, vf3)));
        const float64x2_t ms = vmaxq_f64(
            vmaxq_f64(vmulq_f64(p0, vs0), vmulq_f64(p1, vs1)),
            vmaxq_f64(vmulq_f64(p2, vs2), vmulq_f64(p3, vs3)));
        fastP = std::max(fastP * fd8, vmaxvq_f64(mf));
        slowP = std::max(slowP * sd8, vmaxvq_f64(ms));
    }
    double tpMax = vmaxvq_f64(vmaxq_f64(vmax0, vmax1));
    for (; i < nOS; ++i) {
        const double p = std::max(std::abs(left[i]), std::abs(right[i]));
        if (p > tpMax) tpMax = p;
        fastP = std::max(p, fastP * fd);
        slowP = std::max(p, slowP * sd);
    }
    fp = fastP;
    sp = slowP;
    return tpMax;
}

double computeStereoPeakOS(
    const double* left,
    const double* right,
    double* peak,
    int nOS) noexcept {
    float64x2_t vmax0 = vdupq_n_f64(0.0);
    float64x2_t vmax1 = vdupq_n_f64(0.0);
    int i = 0;
    for (; i + 4 <= nOS; i += 4) {
        const float64x2_t p0 = vmaxq_f64(vabsq_f64(vld1q_f64(left + i)), vabsq_f64(vld1q_f64(right + i)));
        vst1q_f64(peak + i, p0);
        vmax0 = vmaxq_f64(vmax0, p0);
        const float64x2_t p1 = vmaxq_f64(vabsq_f64(vld1q_f64(left + i + 2)), vabsq_f64(vld1q_f64(right + i + 2)));
        vst1q_f64(peak + i + 2, p1);
        vmax1 = vmaxq_f64(vmax1, p1);
    }
    double tpMax = vmaxvq_f64(vmaxq_f64(vmax0, vmax1));
    for (; i < nOS; ++i) {
        const double p = std::max(std::abs(left[i]), std::abs(right[i]));
        peak[i] = p;
        if (p > tpMax) tpMax = p;
    }
    return tpMax;
}

void applyLimitedGainsOS(
    const double* oldL,
    const double* oldR,
    const double* gain,
    double* left,
    double* right,
    int nOS,
    double brick) noexcept {
    const double lo = -brick;
    const float64x2_t vLo = vdupq_n_f64(lo);
    const float64x2_t vHi = vdupq_n_f64(brick);
    int i = 0;
    for (; i + 2 <= nOS; i += 2) {
        const float64x2_t g = vld1q_f64(gain + i);
        vst1q_f64(left + i, vminq_f64(vHi, vmaxq_f64(vLo, vmulq_f64(vld1q_f64(oldL + i), g))));
        vst1q_f64(right + i, vminq_f64(vHi, vmaxq_f64(vLo, vmulq_f64(vld1q_f64(oldR + i), g))));
    }
    for (; i < nOS; ++i) {
        const double g = gain[i];
        left[i] = std::min(brick, std::max(lo, oldL[i] * g));
        right[i] = std::min(brick, std::max(lo, oldR[i] * g));
    }
}

} // namespace

void TruePeakLimiter::runRightCascade(
    int kind, TruePeakLimiter* self, const double* in, double* out, int n) {
    if (self == nullptr || in == nullptr || out == nullptr || n <= 0) return;
    if (kind == 0)
        self->upsample(in, n, out, 1);
    else
        self->downsample(in, n, out, 1);
}

void TruePeakLimiter::ensureCascadeWorker() {
    feeder.prepare(&runCascadeJob);
}

#if QUANTAP_TEST_HOOKS
int TruePeakLimiter::cascadeWorkerLiveForTest() {
    return feeder.workerLive();
}
#endif

void TruePeakLimiter::upsampleStereo(
    const double* inL, const double* inR, int n, double* outL, double* outR) {
    CascadeJob job{this, inR, outR, n, 0};
    if (runSerial(this) || !feeder.post(job)) {
        upsample(inL, n, outL, 0);
        upsample(inR, n, outR, 1);
        return;
    }
    upsample(inL, n, outL, 0);
    feeder.wait();
}

void TruePeakLimiter::downsampleStereo(
    const double* inL, const double* inR, int nOS, double* outL, double* outR) {
    CascadeJob job{this, inR, outR, nOS, 1};
    if (runSerial(this) || !feeder.post(job)) {
        downsample(inL, nOS, outL, 0);
        downsample(inR, nOS, outR, 1);
        return;
    }
    downsample(inL, nOS, outL, 0);
    feeder.wait();
}

namespace {

// Even samples are the half-band branch, odd samples are the delayed input.
void interleaveBranchAndDelay(const double* branch, const double* delayed, double* dst, int n) {
    int i = 0;
    for (; i + 2 <= n; i += 2) {
        const float64x2x2_t z{vld1q_f64(branch + i), vld1q_f64(delayed + i)};
        vst2q_f64(dst + static_cast<size_t>(2 * i), z);
    }
    for (; i < n; ++i) {
        dst[static_cast<size_t>(2 * i)] = branch[i];
        dst[static_cast<size_t>(2 * i + 1)] = delayed[i];
    }
}

} // namespace

double TruePeakLimiter::releaseCoeff(double mix) const {
    // Mix >= kQuietMix maps 20->150 ms; below kQuietMix uses short smooth tail.
    double tRel = kQuietRelease;
    if (std::isfinite(mix) && mix >= kQuietMix) {
        const double frac = std::min(1.0, (mix - kQuietMix) / (1.0 - kQuietMix));
        tRel = kFastRelease + frac * (kSlowRelease - kFastRelease);
    }
    const double x = -1.0 / std::max(tRel * detectionRate(), 1.0);
    if (std::abs(x) <= 1e-3) {
        return 1.0 + x * (1.0 + x * (0.5 + x * ((1.0 / 6.0) + x * (1.0 / 24.0))));
    }
    return std::exp(x);
}

double TruePeakLimiter::releaseCoeffFor(double mix) {
    // IEEE equality: NaN never compares equal and recomputes.
    if (mix != mReleaseMix) {
        mReleaseMix = mix;
        mReleaseCoeff = releaseCoeff(mix);
    }
    return mReleaseCoeff;
}

double TruePeakLimiter::envelopeGains(double* gain, int nOS, double brick) {
    // `gain` enters as stereo peak, leaves as gain. Locals keep serial recursion in registers.
    // Monotonic deque gives O(1) sliding min over [t-n, t]; 3-box B-spline is C² with exact per-lap re-sum.
    // Once-per-chunk guards handle rate-hop/teardown races (mBoxIndex >= mBox, deque head, short rings).
    const int nWin = mN;
    const int cap = nWin + 1;
    const bool dequeOK = nWin > 0 && !mDequeTime.empty() && mDequeValue.size() == mDequeTime.size() &&
                         cap <= static_cast<int>(mDequeTime.size());
    int64_t* times = mDequeTime.data();
    double* values = mDequeValue.data();
    int head = mDequeHead;
    int count = mDequeCount;
    if (dequeOK) {
        if (head < 0 || head >= cap || count < 0) {
            head = 0;
            count = 0;
        }
        count = std::min(count, cap);
    }
    const int box = mBox;
    bool boxesOK = box > 0;
    double* ring[kBoxes] = {};
    int idx[kBoxes] = {};
    double sum[kBoxes] = {};
    // `lap` tracks [0, idx) in order so wrap re-sum costs one add/sample instead of a box-long pass.
    double lap[kBoxes] = {};
    for (int j = 0; j < kBoxes && boxesOK; ++j) {
        boxesOK = static_cast<int>(mBoxRing[j].size()) >= box;
        ring[j] = mBoxRing[j].data();
        idx[j] = mBoxIndex[j];
        sum[j] = mBoxSum[j];
        if (!boxesOK) break;
        if (idx[j] < 0 || idx[j] >= box) {
            idx[j] = 0;
            sum[j] = 0.0;
            for (int k = 0; k < box; ++k) sum[j] += ring[j][k];
        }
        for (int k = 0; k < idx[j]; ++k) lap[j] += ring[j][k];
    }
    const double inv = boxesOK ? 1.0 / static_cast<double>(box) : 0.0;
    const double fd = mFastDecay;
    const double sd = mSlowDecay;
    const double quiet = brick * kQuietFraction;
    double fp = mFastPeak;
    double sp = mSlowPeak;
    double g = mG;
    int64_t t = mT;
    int64_t unity = mUnitySamples;
    double blockMin = 1.0;
    for (int i = 0; i < nOS; ++i, ++t) {
        const double tp = gain[i];
        fp = std::max(tp, fp * fd);
        sp = std::max(tp, sp * sd);
        const double req = tp > brick ? brick / std::max(tp, kMinPeak) : 1.0;

        double x = req <= 1.0 ? req : 1.0;
        if (dequeOK) x = dequePushMin(times, values, head, count, cap, nWin, t, req);
        if (!std::isfinite(x))
            x = 1.0;
        else if (boxesOK)
            x = applyBoxSmooth(ring, idx, sum, lap, box, inv, x);
        const double target = std::min(1.0, x);
        if (target < g) {
            g = target;
        } else if (g != target) {
            const double live = std::max(tp, fp);
            const double mix = live > quiet ? ((sp >= fp + kMinPeak) ? 1.0 : sp / (fp + kMinPeak)) : 0.0;
            g = target + (g - target) * releaseCoeffFor(mix);
        }
        if (!std::isfinite(g) || g > 1.0 - kGainEps) g = 1.0;
        if (g < 0.0) g = 0.0;
        if (req >= 1.0 && g == 1.0 && (count == 0 || (dequeOK && values[head] >= 1.0))) {
            if (unity < (int64_t{1} << 60)) ++unity;
        } else {
            unity = 0;
        }
        gain[i] = g;
        blockMin = std::min(blockMin, g);
    }
    mFastPeak = fp;
    mSlowPeak = sp;
    mG = g;
    mT = t;
    mUnitySamples = unity;
    if (dequeOK) {
        mDequeHead = head;
        mDequeCount = count;
    }
    for (int j = 0; j < kBoxes && boxesOK; ++j) {
        mBoxIndex[j] = idx[j];
        mBoxSum[j] = sum[j];
    }
    return blockMin;
}

void TruePeakLimiter::upsample(const double* in, int n, double* out, int ch) {
    // Polyphase 2x half-band: even outputs = even-tap branch; odd outputs = input delayed m samples.
    const size_t dbl = sizeof(double);
    const double* cur = in;
    int len = n;
    for (int k = 0; k < mStages; ++k) {
        const int taps = kStageTaps[k];
        const int g = polyTaps(taps);
        const int h = g - 1;
        const int m = polyDelay(taps);
        double* work = mConvWork[ch][0].data();
        double* hist = mHistUp[ch][k].data();
        std::memcpy(work, hist, static_cast<size_t>(h) * dbl);
        std::memcpy(work + h, cur, static_cast<size_t>(len) * dbl);

        double* dst = (k == mStages - 1) ? out : mStage[ch][k & 1].data();
        // Stride-1 conv into scratch then scatter (faster than vDSP stride-2).
        double* dense = mConvWork[ch][1].data();
        branchConv(work, len, mPoly[k].data(), g, dense, 1);
        // dst[2i + 1] = x[i − (m − 1)] = work[h + i − (m − 1)] = work[i + m].
        interleaveBranchAndDelay(dense, work + m, dst, len);

        std::memcpy(hist, work + len, static_cast<size_t>(h) * dbl);
        cur = dst;
        len *= 2;
    }
}

void TruePeakLimiter::downsample(const double* in, int nOS, double* out, int ch) {
    // Decimate by 2 computing only kept phase, then * 0.5.
    const size_t dbl = sizeof(double);
    const double half = 0.5;
    const double* cur = in;
    int len = nOS;
    for (int k = mStages - 1; k >= 0; --k) {
        const int taps = kStageTaps[k];
        const int g = polyTaps(taps);
        const int h = g - 1;
        const int m = polyDelay(taps);
        const int lenH = len / 2;
        const int p = mDecimPhase[k];
        double* workE = mConvWork[ch][0].data();
        double* workO = mConvWork[ch][1].data();
        double* histE = mHistDown[ch][k].data();
        double* histO = histE + h;
        std::memcpy(workE, histE, static_cast<size_t>(h) * dbl);
        std::memcpy(workO, histO, static_cast<size_t>(h) * dbl);
        DSPDoubleSplitComplex phases{workE + h, workO + h};
        vDSP_ctozD(reinterpret_cast<const DSPDoubleComplex*>(cur), 2, &phases, 1, static_cast<vDSP_Length>(lenH));

        double* dst = (k == 0) ? out : mStage[ch][k & 1].data();
        if (p == 0) {
            // z[2i] = O[i − m] + Σ g[j] E[i − j]
            branchConv(workE, lenH, mPoly[k].data(), g, dst, 1);
            vDSP_vasmD(dst, 1, workO + (m - 1), 1, &half, dst, 1, static_cast<vDSP_Length>(lenH));
        } else {
            // z[2i + 1] = E[i − (m − 1)] + Σ g[j] O[i − j]
            branchConv(workO, lenH, mPoly[k].data(), g, dst, 1);
            vDSP_vasmD(dst, 1, workE + m, 1, &half, dst, 1, static_cast<vDSP_Length>(lenH));
        }

        std::memcpy(histE, workE + lenH, static_cast<size_t>(h) * dbl);
        std::memcpy(histO, workO + lenH, static_cast<size_t>(h) * dbl);
        if (k == 0) {
            // Clip in parallel per channel while `out` is hot in L1/L2 cache.
            const double ceiling = mCeiling;
            const double neg = -ceiling;
            vDSP_vclipD(dst, 1, &neg, &ceiling, dst, 1, static_cast<vDSP_Length>(lenH));
        }
        cur = dst;
        len = lenH;
    }
}

void TruePeakLimiter::processPlanar(double* left, double* right, int frames) {
    if (!mPrepared || !mEnabled || frames <= 0 || !left || !right) {
        return;
    }
    const int chunkMax = std::max(1, (kChunk * kOSMax) / std::max(mOS, 1));
    int offset = 0;
    double tpIn = 0.0;
    double minG = mG;
    while (offset < frames) {
        const int n = std::min(frames - offset, chunkMax);
        const int nOS = n * mOS;
        // Scrub non-finite inputs to 0 before cascade so NaN cannot poison 255-tap history.
        scrubNonFinitePlanarNeon(left + offset, right + offset, n);
        upsampleStereo(left + offset, right + offset, n, mOSL.data(), mOSR.data());
        tpIn = std::max(tpIn, limitOS(mOSL.data(), mOSR.data(), nOS, minG));
        downsampleStereo(mOSL.data(), mOSR.data(), nOS, left + offset, right + offset);
        offset += n;
    }
    mTruePeakIn = static_cast<float>(tpIn);
    mLastGain = static_cast<float>(minG);
}

void TruePeakLimiter::shiftDelay(
    double* ring,
    int nDel,
    int w,
    const double* in,
    double* out,
    int n) {
    // Ring delay via memcpy segments; heal w if concurrent recomputeWindow shrank mN.
    if (ring == nullptr || in == nullptr || out == nullptr || nDel <= 0 || n <= 0) {
        return;
    }
    if (w < 0 || w >= nDel) {
        w = 0;
    }
    const size_t dbl = sizeof(double);
    const int fromRing = std::min(n, nDel);
    const int firstRead = std::max(0, std::min(fromRing, nDel - w));
    std::memcpy(out, ring + w, static_cast<size_t>(firstRead) * dbl);
    std::memcpy(out + firstRead, ring, static_cast<size_t>(fromRing - firstRead) * dbl);
    if (n > nDel) {
        std::memcpy(out + nDel, in, static_cast<size_t>(n - nDel) * dbl);
    }
    if (n >= nDel) {
        // Every slot is replaced by one of the last nDel inputs.
        const int skip = n - nDel;
        int start = w + (skip % nDel);
        if (start >= nDel) {
            start -= nDel;
        }
        const int firstWrite = nDel - start;
        std::memcpy(ring + start, in + skip, static_cast<size_t>(firstWrite) * dbl);
        std::memcpy(ring, in + skip + firstWrite, static_cast<size_t>(start) * dbl);
    } else {
        const int firstWrite = std::max(0, std::min(n, nDel - w));
        std::memcpy(ring + w, in, static_cast<size_t>(firstWrite) * dbl);
        std::memcpy(ring, in + firstWrite, static_cast<size_t>(n - firstWrite) * dbl);
    }
}

double TruePeakLimiter::limitOS(double* left, double* right, int nOS, double& minG) {
    const int nDel = mN;
    if (nDel <= 0 || mBox <= 0 || nOS <= 0) {
        return 0.0;
    }
    const double targetBrick = mBrick;
    double brick = targetBrick;
    if (mBrickCurrent > targetBrick) {
        const double nextBrick = std::max(targetBrick, mBrickCurrent - mBrickStep * static_cast<double>(nOS));
        brick = nextBrick;
        mBrickCurrent = nextBrick;
        if (nextBrick <= targetBrick) {
            mBrickStep = 0.0;
        }
    } else {
        mBrickCurrent = targetBrick;
        mBrickStep = 0.0;
    }
    double* peak = mPeakOS.data();
    double* oldL = mDelayedL.data();
    double* oldR = mDelayedR.data();

    const int box = mBox;
    const bool dequeUnity = (mDequeCount == 0) ||
                            (mDequeHead >= 0 && mDequeHead < static_cast<int>(mDequeValue.size()) &&
                             mDequeValue[static_cast<size_t>(mDequeHead)] >= 1.0);
#if QUANTAP_TEST_HOOKS
    const bool allowUnityFastPath = !mDisableUnityFastPath;
#else
    constexpr bool allowUnityFastPath = true;
#endif
    const bool boxesSteady = allowUnityFastPath && box > 0 &&
                             mUnitySamples >= 4 * static_cast<int64_t>(box) &&
                             static_cast<int>(mBoxRing[0].size()) >= box &&
                             static_cast<int>(mBoxRing[1].size()) >= box &&
                             static_cast<int>(mBoxRing[2].size()) >= box &&
                             static_cast<int>(mDequeTime.size()) >= nDel + 1 &&
                             mDequeValue.size() == mDequeTime.size();
    const bool slewingBrick = mBrickCurrent > targetBrick || mBrickStep > 0.0;
    const bool canTryUnity = !slewingBrick && mG == 1.0 && dequeUnity && boxesSteady;

    double tpMax = 0.0;
    double fp = mFastPeak;
    double sp = mSlowPeak;
    if (canTryUnity) {
        // Fused NEON peak + dual-TC decay skips writing/reading mPeakOS on steady unity blocks.
        tpMax = computeStereoPeakAndEnvelopeOS(left, right, nOS, mFastDecay, mSlowDecay, fp, sp);
    } else {
        tpMax = computeStereoPeakOS(left, right, peak, nOS);
    }

    // Slot w holds sample from t - n; gain is smoothed sliding min over [t - n, t].
    int write = mWrite;
    if (write < 0 || write >= nDel) {
        write = 0;
        mWrite = 0;
    }
    shiftDelay(mDelayL.data(), nDel, write, left, oldL, nOS);
    shiftDelay(mDelayR.data(), nDel, write, right, oldR, nOS);
    {
        int w = write + (nOS % nDel);
        if (w >= nDel) {
            w -= nDel;
        }
        mWrite = w;
    }

    if (canTryUnity && tpMax <= brick) {
        mFastPeak = fp;
        mSlowPeak = sp;
        mT += nOS;
        mDequeHead = 0;
        mDequeCount = 1;
        mDequeTime[0] = mT - 1;
        mDequeValue[0] = 1.0;
        for (int j = 0; j < kBoxes; ++j) {
            int idx = mBoxIndex[j];
            if (idx < 0 || idx >= box) idx = 0;
            mBoxIndex[j] = (idx + (nOS % box)) % box;
        }
        if (mUnitySamples < (1LL << 60)) mUnitySamples += nOS;
        minG = std::min(minG, 1.0);
        // Only the first min(nDel, nOS) delayed samples came from prior blocks; the tail is already <= tpMax <= brick.
        const vDSP_Length clipN = static_cast<vDSP_Length>(std::min(nDel, nOS));
        const double lo = -brick;
        vDSP_vclipD(oldL, 1, &lo, &brick, oldL, 1, clipN);
        vDSP_vclipD(oldR, 1, &lo, &brick, oldR, 1, clipN);
        std::swap(mOSL, mDelayedL);
        std::swap(mOSR, mDelayedR);
        return tpMax;
    }

    if (canTryUnity) {
        // Rare first-transient fallback: populate mPeakOS for envelopeGains.
        (void)computeStereoPeakOS(left, right, peak, nOS);
    }

    // Gain lands in `peak` as each requirement is consumed.
    double* gain = peak;
    const double blockMin = envelopeGains(gain, nOS, brick);
    minG = std::min(minG, blockMin);

    applyLimitedGainsOS(oldL, oldR, gain, oldL, oldR, nOS, brick);
    std::swap(mOSL, mDelayedL);
    std::swap(mOSR, mDelayedR);
    return tpMax;
}

struct QuantapDSPTruePeakLimiterState {
    TruePeakLimiter lim;
};

extern "C" {

QuantapDSPTruePeakLimiterState* quantap_dsp_true_peak_limiter_create(void) {
    return std::make_unique<QuantapDSPTruePeakLimiterState>().release();
}

void quantap_dsp_true_peak_limiter_state_destroy(QuantapDSPTruePeakLimiterState* state) {
    auto owned = std::unique_ptr<QuantapDSPTruePeakLimiterState>(state);
}

void quantap_dsp_true_peak_limiter_state_prepare(
    QuantapDSPTruePeakLimiterState* state,
    double outputRate,
    int maxBlock,
    int multiplier) {
    if (state) {
        state->lim.prepare(outputRate, maxBlock, multiplier);
    }
}

void quantap_dsp_true_peak_limiter_state_set_rate(QuantapDSPTruePeakLimiterState* state, double outputRate, int multiplier) {
    if (state) {
        state->lim.setRate(outputRate, multiplier);
    }
}

void quantap_dsp_true_peak_limiter_state_set_ceiling_db(QuantapDSPTruePeakLimiterState* state, double db) {
    if (state) {
        state->lim.setCeilingDb(db);
    }
}

void quantap_dsp_true_peak_limiter_state_set_enabled(QuantapDSPTruePeakLimiterState* state, int enabled) {
    if (state) {
        state->lim.setEnabled(enabled != 0);
    }
}

void quantap_dsp_true_peak_limiter_state_reset(QuantapDSPTruePeakLimiterState* state) {
    if (state) {
        state->lim.reset();
    }
}

void quantap_dsp_true_peak_limiter_state_process_planar(
    QuantapDSPTruePeakLimiterState* state,
    double* left,
    double* right,
    int frames) {
    if (state) {
        state->lim.processPlanar(left, right, frames);
    }
}

int quantap_dsp_true_peak_limiter_state_look_ahead_samples(const QuantapDSPTruePeakLimiterState* state) {
    return state ? state->lim.lookAheadSamples() : 0;
}

int quantap_dsp_true_peak_limiter_state_look_ahead_tap_frames(const QuantapDSPTruePeakLimiterState* state) {
    return state ? state->lim.lookAheadTapFrames() : 0;
}

float quantap_dsp_true_peak_limiter_state_last_gain(const QuantapDSPTruePeakLimiterState* state) {
    return state ? state->lim.lastGain() : 1.0f;
}

float quantap_dsp_true_peak_limiter_state_true_peak_in(const QuantapDSPTruePeakLimiterState* state) {
    return state ? state->lim.truePeakIn() : 0.0f;
}

double quantap_dsp_true_peak_limiter_state_ceiling_db(const QuantapDSPTruePeakLimiterState* state) {
    return state ? state->lim.ceilingDb() : TruePeakLimiter::kDefaultCeilingDb;
}

float quantap_dsp_true_peak_limiter_state_overshoot(const QuantapDSPTruePeakLimiterState* state) {
    return state ? state->lim.overshoot() : 1.0f;
}

int quantap_dsp_true_peak_limiter_state_delay_capacity(const QuantapDSPTruePeakLimiterState* state) {
    return state ? state->lim.delayCapacity() : 0;
}

int quantap_dsp_true_peak_limiter_state_work_capacity(const QuantapDSPTruePeakLimiterState* state) {
    return state ? state->lim.workCapacity() : 0;
}

int quantap_dsp_true_peak_limiter_state_oversampling(const QuantapDSPTruePeakLimiterState* state) {
    return state ? state->lim.oversampling() : 0;
}

double quantap_dsp_true_peak_limiter_state_detection_rate(const QuantapDSPTruePeakLimiterState* state) {
    return state ? state->lim.detectionRate() : 0.0;
}

int quantap_dsp_true_peak_limiter_state_cascade_delay_samples(const QuantapDSPTruePeakLimiterState* state) {
    return state ? state->lim.cascadeDelay() : 0;
}

int quantap_dsp_true_peak_limiter_oversampling_for_rate(double outputRate) {
    return TruePeakLimiter::oversamplingFor(outputRate);
}

int quantap_dsp_true_peak_limiter_cascade_delay_for_oversampling(int oversampling) {
    return TruePeakLimiter::cascadeDelaySamples(oversampling);
}

int quantap_dsp_true_peak_limiter_stage_taps(int stage) {
    return TruePeakLimiter::stageTaps(stage);
}

int quantap_dsp_true_peak_limiter_state_stage_count(const QuantapDSPTruePeakLimiterState* state) {
    return state ? state->lim.stages() : 0;
}

} // extern "C"
