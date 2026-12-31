#include "CaptureChromeMenuBridge.h"
#include "CaptureChromePresentationBridge.h"
#include "CaptureChromeStatusBridge.h"
#include "NativeTestAssert.hpp"

#include <cmath>
#include <cstring>

namespace sub_CaptureChromeStatusBridgePolicyTests {
namespace {

void testQualityTailSilentPausedAndOff() {
    char buf[192];
    quantap_capture_quality_tail_help(1, 1, 0, 0, 0, 0, 0, 0, buf, int32_t(sizeof(buf)));
    QUANTAP_NATIVE_EXPECT(std::strstr(buf, "Digital silence") != nullptr);
    quantap_capture_quality_tail_help(0, 0, 0, 0, 0, 0, 0, 0, buf, int32_t(sizeof(buf)));
    QUANTAP_NATIVE_EXPECT(std::strlen(buf) > 0);
    quantap_capture_quality_tail_help(0, 1, 1, 0, 0, 0, 0, 0, buf, int32_t(sizeof(buf)));
    QUANTAP_NATIVE_EXPECT(std::strstr(buf, "not aligned to a clean 16- or 24-bit") != nullptr);
}

void testQualityTailSlidingAndProving() {
    char buf[192];
    quantap_capture_quality_tail_help(0, 1, 0, 1, 1, 1, 0, 0, buf, int32_t(sizeof(buf)));
    QUANTAP_NATIVE_EXPECT(std::strcmp(buf, "Bit-perfect 16-bit PCM.") == 0);
    quantap_capture_quality_tail_help(0, 1, 0, 1, 1, 1, 1, 0, buf, int32_t(sizeof(buf)));
    QUANTAP_NATIVE_EXPECT(std::strstr(buf, "padded to 24-bit") != nullptr);
    quantap_capture_quality_tail_help(0, 1, 0, 1, 1, 0, 0, 1, buf, int32_t(sizeof(buf)));
    QUANTAP_NATIVE_EXPECT(std::strstr(buf, "Float PCM") != nullptr);
    quantap_capture_quality_tail_help(0, 1, 0, 1, 1, 0, 0, 0, buf, int32_t(sizeof(buf)));
    QUANTAP_NATIVE_EXPECT(std::strstr(buf, "Bit-perfect 24-bit PCM.") != nullptr);
    quantap_capture_quality_tail_help(0, 1, 0, 0, 0, 0, 0, 0, buf, int32_t(sizeof(buf)));
    QUANTAP_NATIVE_EXPECT(std::strstr(buf, "Verifying bit-perfect audio") != nullptr);
}

void testRateMatch() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_capture_rate_match(0, kPCMRate44100, 8000), quantapCaptureMatchMismatch);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_capture_rate_match(kPCMRate44100, kPCMRate44100, 8000), quantapCaptureMatchEqual);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_capture_rate_match(kPCMRate44100, kPCMRate48000, 8000), quantapCaptureMatchSrc);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_capture_rate_match(100, 200, 8000), quantapCaptureMatchMismatch);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_capture_rate_match(kPCMRate44100, 8000, 8000), quantapCaptureMatchSrc);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_capture_rate_match(kPCMRate44100, 7999, 8000), quantapCaptureMatchMismatch);
}

} // namespace

static int runCaptureChromeStatusBridgePolicyTestsBase() {
    const int start = quantap::native_test::failureCount();
    testQualityTailSilentPausedAndOff();
    testQualityTailSlidingAndProving();
    testRateMatch();
    return quantap::native_test::failureCount() - start;
}

int runCaptureChromeStatusBridgePolicyTests() {
    if (runCaptureChromeStatusBridgePolicyTestsBase() != 0) return 1;
    return 0;
}
} // namespace sub_CaptureChromeStatusBridgePolicyTests

