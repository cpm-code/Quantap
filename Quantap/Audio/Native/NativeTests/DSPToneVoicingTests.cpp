#include "DSPBlock.h"
#include "DSPToneCurveBridge.h"
#include "DSPToneSynthesis.hpp"
#include "NativeTestAssert.hpp"

#include <algorithm>
#include <cmath>
#include <vector>

namespace {

double evalPointDb(const QuantapToneSpec& spec, double fs, double hz) {
    QuantapToneMagnitudeResult res{};
    quantap_tone_spec_evaluate_magnitude(&spec, fs, 20.0, 20000.0, 0, hz, nullptr, nullptr, 0, &res);
    return res.pointDb;
}

double measureSineGainDb(const QuantapToneSpec& spec, double fs, double hz) {
    const auto synth = quantap::dsp::synthesizeToneBlob(quantap::dsp::copyToneSpec(spec), fs);
    const QuantapToneBlob blob = synth.blob();
    QuantapToneEQ* eq = quantap_tone_eq_create(fs, 1);
    QUANTAP_NATIVE_EXPECT(eq != nullptr);
    quantap_tone_eq_push(eq, &blob, 1);

    const int n = 16384;
    std::vector<double> l(static_cast<size_t>(n), 0.0);
    std::vector<double> r(static_cast<size_t>(n), 0.0);
    for (int i = 0; i < n; ++i) {
        const double s = std::sin(2.0 * M_PI * hz * static_cast<double>(i) / fs);
        l[static_cast<size_t>(i)] = s;
        r[static_cast<size_t>(i)] = s;
    }
    quantap_tone_eq_process(eq, l.data(), r.data(), n);
    quantap_tone_eq_destroy(eq);

    double peak = 0.0;
    for (int i = n / 2; i < n; ++i) {
        peak = std::max(peak, std::fabs(l[static_cast<size_t>(i)]));
    }
    return 20.0 * std::log10(std::max(peak, 1e-18));
}

void testVoicingClampHelpers() {
    QUANTAP_NATIVE_EXPECT_DBL(quantap_dsp_tone_curve_min_tilt_db(), -6.0);
    QUANTAP_NATIVE_EXPECT_DBL(quantap_dsp_tone_curve_max_tilt_db(), 6.0);
    QUANTAP_NATIVE_EXPECT_DBL(quantap_dsp_tone_curve_clamp_tilt_db(-20.0), -6.0);
    QUANTAP_NATIVE_EXPECT_DBL(quantap_dsp_tone_curve_clamp_tilt_db(20.0), 6.0);
    QUANTAP_NATIVE_EXPECT_DBL(quantap_dsp_tone_curve_clamp_tilt_db(std::nan("")), 0.0);

    QUANTAP_NATIVE_EXPECT_DBL(quantap_dsp_tone_curve_min_shelf_db(), -12.0);
    QUANTAP_NATIVE_EXPECT_DBL(quantap_dsp_tone_curve_max_shelf_db(), 12.0);
    QUANTAP_NATIVE_EXPECT_DBL(quantap_dsp_tone_curve_clamp_shelf_db(-24.0), -12.0);
    QUANTAP_NATIVE_EXPECT_DBL(quantap_dsp_tone_curve_clamp_shelf_db(24.0), 12.0);
    QUANTAP_NATIVE_EXPECT_DBL(quantap_dsp_tone_curve_clamp_shelf_db(INFINITY), 0.0);
}

void testTiltPivotAndSymmetry() {
    const double fs = 48000.0;
    QuantapToneSpec pos{};
    pos.on = 1;
    pos.linearPhase = 0;
    pos.tiltDb = 4.0;

    QuantapToneSpec neg = pos;
    neg.tiltDb = -4.0;

    // 1 kHz pivot stays at 0.0 dB; LF and HF tilt symmetrically.
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(evalPointDb(pos, fs, 1000.0), 0.0, 0.05);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(evalPointDb(pos, fs, 50.0), -2.0, 0.15);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(evalPointDb(pos, fs, 12000.0), 2.0, 0.15);

    QUANTAP_NATIVE_EXPECT_NEAR_EPS(evalPointDb(neg, fs, 1000.0), 0.0, 0.05);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(evalPointDb(neg, fs, 50.0), 2.0, 0.15);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(evalPointDb(neg, fs, 12000.0), -2.0, 0.15);
}

void testNonDestructiveVoicingOverOPRAPEQ() {
    const double fs = 48000.0;
    // Simulated OPRA headphone PEQ preset (peak at 3 kHz).
    QuantapDSPToneBand opraBand{};
    opraBand.enabledCode = 1;
    opraBand.kindCode = 0; // peak
    opraBand.topologyCode = 1;
    opraBand.slopeCode = -1;
    opraBand.frequency = 3000.0;
    opraBand.gainDb = -4.0;
    opraBand.q = 2.0;

    QuantapToneSpec base{};
    base.on = 1;
    base.linearPhase = 0;
    base.bands = &opraBand;
    base.bandCount = 1;

    QuantapToneSpec voiced = base;
    voiced.bassDb = 3.5;
    voiced.trebleDb = -2.5;

    // Base PEQ peak at 3 kHz is preserved while bass & treble shelves layer cleanly on top.
    const double base3k = evalPointDb(base, fs, 3000.0);
    const double base40 = evalPointDb(base, fs, 40.0);
    const double voiced40 = evalPointDb(voiced, fs, 40.0);
    const double voiced12k = evalPointDb(voiced, fs, 12000.0);
    const double voiced18k = evalPointDb(voiced, fs, 18000.0);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(base3k, -4.0, 0.1);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(voiced40 - base40, 3.5, 0.35);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(voiced18k, -2.5, 0.25);

    // Runtime audio matches design magnitude for both min-phase and linear-phase PEQ.
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(measureSineGainDb(voiced, fs, 40.0), voiced40, 0.25);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(measureSineGainDb(voiced, fs, 12000.0), voiced12k, 0.25);

    QuantapToneSpec voicedLin = voiced;
    voicedLin.linearPhase = 1;
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(measureSineGainDb(voicedLin, fs, 40.0), voiced40, 0.35);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(measureSineGainDb(voicedLin, fs, 12000.0), voiced12k, 0.35);
}

void testNonDestructiveVoicingOverGraphicEQAndConvolution() {
    const double fs = 48000.0;
    // Simulated AutoEq GraphicEQ curve.
    const QuantapDSPToneGraphicNode nodes[3] = {
        {20.0, 0.0},
        {1000.0, -3.0},
        {20000.0, 0.0},
    };
    QuantapToneSpec geq{};
    geq.on = 1;
    geq.linearPhase = 0;
    geq.nodes = nodes;
    geq.nodeCount = 3;
    geq.bassDb = 4.0;
    geq.trebleDb = -3.0;

    const double geq40 = evalPointDb(geq, fs, 40.0);
    const double geq12k = evalPointDb(geq, fs, 12000.0);
    QUANTAP_NATIVE_EXPECT(geq40 > 2.5);
    QUANTAP_NATIVE_EXPECT(geq12k < -2.0);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(measureSineGainDb(geq, fs, 40.0), geq40, 0.45);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(measureSineGainDb(geq, fs, 12000.0), geq12k, 0.45);

    // Convolution IR (unit impulse) + voicing shelves.
    const double ir[1] = {1.0};
    QuantapToneSpec conv{};
    conv.on = 1;
    conv.hasConvolution = 1;
    conv.irSampleRate = fs;
    conv.irLeft = ir;
    conv.irTapCount = 1;
    conv.bassDb = 5.0;
    conv.trebleDb = -4.0;

    const double conv35 = evalPointDb(conv, fs, 35.0);
    const double conv14k = evalPointDb(conv, fs, 14000.0);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(conv35, 5.0, 0.25);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(evalPointDb(conv, fs, 18000.0), -4.0, 0.35);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(measureSineGainDb(conv, fs, 35.0), conv35, 0.25);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(measureSineGainDb(conv, fs, 14000.0), conv14k, 0.25);
}

void testOffCurveIgnoresVoicingAndPreGainClearsVoicing() {
    QuantapToneSpec off{};
    off.on = 0;
    off.tiltDb = 6.0;
    off.bassDb = 12.0;
    off.trebleDb = 12.0;
    const auto synth = quantap::dsp::synthesizeToneBlob(quantap::dsp::copyToneSpec(off), 48000.0);
    QUANTAP_NATIVE_EXPECT_EQ(synth.bypass, 1);

    const auto withPreGain = quantap::dsp::applyPreGainToSpec(quantap::dsp::copyToneSpec(off), -3.0);
    QUANTAP_NATIVE_EXPECT_DBL(withPreGain.tiltDb, 0.0);
    QUANTAP_NATIVE_EXPECT_DBL(withPreGain.bassDb, 0.0);
    QUANTAP_NATIVE_EXPECT_DBL(withPreGain.trebleDb, 0.0);
}

void testMinPhasePEQKeepsSectionsPastTheOldCap() {
    const double fs = 48000.0;
    std::vector<QuantapDSPToneBand> bands(60);
    for (auto& b : bands) {
        b.enabledCode = 1;
        b.kindCode = 0;
        b.topologyCode = 1;
        b.slopeCode = -1;
        b.frequency = 1000.0;
        b.gainDb = 1.0;
        b.q = 1.0;
    }
    QuantapToneSpec spec{};
    spec.on = 1;
    spec.linearPhase = 0;
    spec.bands = bands.data();
    spec.bandCount = static_cast<int32_t>(bands.size());
    const auto synth = quantap::dsp::synthesizeToneBlob(quantap::dsp::copyToneSpec(spec), fs);
    QUANTAP_NATIVE_EXPECT(synth.blob().nSections > 48);
    const double design = evalPointDb(spec, fs, 1000.0);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(design, 60.0, 0.2);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(measureSineGainDb(spec, fs, 1000.0), design, 0.35);
}

void testNullSOSSectionsDoNotZeroAudio() {
    const double fs = 48000.0;
    QuantapToneBlob blob{};
    blob.bypass = 0;
    blob.trimGain = 1.0;
    blob.sos = nullptr;
    blob.nSections = 4;
    blob.ir = nullptr;
    blob.nTaps = 8;
    QuantapToneEQ* eq = quantap_tone_eq_create(fs, 1);
    QUANTAP_NATIVE_EXPECT(eq != nullptr);
    quantap_tone_eq_push(eq, &blob, 1);
    double l[8] = {0.5, -0.5, 0.25, -0.25, 0.5, -0.5, 0.25, -0.25};
    double r[8] = {0.5, -0.5, 0.25, -0.25, 0.5, -0.5, 0.25, -0.25};
    quantap_tone_eq_process(eq, l, r, 8);
    quantap_tone_eq_destroy(eq);
    QUANTAP_NATIVE_EXPECT_DBL(l[0], 0.5);
    QUANTAP_NATIVE_EXPECT_DBL(r[3], -0.25);
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(DSPToneVoicingTests) {
    testMinPhasePEQKeepsSectionsPastTheOldCap();
    testNullSOSSectionsDoNotZeroAudio();
    testVoicingClampHelpers();
    testTiltPivotAndSymmetry();
    testNonDestructiveVoicingOverOPRAPEQ();
    testNonDestructiveVoicingOverGraphicEQAndConvolution();
    testOffCurveIgnoresVoicingAndPreGainClearsVoicing();
}
