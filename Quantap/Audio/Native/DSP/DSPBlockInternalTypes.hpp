#pragma once

#include "DSPBlock.h"
#include "DSPToneEQ.h"
#include "DSPQuantizer.h"
#include "DSPTruePeakLimiter.h"
#include "HPSSDSP.hpp"
#include "LockFreePCMRingBuffer.hpp"

#include "DSPBlockToneState.hpp"
#include "DSPCrossfeed.hpp"
#include "DSPBinaural.hpp"
#include "DSPLoudness.hpp"
#include "AudioDeadlineShared.h"
#include <arm_neon.h>

struct DelayLine {
    int length = 0;
    int w = 0;
    std::vector<double> buf;
    explicit DelayLine(int n = 0) { reset(n); }
    void reset(int n) {
        length = std::max(0, n);
        buf.assign((size_t)std::max(length, 1), 0);
        w = 0;
    }
    void ensureCap(int cap) {
        size_t need = (size_t)std::max(cap, 1);
        if (buf.size() < need) buf.assign(need, 0);
    }
    void rewind(int n) {
        const int cap = (int)buf.size();
        length = std::max(0, n);
        if (length > cap) length = cap;
        w = 0;
        std::fill(buf.begin(), buf.end(), 0);
    }
    void clear() {
        w = 0;
        std::fill(buf.begin(), buf.end(), 0);
    }
    void process(const double* input, double* output, int frames) {
        if (length == 0) {
            if (input != output) memcpy(output, input, (size_t)frames * sizeof(double));
            return;
        }
        int inOff = 0, outOff = 0, left = frames;
        while (left > 0) {
            int chunk = std::min(left, length - w);
            memcpy(output + outOff, buf.data() + w, (size_t)chunk * sizeof(double));
            memcpy(buf.data() + w, input + inOff, (size_t)chunk * sizeof(double));
            w += chunk;
            if (w == length) w = 0;
            inOff += chunk;
            outOff += chunk;
            left -= chunk;
        }
    }
    void pushOnly(const double* input, int frames) {
        if (length <= 0) return;
        int left = frames, inOff = 0;
        while (left > 0) {
            int chunk = std::min(left, length - w);
            memcpy(buf.data() + w, input + inOff, (size_t)chunk * sizeof(double));
            w += chunk;
            if (w == length) w = 0;
            inOff += chunk;
            left -= chunk;
        }
    }
};

struct Crossover {
    std::vector<double> taps, rev, hist, padded;
    int delay = 0;
    void set(const double* src, int n, int blockFrames) {
        int odd = std::max(n, 0);
        if (src == nullptr || odd <= 0) {
            taps.clear();
            rev.clear();
            hist.clear();
            padded.clear();
            delay = 0;
            return;
        }
        if ((int)taps.size() != odd) taps.assign((size_t)odd, 0);
        memcpy(taps.data(), src, (size_t)odd * sizeof(double));
        if ((int)rev.size() != odd) rev.assign((size_t)odd, 0);
        for (int i = 0; i < odd; i++) rev[(size_t)i] = taps[(size_t)(odd - 1 - i)];
        delay = (odd - 1) / 2;
        int nHist = odd - 1;
        if ((int)hist.size() != nHist)
            hist.assign((size_t)nHist, 0);
        else
            std::fill(hist.begin(), hist.end(), 0);
        size_t need = (size_t)nHist + (size_t)std::max(blockFrames, 1);
        if (padded.size() < need)
            padded.assign(need, 0);
        else
            std::fill(padded.begin(), padded.end(), 0);
    }
    void clear() {
        std::fill(hist.begin(), hist.end(), 0);
        std::fill(padded.begin(), padded.end(), 0);
    }
    bool loadSameSize(const double* src, int n) {
        if (src == nullptr || n <= 0 || (size_t)n != taps.size() || rev.size() != taps.size()) return false;
        memcpy(taps.data(), src, (size_t)n * sizeof(double));
        for (int i = 0; i < n; i++) rev[(size_t)i] = taps[(size_t)(n - 1 - i)];
        delay = (n - 1) / 2;
        clear();
        return true;
    }
    void split(const double* input, int frames, double* low, double* high) {
        int nTaps = (int)taps.size();
        int nHist = (int)hist.size();
        if (frames <= 0 || nTaps <= 0) return;
        int maxFrames = (int)padded.size() - nHist;
        if (maxFrames <= 0) return;
        if (frames > maxFrames) {
            int done = 0;
            while (done < frames) {
                int n = frames - done;
                if (n > maxFrames) n = maxFrames;
                split(input + done, n, low + done, high + done);
                done += n;
            }
            return;
        }
        if (nHist > 0) memcpy(padded.data(), hist.data(), (size_t)nHist * sizeof(double));
        memcpy(padded.data() + nHist, input, (size_t)frames * sizeof(double));
        vDSP_convD(padded.data(), 1, rev.data(), 1, low, 1, (vDSP_Length)frames, (vDSP_Length)nTaps);
        vDSP_vsubD(low, 1, padded.data() + (nHist - delay), 1, high, 1, (vDSP_Length)frames);
        if (nHist == 0) return;
        if (frames >= nHist) {
            memcpy(hist.data(), input + (frames - nHist), (size_t)nHist * sizeof(double));
        } else {
            int keep = nHist - frames;
            if (keep > 0) memmove(hist.data(), hist.data() + frames, (size_t)keep * sizeof(double));
            memcpy(hist.data() + keep, input, (size_t)frames * sizeof(double));
        }
    }
};

