#include "DSPBlock.h"
#include "DSPToneCurveBridge.h"
#include "DSPToneEQ.h"
#include "LivePipelineBridge.h"
#include "NativeTestAssert.hpp"
#include "AudioDeadlineShared.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>
#include <vector>

extern "C" void quantap_dsp_tone_graphic_fft_set_test_serial(int on);
extern "C" int quantap_dsp_tone_graphic_fft_worker_live_for_test(void);

namespace sub_DSPToneCrossfadePolicyTests {
int runDSPToneCrossfadePolicyTests();
}

namespace {

constexpr int kBlockFrames = 4'096;

struct Node {
    double hz;
    double db;
};

// Sub-bass cut that recovers by 125 Hz, then a mid lift.
constexpr Node kNodes[] = {{31.5, -12.0}, {125.0, 0.0}, {1'000.0, 6.0}};
constexpr int kNodeCount = 3;

std::vector<double> design(double fs) {
    double hz[kNodeCount];
    double db[kNodeCount];
    for (int i = 0; i < kNodeCount; ++i) {
        hz[i] = kNodes[i].hz;
        db[i] = kNodes[i].db;
    }
    std::vector<double> ir((size_t)quantap_tone_graphic_tap_count_for_rate(fs), 0.0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tone_graphic_make(hz, db, kNodeCount, fs, ir.data()), 1);
    return ir;
}

double worstNodeErrorDb(double fs) {
    const std::vector<double> ir = design(fs);
    double worst = 0;
    for (const Node& node : kNodes) {
        const double got = quantap_tone_fir_magnitude_db(ir.data(), (int)ir.size(), node.hz, fs, 1.0);
        worst = std::max(worst, std::fabs(got - node.db));
    }
    return worst;
}

void testTapPolicy() {
    struct Row {
        double fs;
        int taps;
    };
    const Row rows[] = {
        {44'100.0, 2'048},
        {48'000.0, 2'048},
        {88'200.0, 4'096},
        {96'000.0, 4'096},
        {176'400.0, 8'192},
        {192'000.0, 8'192},
        {352'800.0, 16'384},
        {384'000.0, 16'384},
        {705'600.0, 32'768},
        {768'000.0, 32'768},
        {1'536'000.0, 32'768},
        {0.0, 2'048},
        {-48'000.0, 8'192},
        {-96'000.0, 16'384},
        {-192'000.0, 32'768},
        {-384'000.0, 65'536},
        {-768'000.0, 131'072},
        {NAN, 2'048},
        {INFINITY, 2'048},
        {-INFINITY, 2'048},
    };
    for (const Row& row : rows) {
        QUANTAP_NATIVE_EXPECT_EQ(quantap_tone_graphic_tap_count_for_rate(row.fs), row.taps);
    }
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tone_graphic_tap_count(), 2'048);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tone_graphic_max_tap_count(), 131'072);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tone_graphic_make(nullptr, nullptr, 0, 48'000.0, nullptr), 0);
}

// The FIR at each node must match the curve, and no rate may be worse than 44.1 kHz.
// A fixed 2048-tap FIR missed the 125 Hz node by about 4 dB at 705.6 kHz.
void testLowBandShapeHoldsAtEveryRate() {
    constexpr double kToleranceDb = 1.0;
    constexpr double kMarginDb = 0.1;
    const double reference = worstNodeErrorDb(44'100.0);
    QUANTAP_NATIVE_EXPECT(reference < kToleranceDb);
    const double rates[] = {48'000.0, 96'000.0, 192'000.0, 384'000.0, 705'600.0, 768'000.0};
    for (double fs : rates) {
        const double worst = worstNodeErrorDb(fs);
        std::printf("graphic-eq-rate: %.1f kHz %d taps worst node error %.3f dB (44.1 kHz %.3f dB)\n",
                    fs / 1'000.0, quantap_tone_graphic_tap_count_for_rate(fs), worst, reference);
        QUANTAP_NATIVE_EXPECT(worst < kToleranceDb);
        QUANTAP_NATIVE_EXPECT(worst <= reference + kMarginDb);
    }
}

void testDesignIsMinimumPhaseAndFinite() {
    const std::vector<double> ir = design(768'000.0);
    QUANTAP_NATIVE_EXPECT_EQ((int)ir.size(), 32'768);
    int peak = 0;
    for (int i = 0; i < (int)ir.size(); ++i) {
        QUANTAP_NATIVE_EXPECT(std::isfinite(ir[(size_t)i]));
        if (std::fabs(ir[(size_t)i]) > std::fabs(ir[(size_t)peak])) peak = i;
    }
    QUANTAP_NATIVE_EXPECT(peak < 64);
}

double medianNs(std::vector<double> values) {
    std::ranges::sort(values);
    return values[values.size() / 2];
}

// 32768 taps on the live FFT engine must leave most of a 768 kHz block to the rest of the chain.
void testLongTapsStayOnFFTUnderBudget() {
    constexpr double fs = 768'000.0;
    const std::vector<double> ir = design(fs);
    QuantapToneEQ* eq = quantap_tone_eq_create(fs, 1);
    QuantapToneBlob blob{};
    blob.ir = ir.data();
    blob.nTaps = (int)ir.size();
    blob.trimGain = 1;
    blob.kind = "graphic 32768";
    quantap_tone_eq_load(eq, &blob);
    QuantapToneStatus st{};
    quantap_tone_eq_status(eq, &st);
    QUANTAP_NATIVE_EXPECT_EQ(st.graphicFFT, 1);
    quantap_tone_eq_destroy(eq);

    QuantapDSPToneGraphicFFT* fft = quantap_dsp_tone_graphic_fft_create(ir.data(), (int)ir.size(), kBlockFrames);
    QUANTAP_NATIVE_EXPECT(fft != nullptr);
    if (fft == nullptr) return;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_tone_graphic_fft_size(fft), 8'192);
    std::vector<double> left((size_t)kBlockFrames);
    std::vector<double> right((size_t)kBlockFrames);
    std::vector<double> samples;
    for (int block = 0; block < 40; ++block) {
        for (int i = 0; i < kBlockFrames; ++i) {
            const double t = (double)(block * kBlockFrames + i) / fs;
            left[(size_t)i] = 0.3 * std::sin(2.0 * M_PI * 997.0 * t);
            right[(size_t)i] = -left[(size_t)i];
        }
        const auto t0 = std::chrono::steady_clock::now();
        quantap_dsp_tone_graphic_fft_process(fft, left.data(), right.data(), kBlockFrames);
        const auto t1 = std::chrono::steady_clock::now();
        if (block >= 8) samples.push_back((double)std::chrono::duration_cast<std::chrono::nanoseconds>(t1 - t0).count());
    }
    quantap_dsp_tone_graphic_fft_destroy(fft);
    const double budget = quantap_live_pipeline_block_budget_ns(fs, kBlockFrames);
    const double median = medianNs(samples);
    std::printf("graphic-eq-rate: 32768 taps x %d frames stereo FFT median %.3f ms (768 kHz block %.3f ms, quarter %.3f ms)\n",
                kBlockFrames, median / 1e6, budget / 1e6, budget / 4e6);
    QUANTAP_NATIVE_EXPECT(median < budget / 4.0);

    // 131072-tap (131071 effective) linear-phase FIR at 768 kHz must stay well under block budget with exact symmetry.
    const std::vector<double> linIR = design(-fs);
    QUANTAP_NATIVE_EXPECT_EQ((int)linIR.size(), 131'072);
    const int oddLin = (int)linIR.size() - 1;
    QUANTAP_NATIVE_EXPECT_DBL(linIR[(size_t)oddLin], 0.0);
    for (int i = 0; i < oddLin / 2; ++i) {
        QUANTAP_NATIVE_EXPECT(std::fabs(linIR[(size_t)i] - linIR[(size_t)(oddLin - 1 - i)]) < 1e-12);
    }
    QuantapDSPToneGraphicFFT* linFFT = quantap_dsp_tone_graphic_fft_create(linIR.data(), (int)linIR.size(), kBlockFrames);
    QUANTAP_NATIVE_EXPECT(linFFT != nullptr);
    if (linFFT == nullptr) return;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_tone_graphic_fft_size(linFFT), 8'192);
    std::vector<double> linSamples;
    for (int block = 0; block < 40; ++block) {
        for (int i = 0; i < kBlockFrames; ++i) {
            const double t = (double)(block * kBlockFrames + i) / fs;
            left[(size_t)i] = 0.3 * std::sin(2.0 * M_PI * 997.0 * t);
            right[(size_t)i] = -left[(size_t)i];
        }
        const auto t0 = std::chrono::steady_clock::now();
        quantap_dsp_tone_graphic_fft_process(linFFT, left.data(), right.data(), kBlockFrames);
        const auto t1 = std::chrono::steady_clock::now();
        if (block >= 8) linSamples.push_back((double)std::chrono::duration_cast<std::chrono::nanoseconds>(t1 - t0).count());
    }
    quantap_dsp_tone_graphic_fft_destroy(linFFT);
    const double linMedian = medianNs(linSamples);
    std::printf("graphic-eq-rate: 131072 taps x %d frames stereo FFT median %.3f ms (768 kHz block %.3f ms, quarter %.3f ms)\n",
                kBlockFrames, linMedian / 1e6, budget / 1e6, budget / 4e6);
    QUANTAP_NATIVE_EXPECT(linMedian < budget / 4.0);

    // Live 768 kHz hot-swap between two 131071-tap linear-phase FIRs: worst-case stepWarm + crossfade block stays under half budget.
    QuantapToneEQ* linEQ = quantap_tone_eq_create(fs, 1);
    QUANTAP_NATIVE_EXPECT(linEQ != nullptr);
    if (linEQ == nullptr) return;
    QuantapToneBlob blobA{};
    blobA.ir = linIR.data();
    blobA.nTaps = (int)linIR.size();
    blobA.trimGain = 1.0;
    blobA.kind = "lin-131k-a";
    quantap_tone_eq_load(linEQ, &blobA);
    // Fill the 131072-frame history ring (32 blocks of 4096 frames).
    for (int block = 0; block < 32; ++block) {
        for (int i = 0; i < kBlockFrames; ++i) {
            const double t = (double)(block * kBlockFrames + i) / fs;
            left[(size_t)i] = 0.25 * std::sin(2.0 * M_PI * 997.0 * t);
            right[(size_t)i] = -left[(size_t)i];
        }
        quantap_tone_eq_process(linEQ, left.data(), right.data(), kBlockFrames);
    }
    QuantapToneBlob blobB = blobA;
    blobB.kind = "lin-131k-b";
    quantap_tone_eq_set_pending(linEQ, &blobB);
    double maxHotSwapNs = 0.0;
    for (int block = 0; block < 28; ++block) {
        for (int i = 0; i < kBlockFrames; ++i) {
            const double t = (double)((32 + block) * kBlockFrames + i) / fs;
            left[(size_t)i] = 0.25 * std::sin(2.0 * M_PI * 997.0 * t);
            right[(size_t)i] = -left[(size_t)i];
        }
        const auto t0 = std::chrono::steady_clock::now();
        quantap_tone_eq_process(linEQ, left.data(), right.data(), kBlockFrames);
        const auto t1 = std::chrono::steady_clock::now();
        const double ns = (double)std::chrono::duration_cast<std::chrono::nanoseconds>(t1 - t0).count();
        if (ns > maxHotSwapNs) maxHotSwapNs = ns;
    }
    QuantapToneStatus hotStatus{};
    quantap_tone_eq_status(linEQ, &hotStatus);
    QUANTAP_NATIVE_EXPECT(hotStatus.crossfadeCount >= 1);
    quantap_tone_eq_destroy(linEQ);
    std::printf("graphic-eq-rate: 131072-tap 768 kHz hot-swap max block %.3f ms (budget %.3f ms)\n",
                maxHotSwapNs / 1e6, budget / 1e6);
    QUANTAP_NATIVE_EXPECT(maxHotSwapNs < budget * 0.5);
}

bool sameGraphicSamples(const std::vector<double>& a, const std::vector<double>& b) {
    return a.size() == b.size() && std::memcmp(a.data(), b.data(), a.size() * sizeof(double)) == 0;
}

// The overlapped channels and the two-convolver pair must match the serial sums.
void testOverlappedGraphicMatchesSerial() {
    constexpr int taps = 8;
    constexpr int block = 16;
    std::vector<double> ir((size_t)taps), irRight((size_t)taps);
    for (int i = 0; i < taps; ++i) {
        ir[(size_t)i] = 0.15 * std::sin(0.35 * (i + 1));
        irRight[(size_t)i] = -0.5 * ir[(size_t)i];
    }
    QuantapDSPToneGraphicFFT* serial = quantap_dsp_tone_graphic_fft_create(ir.data(), taps, block);
    QuantapDSPToneGraphicFFT* parallel = quantap_dsp_tone_graphic_fft_create(ir.data(), taps, block);
    QuantapDSPToneGraphicFFT* caller = quantap_dsp_tone_graphic_fft_create(ir.data(), taps, block);
    QUANTAP_NATIVE_EXPECT(serial != nullptr);
    QUANTAP_NATIVE_EXPECT(parallel != nullptr);
    QUANTAP_NATIVE_EXPECT(caller != nullptr);
    if (serial == nullptr || parallel == nullptr || caller == nullptr) {
        quantap_dsp_tone_graphic_fft_destroy(serial);
        quantap_dsp_tone_graphic_fft_destroy(parallel);
        quantap_dsp_tone_graphic_fft_destroy(caller);
        return;
    }
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_tone_graphic_fft_worker_live_for_test(), 1);
    const int lengths[] = {40, 3};
    for (int frames : lengths) {
        std::vector<double> srcL((size_t)frames), srcR((size_t)frames);
        for (int i = 0; i < frames; ++i) {
            srcL[(size_t)i] = 0.1 * std::sin(0.2 * i) + (i == 0 ? 0.8 : 0.0);
            srcR[(size_t)i] = -0.3 * std::cos(0.11 * i);
        }
        std::vector<double> sL = srcL, sR = srcR, pL = srcL, pR = srcR, cL = srcL, cR = srcR;
        quantap_dsp_tone_graphic_fft_set_test_serial(1);
        quantap_dsp_tone_graphic_fft_process(serial, sL.data(), sR.data(), frames);
        quantap_dsp_tone_graphic_fft_set_test_serial(0);
        quantap_dsp_tone_graphic_fft_process(parallel, pL.data(), pR.data(), frames);
        quantap_dsp_tone_graphic_fft_process_on_caller(caller, cL.data(), cR.data(), frames);
        QUANTAP_NATIVE_EXPECT(sameGraphicSamples(sL, pL));
        QUANTAP_NATIVE_EXPECT(sameGraphicSamples(sR, pR));
        QUANTAP_NATIVE_EXPECT(sameGraphicSamples(sL, cL));
        QUANTAP_NATIVE_EXPECT(sameGraphicSamples(sR, cR));
        QUANTAP_NATIVE_EXPECT(!sameGraphicSamples(sL, sR));
    }
    const double oneTap = 1.25;
    QuantapDSPToneGraphicFFT* unitySerial = quantap_dsp_tone_graphic_fft_create(&oneTap, 1, block);
    QuantapDSPToneGraphicFFT* unityCaller = quantap_dsp_tone_graphic_fft_create(&oneTap, 1, block);
    QUANTAP_NATIVE_EXPECT(unitySerial != nullptr && unityCaller != nullptr);
    std::vector<double> uSL(4, 0.5), uSR(4, -0.25), uCL(4, 0.5), uCR(4, -0.25);
    quantap_dsp_tone_graphic_fft_set_test_serial(1);
    quantap_dsp_tone_graphic_fft_process(unitySerial, uSL.data(), uSR.data(), 4);
    quantap_dsp_tone_graphic_fft_set_test_serial(0);
    quantap_dsp_tone_graphic_fft_process_on_caller(unityCaller, uCL.data(), uCR.data(), 4);
    QUANTAP_NATIVE_EXPECT(sameGraphicSamples(uSL, uCL));
    QUANTAP_NATIVE_EXPECT(sameGraphicSamples(uSR, uCR));
    QuantapDSPToneGraphicFFT* mono = quantap_dsp_tone_graphic_fft_create(ir.data(), taps, block);
    QuantapDSPToneGraphicFFT* stereo = quantap_dsp_tone_graphic_fft_create(ir.data(), taps, block);
    QUANTAP_NATIVE_EXPECT(mono != nullptr && stereo != nullptr);
    std::vector<double> monoSamples(16, 0.0), left(16, 0.0), right(16, 0.0);
    monoSamples[0] = 1;
    left[0] = 1;
    quantap_dsp_tone_graphic_fft_set_test_serial(1);
    quantap_dsp_tone_graphic_fft_process_mono(mono, monoSamples.data(), 16);
    quantap_dsp_tone_graphic_fft_process(stereo, left.data(), right.data(), 16);
    QUANTAP_NATIVE_EXPECT(sameGraphicSamples(monoSamples, left));
    QuantapDSPToneGraphicFFT* pairSL = quantap_dsp_tone_graphic_fft_create(ir.data(), taps, block);
    QuantapDSPToneGraphicFFT* pairSR = quantap_dsp_tone_graphic_fft_create(irRight.data(), taps, block);
    QuantapDSPToneGraphicFFT* pairPL = quantap_dsp_tone_graphic_fft_create(ir.data(), taps, block);
    QuantapDSPToneGraphicFFT* pairPR = quantap_dsp_tone_graphic_fft_create(irRight.data(), taps, block);
    QUANTAP_NATIVE_EXPECT(pairSL != nullptr && pairSR != nullptr && pairPL != nullptr && pairPR != nullptr);
    std::vector<double> psL(24), psR(24), ppL(24), ppR(24);
    for (int i = 0; i < 24; ++i) {
        psL[(size_t)i] = ppL[(size_t)i] = 0.05 * (double)i;
        psR[(size_t)i] = ppR[(size_t)i] = -0.02 * (double)i;
    }
    quantap_dsp_tone_graphic_fft_set_test_serial(1);
    quantap_dsp_tone_graphic_fft_process_pair(pairSL, pairSR, psL.data(), psR.data(), 24);
    quantap_dsp_tone_graphic_fft_set_test_serial(0);
    quantap_dsp_tone_graphic_fft_process_pair(pairPL, pairPR, ppL.data(), ppR.data(), 24);
    QUANTAP_NATIVE_EXPECT(sameGraphicSamples(psL, ppL));
    QUANTAP_NATIVE_EXPECT(sameGraphicSamples(psR, ppR));
    quantap_dsp_tone_graphic_fft_set_test_serial(0);
    quantap_dsp_tone_graphic_fft_destroy(serial);
    quantap_dsp_tone_graphic_fft_destroy(parallel);
    quantap_dsp_tone_graphic_fft_destroy(caller);
    quantap_dsp_tone_graphic_fft_destroy(unitySerial);
    quantap_dsp_tone_graphic_fft_destroy(unityCaller);
    quantap_dsp_tone_graphic_fft_destroy(mono);
    quantap_dsp_tone_graphic_fft_destroy(stereo);
    quantap_dsp_tone_graphic_fft_destroy(pairSL);
    quantap_dsp_tone_graphic_fft_destroy(pairSR);
    quantap_dsp_tone_graphic_fft_destroy(pairPL);
    quantap_dsp_tone_graphic_fft_destroy(pairPR);
}

} // namespace

void testTrimClamp() {
    QUANTAP_NATIVE_EXPECT_NEAR_EXCL_EPS(quantap_dsp_tone_curve_clamp_trim_db(12.0), 6.0, 1e-12);
    QUANTAP_NATIVE_EXPECT_NEAR_EXCL_EPS(quantap_dsp_tone_curve_clamp_trim_db(-40.0), -36.0, 1e-12);
    QUANTAP_NATIVE_EXPECT_NEAR_EXCL_EPS(quantap_dsp_tone_curve_clamp_trim_db(-3.0), -3.0, 1e-12);
    QUANTAP_NATIVE_EXPECT_NEAR_EXCL_EPS(quantap_dsp_tone_curve_clamp_trim_db(std::numeric_limits<double>::quiet_NaN()), 0.0, 1e-12);
    QUANTAP_NATIVE_EXPECT_NEAR_EXCL_EPS(quantap_dsp_tone_curve_clamp_trim_db(std::numeric_limits<double>::infinity()), 0.0, 1e-12);
}

void testClampSortsGraphicNodesByHz() {
    for (double fs : kPCMRates) {
        QuantapDSPToneGraphicNode in[3] = {{1000.0, 6.0}, {31.5, -12.0}, {125.0, 0.0}};
        QuantapDSPToneGraphicNode out[3] = {};
        QuantapDSPToneCurvePresentation paint{};
        paint.on = 1;
        paint.nodeCount = 3;
        QuantapDSPToneCurvePresentation next{};
        quantap_dsp_tone_curve_clamp(paint, fs, nullptr, in, &next, nullptr, 0, out, 3);
        QUANTAP_NATIVE_EXPECT_EQ(next.nodeCount, 3);
        QUANTAP_NATIVE_EXPECT(out[0].hz <= out[1].hz);
        QUANTAP_NATIVE_EXPECT(out[1].hz <= out[2].hz);
        QUANTAP_NATIVE_EXPECT_NEAR(out[0].hz, 31.5);
        QUANTAP_NATIVE_EXPECT_NEAR(out[1].hz, 125.0);
        QUANTAP_NATIVE_EXPECT_NEAR(out[2].hz, 1000.0);
    }
}

void testHearingToneChoice() {
    QuantapHearingToneChoice choice{};
    quantap_hearing_tone_choose(0, 0, 0, 0, &choice);
    QUANTAP_NATIVE_EXPECT_EQ(choice.choice, quantapHearingToneLive);
    quantap_hearing_tone_choose(0, 0, 0, 1, &choice);
    QUANTAP_NATIVE_EXPECT_EQ(choice.choice, quantapHearingToneSolo);
    quantap_hearing_tone_choose(0, 0, 1, 1, &choice);
    QUANTAP_NATIVE_EXPECT_EQ(choice.choice, quantapHearingTonePreset);
    quantap_hearing_tone_choose(1, 0, 1, 1, &choice);
    QUANTAP_NATIVE_EXPECT_EQ(choice.choice, quantapHearingToneBypass);
    quantap_hearing_tone_choose(1, 0.049, 0, 0, &choice);
    QUANTAP_NATIVE_EXPECT_EQ(choice.choice, quantapHearingToneBypass);
    quantap_hearing_tone_choose(1, 0.05, 0, 0, &choice);
    QUANTAP_NATIVE_EXPECT_EQ(choice.choice, quantapHearingToneLevelMatch);
    QUANTAP_NATIVE_EXPECT_NEAR(choice.trimDb, 0.05);
    quantap_hearing_tone_choose(1, 3.2, 1, 1, &choice);
    QUANTAP_NATIVE_EXPECT_EQ(choice.choice, quantapHearingToneLevelMatch);
    QUANTAP_NATIVE_EXPECT_NEAR(choice.trimDb, 3.2);
    quantap_hearing_tone_choose(1, 100, 0, 0, &choice);
    QUANTAP_NATIVE_EXPECT_NEAR(choice.trimDb, quantap_dsp_tone_curve_max_trim_db());
    quantap_hearing_tone_choose(1, -100, 0, 0, &choice);
    QUANTAP_NATIVE_EXPECT_NEAR(choice.trimDb, quantap_dsp_tone_curve_min_trim_db());
    quantap_hearing_tone_choose(1, NAN, 1, 1, &choice);
    QUANTAP_NATIVE_EXPECT_EQ(choice.choice, quantapHearingToneBypass);
    quantap_hearing_tone_choose(0, 0, 0, 0, nullptr);
}

static double linearFIRMagDb(const double* ir, int n, double f, double fs) {
    double re = 0.0;
    double im = 0.0;
    const double w = 2.0 * M_PI * f / fs;
    for (int i = 0; i < n; ++i) {
        re += ir[i] * std::cos(w * i);
        im -= ir[i] * std::sin(w * i);
    }
    return 20.0 * std::log10(std::max(std::hypot(re, im), 1e-12));
}

void testLinearPhaseLowEndAccuracy() {
    static constexpr double kHz[16] = {
        20, 25, 31.5, 40, 50, 63, 80, 100, 125, 160, 200, 500, 1000, 4000, 10000, 20000};
    struct Curve {
        const char* name;
        double db[16];
    };
    const Curve curves[] = {
        {"HD600-subbass",
         {7.0, 6.2, 5.1, 3.8, 2.5, 1.3, 0.4, -0.3, -1.2, -2.0, -1.8, 0.0, 0.0, 0.0, 0.0, 0.0}},
        {"IER-Z1R-bass-cut",
         {-4.5, -5.0, -5.2, -4.8, -3.9, -2.8, -1.8, -0.5, 0.8, 1.8, 2.0, 0.0, 0.0, 0.0, 0.0, 0.0}},
    };
    const double testF[] = {20, 25, 30, 40, 50, 60, 80, 100, 150, 200};
    for (double fs : {48'000.0, 192'000.0}) {
        const int n = quantap_tone_graphic_tap_count_for_rate(-fs);
        const int oddN = n - 1;
        std::vector<double> ir(static_cast<size_t>(n), 0.0);
        for (const auto& c : curves) {
            QUANTAP_NATIVE_EXPECT_EQ(quantap_tone_graphic_make(kHz, c.db, 16, -fs, ir.data()), 1);
            QUANTAP_NATIVE_EXPECT_DBL(ir[static_cast<size_t>(oddN)], 0.0);
            for (int i = 0; i < oddN / 2; ++i) {
                QUANTAP_NATIVE_EXPECT(std::fabs(ir[static_cast<size_t>(i)] - ir[static_cast<size_t>(oddN - 1 - i)]) < 1e-12);
            }
            for (double f : testF) {
                const double tgt = quantap_tone_interp_db(kHz, c.db, 16, f);
                const double act = linearFIRMagDb(ir.data(), oddN, f, fs);
                const double err = std::fabs(act - tgt);
                const double limit = f <= 20.0 ? 0.35 : 0.20;
                QUANTAP_NATIVE_EXPECT(err < limit);
            }
        }
    }
}

static int runDSPToneGraphicAndCrossfadeTestsBase() {
    const int start = quantap::native_test::failureCount();
    testTapPolicy();
    testOverlappedGraphicMatchesSerial();
    testLowBandShapeHoldsAtEveryRate();
    testLinearPhaseLowEndAccuracy();
    testDesignIsMinimumPhaseAndFinite();
    testTrimClamp();
    testClampSortsGraphicNodesByHz();
    testHearingToneChoice();
    return quantap::native_test::failureCount() - start;
}

QUANTAP_NATIVE_TEST(DSPToneGraphicAndCrossfadeTests) {
    if (runDSPToneGraphicAndCrossfadeTestsBase() != 0) return 1;
    if (sub_DSPToneCrossfadePolicyTests::runDSPToneCrossfadePolicyTests() != 0) return 1;
    return 0;
}

QUANTAP_NATIVE_TEST(DSPToneGraphicRateTests) {
    const int start = quantap::native_test::failureCount();
    testLongTapsStayOnFFTUnderBudget();
    return quantap::native_test::failureCount() - start;
}
