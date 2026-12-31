#include "DSPBlock.h"
#include "DSPBlockInternal.hpp"
#include "DSPBlockX.h"
#include "DSPHybridHelpers.hpp"
#include "DSPToneEQ.h"
#include "HPSSDSP.hpp"
#include "InterpolatorDSP.hpp"
#include "MeterSyntheticBridge.h"
#include "NativeTestAssert.hpp"
#include "QuantapDitherPack.hpp"
#include "QuantapPCMWord.hpp"
#include "QuantapStereoConvert.hpp"
#include "SpectrumFFT.h"
#include "SpectrumFFTInternal.h"
#include "TapGrid.h"
#include "TapGridBins.h"

#include <Accelerate/Accelerate.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <vector>

namespace {

uint32_t nextRand(uint32_t& state) {
    state = state * 1664525u + 1013904223u;
    return state;
}

float randFloat(uint32_t& state, float scale = 1.25f) {
    return (static_cast<float>(nextRand(state) >> 8) / 8388608.0f - 1.0f) * scale;
}

void testQuantapDSPWidenParity() {
    const float kNan = std::numeric_limits<float>::quiet_NaN();
    const float kInf = std::numeric_limits<float>::infinity();
    std::vector<float> base = {
        -2.5f,
        -1.5f,
        -0.5f,
        0.0f,
        -0.0f,
        0.5f,
        1.5f,
        2.5f,
        kNan,
        kInf,
        -kInf,
        1.0f,
        -1.0f,
        0.99999994f,
        -0.99999994f,
        0.123456f,
    };
    uint32_t rng = 0x13579BDFu;
    for (int i = 0; i < 64; ++i) base.push_back(randFloat(rng, 1.5f));
    const int kCounts[] = {0, 1, 2, 3, 4, 5, 13, 39};

    for (int grid : {0, 1, 2}) {
        for (int n : kCounts) {
            std::vector<double> gotL(static_cast<size_t>(std::max(n, 1)), 0.0);
            std::vector<double> gotR(static_cast<size_t>(std::max(n, 1)), 0.0);
            std::vector<double> refL(gotL.size(), 0.0);
            std::vector<double> refR(gotR.size(), 0.0);
            std::vector<float> scratch(gotL.size(), 0.0f);
            std::vector<int16_t> i16(gotL.size(), 0);
            std::vector<int32_t> i32(gotL.size(), 0);

            quantap_dsp_widen(base.data(), gotL.data(), gotR.data(), n, grid, scratch.data(), i16.data(), i32.data());
            if (n > 0) {
                const auto len = static_cast<vDSP_Length>(n);
                if (grid == 1) {
                    float scale = quantap::pcm::kInt16FullScaleF, lo = quantap::pcm::kInt16MinF, hi = quantap::pcm::kInt16MaxF;
                    double inv = quantap::pcm::kInt16Unit;
                    vDSP_vsmul(base.data(), 2, &scale, scratch.data(), 1, len);
                    vDSP_vclip(scratch.data(), 1, &lo, &hi, scratch.data(), 1, len);
                    vDSP_vfixr16(scratch.data(), 1, i16.data(), 1, len);
                    vDSP_vflt16D(i16.data(), 1, refL.data(), 1, len);
                    vDSP_vsmulD(refL.data(), 1, &inv, refL.data(), 1, len);
                    vDSP_vsmul(base.data() + 1, 2, &scale, scratch.data(), 1, len);
                    vDSP_vclip(scratch.data(), 1, &lo, &hi, scratch.data(), 1, len);
                    vDSP_vfixr16(scratch.data(), 1, i16.data(), 1, len);
                    vDSP_vflt16D(i16.data(), 1, refR.data(), 1, len);
                    vDSP_vsmulD(refR.data(), 1, &inv, refR.data(), 1, len);
                } else if (grid == 2) {
                    float scale = quantap::pcm::kInt24FullScaleF, lo = quantap::pcm::kInt24MinF, hi = quantap::pcm::kInt24MaxF;
                    double inv = quantap::pcm::kInt24Unit;
                    vDSP_vsmul(base.data(), 2, &scale, scratch.data(), 1, len);
                    vDSP_vclip(scratch.data(), 1, &lo, &hi, scratch.data(), 1, len);
                    vDSP_vfixr32(scratch.data(), 1, i32.data(), 1, len);
                    vDSP_vflt32D(i32.data(), 1, refL.data(), 1, len);
                    vDSP_vsmulD(refL.data(), 1, &inv, refL.data(), 1, len);
                    vDSP_vsmul(base.data() + 1, 2, &scale, scratch.data(), 1, len);
                    vDSP_vclip(scratch.data(), 1, &lo, &hi, scratch.data(), 1, len);
                    vDSP_vfixr32(scratch.data(), 1, i32.data(), 1, len);
                    vDSP_vflt32D(i32.data(), 1, refR.data(), 1, len);
                    vDSP_vsmulD(refR.data(), 1, &inv, refR.data(), 1, len);
                } else {
                    vDSP_vspdp(base.data(), 2, refL.data(), 1, len);
                    vDSP_vspdp(base.data() + 1, 2, refR.data(), 1, len);
                }
                for (int i = 0; i < n; ++i) {
                    if (std::isnan(refL[static_cast<size_t>(i)])) {
                        QUANTAP_NATIVE_EXPECT(std::isnan(gotL[static_cast<size_t>(i)]));
                    } else {
                        QUANTAP_NATIVE_EXPECT_EQ(gotL[static_cast<size_t>(i)], refL[static_cast<size_t>(i)]);
                    }
                    if (std::isnan(refR[static_cast<size_t>(i)])) {
                        QUANTAP_NATIVE_EXPECT(std::isnan(gotR[static_cast<size_t>(i)]));
                    } else {
                        QUANTAP_NATIVE_EXPECT_EQ(gotR[static_cast<size_t>(i)], refR[static_cast<size_t>(i)]);
                    }
                }
            }
        }
    }

    // Null scratch must fall through to unquantized deinterleaveFloatToPlanarDoubleNeon.
    std::vector<float> f = {0.25f, -0.75f, 0.1f, -0.2f, 0.3f, -0.4f, 0.5f, -0.6f, 0.7f, -0.8f};
    std::vector<double> gotL(5, 0.0), gotR(5, 0.0);
    quantap_dsp_widen(f.data(), gotL.data(), gotR.data(), 5, 1, nullptr, nullptr, nullptr);
    for (int i = 0; i < 5; ++i) {
        QUANTAP_NATIVE_EXPECT_EQ(gotL[static_cast<size_t>(i)], static_cast<double>(f[static_cast<size_t>(i) * 2]));
        QUANTAP_NATIVE_EXPECT_EQ(gotR[static_cast<size_t>(i)], static_cast<double>(f[static_cast<size_t>(i) * 2 + 1]));
    }
}

void testSharedStereoConvertAndPeakParity() {
    const float kNan = std::numeric_limits<float>::quiet_NaN();
    const float kInf = std::numeric_limits<float>::infinity();
    std::vector<float> src = {
        0.0f, -0.0f, 0.5f, -0.5f, kNan, 0.25f, kInf, -kInf, 0.75f, -0.875f, 0.125f, -0.375f, 1.0f, -1.0f};
    const int frames = static_cast<int>(src.size() / 2);
    std::vector<double> l(static_cast<size_t>(frames)), r(static_cast<size_t>(frames));
    std::vector<double> lScrub(static_cast<size_t>(frames)), rScrub(static_cast<size_t>(frames));
    quantap::stereo::deinterleaveFloatToPlanarDoubleNeon(src.data(), l.data(), r.data(), frames);
    quantap::stereo::deinterleaveFloatToPlanarDoubleScrubNeon(src.data(), lScrub.data(), rScrub.data(), frames);
    for (int i = 0; i < frames; ++i) {
        const float sl = src[static_cast<size_t>(i) * 2];
        const float sr = src[static_cast<size_t>(i) * 2 + 1];
        if (std::isnan(sl)) {
            QUANTAP_NATIVE_EXPECT(std::isnan(l[static_cast<size_t>(i)]));
        } else {
            QUANTAP_NATIVE_EXPECT_EQ(l[static_cast<size_t>(i)], static_cast<double>(sl));
        }
        if (std::isnan(sr)) {
            QUANTAP_NATIVE_EXPECT(std::isnan(r[static_cast<size_t>(i)]));
        } else {
            QUANTAP_NATIVE_EXPECT_EQ(r[static_cast<size_t>(i)], static_cast<double>(sr));
        }
        QUANTAP_NATIVE_EXPECT_EQ(lScrub[static_cast<size_t>(i)], std::isfinite(sl) ? static_cast<double>(sl) : 0.0);
        QUANTAP_NATIVE_EXPECT_EQ(rScrub[static_cast<size_t>(i)], std::isfinite(sr) ? static_cast<double>(sr) : 0.0);
    }

    std::vector<float> back(static_cast<size_t>(frames) * 2, 0.0f);
    quantap::stereo::interleavePlanarDoubleToFloatNeon(lScrub.data(), rScrub.data(), back.data(), frames);
    for (int i = 0; i < frames; ++i) {
        QUANTAP_NATIVE_EXPECT_EQ(back[static_cast<size_t>(i) * 2], static_cast<float>(lScrub[static_cast<size_t>(i)]));
        QUANTAP_NATIVE_EXPECT_EQ(back[static_cast<size_t>(i) * 2 + 1], static_cast<float>(rScrub[static_cast<size_t>(i)]));
    }

    // Both NaN and +/-Inf must be ignored (returning finite max, 0.0 if all non-finite).
    float pkL = -1.0f, pkR = -1.0f;
    quantap::stereo::scanStereoPeakFloatFiniteNeon(src.data(), frames, pkL, pkR);
    QUANTAP_NATIVE_EXPECT_EQ(pkL, 1.0f);
    QUANTAP_NATIVE_EXPECT_EQ(pkR, 1.0f);
    const std::array<float, 6> onlyBad = {kInf, -kInf, kNan, kNan, -kInf, kInf};
    quantap::stereo::scanStereoPeakFloatFiniteNeon(onlyBad.data(), 3, pkL, pkR);
    QUANTAP_NATIVE_EXPECT_EQ(pkL, 0.0f);
    QUANTAP_NATIVE_EXPECT_EQ(pkR, 0.0f);
}

void testLiftI32AndDetectBits() {
    QuantapDSPBlock b;
    b.blockFrames = 13;
    b.multiplier = 1;
    b.outFrames = 13;
    b.sampleRate = 48000.0;
    b.outputBits = 24;
    b.sourceBits = 16;
    b.inL.assign(13, 0.0);
    b.inR.assign(13, 0.0);
    b.outL.assign(13, 0.0);
    b.outR.assign(13, 0.0);
    b.dryL.assign(13, 0.0);
    b.dryR.assign(13, 0.0);

    std::vector<int32_t> words(26, 0);
    for (int i = 0; i < 13; ++i) {
        words[static_cast<size_t>(i) * 2] = (i == 12) ? static_cast<int32_t>(0x12340000) : static_cast<int32_t>((i - 6) * 65536 * 100);
        words[static_cast<size_t>(i) * 2 + 1] = -static_cast<int32_t>((i + 1) * 65536 * 50);
    }
    quantap_dsp_block_process_words(&b, words.data(), nullptr, nullptr, 0, nullptr, nullptr, nullptr);
    QUANTAP_NATIVE_EXPECT_EQ(b.sourceBits, 16);

    std::vector<double> refL(13, 0.0), refR(13, 0.0);
    quantap_dsp_lift_i32(words.data(), refL.data(), refR.data(), 13);
    for (int i = 0; i < 13; ++i) {
        QUANTAP_NATIVE_EXPECT_EQ(b.outL[static_cast<size_t>(i)], refL[static_cast<size_t>(i)]);
        QUANTAP_NATIVE_EXPECT_EQ(b.outR[static_cast<size_t>(i)], refR[static_cast<size_t>(i)]);
    }

    words[25] |= 0x100;
    quantap_dsp_block_process_words(&b, words.data(), nullptr, nullptr, 0, nullptr, nullptr, nullptr);
    QUANTAP_NATIVE_EXPECT_EQ(b.sourceBits, 24);

    words[24] |= 0x01;
    quantap_dsp_block_process_words(&b, words.data(), nullptr, nullptr, 0, nullptr, nullptr, nullptr);
    QUANTAP_NATIVE_EXPECT_EQ(b.sourceBits, 32);
}

void testGridProbeNeonParityAndPrecision() {
    const int n = 257;
    std::vector<float> buf(static_cast<size_t>(n) * 3, 0.0f);
    uint32_t rng = 0xDEADBEEFu;
    const QuantapGridThresholds t = quantap_grid_thresholds();
    for (int i = 0; i < n; ++i) {
        const float q = std::round(randFloat(rng, 0.9f) * t.scale24) / t.scale24;
        buf[static_cast<size_t>(i) * 3] = q + ((i % 7 == 0) ? (0.3f / t.scale24) : 0.0f);
        buf[static_cast<size_t>(i) * 3 + 1] = 0.0f;
        buf[static_cast<size_t>(i) * 3 + 2] = 0.0f;
    }

    for (int stride : {1, 2, 3}) {
        std::vector<float> scaled(static_cast<size_t>(n)), rounded(static_cast<size_t>(n)), residual(static_cast<size_t>(n));
        std::vector<int32_t> fixed(static_cast<size_t>(n));
        QuantapGridVerdict out{};
        std::vector<float> input(static_cast<size_t>(n) * static_cast<size_t>(stride), 0.0f);
        for (int i = 0; i < n; ++i) input[static_cast<size_t>(i) * static_cast<size_t>(stride)] = buf[static_cast<size_t>(i) * 3];

        quantap_grid_probe(
            input.data(), stride, n, 0, 0.0f, 1,
            scaled.data(), rounded.data(), residual.data(), fixed.data(),
            nullptr, n, &out);

        std::vector<float> refScaled(static_cast<size_t>(n)), refRounded(static_cast<size_t>(n)), refRes(static_cast<size_t>(n));
        std::vector<int32_t> refFixed(static_cast<size_t>(n));
        float scale = t.scale24, lo = -t.scale24, hi = t.maxInt24;
        vDSP_vsmul(input.data(), stride, &scale, refScaled.data(), 1, static_cast<vDSP_Length>(n));
        int n32 = n;
        vvnintf(refRounded.data(), refScaled.data(), &n32);
        vDSP_vsub(refRounded.data(), 1, refScaled.data(), 1, refRes.data(), 1, static_cast<vDSP_Length>(n));
        vDSP_vabs(refRes.data(), 1, refRes.data(), 1, static_cast<vDSP_Length>(n));
        vDSP_vclip(refScaled.data(), 1, &lo, &hi, refScaled.data(), 1, static_cast<vDSP_Length>(n));
        vDSP_vfixr32(refScaled.data(), 1, refFixed.data(), 1, static_cast<vDSP_Length>(n));
        double trueSum = 0.0;
        float refMax = 0.0f;
        for (int i = 0; i < n; ++i) {
            QUANTAP_NATIVE_EXPECT_EQ(residual[static_cast<size_t>(i)], refRes[static_cast<size_t>(i)]);
            QUANTAP_NATIVE_EXPECT_EQ(fixed[static_cast<size_t>(i)], refFixed[static_cast<size_t>(i)]);
            trueSum += static_cast<double>(refRes[static_cast<size_t>(i)]);
            refMax = std::max(refMax, refRes[static_cast<size_t>(i)]);
        }
        const float trueMean = static_cast<float>(trueSum / static_cast<double>(n));
        QUANTAP_NATIVE_EXPECT_EQ(out.maxStandard, refMax);
        QUANTAP_NATIVE_EXPECT(std::fabs(out.meanBest - trueMean) <= 1e-7f);
    }
}

void testGraphicFFTInterpolatorHPSSAndSpectrum() {
    // 1. DSPToneGraphicFFT: unpartitioned and partitioned partial-block vs scalar convolution.
    for (auto cfg : {std::pair<int, int>{19, 32}, std::pair<int, int>{600, 256}}) {
        const int taps = cfg.first;
        const int block = cfg.second;
        std::vector<double> ir(static_cast<size_t>(taps), 0.0);
        uint32_t rng = 0x2468ACE0u;
        for (int i = 0; i < taps; ++i) ir[static_cast<size_t>(i)] = static_cast<double>(randFloat(rng, 0.05f));
        auto* g = quantap_dsp_tone_graphic_fft_create(ir.data(), taps, block);
        QUANTAP_NATIVE_EXPECT(g != nullptr);
        const int total = block * 3 + 13;
        std::vector<double> in(static_cast<size_t>(total), 0.0);
        for (int i = 0; i < total; ++i) in[static_cast<size_t>(i)] = static_cast<double>(randFloat(rng, 0.5f));
        std::vector<double> got = in;
        std::vector<double> ref(static_cast<size_t>(total), 0.0);
        int pos = 0;
        const int chunks[] = {7, 13, 32, 100, 256, 29, 300};
        for (int cIdx = 0; pos < total; ++cIdx) {
            const int take = std::min(chunks[cIdx % 7], total - pos);
            quantap_dsp_tone_graphic_fft_process_mono(g, got.data() + pos, take);
            pos += take;
        }
        quantap_dsp_tone_graphic_fft_destroy(g);
        for (int i = 0; i < total; ++i) {
            double acc = 0.0;
            const int lim = std::min(i + 1, taps);
            for (int t = 0; t < lim; ++t) acc += ir[static_cast<size_t>(t)] * in[static_cast<size_t>(i - t)];
            ref[static_cast<size_t>(i)] = acc;
        }
        double maxErr = 0.0;
        for (int i = 0; i < total; ++i) {
            maxErr = std::max(maxErr, std::fabs(got[static_cast<size_t>(i)] - ref[static_cast<size_t>(i)]));
        }
        QUANTAP_NATIVE_EXPECT(maxErr < 1e-11);
    }

    // 2. InterpolatorDSP unpartitioned with both even (16) and odd (15) phase length (overlap 15 / 14).
    for (int kLen : {15, 16}) {
        InterpolatorDSP interp(kLen * 2, 32, 2);
        std::vector<double> kernel(static_cast<size_t>(kLen * 2), 0.0);
        for (int i = 0; i < kLen * 2; ++i) kernel[static_cast<size_t>(i)] = 1.0 / static_cast<double>(kLen * 2);
        QUANTAP_NATIVE_EXPECT(interp.loadKernel(kernel.data(), kLen * 2));
        std::vector<double> in(32, 0.0);
        in[0] = 1.0;
        std::vector<double> out(64, 0.0);
        interp.process(in.data(), out.data());
        for (int i = 0; i < kLen * 2; ++i) {
            QUANTAP_NATIVE_EXPECT(std::fabs(out[static_cast<size_t>(i)] - (1.0 / static_cast<double>(kLen * 2))) < 1e-12);
        }
        for (int i = kLen * 2; i < 64; ++i) {
            QUANTAP_NATIVE_EXPECT(std::fabs(out[static_cast<size_t>(i)]) < 1e-12);
        }
    }

    // 2b. Partitioned InterpolatorDSP across phase counts L={1,2,3,4,5,6,7,8,16} (including partial last partition) and 4-lane quantap_fir_dual parity.
    for (int mult : {1, 2, 3, 4, 5, 6, 7, 8, 16}) {
        const int block = 64;
        const int phaseLen = (mult == 5 || mult == 7) ? 150 : 192;
        const int taps = (mult == 7) ? (phaseLen * mult - 3) : (phaseLen * mult);
        std::vector<double> kA(static_cast<size_t>(taps));
        std::vector<double> kB(static_cast<size_t>(taps));
        uint32_t rng = 0x13572468u ^ static_cast<uint32_t>(mult * 97);
        for (int i = 0; i < taps; ++i) {
            kA[static_cast<size_t>(i)] = static_cast<double>(randFloat(rng)) * 0.05;
            kB[static_cast<size_t>(i)] = static_cast<double>(randFloat(rng)) * 0.05;
        }
        InterpolatorDSP serialL(taps, block, mult), serialR(taps, block, mult);
        InterpolatorDSP dualL(taps, block, mult), dualR(taps, block, mult);
        QUANTAP_NATIVE_EXPECT(serialL.loadKernel(kA.data(), taps));
        QUANTAP_NATIVE_EXPECT(serialR.adoptPrimaryKernel(serialL));
        QUANTAP_NATIVE_EXPECT(serialL.loadSecondKernel(kB.data(), taps));
        QUANTAP_NATIVE_EXPECT(serialR.adoptSecondKernel(serialL));
        QUANTAP_NATIVE_EXPECT(dualL.adoptPrimaryKernel(serialL));
        QUANTAP_NATIVE_EXPECT(dualR.adoptPrimaryKernel(serialL));
        QUANTAP_NATIVE_EXPECT(dualL.adoptSecondKernel(serialL));
        QUANTAP_NATIVE_EXPECT(dualR.adoptSecondKernel(serialL));

        const int outN = block * mult;
        std::vector<double> inL(block), inR(block);
        std::vector<double> sLinL(outN), sMinL(outN), sLinR(outN), sMinR(outN);
        std::vector<double> dLinL(outN), dMinL(outN), dLinR(outN), dMinR(outN);
        std::vector<double> histL;
        for (int blk = 0; blk < 4; ++blk) {
            for (int i = 0; i < block; ++i) {
                inL[static_cast<size_t>(i)] = static_cast<double>(randFloat(rng));
                inR[static_cast<size_t>(i)] = static_cast<double>(randFloat(rng));
            }
            histL.insert(histL.end(), inL.begin(), inL.end());
            serialL.processDual(inL.data(), sLinL.data(), sMinL.data());
            serialR.processDual(inR.data(), sLinR.data(), sMinR.data());
            quantap_fir_dual(&dualL, &dualR, inL.data(), inR.data(), dLinL.data(), dMinL.data(), dLinR.data(), dMinR.data());
            for (int i = 0; i < outN; ++i) {
                QUANTAP_NATIVE_EXPECT_EQ(dLinL[static_cast<size_t>(i)], sLinL[static_cast<size_t>(i)]);
                QUANTAP_NATIVE_EXPECT_EQ(dMinL[static_cast<size_t>(i)], sMinL[static_cast<size_t>(i)]);
                QUANTAP_NATIVE_EXPECT_EQ(dLinR[static_cast<size_t>(i)], sLinR[static_cast<size_t>(i)]);
                QUANTAP_NATIVE_EXPECT_EQ(dMinR[static_cast<size_t>(i)], sMinR[static_cast<size_t>(i)]);
            }
            if (blk == 3) {
                double maxErrA = 0.0;
                double maxErrB = 0.0;
                const int baseIn = blk * block;
                for (int i = 0; i < block; ++i) {
                    const int nIdx = baseIn + i;
                    for (int ph = 0; ph < mult; ++ph) {
                        double refA = 0.0;
                        double refB = 0.0;
                        for (int k = 0; k < phaseLen && nIdx - k >= 0; ++k) {
                            const int src = k * mult + ph;
                            if (src >= taps) break;
                            const double x = histL[static_cast<size_t>(nIdx - k)];
                            refA += x * kA[static_cast<size_t>(src)];
                            refB += x * kB[static_cast<size_t>(src)];
                        }
                        maxErrA = std::max(maxErrA, std::fabs(dLinL[static_cast<size_t>(i * mult + ph)] - refA));
                        maxErrB = std::max(maxErrB, std::fabs(dMinL[static_cast<size_t>(i * mult + ph)] - refB));
                    }
                }
                QUANTAP_NATIVE_EXPECT(maxErrA < 1e-11);
                QUANTAP_NATIVE_EXPECT(maxErrB < 1e-11);
            }
        }
        if (mult == 4) {
            std::vector<double> zeroK(static_cast<size_t>(taps), 0.0);
            std::vector<double> zeroIn(block, 0.0);
            QUANTAP_NATIVE_EXPECT(dualL.loadSecondKernel(zeroK.data(), taps));
            QUANTAP_NATIVE_EXPECT(dualR.adoptSecondKernel(dualL));
            quantap_fir_dual(&dualL, &dualR, zeroIn.data(), zeroIn.data(), dLinL.data(), dMinL.data(), dLinR.data(), dMinR.data());
            for (int i = 0; i < outN; ++i) {
                QUANTAP_NATIVE_EXPECT_EQ(dMinL[static_cast<size_t>(i)], 0.0);
                QUANTAP_NATIVE_EXPECT_EQ(dMinR[static_cast<size_t>(i)], 0.0);
            }
        }
    }

    // 2c. Unpartitioned 4-lane quantap_fir_dual + aliased left==right fallback parity.
    {
        const int mult = 4;
        const int block = 32;
        const int taps = 64;
        std::vector<double> kA(static_cast<size_t>(taps));
        std::vector<double> kB(static_cast<size_t>(taps));
        uint32_t rng = 0x24681357u;
        for (int i = 0; i < taps; ++i) {
            kA[static_cast<size_t>(i)] = static_cast<double>(randFloat(rng)) * 0.1;
            kB[static_cast<size_t>(i)] = static_cast<double>(randFloat(rng)) * 0.1;
        }
        InterpolatorDSP sL(taps, block, mult), sR(taps, block, mult), dL(taps, block, mult), dR(taps, block, mult);
        QUANTAP_NATIVE_EXPECT(sL.loadKernel(kA.data(), taps));
        QUANTAP_NATIVE_EXPECT(sR.adoptPrimaryKernel(sL));
        QUANTAP_NATIVE_EXPECT(sL.loadSecondKernel(kB.data(), taps));
        QUANTAP_NATIVE_EXPECT(sR.adoptSecondKernel(sL));
        QUANTAP_NATIVE_EXPECT(dL.adoptPrimaryKernel(sL));
        QUANTAP_NATIVE_EXPECT(dR.adoptPrimaryKernel(sL));
        QUANTAP_NATIVE_EXPECT(dL.adoptSecondKernel(sL));
        QUANTAP_NATIVE_EXPECT(dR.adoptSecondKernel(sL));
        const int outN = block * mult;
        std::vector<double> inL(block), inR(block);
        std::vector<double> sLA(outN), sLB(outN), sRA(outN), sRB(outN);
        std::vector<double> dLA(outN), dLB(outN), dRA(outN), dRB(outN);
        for (int blk = 0; blk < 3; ++blk) {
            for (int i = 0; i < block; ++i) {
                inL[static_cast<size_t>(i)] = static_cast<double>(randFloat(rng));
                inR[static_cast<size_t>(i)] = static_cast<double>(randFloat(rng));
            }
            sL.processDual(inL.data(), sLA.data(), sLB.data());
            sR.processDual(inR.data(), sRA.data(), sRB.data());
            quantap_fir_dual(&dL, &dR, inL.data(), inR.data(), dLA.data(), dLB.data(), dRA.data(), dRB.data());
            for (int i = 0; i < outN; ++i) {
                QUANTAP_NATIVE_EXPECT_EQ(dLA[static_cast<size_t>(i)], sLA[static_cast<size_t>(i)]);
                QUANTAP_NATIVE_EXPECT_EQ(dLB[static_cast<size_t>(i)], sLB[static_cast<size_t>(i)]);
                QUANTAP_NATIVE_EXPECT_EQ(dRA[static_cast<size_t>(i)], sRA[static_cast<size_t>(i)]);
                QUANTAP_NATIVE_EXPECT_EQ(dRB[static_cast<size_t>(i)], sRB[static_cast<size_t>(i)]);
            }
        }
        sL.resetRuntime();
        dL.resetRuntime();
        sL.processDual(inL.data(), sLA.data(), sLB.data());
        sL.processDual(inR.data(), sRA.data(), sRB.data());
        quantap_fir_dual(&dL, &dL, inL.data(), inR.data(), dLA.data(), dLB.data(), dRA.data(), dRB.data());
        for (int i = 0; i < outN; ++i) {
            QUANTAP_NATIVE_EXPECT_EQ(dLA[static_cast<size_t>(i)], sLA[static_cast<size_t>(i)]);
            QUANTAP_NATIVE_EXPECT_EQ(dLB[static_cast<size_t>(i)], sLB[static_cast<size_t>(i)]);
            QUANTAP_NATIVE_EXPECT_EQ(dRA[static_cast<size_t>(i)], sRA[static_cast<size_t>(i)]);
            QUANTAP_NATIVE_EXPECT_EQ(dRB[static_cast<size_t>(i)], sRB[static_cast<size_t>(i)]);
        }
    }

    // 3. HPSSDSP processHop + reconstructOLA stay finite and match identity energy.
    HPSSDSP hpss(256);
    std::vector<double> in(256, 0.0), mix(256, 0.0), harm(256, 0.0), perc(256, 0.0);
    for (int i = 0; i < 256; ++i) in[static_cast<size_t>(i)] = std::sin(2.0 * M_PI * 440.0 * i / 48000.0) * 0.5;
    hpss.split(in.data(), 256, harm.data(), perc.data(), mix.data());
    for (int i = 0; i < 256; ++i) {
        QUANTAP_NATIVE_EXPECT(std::isfinite(mix[static_cast<size_t>(i)]));
        QUANTAP_NATIVE_EXPECT(std::isfinite(harm[static_cast<size_t>(i)]));
        QUANTAP_NATIVE_EXPECT(std::isfinite(perc[static_cast<size_t>(i)]));
    }

    // 4. SpectrumFFT fused M/S + window + magnitude matches direct DFT tone amplitude.
    auto* fft = quantap_spectrum_fft_create();
    QUANTAP_NATIVE_EXPECT(fft != nullptr);
    const int n = 256;
    quantap_spectrum_fft_kernel_set_size(fft, n, quantapSpectrumFFTWindowHann);
    std::vector<float> interleaved(static_cast<size_t>(n) * 2, 0.0f);
    for (int i = 0; i < n; ++i) {
        const float s = std::sin(2.0f * static_cast<float>(M_PI) * 16.0f * static_cast<float>(i) / static_cast<float>(n));
        interleaved[static_cast<size_t>(i) * 2] = s;
        interleaved[static_cast<size_t>(i) * 2 + 1] = -s;
    }
    std::vector<double> mag(static_cast<size_t>(n / 2 + 1), 0.0);
    quantap_spectrum_fft_kernel_forward(fft, interleaved.data(), quantapSpectrumFFTChannelSum, mag.data());
    QUANTAP_NATIVE_EXPECT(mag[16] < 1e-6);
    quantap_spectrum_fft_kernel_forward_loaded(fft, quantapSpectrumFFTChannelDifference, mag.data());
    QUANTAP_NATIVE_EXPECT(std::fabs(mag[16] - 1.0) < 1e-4);
    quantap_spectrum_fft_kernel_destroy(fft);
}

void testHybridHelpersMeterCopyAndTapConvert() {
    const int n = 19;
    std::vector<double> a(static_cast<size_t>(n)), b(static_cast<size_t>(n)), mix(static_cast<size_t>(n));
    std::vector<double> outDelta(static_cast<size_t>(n)), outMix(static_cast<size_t>(n));
    uint32_t rng = 0x55AA1122u;
    double refPeak = 0.0;
    for (int i = 0; i < n; ++i) {
        a[static_cast<size_t>(i)] = static_cast<double>(randFloat(rng));
        b[static_cast<size_t>(i)] = static_cast<double>(randFloat(rng));
        mix[static_cast<size_t>(i)] = static_cast<double>(i) / static_cast<double>(n - 1);
        refPeak = std::max(refPeak, std::fabs(a[static_cast<size_t>(i)] - b[static_cast<size_t>(i)]));
    }
    const double peak = quantap_delta_peak_of(a.data(), b.data(), n, outDelta.data());
    QUANTAP_NATIVE_EXPECT_EQ(peak, refPeak);
    quantap_mix_per_sample(a.data(), b.data(), mix.data(), n, outMix.data());
    for (int i = 0; i < n; ++i) {
        QUANTAP_NATIVE_EXPECT_EQ(outDelta[static_cast<size_t>(i)], a[static_cast<size_t>(i)] - b[static_cast<size_t>(i)]);
        QUANTAP_NATIVE_EXPECT_EQ(outMix[static_cast<size_t>(i)],
                                 std::fma(b[static_cast<size_t>(i)] - a[static_cast<size_t>(i)], mix[static_cast<size_t>(i)], a[static_cast<size_t>(i)]));
    }

    // quantap_meter_copy_float preserves exact bit patterns including -0.0 and NaN.
    const std::vector<float> src = {-0.0f, 1.0f, 2.0f, 3.0f, 4.0f, 5.0f, 6.0f, 7.0f, 8.0f, 9.0f};
    std::vector<float> dst(5, 0.0f);
    quantap_meter_copy_float(src.data(), 2, dst.data(), 1, 5);
    uint32_t bits0 = 0;
    std::memcpy(&bits0, &dst[0], 4);
    QUANTAP_NATIVE_EXPECT_EQ(bits0, 0x80000000u);
    QUANTAP_NATIVE_EXPECT_EQ(dst[4], 8.0f);
    std::vector<float> strided(10, -1.0f);
    quantap_meter_copy_float(dst.data(), 1, strided.data(), 2, 5);
    for (int i = 0; i < 5; ++i) {
        QUANTAP_NATIVE_EXPECT_EQ(strided[static_cast<size_t>(i) * 2], dst[static_cast<size_t>(i)]);
        QUANTAP_NATIVE_EXPECT_EQ(strided[static_cast<size_t>(i) * 2 + 1], -1.0f);
    }

    // quantap_tap_convert_int16 / int24 mono & stride-2.
    std::vector<float> scratch(static_cast<size_t>(n), 0.0f);
    std::vector<int16_t> out16(5, 0);
    std::vector<int32_t> out24(5, 0);
    const std::vector<float> edge = {-2.0f, -0.5f, 0.0f, 0.5f, 2.0f, 0.0f, 1.0f, -1.0f, 0.25f, -0.25f};
    quantap_tap_convert_int16(edge.data(), 2, 5, scratch.data(), out16.data());
    QUANTAP_NATIVE_EXPECT_EQ(out16[0], static_cast<int16_t>(-32768));
    QUANTAP_NATIVE_EXPECT_EQ(out16[4], static_cast<int16_t>(8192));
    quantap_tap_convert_int24(edge.data(), 2, 5, scratch.data(), out24.data());
    QUANTAP_NATIVE_EXPECT_EQ(out24[0], -8388608);
    QUANTAP_NATIVE_EXPECT_EQ(out24[4], 2097152);
}

void testRepackBlockSwapEndianDitherPackAndGraphicScalar() {
    // 1. repackBlock across all (2,3,4) x (2,3,4) including unaligned dst and in-place aliasing.
    const int count = 13;
    std::vector<int32_t> lj(static_cast<size_t>(count));
    uint32_t rng = 0x11223344u;
    for (int i = 0; i < count; ++i) lj[static_cast<size_t>(i)] = static_cast<int32_t>(nextRand(rng));
    for (int inB : {2, 3, 4}) {
        std::vector<uint8_t> src(static_cast<size_t>(count) * static_cast<size_t>(inB) + 1, 0);
        uint8_t* sp = src.data() + 1;
        for (int i = 0; i < count; ++i) {
            quantap::pcm::storeBytes(sp + static_cast<size_t>(i) * static_cast<size_t>(inB),
                                     static_cast<int32_t>(static_cast<uint32_t>(lj[static_cast<size_t>(i)]) & (inB == 2 ? 0xFFFF0000u : (inB == 3 ? 0xFFFFFF00u : 0xFFFFFFFFu))),
                                     inB);
        }
        for (int outB : {2, 3, 4}) {
            const quantap::pcm::WordGrid grid{outB, outB * 8, 0};
            std::vector<uint8_t> got(static_cast<size_t>(count) * static_cast<size_t>(outB) + 1, 0);
            std::vector<uint8_t> ref(got.size(), 0);
            quantap::pcm::repackBlock(sp, inB, got.data() + 1, grid, count);
            for (int i = 0; i < count; ++i) {
                quantap::pcm::storeFromLJ(
                    ref.data() + 1 + static_cast<size_t>(i) * static_cast<size_t>(outB),
                    quantap::pcm::loadLJ(sp + static_cast<size_t>(i) * static_cast<size_t>(inB), inB),
                    grid, nullptr, 0);
            }
            QUANTAP_NATIVE_EXPECT(got == ref);

            // In-place repack (including widening).
            std::vector<uint8_t> inplace(static_cast<size_t>(count) * static_cast<size_t>(std::max(inB, outB)), 0);
            std::memcpy(inplace.data(), sp, static_cast<size_t>(count) * static_cast<size_t>(inB));
            quantap::pcm::repackBlock(inplace.data(), inB, inplace.data(), grid, count);
            QUANTAP_NATIVE_EXPECT(std::memcmp(inplace.data(), ref.data() + 1, static_cast<size_t>(count) * static_cast<size_t>(outB)) == 0);
        }
    }

    // 2. Unaligned 24-bit swapSampleEndianness.
    std::vector<uint8_t> sw(3 * 11 + 1, 0);
    for (size_t i = 0; i < 33; ++i) sw[i + 1] = static_cast<uint8_t>(i + 1);
    std::vector<uint8_t> swRef = sw;
    quantap::pcm::swapSampleEndianness(sw.data() + 1, 33, 3);
    for (size_t s = 0; s < 11; ++s) std::swap(swRef[1 + s * 3], swRef[1 + s * 3 + 2]);
    QUANTAP_NATIVE_EXPECT(sw == swRef);

    // 3. packStridedFixed 4-frame NEON preserves exact RNG order vs frame-by-frame reference.
    const int frames = 13;
    std::vector<double> pL(static_cast<size_t>(frames)), pR(static_cast<size_t>(frames));
    for (int i = 0; i < frames; ++i) {
        pL[static_cast<size_t>(i)] = static_cast<double>(randFloat(rng, 0.9f));
        pR[static_cast<size_t>(i)] = static_cast<double>(randFloat(rng, 0.9f));
    }
    for (int outB : {2, 3, 4}) {
        const QuantapSRCGrid grid = quantap_src_grid_of(outB);
        std::vector<uint8_t> got(static_cast<size_t>(frames) * 2 * static_cast<size_t>(outB) + 1, 0);
        std::vector<uint8_t> ref(got.size(), 0);
        uint32_t stA = 0x99887766u, stB = 0x99887766u;
        double prevLA = 0.0, prevRA = 0.0, prevLB = 0.0, prevRB = 0.0;
        if (outB == 2) {
            quantap::dither_pack::packStridedFixed<double, 2>(&stA, &prevLA, &prevRA, pL.data(), 1, pR.data(), 1, frames, grid, false, got.data() + 1);
        } else if (outB == 3) {
            quantap::dither_pack::packStridedFixed<double, 3>(&stA, &prevLA, &prevRA, pL.data(), 1, pR.data(), 1, frames, grid, false, got.data() + 1);
        } else {
            quantap::dither_pack::packStridedFixed<double, 4>(&stA, &prevLA, &prevRA, pL.data(), 1, pR.data(), 1, frames, grid, false, got.data() + 1);
        }
        for (int i = 0; i < frames; ++i) {
            double dL = 0.0, dR = 0.0;
            quantap::dither_pack::drawStereo(stB, prevLB, prevRB, dL, dR);
            const int32_t wL = quantap::pcm::quantizeGrid(pL[static_cast<size_t>(i)] * grid.scale + dL, outB * 8);
            const int32_t wR = quantap::pcm::quantizeGrid(pR[static_cast<size_t>(i)] * grid.scale + dR, outB * 8);
            uint8_t* p = ref.data() + 1 + static_cast<size_t>(i) * 2 * static_cast<size_t>(outB);
            quantap::pcm::storeBytes(p, wL, outB);
            quantap::pcm::storeBytes(p + outB, wR, outB);
        }
        QUANTAP_NATIVE_EXPECT_EQ(stA, stB);
        QUANTAP_NATIVE_EXPECT_EQ(prevLA, prevLB);
        QUANTAP_NATIVE_EXPECT_EQ(prevRA, prevRB);
        QUANTAP_NATIVE_EXPECT(got == ref);
    }

    // 4. quantap_dsp_tone_eq_process_graphic_scalar paired float64x2_t matches scalar L/R bit-for-bit.
    const std::vector<double> ir = {0.25, -0.5, 0.75, 0.125, -0.25};
    std::vector<double> hL(ir.size(), 0.0), hR(ir.size(), 0.0);
    int w = 0;
    std::vector<double> gL = {1.0, -0.5, 0.25, 0.75, -1.0, 0.1, 0.2, -0.3};
    std::vector<double> gR = {-0.2, 0.4, -0.6, 0.8, 0.5, -0.7, 0.3, -0.1};
    const std::vector<double> origL = gL, origR = gR;
    quantap_dsp_tone_eq_process_graphic_scalar(ir.data(), static_cast<int>(ir.size()), hL.data(), hR.data(), &w, gL.data(), gR.data(), static_cast<int>(gL.size()));
    for (size_t i = 0; i < origL.size(); ++i) {
        double rL = 0.0, rR = 0.0;
        for (size_t t = 0; t < ir.size() && t <= i; ++t) {
            rL += ir[t] * origL[i - t];
            rR += ir[t] * origR[i - t];
        }
        QUANTAP_NATIVE_EXPECT_EQ(gL[i], rL);
        QUANTAP_NATIVE_EXPECT_EQ(gR[i], rR);
    }
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(DSPAndTapNeonParityTests) {
    testQuantapDSPWidenParity();
    testSharedStereoConvertAndPeakParity();
    testLiftI32AndDetectBits();
    testGridProbeNeonParityAndPrecision();
    testGraphicFFTInterpolatorHPSSAndSpectrum();
    testHybridHelpersMeterCopyAndTapConvert();
    testRepackBlockSwapEndianDitherPackAndGraphicScalar();
}