struct Detector {
    double mix = 0, slow = 1, prev = 0;
    double cachedSR = 0, cachedAtk = 0, cachedRel = 0, cachedSlowA = 0;
    int cachedHoldN = 1;
    int warmupRemain = 0, holdRemain = 0;
    bool didInit = false;
    void clear() {
        mix = 0;
        slow = 1;
        prev = 0;
        warmupRemain = 0;
        holdRemain = 0;
        didInit = false;
    }
    static bool blockSafeFinite(const double* left, const double* right, int frames) QUANTAP_RT {
        const float64x2_t vLim = vdupq_n_f64(1e150);
        uint64x2_t ok = vdupq_n_u64(~uint64_t{0});
        int i = 0;
        for (; i + 4 <= frames; i += 4) {
            const uint64x2_t m0 = vcleq_f64(vabsq_f64(vld1q_f64(left + i)), vLim);
            const uint64x2_t m1 = vcleq_f64(vabsq_f64(vld1q_f64(left + i + 2)), vLim);
            const uint64x2_t m2 = vcleq_f64(vabsq_f64(vld1q_f64(right + i)), vLim);
            const uint64x2_t m3 = vcleq_f64(vabsq_f64(vld1q_f64(right + i + 2)), vLim);
            ok = vandq_u64(ok, vandq_u64(vandq_u64(m0, m1), vandq_u64(m2, m3)));
        }
        if ((vgetq_lane_u64(ok, 0) & vgetq_lane_u64(ok, 1)) == 0) {
            return false;
        }
        for (; i < frames; ++i) {
            if (!(std::fabs(left[i]) <= 1e150) || !(std::fabs(right[i]) <= 1e150)) {
                return false;
            }
        }
        return true;
    }
    void process(const double* left, const double* right, int frames, double sampleRate, double* mixOut) {
        const double sr = std::isfinite(sampleRate) ? std::max(sampleRate, 1.0) : 1.0;
        if (!didInit) {
            warmupRemain = (int)(0.25 * sr);
            didInit = true;
        }
        if (sr != cachedSR) {
            cachedSR = sr;
            cachedAtk = 1.0 - std::exp(-1.0 / (0.002 * sr));
            cachedRel = 1.0 - std::exp(-1.0 / (0.050 * sr));
            cachedSlowA = 1.0 - std::exp(-1.0 / (0.080 * sr));
            cachedHoldN = std::max(1, (int)(0.040 * sr));
        }
        if (!std::isfinite(prev)) prev = 0.0;
        if (!std::isfinite(slow) || slow < 0.0) slow = 1.0;
        if (!std::isfinite(mix)) mix = 0.0;
        const double atk = cachedAtk;
        const double rel = cachedRel;
        const double slowA = cachedSlowA;
        const int holdN = cachedHoldN;
        if (std::fabs(prev) <= 1e150 && slow <= 1e150 && blockSafeFinite(left, right, frames)) {
            double p = prev;
            double s = slow;
            double m = mix;
            int warm = warmupRemain;
            int hold = holdRemain;
            for (int i = 0; i < frames; i++) {
                const double x = 0.5 * (left[i] + right[i]);
                const double fast = std::fabs(x - p);
                p = x;
                s += slowA * (fast - s);
                const bool armed = warm <= 0;
                if (warm > 0) warm -= 1;
                const double floor = std::max(s, 1e-12);
                if (armed && fast > 4.0 * floor)
                    hold = holdN;
                else if (armed && m > 0.5 && fast > 2.0 * floor)
                    hold = std::max(hold, 1);
                const double target = hold > 0 ? 1.0 : 0.0;
                if (hold > 0) hold -= 1;
                const double a = target > m ? atk : rel;
                m += a * (target - m);
                mixOut[i] = m;
            }
            prev = p;
            slow = s < 0.0 ? 0.0 : s;
            mix = m;
            warmupRemain = warm;
            holdRemain = hold;
            return;
        }
        for (int i = 0; i < frames; i++) {
            const double l = std::isfinite(left[i]) ? left[i] : 0.0;
            const double r = std::isfinite(right[i]) ? right[i] : 0.0;
            double x = 0.5 * (l + r);
            if (!std::isfinite(x)) x = 0.0;
            double fast = std::fabs(x - prev);
            if (!std::isfinite(fast)) fast = 0.0;
            prev = x;
            slow += slowA * (fast - slow);
            if (!std::isfinite(slow) || slow < 0.0) slow = 0.0;
            bool armed = warmupRemain <= 0;
            if (warmupRemain > 0) warmupRemain -= 1;
            double floor = std::max(slow, 1e-12);
            if (armed && fast > 4.0 * floor)
                holdRemain = holdN;
            else if (armed && mix > 0.5 && fast > 2.0 * floor)
                holdRemain = std::max(holdRemain, 1);
            double target = holdRemain > 0 ? 1.0 : 0.0;
            if (holdRemain > 0) holdRemain -= 1;
            double a = target > mix ? atk : rel;
            mix += a * (target - mix);
            if (!std::isfinite(mix)) mix = 0.0;
            mixOut[i] = mix;
        }
    }
};

