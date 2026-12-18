#pragma once

#include <Accelerate/Accelerate.h>
#include <cstdint>
#include <cstring>
#include <vector>

/// 50% hop Hann STFT HPSS with the FFT capped at 1024; runs in -O3 C++ so Debug listening does not miss the 93 ms TAP block.
class HPSSDSP {
  public:
    static constexpr int kHistory = 17;
    static constexpr int kMedianBins = 17;
    static constexpr int kMaxFFT = 1024;

    static int fftLength(int blockFrames);
    static int hopLength(int blockFrames);

    explicit HPSSDSP(int blockFrames);
    ~HPSSDSP();

    HPSSDSP(const HPSSDSP&) = delete;
    HPSSDSP& operator=(const HPSSDSP&) = delete;

    int fftN() const { return mFFTN; }
    int hop() const { return mHop; }
    int bins() const { return mBins; }
    /// Primary FFT setup. A null setup must not open a graph or write a silent mix.
    bool primaryReady() const { return mSetup != nullptr; }
    /// Medians of the most recent hop (`bins()` each) — test oracle hooks.
    const double* lastHarmonicMedians() const { return mHarm.data(); }
    const double* lastPercussiveMedians() const { return mPerc.data(); }

    void reset();
    void split(
        const double* input,
        int frames,
        double* harmonic,
        double* percussive,
        double* mixOut);
    void fillMix(const double* input, int frames, double* mixOut);

  private:
    void run(
        const double* input,
        int frames,
        double* harmonic,
        double* percussive,
        double* mixOut);
    double processHop(const double* samples, bool reconstruct);
    void emitTime(int frames, double* harmonic, double* percussive);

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
        if (oldVal == oldVal && newVal == newVal && sorted[count - 1] == sorted[count - 1]) {
            const uint64_t oldBits = __builtin_bit_cast(uint64_t, oldVal);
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
            int insLo = 0;
            int insHi = count;
            while (insLo < insHi) {
                const int mid = (insLo + insHi) >> 1;
                if (newVal < sorted[mid]) {
                    insHi = mid;
                } else {
                    insLo = mid + 1;
                }
            }
            const int dst = insLo > oldIdx ? insLo - 1 : insLo;
            if (dst > oldIdx) {
                std::memmove(
                    sorted + oldIdx,
                    sorted + oldIdx + 1,
                    static_cast<size_t>(dst - oldIdx) * sizeof(double));
            } else if (dst < oldIdx) {
                std::memmove(
                    sorted + dst + 1,
                    sorted + dst,
                    static_cast<size_t>(oldIdx - dst) * sizeof(double));
            }
            sorted[dst] = newVal;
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
    vDSP_Length mLog2n = 0;
    FFTSetupD mSetup = nullptr;

    int mHistWrite = 0;
    int mHistFilled = 0;
    int mCarryCount = 0;
    int mOutCount = 0;
    double mPrevHopMix = 0;

    std::vector<double> mWindow;
    /// Bin-major magnitude history: `mMagHist[k * kHistory + slot]`, so the
    /// per-bin time window is one contiguous line rather than a `mBins` stride.
    std::vector<double> mMagHist;
    /// Per-bin sorted copy of that window (`mHistFilled` live entries each).
    std::vector<double> mHarmSorted;
    /// Sorted frequency window that slides across one hop's magnitudes.
    std::vector<double> mPercSorted;
    std::vector<double> mInHist;
    std::vector<double> mInCarry;
    std::vector<double> mInScratch;
    std::vector<double> mOlaH;
    std::vector<double> mOlaP;
    std::vector<double> mOutH;
    std::vector<double> mOutP;
    std::vector<double> mTime;
    std::vector<double> mTimeH;
    std::vector<double> mRe;
    std::vector<double> mIm;
    std::vector<double> mMag;
    std::vector<double> mHarm;
    std::vector<double> mPerc;
    std::vector<double> mHr;
    std::vector<double> mHi;
};
