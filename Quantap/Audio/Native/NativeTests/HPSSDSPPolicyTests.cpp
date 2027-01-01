#include "DSPBlock.h"
#include "DSPBlockInternal.hpp"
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
    const int fullHistoryHop = historyCap - 1;
    const int postEvictHop = historyCap + 4;
    const HPSSDSP refLayout(frames, HPSSDSP::kDefaultSampleRate);
    QUANTAP_NATIVE_EXPECT_EQ(refLayout.bins(), bins);
    QUANTAP_NATIVE_EXPECT_EQ(refLayout.percRadiusAt(0), HPSSDSP::kMinPercRadius);
    QUANTAP_NATIVE_EXPECT(refLayout.percRadiusAt(bins - 1) > refLayout.percRadiusAt(0));
    for (int k = 1; k < bins; ++k) {
        const int rPrev = refLayout.percRadiusAt(k - 1);
        const int rCur = refLayout.percRadiusAt(k);
        QUANTAP_NATIVE_EXPECT(rCur >= rPrev && rCur <= rPrev + 1);
        QUANTAP_NATIVE_EXPECT(refLayout.percLoAt(k) >= refLayout.percLoAt(k - 1));
        QUANTAP_NATIVE_EXPECT(refLayout.percHiAt(k) >= refLayout.percHiAt(k - 1));
    }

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
                for (int k = 0; k < bins; ++k) {
                    std::vector<double> timeWin;
                    timeWin.reserve(oracleMagHistory.size());
                    for (const auto& frameMag : oracleMagHistory) {
                        timeWin.push_back(frameMag[size_t(k)]);
                    }
                    const double expH = oracleMedian(timeWin);
                    const int lo = refLayout.percLoAt(k);
                    const int hi = refLayout.percHiAt(k);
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

    // Pure DC step must not peg the transient mask to 1.0 (DC / <20 Hz is de-weighted; 20+ Hz stays 1.0).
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

void testBarkAdaptiveSeparationAcrossRates() {
    constexpr int frames = 1024;
    struct RateCase {
        double sr;
        int expectedHistory;
    };
    const RateCase cases[] = {
        {44100.0, 17},
        {48000.0, 19},
        {88200.0, 33},
        {96000.0, 37},
        {176400.0, 65},
        {192000.0, 65},
    };
    for (const RateCase& rc : cases) {
        const double sr = rc.sr;
        HPSSDSP hpss(frames, sr);
        QUANTAP_NATIVE_EXPECT_EQ(hpss.fftN(), 1024);
        QUANTAP_NATIVE_EXPECT_EQ(hpss.hop(), 256);
        QUANTAP_NATIVE_EXPECT_EQ(hpss.historyHops(), rc.expectedHistory);
        // Bass uses a tighter bin span (+/-7..9) than treble (+/-20), scaling along Bark bandwidth.
        QUANTAP_NATIVE_EXPECT(hpss.percRadiusAt(2) >= HPSSDSP::kMinPercRadius && hpss.percRadiusAt(2) <= 9);
        QUANTAP_NATIVE_EXPECT_EQ(hpss.percRadiusAt(hpss.bins() - 1), HPSSDSP::kMaxPercRadius);
        QUANTAP_NATIVE_EXPECT(hpss.percRadiusAt(hpss.bins() - 1) > hpss.percRadiusAt(2));
        // DC (<20 Hz) is de-weighted while audible bass (bin 1 >= 43 Hz) keeps full 2x interior weight.
        QUANTAP_NATIVE_EXPECT_NEAR(hpss.binWeightAt(0), 0.1);
        QUANTAP_NATIVE_EXPECT_NEAR(hpss.binWeightAt(1), 2.0);
        if (sr >= 88200.0) {
            QUANTAP_NATIVE_EXPECT_NEAR(hpss.binWeightAt(hpss.bins() - 1), 0.0);
        } else if (sr == 44100.0) {
            QUANTAP_NATIVE_EXPECT_NEAR(hpss.releaseCoeff(), 0.55);
        }

        std::vector<double> x(frames, 0.0);
        std::vector<double> harm(frames, 0.0);
        std::vector<double> perc(frames, 0.0);
        std::vector<double> mix(frames, 0.0);
        const int warmBlocks = std::max(8, (hpss.historyHops() * 256) / frames + 4);
        auto checkSustainedHarmonic = [&](auto sampleFn, double minRatio, double maxAllowedMix) {
            hpss.reset();
            double harmE = 0.0;
            double percE = 0.0;
            double maxMix = 0.0;
            int64_t idx = 0;
            for (int b = 0; b < warmBlocks + 6; ++b) {
                for (int i = 0; i < frames; ++i) {
                    x[size_t(i)] = sampleFn(static_cast<double>(idx++) / sr);
                }
                hpss.split(x.data(), frames, harm.data(), perc.data(), mix.data());
                if (b >= warmBlocks) {
                    for (int i = 0; i < frames; ++i) {
                        harmE += harm[size_t(i)] * harm[size_t(i)];
                        percE += perc[size_t(i)] * perc[size_t(i)];
                        maxMix = std::max(maxMix, mix[size_t(i)]);
                    }
                }
            }
            QUANTAP_NATIVE_EXPECT(harmE > percE * minRatio);
            QUANTAP_NATIVE_EXPECT(maxMix < maxAllowedMix);
        };
        // Dense bass harmonics (55/110/165/220 Hz), C-major piano chord, and 4-5 / 9-10.5 kHz harmonic clusters.
        checkSustainedHarmonic(
            [](double t) {
                return 0.25 * std::sin(2.0 * std::numbers::pi * 55.0 * t) +
                       0.18 * std::sin(2.0 * std::numbers::pi * 110.0 * t) +
                       0.12 * std::sin(2.0 * std::numbers::pi * 165.0 * t) +
                       0.08 * std::sin(2.0 * std::numbers::pi * 220.0 * t);
            },
            50.0, 0.05);
        checkSustainedHarmonic(
            [](double t) {
                constexpr double chord[] = {130.81, 164.81, 196.0, 261.63, 329.63, 392.0};
                double s = 0.0;
                for (double f : chord) s += 0.1 * std::sin(2.0 * std::numbers::pi * f * t);
                return s;
            },
            50.0, 0.05);
        checkSustainedHarmonic(
            [](double t) {
                double s = 0.0;
                for (int k = 0; k < 6; ++k) s += 0.08 * std::sin(2.0 * std::numbers::pi * (4000.0 + 180.0 * k) * t);
                return s;
            },
            20.0, 0.15);
        checkSustainedHarmonic(
            [](double t) {
                double s = 0.0;
                for (int k = 0; k < 6; ++k) s += 0.08 * std::sin(2.0 * std::numbers::pi * (9000.0 + 250.0 * k) * t);
                return s;
            },
            50.0, 0.05);

        // Sustained audible sub-bass/bass tones (50 Hz + 82 Hz) followed by a 12 ms transient burst.
        hpss.reset();
        double bassHarmE = 0.0;
        double bassPercE = 0.0;
        double bassMaxMix = 0.0;
        int64_t sampleIdx = 0;
        for (int b = 0; b < warmBlocks + 6; ++b) {
            for (int i = 0; i < frames; ++i) {
                const double t = static_cast<double>(sampleIdx++) / sr;
                x[size_t(i)] =
                    0.25 * std::sin(2.0 * std::numbers::pi * 50.0 * t) +
                    0.25 * std::sin(2.0 * std::numbers::pi * 82.0 * t);
            }
            hpss.split(x.data(), frames, harm.data(), perc.data(), mix.data());
            if (b >= warmBlocks) {
                for (int i = 0; i < frames; ++i) {
                    bassHarmE += harm[size_t(i)] * harm[size_t(i)];
                    bassPercE += perc[size_t(i)] * perc[size_t(i)];
                    bassMaxMix = std::max(bassMaxMix, mix[size_t(i)]);
                }
            }
        }
        QUANTAP_NATIVE_EXPECT(bassHarmE > bassPercE * 5.0);
        QUANTAP_NATIVE_EXPECT(bassMaxMix < 0.12);

        SplitMix64 rng{0xBEEF + static_cast<uint64_t>(sr)};
        const int burstSamples = std::max(16, static_cast<int>(std::llround(0.012 * sr)));
        double burstPeakMix = 0.0;
        double burstPercE = 0.0;
        int burstRemaining = burstSamples;
        for (int b = 0; b < 6; ++b) {
            for (int i = 0; i < frames; ++i) {
                const double t = static_cast<double>(sampleIdx++) / sr;
                double s = 0.20 * std::sin(2.0 * std::numbers::pi * 82.0 * t);
                if (burstRemaining > 0) {
                    const double env = static_cast<double>(burstRemaining) / static_cast<double>(burstSamples);
                    s += 0.65 * env * (rng.nextDouble() * 2.0 - 1.0);
                    burstRemaining -= 1;
                }
                x[size_t(i)] = s;
            }
            hpss.split(x.data(), frames, harm.data(), perc.data(), mix.data());
            for (int i = 0; i < frames; ++i) {
                burstPeakMix = std::max(burstPeakMix, mix[size_t(i)]);
                burstPercE += perc[size_t(i)] * perc[size_t(i)];
            }
        }
        QUANTAP_NATIVE_EXPECT(burstPeakMix > 0.45);
        QUANTAP_NATIVE_EXPECT(burstPercE > 0.5);
    }

    // At 192 kHz, ultrasonic noise (>40 kHz) must not falsely bias fillMix on a clean sustained 440 Hz tone.
    {
        HPSSDSP hpss(frames, 192000.0);
        std::vector<double> x(frames, 0.0);
        std::vector<double> mix(frames, 0.0);
        int64_t n = 0;
        double settledMaxMix = 0.0;
        for (int b = 0; b < 28; ++b) {
            for (int i = 0; i < frames; ++i) {
                const double t = static_cast<double>(n++) / 192000.0;
                const double tone = 0.35 * std::sin(2.0 * std::numbers::pi * 440.0 * t);
                // Modulated ultrasonic carrier at 55 kHz (above 36 kHz cutoff).
                const double ultra = (b == 24 && i < 256) ? 0.5 * std::sin(2.0 * std::numbers::pi * 55000.0 * t) : 0.0;
                x[size_t(i)] = tone + ultra;
            }
            hpss.fillMix(x.data(), frames, mix.data());
            if (b >= 22) {
                for (double m : mix) settledMaxMix = std::max(settledMaxMix, m);
            }
        }
        QUANTAP_NATIVE_EXPECT(settledMaxMix < 0.05);
    }

    // Live setSampleRate transitions match fresh construction bit-for-bit, and edge cases stay finite.
    {
        HPSSDSP live(frames, 44100.0);
        HPSSDSP fresh(frames, 192000.0);
        live.setSampleRate(96000.0);
        QUANTAP_NATIVE_EXPECT_EQ(live.historyHops(), 37);
        live.setSampleRate(192000.0);
        QUANTAP_NATIVE_EXPECT_EQ(live.historyHops(), fresh.historyHops());
        QUANTAP_NATIVE_EXPECT_NEAR(live.releaseCoeff(), fresh.releaseCoeff());
        for (int k = 0; k < live.bins(); ++k) {
            QUANTAP_NATIVE_EXPECT_EQ(live.percLoAt(k), fresh.percLoAt(k));
            QUANTAP_NATIVE_EXPECT_EQ(live.percHiAt(k), fresh.percHiAt(k));
            QUANTAP_NATIVE_EXPECT_NEAR(live.binWeightAt(k), fresh.binWeightAt(k));
        }
        std::vector<double> x(frames, 0.0);
        std::vector<double> mA(frames, 0.0);
        std::vector<double> mB(frames, 0.0);
        for (int i = 0; i < frames; ++i) x[size_t(i)] = 0.25 * std::sin(0.03 * i);
        x[17] = 0.9;
        live.fillMix(x.data(), frames, mA.data());
        fresh.fillMix(x.data(), frames, mB.data());
        for (int i = 0; i < frames; ++i) {
            QUANTAP_NATIVE_EXPECT_DBL(mA[size_t(i)], mB[size_t(i)]);
        }
        // Alternating split -> fillMix -> split on the same 192 kHz instance stays finite and consistent.
        std::vector<double> h(frames, 0.0);
        std::vector<double> p(frames, 0.0);
        live.split(x.data(), frames, h.data(), p.data(), mA.data());
        live.fillMix(x.data(), frames, mA.data());
        live.split(x.data(), frames, h.data(), p.data(), mA.data());
        for (int i = 0; i < frames; ++i) {
            QUANTAP_NATIVE_EXPECT(std::isfinite(h[size_t(i)]));
            QUANTAP_NATIVE_EXPECT(std::isfinite(p[size_t(i)]));
            QUANTAP_NATIVE_EXPECT(std::isfinite(mA[size_t(i)]));
        }
        // Switching between rates with the same historyCap (176.4k <-> 192k) must reset cleanly so mHarmSorted never corrupts.
        {
            HPSSDSP sw(frames, 176400.0);
            std::vector<double> sx(frames, 0.0), sm(frames, 0.0), sh(frames, 0.0), sp(frames, 0.0);
            for (int b = 0; b < 10; ++b) {
                for (int i = 0; i < frames; ++i) {
                    sx[size_t(i)] = 0.5 * std::sin(2.0 * std::numbers::pi * 34000.0 * double(b * frames + i) / 176400.0);
                }
                sw.fillMix(sx.data(), frames, sm.data());
            }
            sw.setSampleRate(192000.0);
            std::fill(sx.begin(), sx.end(), 0.0);
            for (int b = 0; b < 7; ++b) {
                sw.fillMix(sx.data(), frames, sm.data());
            }
            sw.setSampleRate(176400.0);
            sw.split(sx.data(), frames, sh.data(), sp.data(), sm.data());
            const double* medH = sw.lastHarmonicMedians();
            for (int k = 0; k < sw.bins(); ++k) {
                QUANTAP_NATIVE_EXPECT_NEAR(medH[k], 0.0);
            }
        }
        // Hybrid HPSS rate update via quantapHybridLoadCrossoverRT works even without explicit crossover taps.
        {
            QuantapHybridInfo info{};
            QuantapHybrid* hyb = quantap_hybrid_assemble(
                1, 64, 2, 44100.0, 31, quantapDSPPassbandBrickWall, 0, quantapDSPPrototypeKaiser, 1, 1, &info);
            QUANTAP_NATIVE_EXPECT(hyb != nullptr);
            if (hyb != nullptr) {
                quantapHybridLoadCrossoverRT(hyb, nullptr, 0, 192000.0);
                QUANTAP_NATIVE_EXPECT_NEAR(hyb->sampleRate, 192000.0);
                QUANTAP_NATIVE_EXPECT_NEAR(hyb->hpssL.sampleRate(), 192000.0);
                QUANTAP_NATIVE_EXPECT_NEAR(hyb->hpssR.sampleRate(), 192000.0);
                QUANTAP_NATIVE_EXPECT_EQ(hyb->hpssL.historyHops(), 65);
                quantap_hybrid_destroy(hyb);
            }
        }
        // Invalid rates fall back safely to default 44.1 kHz, and minimal FFT=8 runs cleanly.
        live.setSampleRate(NAN);
        QUANTAP_NATIVE_EXPECT_NEAR(live.sampleRate(), HPSSDSP::kDefaultSampleRate);
        live.setSampleRate(-100.0);
        QUANTAP_NATIVE_EXPECT_NEAR(live.sampleRate(), HPSSDSP::kDefaultSampleRate);
        HPSSDSP tiny(8, 96000.0);
        QUANTAP_NATIVE_EXPECT_EQ(tiny.fftN(), 8);
        std::vector<double> tx(8, 0.1), th(8, 0.0), tp(8, 0.0), tm(8, 0.0);
        tiny.split(tx.data(), 8, th.data(), tp.data(), tm.data());
        for (int i = 0; i < 8; ++i) {
            QUANTAP_NATIVE_EXPECT(std::isfinite(th[size_t(i)]) && std::isfinite(tp[size_t(i)]) && std::isfinite(tm[size_t(i)]));
        }
    }
}

} // namespace

int runHPSSDSPPolicyTestsMore() {
    const int start = quantap::native_test::failureCount();
    testSlidingMediansMatchTheFrozenLiveTable();
    testAsymmetricSmoothingAndLowBinDeweighting();
    testBarkAdaptiveSeparationAcrossRates();
    return quantap::native_test::failureCount() - start;
}

} // namespace more_section

int runHPSSDSPPolicyTestsMore() { return more_section::runHPSSDSPPolicyTestsMore(); }
