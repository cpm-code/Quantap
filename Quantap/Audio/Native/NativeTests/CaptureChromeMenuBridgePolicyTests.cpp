#include "CaptureChromeMenuBridge.h"
#include "CaptureChromePresentationBridge.h"
#include "CaptureChromeStatusBridge.h"
#include "NativeTestAssert.hpp"
#include "ReclockState.h"

#include <cmath>
#include <cstring>

namespace sub_CaptureChromeStatusBridgePolicyTests {
namespace sub_CaptureChromePresentationBridgePolicyTests {
namespace {

void testGridVoteHopTitles() {
    char buf[128];
    quantap_capture_grid_vote_hop_title(quantapCaptureGridVoteSourceOut, buf, int32_t(sizeof(buf)));
    QUANTAP_NATIVE_EXPECT(std::strcmp(buf, "Source Out") == 0);
    quantap_capture_grid_vote_hop_title(quantapCaptureGridVoteTapOutAlias, buf, int32_t(sizeof(buf)));
    QUANTAP_NATIVE_EXPECT(std::strcmp(buf, "TAP Out") == 0);
}

void testAliasRuleContainsHopTitle() {
    char buf[256];
    quantap_capture_grid_vote_hop_alias_rule(buf, int32_t(sizeof(buf)));
    QUANTAP_NATIVE_EXPECT(std::strstr(buf, "Source Out") != nullptr);
    QUANTAP_NATIVE_EXPECT(std::strstr(buf, "verified 16- or 24-bit") != nullptr);
}

} // namespace

int runCaptureChromePresentationBridgePolicyTests() {
    const int start = quantap::native_test::failureCount();
    testGridVoteHopTitles();
    testAliasRuleContainsHopTitle();
    return quantap::native_test::failureCount() - start;
}
} // namespace sub_CaptureChromePresentationBridgePolicyTests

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

void testStatusLines() {
    char buf[64];
    quantap_capture_status_line(quantapCaptureStateIdle, 0, 1, 1, buf, int32_t(sizeof(buf)));
    QUANTAP_NATIVE_EXPECT(std::strcmp(buf, "Waiting for Music") == 0);
    quantap_capture_status_line(quantapCaptureStateRunning, 1, 1, 1, buf, int32_t(sizeof(buf)));
    QUANTAP_NATIVE_EXPECT(std::strcmp(buf, "Audio overload") == 0);
    quantap_capture_status_line(quantapCaptureStateRunning, 0, 1, 1, buf, int32_t(sizeof(buf)));
    QUANTAP_NATIVE_EXPECT(std::strcmp(buf, "Ingest on") == 0);
    quantap_capture_status_line(quantapCaptureStateRunning, 0, 0, 1, buf, int32_t(sizeof(buf)));
    QUANTAP_NATIVE_EXPECT(std::strcmp(buf, "Monitoring") == 0);
    quantap_capture_status_line(quantapCaptureStateRunning, 0, 0, 0, buf, int32_t(sizeof(buf)));
    QUANTAP_NATIVE_EXPECT(std::strcmp(buf, "Idle") == 0);
    quantap_capture_status_line(quantapCaptureStateSwitching, 0, 1, 1, buf, int32_t(sizeof(buf)));
    QUANTAP_NATIVE_EXPECT(std::strcmp(buf, "Rebuilding") == 0);
    quantap_capture_status_line(quantapCaptureStateFailed, 0, 1, 1, buf, int32_t(sizeof(buf)));
    QUANTAP_NATIVE_EXPECT(std::strcmp(buf, "Failed") == 0);
}

void testStatusTones() {
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_capture_status_tone(1, 0, quantapCaptureStateRunning, 0, 1, 1, 1),
        quantapCaptureToneYellow);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_capture_status_tone(0, 1, quantapCaptureStateRunning, 0, 1, 1, 1),
        quantapCaptureToneOrange);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_capture_status_tone(0, 0, quantapCaptureStateIdle, 0, 0, 0, 0), quantapCaptureToneGray);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_capture_status_tone(0, 0, quantapCaptureStateRunning, 1, 1, 1, 1),
        quantapCaptureToneOrange);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_capture_status_tone(0, 0, quantapCaptureStateRunning, 0, 0, 1, 0),
        quantapCaptureToneBlue);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_capture_status_tone(0, 0, quantapCaptureStateRunning, 0, 0, 0, 0),
        quantapCaptureToneGray);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_capture_status_tone(0, 0, quantapCaptureStateRunning, 0, 1, 1, 1),
        quantapCaptureToneGreen);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_capture_status_tone(0, 0, quantapCaptureStateRunning, 0, 1, 1, 0),
        quantapCaptureToneBlue);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_capture_status_tone(0, 0, quantapCaptureStateSwitching, 0, 1, 1, 1),
        quantapCaptureToneOrange);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_capture_status_tone(0, 0, quantapCaptureStateFailed, 0, 1, 1, 1), quantapCaptureToneRed);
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
    testStatusLines();
    testStatusTones();
    testRateMatch();
    return quantap::native_test::failureCount() - start;
}

