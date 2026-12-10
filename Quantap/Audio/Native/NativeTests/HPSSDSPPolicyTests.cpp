#include "DSPBlock.h"
#include "DSPKnobPaintDoor.h"
#include "HPSSDSP.h"
#include "HPSSDSP.hpp"
#include "LivePipelineDoor.h"
#include "NativeTestAssert.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <numbers>
#include <vector>

#include "DSPBlock.h"
#include "DSPKnobPaintDoor.h"
#include "HPSSDSP.h"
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

void testNullPrimarySetupFailsOpenAndLeavesTheMix() {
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
        input[i] = 0.4;
        mix[i] = 0.25;
        harmonic[i] = 0.5;
        percussive[i] = 0.75;
    }
    ear.fillMix(input, 8, mix);
    ear.split(input, 8, harmonic, percussive, mix);
    for (int i = 0; i < 8; ++i) {
        QUANTAP_NATIVE_EXPECT_DBL(mix[i], 0.25);
        QUANTAP_NATIVE_EXPECT_DBL(harmonic[i], 0.5);
        QUANTAP_NATIVE_EXPECT_DBL(percussive[i], 0.75);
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

QUANTAP_NATIVE_BELT(HPSSDSPPolicyTests) {
    const int start = quantap::native_test::failureCount();
    testSineEnergyStaysMostlyHarmonic();
    testImpulseLeansPercussiveAfterWarmup();
    testResetClearsOLA();
    testHalfbandCascadeResetReplaysAndPassesDC();
    testNullPrimarySetupFailsOpenAndLeavesTheMix();
    if (runHPSSDSPPolicyTestsMore() != 0) return 1;
    return quantap::native_test::failureCount() - start;
}

namespace more_section {

namespace {
using namespace HPSSDSPPolicyTestsSupport;

struct FrozenMedianRow {
    const char* label;
    uint64_t harmonicBin0;
    uint64_t harmonicLast;
    uint64_t percussiveBin0;
    uint64_t percussiveLast;
    uint64_t mixFirst;
    uint64_t mixMid;
    uint64_t mixLast;
};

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

// hop 128, SplitMix64 seed 99, 1 kHz sine plus noise, a rounded grid when
// block % 7 == 3. Rows: first hop, second hop, the hop that fills the
// 17-deep history, and the first hop after reset. Band 1e-9.

constexpr FrozenMedianRow kCount1{
    "count 1",
    0x40024BC95E434675ULL,
    0x3FD2CFCF785EE472ULL,
    0x400673812567B438ULL,
    0x3FD876E39B70D801ULL,
    0x3F523E8AA51DF89AULL,
    0x3FB28784CFB2707CULL,
    0x3FC23E8AA51DF89AULL,
};
constexpr FrozenMedianRow kCount2{
    "count 2",
    0x3FF828368C7C3160ULL,
    0x3FE13118D981D1C6ULL,
    0x3FECC5B49695DED4ULL,
    0x3FDB2C8C3E5058E8ULL,
    0x3FC222C2D885A34EULL,
    0x3FB6619F64E0A0DCULL,
    0x3FA16A9163CD4B66ULL,
};
constexpr FrozenMedianRow kCount17{
    "count 17",
    0x3FE026F407487872ULL,
    0x3FE31732CCEBD3E6ULL,
    0x3FEA28420AEAF3F6ULL,
    0x3FD9D9045A107BFCULL,
    0x3F9DC37F29A3E61BULL,
    0x3FA150A01CE0D3ACULL,
    0x3FA3B5C522CF78C7ULL,
};
constexpr FrozenMedianRow kAfterReset{
    "after reset",
    0x3FF9C708A301B91CULL,
    0x3FDA7835C9D4A1C0ULL,
    0x400CCAD4208ED504ULL,
    0x3FD7CDDCA0FEFCC0ULL,
    0x3F50CA56469B7A68ULL,
    0x3FB10D7F9FB5E852ULL,
    0x3FC0CA56469B7A68ULL,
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

void expectFrozenRow(const QuantapHPSS* hpss, const std::vector<double>& mix, const FrozenMedianRow& row) {
    constexpr double band = 1e-9;
    const int fftN = quantap_hpss_fft_n(hpss);
    const int hop = quantap_hpss_hop(hpss);
    const int last = fftN / 2;
    std::vector<double> harmonic(size_t(last + 1), 0.0);
    std::vector<double> percussive(size_t(last + 1), 0.0);
    quantap_hpss_copy_last_medians(hpss, harmonic.data(), percussive.data());
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(harmonic[0], std::bit_cast<double>(row.harmonicBin0), band);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(harmonic[size_t(last)], std::bit_cast<double>(row.harmonicLast), band);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(percussive[0], std::bit_cast<double>(row.percussiveBin0), band);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(percussive[size_t(last)], std::bit_cast<double>(row.percussiveLast), band);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(mix[0], std::bit_cast<double>(row.mixFirst), band);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(mix[size_t(hop / 2)], std::bit_cast<double>(row.mixMid), band);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(mix[size_t(hop - 1)], std::bit_cast<double>(row.mixLast), band);
}

void testSlidingMediansMatchTheFrozenLiveTable() {
    constexpr int frames = 256;
    QuantapHPSS* hpss = openHPSS(frames);
    QUANTAP_NATIVE_EXPECT(hpss != nullptr);
    if (hpss == nullptr) {
        return;
    }
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hpss_fft_n(hpss), frames);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hpss_hop(hpss), frames / 2);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hpss_history_hops(), 17);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hpss_median_bins(), 17);
    const int hop = quantap_hpss_hop(hpss);
    const int fullHistoryHop = quantap_hpss_history_hops() - 1;
    SplitMix64 rng{99};
    std::vector<double> x(frames, 0.0);
    std::vector<double> hopX(size_t(hop), 0.0);
    HPSSBlock out;
    int hopIndex = 0;
    int matched = 0;
    for (int block = 0; block < 20; ++block) {
        fillFreezeBlock(block, x, rng);
        for (int pos = 0; pos + hop <= frames; pos += hop) {
            std::copy_n(x.begin() + pos, hop, hopX.begin());
            splitBlock(hpss, hopX, out, true);
            const FrozenMedianRow* row = hopIndex == 0                ? &kCount1
                                         : hopIndex == 1              ? &kCount2
                                         : hopIndex == fullHistoryHop ? &kCount17
                                                                      : nullptr;
            if (row != nullptr) {
                expectFrozenRow(hpss, out.mix, *row);
                ++matched;
            }
            ++hopIndex;
        }
    }
    QUANTAP_NATIVE_EXPECT_EQ(hopIndex, 40);
    QUANTAP_NATIVE_EXPECT_EQ(matched, 3);
    quantap_hpss_reset(hpss);
    fillFreezeBlock(20, x, rng);
    std::copy_n(x.begin(), hop, hopX.begin());
    splitBlock(hpss, hopX, out, true);
    expectFrozenRow(hpss, out.mix, kAfterReset);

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

} // namespace

int runHPSSDSPPolicyTestsMore() {
    const int start = quantap::native_test::failureCount();
    testSlidingMediansMatchTheFrozenLiveTable();
    return quantap::native_test::failureCount() - start;
}

} // namespace more_section

int runHPSSDSPPolicyTestsMore() { return more_section::runHPSSDSPPolicyTestsMore(); }
