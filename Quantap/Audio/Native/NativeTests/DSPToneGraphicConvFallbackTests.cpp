#include "DSPBlock.h"
#include "DSPToneEQ.h"
#include "NativeTestAssert.hpp"

#include <cmath>
#include <vector>

extern "C" void quantap_dsp_tone_graphic_fft_test_fail_right_setup(int on);
extern "C" void quantap_dsp_tone_graphic_fft_test_fail_create(int on);

namespace {

void makeIR(std::vector<double>& ir, int taps) {
    ir.assign(static_cast<size_t>(taps), 0.0);
    if (taps <= 0) return;
    ir[0] = 0.5;
    if (taps > 1) ir[1] = -0.2;
    if (taps > 17) ir[17] = 0.05;
    ir[static_cast<size_t>(taps - 1)] += 0.01;
}

void fill(std::vector<double>& x, int pass) {
    for (int i = 0; i < static_cast<int>(x.size()); ++i) {
        x[static_cast<size_t>(i)] = 0.3 * std::sin(0.21 * i + pass);
    }
    if (!x.empty()) x[0] += 0.8;
}

int workCount(int taps, int frames) {
    const int histN = taps > 1 ? taps - 1 : 0;
    const int extra = taps > quantap_tone_graphic_tap_count() ? frames : 0;
    return histN + frames + extra;
}

void testDirectAndSplitMatchTheScalar() {
    const int lengths[] = {8, quantap_tone_graphic_tap_count(), quantap_tone_graphic_tap_count() + 1, 4096};
    constexpr int kFrames = 32;
    constexpr int kPasses = 3;
    for (int taps : lengths) {
        std::vector<double> ir;
        makeIR(ir, taps);
        const int histN = taps > 1 ? taps - 1 : 0;
        std::vector<double> histL(static_cast<size_t>(std::max(histN, 0))), histR(histL);
        std::vector<double> circL(static_cast<size_t>(taps)), circR(circL);
        int write = 0;
        std::vector<double> workL(static_cast<size_t>(workCount(taps, kFrames)));
        std::vector<double> workR(workL.size());
        for (int pass = 0; pass < kPasses; ++pass) {
            std::vector<double> convL(kFrames), convR(kFrames), refL(kFrames), refR(kFrames);
            fill(convL, pass);
            fill(convR, pass + 3);
            refL = convL;
            refR = convR;
            quantap_dsp_tone_eq_process_graphic(
                ir.data(), taps, histL.data(), workL.data(), convL.data(), kFrames);
            quantap_dsp_tone_eq_process_graphic(
                ir.data(), taps, histR.data(), workR.data(), convR.data(), kFrames);
            quantap_dsp_tone_eq_process_graphic_scalar(
                ir.data(), taps, circL.data(), circR.data(), &write, refL.data(), refR.data(), kFrames);
            for (int i = 0; i < kFrames; ++i) {
                QUANTAP_NATIVE_EXPECT(std::fabs(convL[static_cast<size_t>(i)] - refL[static_cast<size_t>(i)]) < 1e-9);
                QUANTAP_NATIVE_EXPECT(std::fabs(convR[static_cast<size_t>(i)] - refR[static_cast<size_t>(i)]) < 1e-9);
            }
        }
    }
}

void testRightSetupFailureReturnsNull() {
    std::vector<double> ir;
    makeIR(ir, 8);
    quantap_dsp_tone_graphic_fft_test_fail_right_setup(1);
    QuantapDSPToneGraphicFFT* failed = quantap_dsp_tone_graphic_fft_create(ir.data(), 8, 16);
    quantap_dsp_tone_graphic_fft_test_fail_right_setup(0);
    QUANTAP_NATIVE_EXPECT(failed == nullptr);
    quantap_dsp_tone_graphic_fft_destroy(failed);
    QuantapDSPToneGraphicFFT* ok = quantap_dsp_tone_graphic_fft_create(ir.data(), 8, 16);
    QUANTAP_NATIVE_EXPECT(ok != nullptr);
    quantap_dsp_tone_graphic_fft_destroy(ok);
}

void testFFTFailureKeepsTheCurve() {
    constexpr int kTaps = 2050;
    constexpr int kFrames = 48;
    std::vector<double> ir;
    makeIR(ir, kTaps);
    QuantapToneBlob blob{};
    blob.ir = ir.data();
    blob.nTaps = kTaps;
    blob.trimGain = 1;
    blob.kind = "graphic fallback";
    quantap_dsp_tone_graphic_fft_test_fail_create(1);
    QuantapToneEQ* eq = quantap_tone_eq_create(48'000.0, 1);
    quantap_tone_eq_load(eq, &blob);
    quantap_dsp_tone_graphic_fft_test_fail_create(0);
    QuantapToneStatus st{};
    quantap_tone_eq_status(eq, &st);
    QUANTAP_NATIVE_EXPECT_EQ(st.graphicFFT, 0);
    std::vector<double> left(kFrames), right(kFrames), refL(kFrames), refR(kFrames);
    fill(left, 1);
    fill(right, 2);
    refL = left;
    refR = right;
    quantap_tone_eq_process(eq, left.data(), right.data(), kFrames);
    std::vector<double> circL(kTaps), circR(kTaps);
    int write = 0;
    quantap_dsp_tone_eq_process_graphic_scalar(
        ir.data(), kTaps, circL.data(), circR.data(), &write, refL.data(), refR.data(), kFrames);
    for (int i = 0; i < kFrames; ++i) {
        QUANTAP_NATIVE_EXPECT(std::fabs(left[static_cast<size_t>(i)] - refL[static_cast<size_t>(i)]) < 1e-9);
        QUANTAP_NATIVE_EXPECT(std::fabs(right[static_cast<size_t>(i)] - refR[static_cast<size_t>(i)]) < 1e-9);
    }
    quantap_tone_eq_destroy(eq);
}

} // namespace

QUANTAP_NATIVE_BELT(DSPToneGraphicConvFallbackTests) {
    const int start = quantap::native_test::failureCount();
    testDirectAndSplitMatchTheScalar();
    testRightSetupFailureReturnsNull();
    testFFTFailureKeepsTheCurve();
    quantap_dsp_tone_graphic_fft_test_fail_right_setup(0);
    quantap_dsp_tone_graphic_fft_test_fail_create(0);
    return quantap::native_test::failureCount() == start ? 0 : 1;
}