int runCaptureChromeStatusBridgePolicyTests() {
    if (runCaptureChromeStatusBridgePolicyTestsBase() != 0) return 1;
    if (sub_CaptureChromePresentationBridgePolicyTests::runCaptureChromePresentationBridgePolicyTests() != 0) return 1;
    return 0;
}
} // namespace sub_CaptureChromeStatusBridgePolicyTests

namespace {

void testRateOriginResolveAndTone() {
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_capture_rate_origin_resolve(0, 0, 0, 1, 0), -1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_capture_rate_origin_resolve(kPCMRate44100, 1, kPCMRate44100, 1, 0), quantapCaptureRateOriginDB);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_capture_rate_origin_resolve(kPCMRate48000, 1, kPCMRate44100, 1, 0),
        quantapCaptureRateOriginDiscovered);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_capture_rate_origin_resolve(kPCMRate44100, 1, kPCMRate44100, 0, 0),
        quantapCaptureRateOriginDiscovered);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_capture_rate_origin_resolve(96000, 1, 96000, 0, 1), quantapCaptureRateOriginFile);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_capture_rate_origin_resolve(96000, 1, 96000, 1, 1), quantapCaptureRateOriginFile);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_capture_rate_origin_resolve(kPCMRate96000, 1, kPCMRate44100, 1, 1),
        quantapCaptureRateOriginDiscovered);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_capture_rate_origin_tone(quantapCaptureRateOriginDB), quantapCaptureToneBlue);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_capture_rate_origin_tone(quantapCaptureRateOriginFile), quantapCaptureToneBlue);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_capture_rate_origin_tone(quantapCaptureRateOriginDiscovered), quantapCaptureToneGreen);
}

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

    quantap_tap_buffer_caption(1, 1.5, 2.0, buf, int32_t(sizeof(buf)));
    QUANTAP_NATIVE_EXPECT(std::strcmp(buf, "1.50s buffered") == 0);
    quantap_tap_buffer_caption(0, 0.25, 1.0, buf, int32_t(sizeof(buf)));
    QUANTAP_NATIVE_EXPECT(std::strcmp(buf, "0.25s queued · 1.00s live") == 0);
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
    QUANTAP_NATIVE_EXPECT_EQ(quantap_capture_menu_grid_tone(quantapCaptureMenuGridBitPerfect), quantapCaptureToneGreen);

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

    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_capture_tap_card_hunt_resolve(0, quantapReclockMatching, 0), -1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_capture_tap_card_hunt_resolve(1, quantapReclockMatching, 1),
        quantapCaptureTapCardHolding);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_capture_tap_card_hunt_resolve(1, quantapReclockReclocking, 0),
        quantapCaptureTapCardReclocking);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_capture_tap_card_hunt_resolve(1, quantapReclockMatching, 0),
        quantapCaptureTapCardMatching);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_capture_tap_card_hunt_resolve(1, quantapReclockReady, 0), -1);
}

} // namespace

int runCaptureChromeMenuBridgePolicyTestsBase() {
    const int start = quantap::native_test::failureCount();
    testRateOriginResolveAndTone();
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
