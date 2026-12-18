#include "TapHuntGridDoor.h"
#include "NativeTestAssert.hpp"
#include "TapDepthDoor.h"
#include <cmath>

namespace sub_TapPackClockDoorPolicyTests {
namespace {

void testCadenceTol() {
    QUANTAP_NATIVE_EXPECT_DBL(quantap_tap_pack_cadence_tol(), 0.02);
}

void testInputRateArmedMixBeatsStaleASBD() {
    QUANTAP_NATIVE_EXPECT_NEAR(
        quantap_tap_pack_input_rate(kPCMRate96000, kPCMRate44100, 1), kPCMRate96000);
    QUANTAP_NATIVE_EXPECT_NEAR(
        quantap_tap_pack_input_rate(kPCMRate44100, kPCMRate48000, 0), kPCMRate48000);
    QUANTAP_NATIVE_EXPECT_NEAR(
        quantap_tap_pack_input_rate(96000.0, 96000.0, 1), 96000.0);
    QUANTAP_NATIVE_EXPECT_NEAR(
        quantap_tap_pack_input_rate(kPCMRate44100, 0.0, 0), kPCMRate44100);
    QUANTAP_NATIVE_EXPECT_NEAR(
        quantap_tap_pack_input_rate(7999.0, kPCMRate48000, 0), kPCMRate48000);
    QUANTAP_NATIVE_EXPECT_NEAR(
        quantap_tap_pack_input_rate(0.0, 0.0, 0), 0.0);
    QUANTAP_NATIVE_EXPECT_NEAR(
        quantap_tap_pack_input_rate(7999.0, 96000.0, 1), 96000.0);
    QUANTAP_NATIVE_EXPECT_NEAR(
        quantap_tap_pack_input_rate(8000.0, kPCMRate48000, 1), kPCMRate48000);
    QUANTAP_NATIVE_EXPECT_NEAR(
        quantap_tap_pack_input_rate(8000.0, 8000.0, 1), 0.0);
    QUANTAP_NATIVE_EXPECT_NEAR(
        quantap_tap_pack_input_rate(8000.0, kPCMRate48000, 0), kPCMRate48000);
    QUANTAP_NATIVE_EXPECT_NEAR(
        quantap_tap_pack_input_rate(NAN, NAN, 1), 0.0);
}

void testCadenceAllowsBandAndLost() {
    // Mirrors CaptureTCCCadenceRejectsFortyEightPackedAsFortyFour (+ gapless/armed).
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_pack_cadence_allows(0.0, kPCMRate44100, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_pack_cadence_allows(8000.0, kPCMRate44100, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_pack_cadence_allows(11025.0, kPCMRate44100, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_pack_cadence_allows(16000.0, kPCMRate48000, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_pack_cadence_allows(22050.0, kPCMRate44100, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_pack_cadence_allows(32000.0, kPCMRate44100, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_pack_cadence_allows(44099.0, kPCMRate44100, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_pack_cadence_allows(8000.0, 8000.0, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_pack_cadence_allows(kPCMRate44100, kPCMRate44100, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_pack_cadence_allows(44500.0, kPCMRate44100, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_pack_cadence_allows(47080.0, kPCMRate48000, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_pack_cadence_allows(45391.0, kPCMRate44100, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_pack_cadence_allows(kPCMRate48000, kPCMRate44100, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_pack_cadence_allows(kPCMRate44100, kPCMRate48000, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_pack_cadence_allows(kPCMRate96000, kPCMRate44100, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_pack_cadence_allows(100884.0, 192000.0, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_pack_cadence_allows(176400.0, 176400.0, 1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_pack_cadence_allows(0.0, 176400.0, 1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_pack_cadence_allows(176400.0, 176400.0, 0), 1);
    const double nanHz = std::numeric_limits<double>::quiet_NaN();
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_pack_cadence_allows(0.0, nanHz, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_pack_cadence_allows(nanHz, nanHz, 0), 0);
}

void testGaplessKeepIgnoresLost() {
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_tap_pack_may_gapless_keep(192000.0, 192000.0, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_tap_pack_may_gapless_keep(192000.0, 192000.0, 1), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_tap_pack_may_gapless_keep(192000.0, 0.0, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_tap_pack_may_gapless_keep(kPCMRate44100, kPCMRate192000, 0), 0);
}

} // namespace

int runTapPackClockDoorPolicyTests() {
    const int start = quantap::native_test::failureCount();
    testCadenceTol();
    testInputRateArmedMixBeatsStaleASBD();
    testCadenceAllowsBandAndLost();
    testGaplessKeepIgnoresLost();
    return quantap::native_test::failureCount() - start;
}
} // namespace sub_TapPackClockDoorPolicyTests

namespace {

void testPackDisagreesMix() {
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_tap_hunt_pack_disagrees_mix(kPCMRate44100, kPCMRate48000), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_tap_hunt_pack_disagrees_mix(kPCMRate44100, kPCMRate44100), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_tap_hunt_pack_disagrees_mix(0.0, kPCMRate48000), 0);
}

void testPathBeltCaptureTCCTapHuntGridVotesMixWithoutPackingOldPipe() {
    // Mirrors CaptureTCCTapHuntGridVotesMixWithoutPackingOldPipeTests.
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_tap_hunt_grid_path(kPCMRate44100, kPCMRate44100, kPCMRate44100, 0),
        quantapTapHuntPathPackAndVote);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_tap_hunt_grid_path(kPCMRate44100, kPCMRate48000, kPCMRate48000, 0),
        quantapTapHuntPathHuntVoteOnly);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_tap_hunt_grid_path(kPCMRate44100, kPCMRate44100, kPCMRate48000, 0),
        quantapTapHuntPathSkip);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_tap_hunt_grid_path(kPCMRate48000, kPCMRate48000, kPCMRate48000, 0),
        quantapTapHuntPathPackAndVote);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_tap_hunt_grid_path(kPCMRate44100, kPCMRate48000, kPCMRate44100, 0),
        quantapTapHuntPathSkip);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_tap_hunt_grid_path(kPCMRate44100, kPCMRate48000, kPCMRate48000, 1),
        quantapTapHuntPathSkip);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_hunt_grid_path(kPCMRate44100, kPCMRate48000, 0.0, 0), quantapTapHuntPathSkip);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_tap_hunt_grid_path(kPCMRate44100, kPCMRate96000, kPCMRate88200, 0),
        quantapTapHuntPathHuntVoteOnly);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_tap_hunt_grid_path(kPCMRate44100, kPCMRate44100, kPCMRate88200, 0),
        quantapTapHuntPathSkip);
}

void testOffRateAction() {
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_tap_hunt_off_rate_action(kPCMRate44100, kPCMRate48000, kPCMRate44100, 0),
        quantapHuntOffRateMuteDrop);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_tap_hunt_off_rate_action(kPCMRate44100, kPCMRate44100, kPCMRate44100, 0),
        quantapHuntOffRatePackSteady);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_tap_hunt_off_rate_action(kPCMRate44100, kPCMRate48000, kPCMRate48000, 0),
        quantapHuntOffRateHuntVoteOnly);
}

void testShapeOffGridCountsAsModified() {
    // Unit-dyadic on-grid must not count as shape-modified; modified24 off-grid (floatPCMUnitDyadic=0) must.
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_tap_hunt_shape_off_grid_counts_as_modified(1, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_tap_hunt_shape_off_grid_counts_as_modified(1, 1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_tap_hunt_shape_off_grid_counts_as_modified(0, 1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_tap_hunt_shape_off_grid_counts_as_modified(0, 0), 0);
}

void testStickyConfirm() {
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_tap_hunt_should_pack(quantapTapHuntPathPackAndVote), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_tap_hunt_should_pack(quantapTapHuntPathHuntVoteOnly), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_tap_hunt_should_pack(quantapTapHuntPathSkip), 0);

    const int paths[] = {
        quantapTapHuntPathPackAndVote,
        quantapTapHuntPathHuntVoteOnly,
        quantapTapHuntPathSkip};
    for (int from : paths) {
        for (int to : paths) {
            const int want = (from != to && to == quantapTapHuntPathHuntVoteOnly) ? 1 : 0;
            QUANTAP_NATIVE_EXPECT_EQ(
                quantap_tap_hunt_should_reset_confirm(from, to), want);
            QUANTAP_NATIVE_EXPECT_EQ(
                quantap_tap_hunt_should_clear_sticky_modified(from, to), want);
        }
    }
    for (int path : paths) {
        QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_hunt_sticky_modified(path), path != quantapTapHuntPathSkip ? 1 : 0);
    }
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_tap_hunt_should_clear_sticky_modified_on_hunt_arm(), 1);
}

} // namespace

static int runTapHuntGridDoorPolicyTestsBase() {
    const int start = quantap::native_test::failureCount();
    testPackDisagreesMix();
    testPathBeltCaptureTCCTapHuntGridVotesMixWithoutPackingOldPipe();
    testOffRateAction();
    testShapeOffGridCountsAsModified();
    testStickyConfirm();
    return quantap::native_test::failureCount() - start;
}

QUANTAP_NATIVE_BELT(TapHuntGridDoorPolicyTests) {
    if (runTapHuntGridDoorPolicyTestsBase() != 0) return 1;
    if (sub_TapPackClockDoorPolicyTests::runTapPackClockDoorPolicyTests() != 0) return 1;
    return 0;
}