struct QuantapHybrid {
    int transient = 0;
    int blockFrames = 0;
    int multiplier = 1;
    int outFrames = 0;
    int spectral = 0;
    int hpss = 0;
    double sampleRate = kPCMMinRate;
    InterpolatorDSP *unitLinL = nullptr, *unitLinR = nullptr, *unitMinL = nullptr, *unitMinR = nullptr;
    std::unique_ptr<InterpolatorDSP> ownedLinL, ownedLinR, ownedMinL, ownedMinR;
    DelayLine delayL, delayR, mixDelay;
    Crossover xoL, xoR;
    HPSSDSP hpssL, hpssR;
    Detector detector;
    double prevTapMix = 0;
    std::vector<double> lowL, lowR, highL, highR, linL, linR, minOutL, minOutR, alignedL, alignedR, scratch, mix, mixHR, mixDelayed;
    QuantapHybrid(int block, int mult, double sr = kPCMMinRate)
        : sampleRate(sr > 1 ? sr : 1),
          hpssL(std::max(block, 1), sampleRate),
          hpssR(std::max(block, 1), sampleRate) {
        blockFrames = std::max(block, 1);
        multiplier = std::max(mult, 1);
        outFrames = blockFrames * multiplier;
    }
};

void sizeHybrid(QuantapHybrid* h);

