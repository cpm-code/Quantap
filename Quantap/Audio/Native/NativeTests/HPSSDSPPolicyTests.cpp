#include "DSPBlock.h"
#include "DSPBlockXInternal.h"
#include "DSPParameterPresentationBridge.h"
#include "HPSSDSP.h"
#include "HPSSDSP.hpp"
#include "LivePipelineBridge.h"
#include "NativeTestAssert.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <numbers>
#include <vector>

namespace HPSSDSPPolicyTestsSupport {

struct HPSSBlock {
    std::vector<double> harmonic;
    std::vector<double> percussive;
    std::vector<double> mix;
};

inline void splitBlock(QuantapHPSS* hpss, const std::vector<double>& input, HPSSBlock& out, bool withMix = false) {
    const size_t frames = input.size();
    out.harmonic.assign(frames, 0.0);
    out.percussive.assign(frames, 0.0);
    out.mix.assign(frames, 0.0);
    quantap_hpss_split(
        hpss,
        input.data(),
        intptr_t(frames),
        out.harmonic.data(),
        out.percussive.data(),
        withMix ? out.mix.data() : nullptr);
}

inline QuantapHPSS* openHPSS(int frames) {
    QuantapHPSSOpen opened{};
    quantap_hpss_open(frames, &opened);
    return opened.hpss;
}

} // namespace HPSSDSPPolicyTestsSupport

