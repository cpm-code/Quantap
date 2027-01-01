#include "DSPBlockInternal.hpp"
#include "DSPBlockXInternal.h"
#include "DSPBinaural.hpp"
#include "DSPParameterPresentationBridge.h"
#include "SourceToSinkAB.hpp"
#include "AudioDeadlineShared.h"
#include "NativeTestAssert.hpp"

#include <algorithm>
#include <cmath>
#include <memory>
#include <vector>

namespace {

std::unique_ptr<QuantapBinaural> makeBinaural(double fs, int32_t code) {
    auto bn = std::make_unique<QuantapBinaural>();
    quantap_binaural_prepare(bn.get(), fs);
    quantap_binaural_request(bn.get(), code);
    return bn;
}

double measureDiffuseFieldDb(int32_t code, double freqHz, double fs) {
    // Uncorrelated stereo power = |H_ipsi(f)|^2 + |H_contra(f)|^2, measured by driving L only and summing L^2 + R^2.
    auto bn = makeBinaural(fs, code);
    const int n = std::max(8192, static_cast<int>(fs * 0.25));
    std::vector<double> l(static_cast<size_t>(n), 0.0);
    std::vector<double> r(static_cast<size_t>(n), 0.0);
    for (int i = 0; i < n; ++i) {
        l[static_cast<size_t>(i)] = std::sin(2.0 * M_PI * freqHz * static_cast<double>(i) / fs);
    }
    quantap_binaural_process(bn.get(), l.data(), r.data(), n);
    double sumSq = 0.0;
    const int start = n / 2;
    for (int i = start; i < n; ++i) {
        sumSq += l[static_cast<size_t>(i)] * l[static_cast<size_t>(i)] +
                 r[static_cast<size_t>(i)] * r[static_cast<size_t>(i)];
    }
    const double meanSq = sumSq / static_cast<double>(n - start);
    // Input sine has mean square 0.5.
    return 10.0 * std::log10(std::max(meanSq / 0.5, 1e-18));
}

void testCodeHelpers() {
    for (int32_t p = 1; p <= 3; ++p) {
        for (int32_t refl = 0; refl <= 1; ++refl) {
            const int32_t code = quantap_binaural_code_make(p, refl);
            QUANTAP_NATIVE_EXPECT_EQ(quantap_binaural_code_preset(code), p);
            QUANTAP_NATIVE_EXPECT_EQ(quantap_binaural_code_early_reflections(code), refl);
            QUANTAP_NATIVE_EXPECT_EQ(quantap_binaural_code_clamp(code), code);
        }
    }
    QUANTAP_NATIVE_EXPECT_EQ(quantap_binaural_code_make(quantapBinauralOff, 1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_binaural_code_clamp(quantapBinauralEarlyReflections), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_binaural_code_clamp(0x7f1), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_binaural_code_clamp(-1), 7);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_binaural_code_make(4, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_binaural_code_make(-2, 1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_binaural_restore_code(0, 5), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_binaural_restore_code(1, 5), 5);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_binaural_restore_code(1, 4), 0);
}

void testDesignITDAndRates() {
    const double rates[] = {44100.0, 48000.0, 96000.0, 192000.0, 384000.0, 768000.0};
    for (double fs : rates) {
        QuantapBinauralDesign d{};
        quantap_binaural_design(quantapBinauralNearfield, fs, &d);
        QUANTAP_NATIVE_EXPECT_EQ(d.active, 1);
        QUANTAP_NATIVE_EXPECT_NEAR_EPS(d.azimuthDeg, 30.0, 1e-9);
        // Woodworth-Schlosberg ITD at 30 deg is ~261 us.
        QUANTAP_NATIVE_EXPECT_NEAR_EPS(d.itdSeconds, 261e-6, 5e-6);
        QUANTAP_NATIVE_EXPECT_NEAR_EPS(d.delaySamples, d.itdSeconds * fs, 1e-6);
        QUANTAP_NATIVE_EXPECT(d.ipsiGain > d.contraGain);
        QUANTAP_NATIVE_EXPECT_NEAR_EPS(d.ipsiGain * d.ipsiGain + d.contraGain * d.contraGain, 1.0, 1e-9);
    }
    QuantapBinauralDesign d25{}, d30{}, d40{};
    quantap_binaural_design(quantapBinauralIntimate, 48000.0, &d25);
    quantap_binaural_design(quantapBinauralNearfield, 48000.0, &d30);
    quantap_binaural_design(quantapBinauralWide, 48000.0, &d40);
    QUANTAP_NATIVE_EXPECT(d25.itdSeconds < d30.itdSeconds);
    QUANTAP_NATIVE_EXPECT(d30.itdSeconds < d40.itdSeconds);
    quantap_binaural_design(quantapBinauralNearfield, 48000.0, nullptr);
}

void testDiffuseFieldNeutrality() {
    const int32_t dryCodes[] = {
        quantapBinauralNearfield,
        quantapBinauralIntimate,
        quantapBinauralWide,
    };
    const double freqs[] = {60.0, 200.0, 500.0, 1000.0, 2500.0, 5000.0, 10000.0, 15000.0};
    for (int32_t code : dryCodes) {
        for (double f : freqs) {
            const double db = measureDiffuseFieldDb(code, f, 48000.0);
            // Diffuse-field compensated dry HRTF stays tonally neutral across the audible band.
            QUANTAP_NATIVE_EXPECT(std::fabs(db) < 2.0);
        }
    }

    // Broadband uncorrelated noise RMS parity: toggling early reflections preserves loudness within 0.5 dB.
    const int n = 32768;
    std::vector<double> noiseL(n), noiseR(n);
    uint64_t rng = 0x9e3779b97f4a7c15ULL;
    auto nextUniform = [&rng]() {
        rng ^= rng >> 12;
        rng ^= rng << 25;
        rng ^= rng >> 27;
        return static_cast<double>((rng * 2685821657736338717ULL) >> 11) * (1.0 / 9007199254740992.0) * 2.0 - 1.0;
    };
    double inPower = 0.0;
    for (int i = 0; i < n; ++i) {
        noiseL[static_cast<size_t>(i)] = nextUniform() * 0.25;
        noiseR[static_cast<size_t>(i)] = nextUniform() * 0.25;
        if (i >= n / 4) {
            inPower += noiseL[static_cast<size_t>(i)] * noiseL[static_cast<size_t>(i)] +
                       noiseR[static_cast<size_t>(i)] * noiseR[static_cast<size_t>(i)];
        }
    }
    const int32_t allCodes[] = {
        quantapBinauralNearfield,
        quantapBinauralNearfield | quantapBinauralEarlyReflections,
        quantapBinauralIntimate | quantapBinauralEarlyReflections,
        quantapBinauralWide | quantapBinauralEarlyReflections,
    };
    for (int32_t code : allCodes) {
        auto bn = makeBinaural(48000.0, code);
        std::vector<double> l = noiseL, r = noiseR;
        quantap_binaural_process(bn.get(), l.data(), r.data(), n);
        double outPower = 0.0;
        for (int i = n / 4; i < n; ++i) {
            outPower += l[static_cast<size_t>(i)] * l[static_cast<size_t>(i)] +
                        r[static_cast<size_t>(i)] * r[static_cast<size_t>(i)];
        }
        const double gainDb = 10.0 * std::log10(std::max(outPower / inPower, 1e-18));
        QUANTAP_NATIVE_EXPECT(std::fabs(gainDb) < 0.6);
    }
}

void testContralateralITDAndEarlyReflections() {
    const double fs = 48000.0;
    const int n = 1024;
    // Dry 30° HRTF: impulse on L only.
    auto dry = makeBinaural(fs, quantapBinauralNearfield);
    std::vector<double> dl(n, 0.0), dr(n, 0.0);
    dl[0] = 1.0;
    quantap_binaural_process(dry.get(), dl.data(), dr.data(), n);

    // Peak of contralateral R should arrive near 261 us (~12.5 samples at 48 kHz).
    int peakIdx = 0;
    double peakVal = 0.0;
    for (int i = 0; i < 40; ++i) {
        if (std::fabs(dr[static_cast<size_t>(i)]) > peakVal) {
            peakVal = std::fabs(dr[static_cast<size_t>(i)]);
            peakIdx = i;
        }
    }
    QUANTAP_NATIVE_EXPECT(peakIdx >= 10 && peakIdx <= 16);
    QUANTAP_NATIVE_EXPECT(peakVal > 0.08);

    // Tail after 3 ms (144 samples) should be near zero when early reflections are off.
    double dryTailEnergy = 0.0;
    for (int i = 150; i < n; ++i) {
        dryTailEnergy += dl[static_cast<size_t>(i)] * dl[static_cast<size_t>(i)] +
                         dr[static_cast<size_t>(i)] * dr[static_cast<size_t>(i)];
    }
    QUANTAP_NATIVE_EXPECT(dryTailEnergy < 1e-6);

    // With early reflections enabled: measurable subtle energy between 3 ms and 16 ms.
    auto wet = makeBinaural(fs, quantapBinauralNearfield | quantapBinauralEarlyReflections);
    std::vector<double> wl(n, 0.0), wr(n, 0.0);
    wl[0] = 1.0;
    quantap_binaural_process(wet.get(), wl.data(), wr.data(), n);
    double wetTailEnergy = 0.0;
    for (int i = 150; i < n; ++i) {
        wetTailEnergy += wl[static_cast<size_t>(i)] * wl[static_cast<size_t>(i)] +
                         wr[static_cast<size_t>(i)] * wr[static_cast<size_t>(i)];
    }
    QUANTAP_NATIVE_EXPECT(wetTailEnergy > 0.005);
    QUANTAP_NATIVE_EXPECT(wetTailEnergy < 0.15);
}

void testBlockSizeInvarianceAndTransitions() {
    const double fs = 48000.0;
    const int n = 2048;
    std::vector<double> srcL(n), srcR(n);
    for (int i = 0; i < n; ++i) {
        srcL[static_cast<size_t>(i)] = 0.4 * std::sin(2.0 * M_PI * 440.0 * i / fs);
        srcR[static_cast<size_t>(i)] = 0.3 * std::cos(2.0 * M_PI * 660.0 * i / fs);
    }

    auto a = makeBinaural(fs, quantapBinauralOff);
    auto b = makeBinaural(fs, quantapBinauralOff);
    std::vector<double> lA = srcL, rA = srcR;
    std::vector<double> lB = srcL, rB = srcR;

    quantap_binaural_process(a.get(), lA.data(), rA.data(), 64);
    for (int i = 0; i < 64; ++i) {
        quantap_binaural_process(b.get(), lB.data() + i, rB.data() + i, 1);
    }
    quantap_binaural_request(a.get(), quantapBinauralNearfield | quantapBinauralEarlyReflections);
    quantap_binaural_request(b.get(), quantapBinauralNearfield | quantapBinauralEarlyReflections);
    quantap_binaural_process(a.get(), lA.data() + 64, rA.data() + 64, 1024);
    for (int i = 64; i < 64 + 1024; ++i) {
        quantap_binaural_process(b.get(), lB.data() + i, rB.data() + i, 1);
    }
    quantap_binaural_request(a.get(), quantapBinauralWide);
    quantap_binaural_request(b.get(), quantapBinauralWide);
    quantap_binaural_process(a.get(), lA.data() + 1088, rA.data() + 1088, n - 1088);
    for (int i = 1088; i < n; ++i) {
        quantap_binaural_process(b.get(), lB.data() + i, rB.data() + i, 1);
    }

    double maxDiff = 0.0;
    for (int i = 0; i < n; ++i) {
        maxDiff = std::max(maxDiff, std::fabs(lA[static_cast<size_t>(i)] - lB[static_cast<size_t>(i)]));
        maxDiff = std::max(maxDiff, std::fabs(rA[static_cast<size_t>(i)] - rB[static_cast<size_t>(i)]));
    }
    QUANTAP_NATIVE_EXPECT(maxDiff < 1e-12);
}

void testClickFreeLivePresetSwitching() {
    const double rates[] = {48000.0, 192000.0, 768000.0};
    for (double fs : rates) {
        const int settle = static_cast<int>(fs * 0.04);
        const int seg = static_cast<int>(fs * 0.03);
        const int halfSlew = std::max(16, static_cast<int>(fs * 0.008));
        const int total = settle + seg * 4 + halfSlew * 2;
        std::vector<double> l(static_cast<size_t>(total), 0.0);
        std::vector<double> r(static_cast<size_t>(total), 0.0);
        for (int i = 0; i < total; ++i) {
            const double t = static_cast<double>(i) / fs;
            // Loud sustained tones spanning pinna peak (3.1 kHz), contra dip (4.4 kHz), and head-shadow shelf.
            l[static_cast<size_t>(i)] = 0.45 * std::sin(2.0 * M_PI * 1000.0 * t) +
                                        0.30 * std::sin(2.0 * M_PI * 3100.0 * t);
            r[static_cast<size_t>(i)] = 0.45 * std::cos(2.0 * M_PI * 1200.0 * t) +
                                        0.30 * std::sin(2.0 * M_PI * 4400.0 * t);
        }

        auto bn = makeBinaural(fs, quantapBinauralNearfield);
        int pos = 0;
        quantap_binaural_process(bn.get(), l.data() + pos, r.data() + pos, settle);
        pos += settle;

        double steadyMaxD2 = 0.0;
        for (int i = settle / 2; i < settle; ++i) {
            const double d2L = std::fabs(l[static_cast<size_t>(i)] - 2.0 * l[static_cast<size_t>(i - 1)] + l[static_cast<size_t>(i - 2)]);
            const double d2R = std::fabs(r[static_cast<size_t>(i)] - 2.0 * r[static_cast<size_t>(i - 1)] + r[static_cast<size_t>(i - 2)]);
            steadyMaxD2 = std::max(steadyMaxD2, std::max(d2L, d2R));
        }

        const std::pair<int32_t, int> transitions[] = {
            {quantapBinauralWide, seg},
            {quantapBinauralIntimate, halfSlew}, // mid-slew retarget
            {quantapBinauralNearfield | quantapBinauralEarlyReflections, seg},
            {quantapBinauralWide | quantapBinauralEarlyReflections, seg},
            {quantapBinauralOff, halfSlew}, // mid-fade reversal
            {quantapBinauralIntimate, seg},
        };
        for (const auto& [nextCode, len] : transitions) {
            const int switchAt = pos;
            quantap_binaural_request(bn.get(), nextCode);
            quantap_binaural_process(bn.get(), l.data() + pos, r.data() + pos, len);
            pos += len;

            double transitionMaxD2 = 0.0;
            for (int i = switchAt; i < pos; ++i) {
                const double d2L = std::fabs(l[static_cast<size_t>(i)] - 2.0 * l[static_cast<size_t>(i - 1)] + l[static_cast<size_t>(i - 2)]);
                const double d2R = std::fabs(r[static_cast<size_t>(i)] - 2.0 * r[static_cast<size_t>(i - 1)] + r[static_cast<size_t>(i - 2)]);
                transitionMaxD2 = std::max(transitionMaxD2, std::max(d2L, d2R));
            }
            QUANTAP_NATIVE_EXPECT(transitionMaxD2 < steadyMaxD2 * 1.35 + 1e-5);
        }

        double peak = 0.0;
        for (int i = 0; i < pos; ++i) {
            QUANTAP_NATIVE_EXPECT(std::isfinite(l[static_cast<size_t>(i)]));
            QUANTAP_NATIVE_EXPECT(std::isfinite(r[static_cast<size_t>(i)]));
            peak = std::max(peak, std::max(std::fabs(l[static_cast<size_t>(i)]), std::fabs(r[static_cast<size_t>(i)])));
        }
        QUANTAP_NATIVE_EXPECT(peak < 1.25);
    }
}

void testRobustnessAndNullSafety() {
    auto bn = makeBinaural(48000.0, quantapBinauralNearfield | quantapBinauralEarlyReflections);
    double l = 0.5, r = -0.25;
    quantap_binaural_process(nullptr, &l, &r, 1);
    quantap_binaural_process(bn.get(), nullptr, &r, 1);
    quantap_binaural_process(bn.get(), &l, nullptr, 1);
    quantap_binaural_process(bn.get(), &l, &r, 0);
    quantap_binaural_process(bn.get(), &l, &r, -5);
    quantap_binaural_prepare(nullptr, 48000.0);
    quantap_binaural_reset(nullptr);
    quantap_binaural_request(nullptr, 5);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_binaural_is_active(nullptr), 0);

    // Feed NaN, then clean audio: state must recover to finite values.
    double badL = std::nan(""), badR = 0.1;
    quantap_binaural_process(bn.get(), &badL, &badR, 1);
    std::vector<double> cleanL(128, 0.2), cleanR(128, -0.2);
    quantap_binaural_process(bn.get(), cleanL.data(), cleanR.data(), 128);
    for (int i = 0; i < 128; ++i) {
        QUANTAP_NATIVE_EXPECT(std::isfinite(cleanL[static_cast<size_t>(i)]));
        QUANTAP_NATIVE_EXPECT(std::isfinite(cleanR[static_cast<size_t>(i)]));
    }

    // Toggling early reflections off clears reflection filter state once slew completes.
    quantap_binaural_request(bn.get(), quantapBinauralNearfield);
    std::vector<double> settleL(2048, 0.1), settleR(2048, -0.1);
    quantap_binaural_process(bn.get(), settleL.data(), settleR.data(), 2048);
    QUANTAP_NATIVE_EXPECT_DBL(bn->reflMix, 0.0);
    QUANTAP_NATIVE_EXPECT_DBL(bn->reflLpL, 0.0);
    QUANTAP_NATIVE_EXPECT_DBL(bn->reflLpR, 0.0);
}

void testABHoldAndExplainerIntegration() {
    // A/B hold with PEQ bypass needs a compare block when binaural is active.
    QuantapSourceToSinkLiveRun live{};
    live.abOutput = quantapDSPABOutputHold;
    live.abToneBypass = 1;
    live.binauralCode = quantapBinauralNearfield | quantapBinauralEarlyReflections;
    QUANTAP_NATIVE_EXPECT(quantap::sourcesink::abHoldNeedsCompareBlock(live));

    // A/B hold with System B crossfeed override = Off differs from active binaural on A.
    live.abToneBypass = 0;
    live.compareCrossfeedOverride = 1;
    QUANTAP_NATIVE_EXPECT(quantap::sourcesink::abHoldNeedsCompareBlock(live));

    // Explainer emits "HRTF" chip when binaural is active and crossfeed is off.
    QuantapDSPExplainerFacts facts{};
    facts.mode = quantapDSPExplainerStoryMake;
    facts.enabled = 1;
    facts.multiplier = 4;
    facts.taps = 65536;
    facts.binauralCode = quantapBinauralNearfield;
    QuantapDSPExplainerStoryPresentation story{};
    quantap_dsp_explainer_story_presentation(&facts, &story);
    bool sawHRTF = false;
    for (int i = 0; i < story.chipCount; ++i) {
        if (std::strcmp(story.chipsBuf[i], "HRTF") == 0) {
            sawHRTF = true;
        }
    }
    QUANTAP_NATIVE_EXPECT(sawHRTF);
}

void testNeonMatchesScalarReferenceAndHighRate() {
    auto stepBiquadRef = [](double x, const double c[5], double st[2]) {
        const double y = std::fma(x, c[0], st[0]);
        st[0] = std::fma(-y, c[3], std::fma(x, c[1], st[1]));
        st[1] = std::fma(-y, c[4], x * c[2]);
        return y;
    };
    const double rates[] = {48000.0, 384000.0, 768000.0};
    for (double rate : rates) {
        for (int refl : {0, 1}) {
            const int32_t code = quantapBinauralNearfield | (refl ? quantapBinauralEarlyReflections : 0);
            auto bn = makeBinaural(rate, code);
            constexpr int n = 4096;
            std::vector<double> l(n), r(n);
            for (int i = 0; i < n; ++i) {
                const double t = static_cast<double>(i) / rate;
                l[static_cast<size_t>(i)] = 0.5 * std::sin(2.0 * M_PI * 997.0 * t) + 0.25 * std::cos(2.0 * M_PI * 4103.0 * t);
                r[static_cast<size_t>(i)] = -0.4 * std::sin(2.0 * M_PI * 1423.0 * t) + 0.3 * std::cos(2.0 * M_PI * 6311.0 * t);
            }
            std::vector<double> refL = l;
            std::vector<double> refR = r;

            // Prime first sample on both instances so parameters snap identically.
            auto bnRef = makeBinaural(rate, code);
            double pL = 0.0, pR = 0.0;
            quantap_binaural_process(bn.get(), &pL, &pR, 1);
            pL = 0.0;
            pR = 0.0;
            quantap_binaural_process(bnRef.get(), &pL, &pR, 1);
            QuantapBinaural& snapState = *bnRef;

            quantap_binaural_process(bn.get(), l.data(), r.data(), n);

            constexpr uint32_t mask = QuantapBinaural::kMask;
            uint32_t w = snapState.write;
            for (int i = 0; i < n; ++i) {
                const double sl = refL[static_cast<size_t>(i)];
                const double sr = refR[static_cast<size_t>(i)];
                snapState.ringL[w & mask] = sl;
                snapState.ringR[w & mask] = sr;
                const uint32_t at0 = w - snapState.tapBase;
                const uint32_t i0 = at0 & mask;
                const uint32_t i1 = (at0 - 1u) & mask;
                const uint32_t i2 = (at0 - 2u) & mask;
                const uint32_t i3 = (at0 - 3u) & mask;
                const double delL =
                    std::fma(snapState.ringL[i1], snapState.taps[1], snapState.ringL[i0] * snapState.taps[0]) +
                    std::fma(snapState.ringL[i3], snapState.taps[3], snapState.ringL[i2] * snapState.taps[2]);
                const double delR =
                    std::fma(snapState.ringR[i1], snapState.taps[1], snapState.ringR[i0] * snapState.taps[0]) +
                    std::fma(snapState.ringR[i3], snapState.taps[3], snapState.ringR[i2] * snapState.taps[2]);
                double ipsiL = stepBiquadRef(sl, snapState.bq[QuantapBinaural::kIpsiPinna1], snapState.stIpsi1L);
                ipsiL = stepBiquadRef(ipsiL, snapState.bq[QuantapBinaural::kIpsiPinna2], snapState.stIpsi2L);
                double ipsiR = stepBiquadRef(sr, snapState.bq[QuantapBinaural::kIpsiPinna1], snapState.stIpsi1R);
                ipsiR = stepBiquadRef(ipsiR, snapState.bq[QuantapBinaural::kIpsiPinna2], snapState.stIpsi2R);
                double contraL = stepBiquadRef(delR, snapState.bq[QuantapBinaural::kContraShadow], snapState.stContra1L);
                contraL = stepBiquadRef(contraL, snapState.bq[QuantapBinaural::kContraPinna], snapState.stContra2L);
                double contraR = stepBiquadRef(delL, snapState.bq[QuantapBinaural::kContraShadow], snapState.stContra1R);
                contraR = stepBiquadRef(contraR, snapState.bq[QuantapBinaural::kContraPinna], snapState.stContra2R);
                double wetL = stepBiquadRef(
                    std::fma(contraL, snapState.contraGain, ipsiL * snapState.ipsiGain),
                    snapState.bq[QuantapBinaural::kDfComp], snapState.stDfL);
                double wetR = stepBiquadRef(
                    std::fma(contraR, snapState.contraGain, ipsiR * snapState.ipsiGain),
                    snapState.bq[QuantapBinaural::kDfComp], snapState.stDfR);
                if (snapState.reflMix > 0.0) {
                    double erL = 0.0, erR = 0.0;
                    for (int k = 0; k < QuantapBinaural::kReflTaps; ++k) {
                        const uint32_t idx = (w - snapState.reflDelay[k]) & mask;
                        if (snapState.reflCross[k] != 0) {
                            erL += snapState.reflGain[k] * snapState.ringR[idx];
                            erR += snapState.reflGain[k] * snapState.ringL[idx];
                        } else {
                            erL += snapState.reflGain[k] * snapState.ringL[idx];
                            erR += snapState.reflGain[k] * snapState.ringR[idx];
                        }
                    }
                    snapState.reflLpL = snapState.reflB * (erL + snapState.reflPrevL) - snapState.reflA1 * snapState.reflLpL;
                    snapState.reflPrevL = erL;
                    snapState.reflLpR = snapState.reflB * (erR + snapState.reflPrevR) - snapState.reflA1 * snapState.reflLpR;
                    snapState.reflPrevR = erR;
                    wetL = wetL * snapState.reflScale + snapState.reflMix * snapState.reflLpL;
                    wetR = wetR * snapState.reflScale + snapState.reflMix * snapState.reflLpR;
                }
                ++w;
                refL[static_cast<size_t>(i)] = sl + snapState.weight * (wetL - sl);
                refR[static_cast<size_t>(i)] = sr + snapState.weight * (wetR - sr);
            }
            double maxDiff = 0.0;
            for (int i = 0; i < n; ++i) {
                maxDiff = std::max(maxDiff, std::fabs(l[static_cast<size_t>(i)] - refL[static_cast<size_t>(i)]));
                maxDiff = std::max(maxDiff, std::fabs(r[static_cast<size_t>(i)] - refR[static_cast<size_t>(i)]));
            }
            QUANTAP_NATIVE_EXPECT(maxDiff < 1e-14);
        }
    }
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(DSPBinauralTests) {
    testNeonMatchesScalarReferenceAndHighRate();
    testCodeHelpers();
    testDesignITDAndRates();
    testDiffuseFieldNeutrality();
    testContralateralITDAndEarlyReflections();
    testBlockSizeInvarianceAndTransitions();
    testClickFreeLivePresetSwitching();
    testRobustnessAndNullSafety();
    testABHoldAndExplainerIntegration();
}
