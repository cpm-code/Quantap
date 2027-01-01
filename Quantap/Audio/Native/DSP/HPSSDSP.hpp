#pragma once

#include "QuantapCBridge.h"

#include <Accelerate/Accelerate.h>
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <vector>

/// 75% overlap (25% hop) Hann STFT HPSS with Bark-adaptive percussive median width and rate-scaled history.
class HPSSDSP {
  public:
    static constexpr int kHistory = 17;
    static constexpr int kMaxHistory = 65;
    static constexpr int kMedianBins = 17;
    static constexpr int kMinPercRadius = 7;
    static constexpr int kMaxPercRadius = 20;
    static constexpr int kMaxMedianBins = 2 * kMaxPercRadius + 1;
    static constexpr int kMaxFFT = 1024;
    static constexpr int kShortMinPrimaryFFT = 256;
    static constexpr int kShortHistory = 25;
    static constexpr int kMaxShortHistory = 65;
    static constexpr int kShortMinPercRadius = 9;
    static constexpr double kDualCrossLoHz = 1500.0;
    static constexpr double kDualCrossHiHz = 2500.0;
    static constexpr double kDualMaxShortBinHz = 400.0;
    static constexpr double kDefaultSampleRate = 44100.0;

    static int fftLength(int blockFrames);

    explicit HPSSDSP(int blockFrames, double sampleRate = kDefaultSampleRate);
    ~HPSSDSP();

    HPSSDSP(const HPSSDSP&) = delete;
    HPSSDSP& operator=(const HPSSDSP&) = delete;

    int fftN() const { return mFFTN; }
    int hop() const { return mHop; }
    int bins() const { return mBins; }
    int shortFFTN() const { return mShortFFTN; }
    int shortHop() const { return mShortHop; }
    int shortBins() const { return mShortBins; }
    int shortHistoryHops() const { return mShortHistoryCap; }
    bool dualWindowActive() const { return mDualWindowActive; }
    double sampleRate() const { return mSampleRate; }
    int historyHops() const { return mHistoryCap; }
    double releaseCoeff() const { return mReleaseCoeff; }
    int percLoAt(int bin) const {
        return (bin >= 0 && bin < mBins) ? static_cast<int>(mPercLo[static_cast<size_t>(bin)]) : 0;
    }
    int percHiAt(int bin) const {
        return (bin >= 0 && bin < mBins) ? static_cast<int>(mPercHi[static_cast<size_t>(bin)]) : 0;
    }
    int percRadiusAt(int bin) const {
        if (bin < 0 || bin >= mBins) return 0;
        const int lo = static_cast<int>(mPercLo[static_cast<size_t>(bin)]);
        const int hi = static_cast<int>(mPercHi[static_cast<size_t>(bin)]);
        return (hi - lo) / 2;
    }
    double binWeightAt(int bin) const {
        return (bin >= 0 && bin < mBins) ? mBinWeight[static_cast<size_t>(bin)] : 0.0;
    }
    /// Primary FFT setup. A null setup must not open a graph or write a silent mix.
    bool primaryReady() const { return mSetup != nullptr; }
    /// Medians of the most recent hop (`bins()` each) — test oracle hooks.
    const double* lastHarmonicMedians() const { return mHarm.data(); }
    const double* lastPercussiveMedians() const { return mPerc.data(); }

    void setSampleRate(double sampleRate) QUANTAP_RT;
    void reset() QUANTAP_RT;
    void split(
        const double* input,
        int frames,
        double* harmonic,
        double* percussive,
        double* mixOut) QUANTAP_RT;
    void fillMix(const double* input, int frames, double* mixOut) QUANTAP_RT;

  private:
    void prepareForSampleRate(double sampleRate, bool force) QUANTAP_RT;
    void run(
        const double* input,
        int frames,
        double* harmonic,
        double* percussive,
        double* mixOut) QUANTAP_RT;
    double processHop(const double* samples, bool reconstruct) QUANTAP_RT;
    void processShortHop(const double* samples) QUANTAP_RT;
    void emitTime(int frames, double* harmonic, double* percussive) QUANTAP_RT;

  public:
    /// Sorted sliding window, ≤ `kMedianBins` / `kHistory` entries.
    /// One linear pass per insert / remove (a memmove) beats heaps at this size, and the order statistics are exact.
    static inline void sortedInsert(double* sorted, int& count, double value) {
        if (value == value && (count == 0 || sorted[count - 1] == sorted[count - 1])) {
            int lo = 0;
            int hi = count;
            while (lo < hi) {
                const int mid = (lo + hi) >> 1;
                if (value < sorted[mid]) {
                    hi = mid;
                } else {
                    lo = mid + 1;
                }
            }
            if (lo < count) {
                std::memmove(
                    sorted + lo + 1,
                    sorted + lo,
                    static_cast<size_t>(count - lo) * sizeof(double));
            }
            sorted[lo] = value;
            count += 1;
            return;
        }
        int i = count;
        while (i > 0) {
            const double prev = sorted[i - 1];
            const bool less = (prev != prev) ? (value == value) : ((value != value) ? false : (value < prev));
            if (!less) {
                break;
            }
            sorted[i] = prev;
            i -= 1;
        }
        sorted[i] = value;
        count += 1;
    }