namespace {
using namespace HPSSDSPPolicyTestsSupport;

void testSineEnergyStaysMostlyHarmonic() {
    constexpr int frames = 1024;
    QuantapHPSS* hpss = openHPSS(frames);
    QUANTAP_NATIVE_EXPECT(hpss != nullptr);
    if (hpss == nullptr) {
        return;
    }
    std::vector<double> x(frames);
    HPSSBlock out;
    double inE = 0.0;
    double outE = 0.0;
    double harmE = 0.0;
    double percE = 0.0;
    for (int block = 0; block < 12; ++block) {
        for (int i = 0; i < frames; ++i) {
            x[size_t(i)] = 0.25 * std::sin(2.0 * std::numbers::pi * 1000.0 * double(block * frames + i) / kPCMRate44100);
        }
        splitBlock(hpss, x, out);
        if (block < 4) {
            continue;
        }
        for (int i = 0; i < frames; ++i) {
            const double h = out.harmonic[size_t(i)];
            const double p = out.percussive[size_t(i)];
            inE += x[size_t(i)] * x[size_t(i)];
            outE += (h + p) * (h + p);
            harmE += h * h;
            percE += p * p;
        }
    }
    QUANTAP_NATIVE_EXPECT(inE > 1.0);
    const double ratio = outE / inE;
    QUANTAP_NATIVE_EXPECT(ratio > 0.6);
    QUANTAP_NATIVE_EXPECT(ratio < 1.6);
    QUANTAP_NATIVE_EXPECT(harmE > percE * 3.0);
    quantap_hpss_destroy(hpss);
}

void testImpulseLeansPercussiveAfterWarmup() {
    constexpr int frames = 1024;
    QuantapHPSS* hpss = openHPSS(frames);
    QUANTAP_NATIVE_EXPECT(hpss != nullptr);
    if (hpss == nullptr) {
        return;
    }
    HPSSBlock out;
    double peakMix = 0.0;
    double peakPerc = 0.0;
    double peakHarm = 0.0;
    for (int block = 0; block < 8; ++block) {
        std::vector<double> x(frames, 0.0);
        if (block == 4) {
            x[0] = 1.0;
        }
        splitBlock(hpss, x, out, true);
        if (block < 4) {
            continue;
        }
        double percE = 0.0;
        double harmE = 0.0;
        for (int i = 0; i < frames; ++i) {
            peakMix = std::max(peakMix, out.mix[size_t(i)]);
            percE += out.percussive[size_t(i)] * out.percussive[size_t(i)];
            harmE += out.harmonic[size_t(i)] * out.harmonic[size_t(i)];
        }
        peakPerc = std::max(peakPerc, percE);
        peakHarm = std::max(peakHarm, harmE);
    }
    QUANTAP_NATIVE_EXPECT(peakPerc > 0.0);
    QUANTAP_NATIVE_EXPECT(peakMix > 0.15);
    QUANTAP_NATIVE_EXPECT(peakPerc > peakHarm);
    quantap_hpss_destroy(hpss);
}

void testResetClearsOLA() {
    constexpr int frames = 512;
    QuantapHPSS* hpss = openHPSS(frames);
    QUANTAP_NATIVE_EXPECT(hpss != nullptr);
    if (hpss == nullptr) {
        return;
    }
    HPSSBlock out;
    const std::vector<double> dc(frames, 0.2);
    for (int block = 0; block < 4; ++block) {
        splitBlock(hpss, dc, out);
    }
    quantap_hpss_reset(hpss);
    splitBlock(hpss, std::vector<double>(frames, 0.0), out);
    double energy = 0.0;
    for (int i = 0; i < frames; ++i) {
        energy += out.harmonic[size_t(i)] * out.harmonic[size_t(i)];
        energy += out.percussive[size_t(i)] * out.percussive[size_t(i)];
    }
    QUANTAP_NATIVE_EXPECT(energy < 1e-6);
    quantap_hpss_destroy(hpss);
}

void testHalfbandCascadeResetReplaysAndPassesDC() {
    constexpr int frames = 16;
    int stages = 0;
    QuantapCascade* chain = quantap_cascade_assemble(31, frames, 2, quantapDSPPrototypeHann, &stages);
    QUANTAP_NATIVE_EXPECT(chain != nullptr);
    if (chain == nullptr) {
        return;
    }
    QUANTAP_NATIVE_EXPECT(stages >= 1);
    const std::vector<double> in(frames, 0.25);
    std::vector<double> outA(frames * 2, 0.0);
    std::vector<double> outB(frames * 2, 0.0);
    std::vector<double> outC(frames * 2, 0.0);
    std::vector<double> outD(frames * 2, 0.0);
    quantap_cascade_process(chain, in.data(), in.data(), outA.data(), outB.data());
    QUANTAP_NATIVE_EXPECT(outA == outB);
    quantap_cascade_reset(chain);
    quantap_cascade_process(chain, in.data(), in.data(), outC.data(), outD.data());
    QUANTAP_NATIVE_EXPECT(outA == outC);
    QUANTAP_NATIVE_EXPECT(outB == outD);
    double energy = 0.0;
    for (int block = 0; block < 8; ++block) {
        quantap_cascade_process(chain, in.data(), in.data(), outA.data(), outB.data());
        for (double v : outA) {
            QUANTAP_NATIVE_EXPECT(std::isfinite(v));
            energy += v * v;
        }
    }
    QUANTAP_NATIVE_EXPECT(energy > 1e-6);
    quantap_cascade_destroy(chain);
}

void testNullPrimarySetupFailsOpenAndPassesTheMix() {
    struct ClearFail {
        ~ClearFail() { quantap_hpss_fail_primary_setup_for_test(0); }
    } clear;
    (void)clear;
    quantap_hpss_fail_primary_setup_for_test(1);
    QUANTAP_NATIVE_EXPECT(quantap_hpss_create(64) == nullptr);
    QuantapDSPLiveAssembleRequest request{};
    request.phase = quantapDSPPhaseHybridBands;
    request.passband = quantapDSPPassbandBrickWall;
    request.prototype = quantapDSPPrototypeKaiser;
    request.phaseMath = quantapDSPPhaseMathSoxLerp;
    request.convolve = quantapDSPConvolvePolyphase;
    request.hpssSplit = quantapDSPHybridSplitHPSS;
    request.taps = 15;
    request.sampleRate = 48000;
    request.frames = 64;
    request.multiplier = 2;
    request.outFrames = 128;
    request.ditherMode = quantapDitherModeHPTPDFShaped;
    QuantapDSPLiveAssemble failed{};
    quantap_dsp_live_assemble(&request, &failed);
    QUANTAP_NATIVE_EXPECT_EQ(failed.ok, 0);
    QUANTAP_NATIVE_EXPECT(failed.graph == nullptr);
    HPSSDSP ear(32);
    double input[8];
    double mix[8];
    double harmonic[8];
    double percussive[8];
    for (int i = 0; i < 8; ++i) {
        input[i] = (i & 1) != 0 ? -0.4 : 0.4;
        mix[i] = 0.25;
        harmonic[i] = 0.5;
        percussive[i] = 0.75;
    }
    ear.fillMix(input, 8, mix);
    ear.split(input, 8, harmonic, percussive, mix);
    for (int i = 0; i < 8; ++i) {
        QUANTAP_NATIVE_EXPECT_DBL(mix[i], 0.0);
        QUANTAP_NATIVE_EXPECT_DBL(harmonic[i], 0.0);
        QUANTAP_NATIVE_EXPECT_DBL(percussive[i], 0.0);
    }
    quantap_hpss_fail_primary_setup_for_test(0);
    QuantapHPSS* ready = quantap_hpss_create(64);
    QUANTAP_NATIVE_EXPECT(ready != nullptr);
    quantap_hpss_destroy(ready);
    QuantapDSPLiveAssemble opened{};
    quantap_dsp_live_assemble(&request, &opened);
    QUANTAP_NATIVE_EXPECT_EQ(opened.ok, 1);
    QUANTAP_NATIVE_EXPECT(opened.graph != nullptr);
    quantap_dsp_live_graph_destroy(opened.graph);
}

// Frozen live medians and hop-lerped mix on one stream: 256-frame blocks,

} // namespace