namespace {

void testMatchRowAndCaption() {
    char buf[160];
    quantap_capture_match_row(
        quantapCaptureStateIdle, 1, 1, 0, "", "44.1 kHz", "44.1 kHz", 0, buf, int32_t(sizeof(buf)));
    QUANTAP_NATIVE_EXPECT(std::strcmp(buf, "Track known — Source idle") == 0);
    quantap_capture_match_row(
        quantapCaptureStateIdle, 0, 0, 0, "", "", "", -2, buf, int32_t(sizeof(buf)));
    QUANTAP_NATIVE_EXPECT(std::strcmp(buf, "Waiting for Music") == 0);
    quantap_capture_match_row(
        quantapCaptureStateRunning, 1, 1, 1, "hog 48", "44.1 kHz", "44.1 kHz", 0, buf,
        int32_t(sizeof(buf)));
    QUANTAP_NATIVE_EXPECT(std::strcmp(buf, "hog 48") == 0);
    quantap_capture_match_row(
        quantapCaptureStateRunning, 1, 1, 1, "", "44.1 kHz", "44.1 kHz", quantapCaptureMatchEqual,
        buf, int32_t(sizeof(buf)));
    QUANTAP_NATIVE_EXPECT(std::strcmp(buf, "") == 0);
    quantap_capture_match_row(
        quantapCaptureStateRunning, 1, 1, 0, "", "44.1 kHz", "44.1 kHz", quantapCaptureMatchEqual,
        buf, int32_t(sizeof(buf)));
    QUANTAP_NATIVE_EXPECT(std::strcmp(buf, "Rate match · 44.1 kHz") == 0);
    quantap_capture_match_row(
        quantapCaptureStateRunning, 1, 1, 0, "", "44.1 kHz", "96 kHz", quantapCaptureMatchSrc, buf,
        int32_t(sizeof(buf)));
    QUANTAP_NATIVE_EXPECT(std::strstr(buf, "Resampled") != nullptr);
    quantap_capture_match_row(
        quantapCaptureStateRunning, 1, 1, 0, "", "", "", -2, buf, int32_t(sizeof(buf)));
    QUANTAP_NATIVE_EXPECT(std::strcmp(buf, "—") == 0);
}

void testMenuGridRateClient() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_capture_menu_grid(0, quantapCaptureHoldNone, 1, 1, 1, 0), quantapCaptureMenuGridIdle);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_capture_menu_grid(1, quantapCaptureHoldStartHog, 0, 0, 0, 0),
        quantapCaptureMenuGridHolding);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_capture_menu_grid(1, quantapCaptureHoldWaitExpired, 0, 0, 0, 0),
        quantapCaptureMenuGridHeld);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_capture_menu_grid(1, quantapCaptureHoldNone, 1, 0, 0, 0), quantapCaptureMenuGridSilent);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_capture_menu_grid(1, quantapCaptureHoldNone, 0, 1, 0, 0),
        quantapCaptureMenuGridOffUnitDyadic);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_capture_menu_grid(1, quantapCaptureHoldNone, 0, 0, 1, 0),
        quantapCaptureMenuGridBitPerfect);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_capture_menu_grid(1, quantapCaptureHoldNone, 0, 0, 1, 1),
        quantapCaptureMenuGridConfirming);

    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_capture_menu_rate(100, 8000, 0, 0, 0, 0, 0), quantapCaptureMenuRateUnknown);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_capture_menu_rate(kPCMRate44100, 8000, 1, 0, 0, 0, 0), quantapCaptureMenuRateIncapable);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_capture_menu_rate(kPCMRate44100, 8000, 0, 1, 0, 0, 0), quantapCaptureMenuRateCapable);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_capture_menu_rate(kPCMRate44100, 8000, 0, 0, 1, 0, 0), quantapCaptureMenuRateUnknown);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_capture_menu_rate(kPCMRate44100, 8000, 0, 0, 0, 1, 1), quantapCaptureMenuRateCapable);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_capture_menu_rate(kPCMRate44100, 8000, 0, 0, 0, 0, 1), quantapCaptureMenuRateIncapable);

    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_capture_menu_client(1, 0, 0), quantapCaptureMenuClientInteger);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_capture_menu_client(0, 1, 0), quantapCaptureMenuClientIdle);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_capture_menu_client(0, 1, 1), quantapCaptureMenuClientFloat);
}

void testTraceAndTapCard() {
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_capture_trace_waiting_resolve(1, 1, quantapCaptureStateIdle),
        quantapCaptureTraceTapZeros);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_capture_trace_waiting_resolve(1, 0, quantapCaptureStateIdle), quantapCaptureTracePaused);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_capture_trace_waiting_resolve(0, 1, quantapCaptureStateRunning),
        quantapCaptureTraceWaitingPCM);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_capture_trace_waiting_resolve(0, 1, quantapCaptureStateFailed),
        quantapCaptureTraceSourceFailed);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_capture_trace_waiting_resolve(0, 1, quantapCaptureStateIdle),
        quantapCaptureTraceSourceNotInstalled);
}

} // namespace

int runCaptureChromeMenuBridgePolicyTestsBase() {
    const int start = quantap::native_test::failureCount();
    testMatchRowAndCaption();
    testMenuGridRateClient();
    testTraceAndTapCard();
    return quantap::native_test::failureCount() - start;
}

QUANTAP_NATIVE_TEST(CaptureChromeMenuBridgePolicyTests) {
    if (runCaptureChromeMenuBridgePolicyTestsBase() != 0) return 1;
    if (sub_CaptureChromeStatusBridgePolicyTests::runCaptureChromeStatusBridgePolicyTests() != 0) return 1;
    return 0;
}
