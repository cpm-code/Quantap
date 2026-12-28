#pragma once

#include "DSPBlock.h"
#include "DSPToneEQ.h"
#include "DSPQuantizer.h"
#include "DSPTruePeakLimiter.h"
#include "HPSSDSP.hpp"
#include "LockFreePCMRingBuffer.hpp"

#include "DSPBlockToneState.hpp"
#include "DSPCrossfeed.hpp"
#include "DSPLoudness.hpp"
#include "AudioDeadlineShared.h"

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
    void process(const double* left, const double* right, int frames, double sampleRate, double* mixOut) {
        double sr = std::max(sampleRate, 1.0);
        if (!didInit) {
            warmupRemain = (int)(0.25 * sr);
            didInit = true;
        }
        double atk = 1.0 - std::exp(-1.0 / (0.002 * sr));
        double rel = 1.0 - std::exp(-1.0 / (0.050 * sr));
        double slowA = 1.0 - std::exp(-1.0 / (0.080 * sr));
        int holdN = std::max(1, (int)(0.040 * sr));
        for (int i = 0; i < frames; i++) {
            double x = 0.5 * (left[i] + right[i]);
            double fast = std::fabs(x - prev);
            prev = x;
            slow += slowA * (fast - slow);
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
    QuantapHybrid(int block, int mult)
        : hpssL(std::max(block, 1)), hpssR(std::max(block, 1)) {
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
    QuantapBandwidth(int block, int mult)
        : blockFrames(std::max(block, 1)),
          multiplier(std::max(mult, 1)),
          outFrames(blockFrames * multiplier),
          hpssL(blockFrames),
          hpssR(blockFrames) {}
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
    double outGainTargetL = 1.0;
    double outGainTargetR = 1.0;
    int outGainPrimed = 0;
    int outGainRampLeft = 0;
    double outGainStepL = 0.0;
    double outGainStepR = 0.0;
    int solo = 0;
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