int runHPSSDSPPolicyTestsMore();

QUANTAP_NATIVE_TEST(HPSSDSPPolicyTests) {
    const int start = quantap::native_test::failureCount();
    testSineEnergyStaysMostlyHarmonic();
    testImpulseLeansPercussiveAfterWarmup();
    testResetClearsOLA();
    testHalfbandCascadeResetReplaysAndPassesDC();
    testNullPrimarySetupFailsOpenAndPassesTheMix();
    if (runHPSSDSPPolicyTestsMore() != 0) return 1;
    return quantap::native_test::failureCount() - start;
}

namespace more_section {

namespace {
using namespace HPSSDSPPolicyTestsSupport;

struct SplitMix64 {
    uint64_t state;

    uint64_t next() {
        state += 0x9E3779B97F4A7C15ULL;
        uint64_t z = state;
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
        return z ^ (z >> 31);
    }

    double nextDouble() {
        return double(next() >> 11) / 9007199254740992.0;
    }
};

void fillFreezeBlock(int block, std::vector<double>& x, SplitMix64& rng) {
    const int count = int(x.size());
    for (int i = 0; i < count; ++i) {
        const double t = double(block * count + i);
        x[size_t(i)] = 0.3 * std::sin(2 * std::numbers::pi * 1000 * t / kPCMRate44100) + (rng.nextDouble() * 2 - 1) * 0.1;
        if (block % 7 == 3) {
            x[size_t(i)] = std::round(rng.nextDouble() * 4) / 4;
        }
    }
}

void testSlidingMediansMatchTheFrozenLiveTable() {
    constexpr int frames = 256;
    QuantapHPSS* hpss = openHPSS(frames);
    QUANTAP_NATIVE_EXPECT(hpss != nullptr);
    if (hpss == nullptr) {
        return;
    }
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hpss_fft_n(hpss), frames);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hpss_hop(hpss), frames / 4);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hpss_history_hops(), 17);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hpss_median_bins(), 17);
    const int hop = quantap_hpss_hop(hpss);
    const int bins = quantap_hpss_bins(hpss);
    const int historyCap = quantap_hpss_history_hops();
    const int medianBins = quantap_hpss_median_bins();
    const int fullHistoryHop = historyCap - 1;
    const int postEvictHop = historyCap + 4;

    // Independent direct-DFT + std::sort oracle for time (harmonic) and frequency (percussive) medians.
    std::vector<double> oracleWindow(size_t(frames), 0.0);
    for (int i = 0; i < frames; ++i) {
        oracleWindow[size_t(i)] = 0.5 * (1.0 - std::cos(2.0 * std::numbers::pi * double(i) / double(frames)));
    }
    std::vector<double> oracleInHist(size_t(frames), 0.0);
    std::vector<std::vector<double>> oracleMagHistory;
    auto oracleMedian = [](std::vector<double> vals) -> double {
        std::sort(vals.begin(), vals.end());
        const size_t n = vals.size();
        if (n == 0) return 0.0;
        return (n % 2 == 1) ? vals[n / 2] : 0.5 * (vals[n / 2 - 1] + vals[n / 2]);
    };

    SplitMix64 rng{99};
    std::vector<double> x(frames, 0.0);
    std::vector<double> hopX(size_t(hop), 0.0);
    HPSSBlock out;
    std::vector<double> medH(size_t(bins), -1.0);
    std::vector<double> medP(size_t(bins), -1.0);
    std::vector<double> firstHopH(size_t(bins), 0.0);
    std::vector<double> firstHopP(size_t(bins), 0.0);
    int hopIndex = 0;
    int matched = 0;
    double maxMedH = 0.0;
    double maxMedP = 0.0;
    for (int block = 0; block < 20; ++block) {
        fillFreezeBlock(block, x, rng);
        for (int pos = 0; pos + hop <= frames; pos += hop) {
            std::copy_n(x.begin() + pos, hop, hopX.begin());
            splitBlock(hpss, hopX, out, true);

            std::move(oracleInHist.begin() + hop, oracleInHist.end(), oracleInHist.begin());
            std::copy_n(hopX.begin(), hop, oracleInHist.end() - hop);
            std::vector<double> curMag(size_t(bins), 0.0);
            for (int k = 0; k < bins; ++k) {
                double re = 0.0;
                double im = 0.0;
                const double freq = 2.0 * std::numbers::pi * double(k) / double(frames);
                for (int n = 0; n < frames; ++n) {
                    const double w = oracleInHist[size_t(n)] * oracleWindow[size_t(n)];
                    re += w * std::cos(freq * double(n));
                    im -= w * std::sin(freq * double(n));
                }
                curMag[size_t(k)] = (k == 0 || k == bins - 1) ? std::fabs(re) : std::hypot(re, im);
            }
            oracleMagHistory.push_back(curMag);
            if (static_cast<int>(oracleMagHistory.size()) > historyCap) {
                oracleMagHistory.erase(oracleMagHistory.begin());
            }

            const bool isSampleHop =
                (hopIndex == 0 || hopIndex == 1 || hopIndex == fullHistoryHop || hopIndex == postEvictHop);
            if (isSampleHop) {
                quantap_hpss_copy_last_medians(hpss, medH.data(), medP.data());
                QUANTAP_NATIVE_EXPECT(std::isfinite(out.mix[0]));
                QUANTAP_NATIVE_EXPECT(out.mix[0] >= 0.0 && out.mix[0] <= 1.0);
                const int radius = medianBins / 2;
                for (int k = 0; k < bins; ++k) {
                    std::vector<double> timeWin;
                    timeWin.reserve(oracleMagHistory.size());
                    for (const auto& frameMag : oracleMagHistory) {
                        timeWin.push_back(frameMag[size_t(k)]);
                    }
                    const double expH = oracleMedian(timeWin);
                    const int lo = std::max(0, k - radius);
                    const int hi = std::min(bins - 1, k + radius);
                    std::vector<double> freqWin(curMag.begin() + lo, curMag.begin() + hi + 1);
                    const double expP = oracleMedian(freqWin);
                    QUANTAP_NATIVE_EXPECT(std::isfinite(medH[size_t(k)]) && medH[size_t(k)] >= 0.0);
                    QUANTAP_NATIVE_EXPECT(std::isfinite(medP[size_t(k)]) && medP[size_t(k)] >= 0.0);
                    QUANTAP_NATIVE_EXPECT_NEAR_EXCL_EPS(medH[size_t(k)], expH, 1e-9);
                    QUANTAP_NATIVE_EXPECT_NEAR_EXCL_EPS(medP[size_t(k)], expP, 1e-9);
                    maxMedH = std::max(maxMedH, medH[size_t(k)]);
                    maxMedP = std::max(maxMedP, medP[size_t(k)]);
                }
                if (hopIndex == 0) {
                    firstHopH = medH;
                    firstHopP = medP;
                }
                ++matched;
            }
            ++hopIndex;
        }
    }
    QUANTAP_NATIVE_EXPECT_EQ(hopIndex, 80);
    QUANTAP_NATIVE_EXPECT_EQ(matched, 4);
    QUANTAP_NATIVE_EXPECT(maxMedH > 0.01 && maxMedP > 0.01);
    // Reset must reproduce hop 0 medians identically on fresh identical input.
    quantap_hpss_reset(hpss);
    SplitMix64 rngReset{99};
    fillFreezeBlock(0, x, rngReset);
    std::copy_n(x.begin(), hop, hopX.begin());
    splitBlock(hpss, hopX, out, true);
    quantap_hpss_copy_last_medians(hpss, medH.data(), medP.data());
    QUANTAP_NATIVE_EXPECT(std::isfinite(out.mix[0]) && out.mix[0] >= 0.0 && out.mix[0] <= 1.0);
    for (int k = 0; k < bins; ++k) {
        QUANTAP_NATIVE_EXPECT_NEAR_EXCL_EPS(medH[size_t(k)], firstHopH[size_t(k)], 1e-12);
        QUANTAP_NATIVE_EXPECT_NEAR_EXCL_EPS(medP[size_t(k)], firstHopP[size_t(k)], 1e-12);
    }

    std::vector<double> bad(frames, 0.1);
    bad[3] = NAN;
    bad[9] = INFINITY;
    splitBlock(hpss, bad, out, true);
    for (int i = 0; i < frames; ++i) {
        x[size_t(i)] = 0.1 * std::sin(0.05 * double(i));
    }
    for (int block = 0; block < 40; ++block) {
        splitBlock(hpss, x, out, true);
    }
    for (int i = 0; i < frames; ++i) {
        QUANTAP_NATIVE_EXPECT(std::isfinite(out.harmonic[size_t(i)]));
        QUANTAP_NATIVE_EXPECT(std::isfinite(out.percussive[size_t(i)]));
        QUANTAP_NATIVE_EXPECT(std::isfinite(out.mix[size_t(i)]));
    }
    quantap_hpss_destroy(hpss);
}