struct QuantapBandwidth {
    int blockFrames = 0, multiplier = 0, outFrames = 0, hpss = 0;
    double sampleRate = 0;
    InterpolatorDSP *brickL = nullptr, *brickR = nullptr;
    std::unique_ptr<InterpolatorDSP> ownedBrickL, ownedBrickR;
    DelayLine delayL, delayR, mixDelay;
    HPSSDSP hpssL, hpssR;
    Detector detector;
    double prevTapMix = 0;
    int delayBrick = 0;
    std::vector<double> brickLbuf, brickRbuf, wideL, wideR, alignedL, alignedR, harmL, harmR, percL, percR, scratch, mix, mixHR, mixDelayed;
    QuantapBandwidth(int block, int mult, double sr = kPCMMinRate)
        : blockFrames(std::max(block, 1)),
          multiplier(std::max(mult, 1)),
          outFrames(blockFrames * multiplier),
          sampleRate(sr > 1 ? sr : 1),
          hpssL(blockFrames, sampleRate),
          hpssR(blockFrames, sampleRate) {}
};

struct QuantapCascade {
    int stages = 0;
    std::vector<InterpolatorDSP*> left, right;
    std::vector<std::unique_ptr<InterpolatorDSP>> owned;
    std::vector<int> frames;
    std::vector<double> bufL, bufR;
    std::vector<size_t> bufOffset;
};

struct QuantapDSPBlock {
    int blockFrames = 0;
    int multiplier = 1;
    int outFrames = 0;
    int outputBits = 24;
    int sourceBits = 0;
    /// Ring container width: 32 packs 24-bit output left-justified in int32; 24 packs 6-byte stereo.
    int containerBits = 24;
    int truePeak = 1;
    int zohHold = 0;
    double sampleRate = kPCMMinRate;
    std::atomic<double> publishedSampleRate{kPCMMinRate};
    double preLimiterGain = 1.0;
    double dcRate = 0.0;
    double dcR = 0.0;
    double dcNorm = 1.0;
    double dcPrevInL = 0.0;
    double dcPrevInR = 0.0;
    double dcPrevOutL = 0.0;
    double dcPrevOutR = 0.0;
    double outGainL = 1.0;
    double outGainR = 1.0;
    float preOutGainPeakL = 0.0f;
    float preOutGainPeakR = 0.0f;
    bool hasPreOutGainPeaks = false;
    double outGainTargetL = 1.0;
    double outGainTargetR = 1.0;
    double holdGainL = 1.0;
    double holdGainR = 1.0;
    double holdGainTargetL = 1.0;
    double holdGainTargetR = 1.0;
    double holdGainStepL = 0.0;
    double holdGainStepR = 0.0;
    int holdGainRampLeft = 0;
    int holdGainPrimed = 0;
    int outGainPrimed = 0;
    int outGainRampLeft = 0;
    double outGainStepL = 0.0;
    double outGainStepR = 0.0;
    double ispHeadroomGain = 1.0;
    double ispHeadroomTarget = 1.0;
    double ispHeadroomStep = 0.0;
    int ispHeadroomRampLeft = 0;
    int ispHeadroomPrimed = 0;
    int solo = 0;
    uint64_t ingressStartByte = 0;
    bool hasIngressStartByte = false;
    InterpolatorDSP *upL = nullptr, *upR = nullptr;
    void *quantizer = nullptr, *limiter = nullptr;
    QuantapToneEQ* tone = nullptr;
    QuantapHybrid* hybrid = nullptr;
    QuantapBandwidth* bandwidth = nullptr;
    QuantapCascade* cascade = nullptr;
    int ownsHybrid = 0;
    int ownsBandwidth = 0;
    int ownsCascade = 0;
    double toneABPhase = 0;
    int toneABPrimed = 0;
    int toneABDelayFrames = 0;
    DelayLine toneABDryDelayL, toneABDryDelayR;
    std::atomic<float> deltaPeak{0};
    QuantapLoudness loudness;
    QuantapCrossfeed xfeed;
    QuantapBinaural binaural;
    std::vector<double> inL, inR, dryL, dryR, outL, outR;
    std::vector<float> scratch;
    std::vector<int16_t> i16;
    std::vector<int32_t> i32;
    DelayLine oneXRawL, oneXRawR;
    std::vector<double> oneXScratchL, oneXScratchR;
    int oneXDelay = 0;
    int oneXHold = 0;
    int oneXQuiet = 0;
    int oneXWarm = 0;
    int oneXFadePos = 0;
    int oneXFadeLen = 0;
    double oneXMix = 0;
    double oneXFadeFrom = 0;
    double oneXFadeTo = 0;
    int oneXTransparent = 0;
};
