#include <limits>
#include "SpectrumPolicyBridge.h"
#include "SpectrumTraceBuild.h"
#include "SpectrumParameterPresentationBridge.h"
#include "SpectrumSharedBufferBridge.h"
#include "SpectrumFFT.h"
#include "SpectrumFFTRing.h"
#include "NativeTestAssert.hpp"

#include <cmath>
#include <cstring>
#include <vector>

namespace sub_SpectrumPolicyBridgePolicyTestsDisplay {
namespace {

void testDisplaySampleMath() {
    const float bins[] = {-120.f, -60.f, -12.f};
    QUANTAP_NATIVE_EXPECT(!std::isfinite(quantap_spectrum_interpolate_db(0, nullptr, 0, kPCMRate48000, 8)));
    QUANTAP_NATIVE_EXPECT(!std::isfinite(quantap_spectrum_interpolate_db(30000, bins, 3, kPCMRate48000, 8)));
    const double mid = quantap_spectrum_interpolate_db(9000, bins, 3, kPCMRate48000, 8);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(mid, (-36.0), 0.01);

    float src[] = {-12.f, -24.f, -36.f};
    float out[5];
    int outCount = -1;
    int outSecCount = -1;
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_spectrum_hz_align(
            src, 3, nullptr, 0, kPCMRate48000, 4, 0, kPCMRate48000, 4, out, 5, nullptr, 0, &outCount, &outSecCount),
        0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_spectrum_hz_align(
            src, 3, nullptr, 0, kPCMRate48000, 4, 3, kPCMRate48000, 4, out, 5, nullptr, 0, &outCount, &outSecCount),
        1);
    float lane[] = {-10.f, -20.f, -30.f};
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_spectrum_passband_mix_shared(
            lane, 3, nullptr, 0, kPCMRate48000, 4, src, 3, nullptr, 0, 100, 4),
        0);
    QUANTAP_NATIVE_EXPECT_EQ(lane[0], -10.f);
}

void testDeepZoomCurveSpansThePlot() {
    const int pixels = 800;
    const float bins[] = {-20.f, -22.f};
    const int32_t columns[] = {200, 250};
    std::vector<double> outT(static_cast<size_t>(pixels), 0.0);
    std::vector<double> outDb(static_cast<size_t>(pixels), 0.0);
    const int n = quantap_spectrum_trace_curve_samples(
        bins, columns, 2, pixels, -120.0, outT.data(), outDb.data(), pixels, 1);
    QUANTAP_NATIVE_EXPECT(n > 2);
    QUANTAP_NATIVE_EXPECT(outT[0] == 0.0);
    QUANTAP_NATIVE_EXPECT(outT[n - 1] > 0.99);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(outDb[0], -20.0, 0.01);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(outDb[n - 1], -22.0, 0.01);
    const int stopped = quantap_spectrum_trace_curve_samples(
        bins, columns, 2, pixels, -120.0, outT.data(), outDb.data(), pixels, 0);
    QUANTAP_NATIVE_EXPECT(stopped > 2);
    QUANTAP_NATIVE_EXPECT(outT[0] > 0.20);
    QUANTAP_NATIVE_EXPECT(outT[0] < 0.30);
    QUANTAP_NATIVE_EXPECT(outT[stopped - 1] > 0.25);
    QUANTAP_NATIVE_EXPECT(outT[stopped - 1] < 0.40);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(outDb[0], -20.0, 0.01);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(outDb[stopped - 1], -22.0, 0.01);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_spectrum_trace_hold_edges(192000.0, 96000.0), quantapSpectrumTraceHoldBoth);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_spectrum_trace_hold_edges(192000.0, 384000.0), quantapSpectrumTraceHoldLeft);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_spectrum_trace_hold_edges(0.0, 20000.0), quantapSpectrumTraceHoldBoth);
    const int leftOnly = quantap_spectrum_trace_curve_samples(
        bins, columns, 2, pixels, -120.0, outT.data(), outDb.data(), pixels, quantapSpectrumTraceHoldLeft);
    QUANTAP_NATIVE_EXPECT(leftOnly > 2);
    QUANTAP_NATIVE_EXPECT(outT[0] == 0.0);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(outDb[0], -20.0, 0.01);
    QUANTAP_NATIVE_EXPECT(outT[leftOnly - 1] > 0.25);
    QUANTAP_NATIVE_EXPECT(outT[leftOnly - 1] < 0.40);
}

void testWindowChannelKernelMapsAndDenseCodes() {
    QUANTAP_NATIVE_EXPECT_EQ(quantapSpectrumAveragingNone, 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantapSpectrumAveragingFast, 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantapSpectrumAveragingSlow, 2);
    QUANTAP_NATIVE_EXPECT_EQ(quantapSpectrumAveragingInfinite, 3);
    QUANTAP_NATIVE_EXPECT_EQ(quantapSpectrumWindowHann, 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantapSpectrumWindowBlackman, 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantapSpectrumWindowRectangular, 2);
    QUANTAP_NATIVE_EXPECT_EQ(quantapSpectrumFFTWindowHann, 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantapSpectrumFFTWindowBlackman, 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantapSpectrumFFTWindowRectangular, 2);
    QUANTAP_NATIVE_EXPECT_EQ(quantapSpectrumPlotFloorAuto, 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantapSpectrumPlotFloorDBFS110, 1);

    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_window_fft_kernel(quantapSpectrumWindowHann), quantapSpectrumFFTWindowHann);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_spectrum_window_fft_kernel(quantapSpectrumWindowBlackman),
        quantapSpectrumFFTWindowBlackman);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_spectrum_window_fft_kernel(quantapSpectrumWindowRectangular),
        quantapSpectrumFFTWindowRectangular);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_window_fft_kernel(99), quantapSpectrumFFTWindowHann);

    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_channel_fft_kernel(quantapSpectrumChannelSum), quantapSpectrumFFTChannelSum);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_channel_fft_kernel(quantapSpectrumChannelLeft), quantapSpectrumFFTChannelLeft);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_spectrum_channel_fft_kernel(quantapSpectrumChannelRight),
        quantapSpectrumFFTChannelRight);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_channel_fft_kernel(quantapSpectrumChannelBoth), quantapSpectrumFFTChannelLeft);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_spectrum_channel_fft_kernel(quantapSpectrumChannelDifference),
        quantapSpectrumFFTChannelDifference);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_channel_fft_kernel(99), quantapSpectrumFFTChannelSum);
}

} // namespace

int runSpectrumPolicyBridgePolicyTestsDisplay() {
    const int start = quantap::native_test::failureCount();
    testDisplaySampleMath();
    testDeepZoomCurveSpansThePlot();
    testWindowChannelKernelMapsAndDenseCodes();
    return quantap::native_test::failureCount() - start;
}
} // namespace sub_SpectrumPolicyBridgePolicyTestsDisplay