void testAsymmetricSmoothingAndLowBinDeweighting() {
    constexpr int frames = 1024;
    QuantapHPSS* hpss = openHPSS(frames);
    QUANTAP_NATIVE_EXPECT(hpss != nullptr);
    if (hpss == nullptr) return;
    HPSSBlock out;

    // Pure DC step must not peg the transient mask to 1.0 (bins 0..2 are de-weighted).
    std::vector<double> dc(frames, 0.0);
    for (int block = 0; block < 8; ++block) {
        std::fill(dc.begin(), dc.end(), block < 4 ? 0.0 : 0.5);
        splitBlock(hpss, dc, out, true);
    }
    double maxDCMix = 0.0;
    for (int i = 0; i < frames; ++i) {
        QUANTAP_NATIVE_EXPECT(std::isfinite(out.mix[size_t(i)]));
        maxDCMix = std::max(maxDCMix, out.mix[size_t(i)]);
    }
    QUANTAP_NATIVE_EXPECT(maxDCMix < 0.85);

    // After a sharp impulse, release must decay smoothly rather than snapping instantly to 0.
    quantap_hpss_reset(hpss);
    std::vector<double> x(frames, 0.0);
    double peakAtImpulse = 0.0;
    double mixAfter1 = 0.0;
    for (int block = 0; block < 8; ++block) {
        std::fill(x.begin(), x.end(), 0.0);
        if (block == 4) x[0] = 1.0;
        splitBlock(hpss, x, out, true);
        if (block == 4) {
            for (int i = 0; i < frames; ++i) peakAtImpulse = std::max(peakAtImpulse, out.mix[size_t(i)]);
        } else if (block == 5) {
            mixAfter1 = out.mix[0];
        }
    }
    QUANTAP_NATIVE_EXPECT(peakAtImpulse > 0.15);
    QUANTAP_NATIVE_EXPECT(std::isfinite(mixAfter1) && mixAfter1 > 0.0 && mixAfter1 < peakAtImpulse);
    quantap_hpss_destroy(hpss);
}

} // namespace

int runHPSSDSPPolicyTestsMore() {
    const int start = quantap::native_test::failureCount();
    testSlidingMediansMatchTheFrozenLiveTable();
    testAsymmetricSmoothingAndLowBinDeweighting();
    return quantap::native_test::failureCount() - start;
}

} // namespace more_section

int runHPSSDSPPolicyTestsMore() { return more_section::runHPSSDSPPolicyTestsMore(); }