    static inline void sortedRemove(double* sorted, int& count, double value) {
        if (count <= 0) {
            return;
        }
        const uint64_t bits = __builtin_bit_cast(uint64_t, value);
        int i = 0;
        while (i < count - 1 && __builtin_bit_cast(uint64_t, sorted[i]) != bits) {
            i += 1;
        }
        std::memmove(sorted + i, sorted + i + 1, static_cast<size_t>(count - 1 - i) * sizeof(double));
        count -= 1;
    }

    static inline void sortedReplace(double* sorted, int count, double oldVal, double newVal) {
        if (count <= 0) {
            return;
        }
        const uint64_t oldBits = __builtin_bit_cast(uint64_t, oldVal);
        const uint64_t newBits = __builtin_bit_cast(uint64_t, newVal);
        if (oldBits == newBits) {
            return;
        }
        if (oldVal == oldVal && newVal == newVal && sorted[count - 1] == sorted[count - 1]) {
            int lo = 0;
            int hi = count;
            while (lo < hi) {
                const int mid = (lo + hi) >> 1;
                if (sorted[mid] < oldVal) {
                    lo = mid + 1;
                } else {
                    hi = mid;
                }
            }
            int oldIdx = lo;
            while (oldIdx < count - 1 && __builtin_bit_cast(uint64_t, sorted[oldIdx]) != oldBits) {
                oldIdx += 1;
            }
            if (oldIdx >= count || __builtin_bit_cast(uint64_t, sorted[oldIdx]) != oldBits) {
                oldIdx = 0;
                while (oldIdx < count - 1 && __builtin_bit_cast(uint64_t, sorted[oldIdx]) != oldBits) {
                    oldIdx += 1;
                }
            }
            int i = oldIdx;
            if (newVal > oldVal) {
                while (i + 1 < count && sorted[i + 1] < newVal) {
                    sorted[i] = sorted[i + 1];
                    i += 1;
                }
            } else if (newVal < oldVal) {
                while (i > 0 && sorted[i - 1] > newVal) {
                    sorted[i] = sorted[i - 1];
                    i -= 1;
                }
            }
            sorted[i] = newVal;
            return;
        }
        int c = count;
        sortedRemove(sorted, c, oldVal);
        sortedInsert(sorted, c, newVal);
    }

    static inline double medianSorted(const double* sorted, int count) {
        if (count <= 0) {
            return 0.0;
        }
        if (count % 2 == 1) {
            return sorted[count / 2];
        }
        return 0.5 * (sorted[count / 2 - 1] + sorted[count / 2]);
    }

  private:
    int mFFTN = 0;
    int mHop = 0;
    int mMaxFrames = 0;
    int mBins = 0;
    double mSampleRate = kDefaultSampleRate;
    int mHistoryCap = kHistory;
    int mMixHalf = 0;
    int mLongLowMixHalf = 0;
    bool mFullBinsDirty = false;
    double mReleaseCoeff = 0.55;
    double mShortReleaseCoeff = 0.861;
    vDSP_Length mLog2n = 0;
    FFTSetupD mSetup = nullptr;

    int mShortFFTN = 0;
    int mShortHop = 0;
    int mShortBins = 0;
    int mShortHistoryCap = kShortHistory;
    int mShortMixHalf = 0;
    bool mDualWindowActive = false;
    vDSP_Length mShortLog2n = 0;
    FFTSetupD mShortSetup = nullptr;

    int mHistWrite = 0;
    int mHistFilled = 0;
    int mShortHistWrite = 0;
    int mShortHistFilled = 0;
    int mLongPendingCount = 0;
    int mCarryCount = 0;
    int mOutCount = 0;
    double mPrevHopMix = 0;
    double mLongLowEH = 0.0;
    double mLongLowEP = 0.0;
    double mShortEH = 0.0;
    double mShortEP = 0.0;

    std::vector<double> mWindow;
    std::vector<int16_t> mPercLo;
    std::vector<int16_t> mPercHi;
    std::vector<double> mBinWeight;
    std::vector<double> mLongLowWeight;
    std::vector<double> mLongPending;
    /// Bin-major magnitude history: `mMagHist[k * mHistoryCap + slot]`, stride `mHistoryCap` (<= `kMaxHistory`).
    std::vector<double> mMagHist;
    /// Per-bin sorted copy of that window (`mHistFilled` live entries each).
    std::vector<double> mHarmSorted;
    /// Sorted frequency window that slides across one hop's magnitudes (<= `kMaxMedianBins`).
    std::vector<double> mPercSorted;
    std::vector<double> mInHist;
    std::vector<double> mInCarry;
    std::vector<double> mInScratch;
    std::vector<double> mOlaH;
    std::vector<double> mOlaP;
    std::vector<double> mOutH;
    std::vector<double> mOutP;
    std::vector<double> mTime;
    std::vector<double> mRe;
    std::vector<double> mIm;
    std::vector<double> mMag;
    std::vector<double> mHarm;
    std::vector<double> mPerc;
    std::vector<double> mHr;
    std::vector<double> mHi;

    std::vector<double> mShortWindow;
    std::vector<int16_t> mShortPercLo;
    std::vector<int16_t> mShortPercHi;
    std::vector<double> mShortBinWeight;
    std::vector<double> mShortMagHist;
    std::vector<double> mShortHarmSorted;
    std::vector<double> mShortPercSorted;
    std::vector<double> mShortInHist;
    std::vector<double> mShortRe;
    std::vector<double> mShortIm;
    std::vector<double> mShortMag;
    std::vector<double> mShortHarm;
    std::vector<double> mShortPerc;
};
