#include "NativeTestAssert.hpp"
#include "DACAUHALDoor.h"
#include "PolicyTables.h"

#include <AudioUnit/AudioUnit.h>
#include <limits>

namespace sub_DACAUHALDoorSoftVolumePolicyTestsAnalog {
namespace {

void testAnalogDecibelsAndBumpScalar() {
    const float oneStage = quantap_volume_analog_decibels(0.5, -60.0f, 0.0f, 1);
    const float zeroStages = quantap_volume_analog_decibels(0.5, -60.0f, 0.0f, 0);
    const float deep = quantap_volume_analog_decibels(0.5, -127.5f, 0.0f, 2);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(static_cast<double>(oneStage), -30.0, 1e-4);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(static_cast<double>(zeroStages), -30.0, 1e-4);
    QUANTAP_NATIVE_EXPECT(deep < -120.0f);
    const double held = quantap_volume_scalar_preserving_analog(deep, -63.5f, 0.0f, 1);
    const float heldDb = quantap_volume_decibels(held, -63.5f, 0.0f, 0.5f);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(static_cast<double>(heldDb), -63.5, 1e-3);
    const double same = quantap_volume_scalar_preserving_analog(-20.0f, -63.5f, 0.0f, 1);
    const float sameDb = quantap_volume_decibels(same, -63.5f, 0.0f, 0.5f);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(static_cast<double>(sameDb), -20.0, 1e-3);
    const double infiniteAnalog = quantap_volume_scalar_preserving_analog(
        std::numeric_limits<float>::infinity(), -60.0f, 0.0f, 1);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(infiniteAnalog, 1.0, 1e-12);

    const double slider = quantap_volume_scalar_from_decibels(-30.0f, -60.0f, 0.0f);
    const double idle = quantap_unit_volume_bump_scalar(slider, 0.0, -60.0f, 0.0f, 0.0f);
    const double atEpsilon = quantap_unit_volume_bump_scalar(slider, 0.05, -60.0f, 0.0f, 0.0f);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(idle, slider, 1e-12);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(atEpsilon, slider, 1e-12);
    const double raised = quantap_unit_volume_bump_scalar(slider, 6.0, -60.0f, 0.0f, 0.0f);
    const float raisedDb = quantap_volume_decibels(raised, -60.0f, 0.0f, 0.5f);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(static_cast<double>(raisedDb), -24.0, 0.5);
    const double capped = quantap_unit_volume_bump_scalar(slider, 40.0, -60.0f, 0.0f, -12.0f);
    const float cappedDb = quantap_volume_decibels(capped, -60.0f, 0.0f, 0.5f);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(static_cast<double>(cappedDb), -12.0, 0.5);
    const double nanSlider = std::numeric_limits<double>::quiet_NaN();
    const double nanGot = quantap_unit_volume_bump_scalar(nanSlider, 6.0, -60.0f, 0.0f, 0.0f);
    QUANTAP_NATIVE_EXPECT(nanGot != nanGot);
}

void testPEQCapPinsDecibels() {
    const double room = quantap_volume_scalar_from_decibels(-30.0f, -60.0f, 0.0f);
    const double nearCap = quantap_volume_scalar_from_decibels(-12.5f, -60.0f, 0.0f);
    const double onCap = quantap_volume_scalar_from_decibels(-12.0f, -60.0f, 0.0f);
    const double nanSlider = std::numeric_limits<double>::quiet_NaN();
    QUANTAP_NATIVE_EXPECT_EQ(quantap_volume_peq_cap_pins_db(room, 0.0, -60.0f, 0.0f, 0.0f), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_volume_peq_cap_pins_db(room, 0.05, -60.0f, 0.0f, 0.0f), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_volume_peq_cap_pins_db(room, 6.0, -60.0f, 0.0f, 0.0f), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_volume_peq_cap_pins_db(room, 40.0, -60.0f, 0.0f, -12.0f), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_volume_peq_cap_pins_db(onCap, 40.0, -60.0f, 0.0f, -12.0f), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_volume_peq_cap_pins_db(nearCap, 0.5, -60.0f, 0.0f, -12.0f), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_volume_peq_cap_pins_db(nearCap, 0.4, -60.0f, 0.0f, -12.0f), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_volume_peq_cap_pins_db(nanSlider, 12.0, -60.0f, 0.0f, 0.0f), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_volume_peq_cap_pins_db(room, nanSlider, -60.0f, 0.0f, 0.0f), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_volume_peq_cap_pins_db(room, 40.0, 0.0f, -60.0f, -12.0f), 1);
    const double sixDown = quantap_volume_scalar_from_decibels(-6.0f, -60.0f, 0.0f);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_volume_peq_cap_pins_db(sixDown, 20.0, -60.0f, 0.0f, 10.0f), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_volume_peq_cap_pins_db(sixDown, 20.0, -60.0f, 0.0f, std::numeric_limits<float>::quiet_NaN()),
        1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_volume_peq_cap_pins_db(room, 6.0, 0.0f, 0.0f, 0.0f), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_volume_peq_cap_mark_percent(0.0, -60.0f, 0.0f, 0.0f, 100), -1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_volume_peq_cap_mark_percent(0.05, -60.0f, 0.0f, 0.0f, 100), -1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_volume_peq_cap_mark_percent(0.2, -60.0f, 0.0f, 0.0f, 100), -1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_volume_peq_cap_mark_percent(6.0, -60.0f, 0.0f, 0.0f, 100), 90);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_volume_peq_cap_mark_percent(6.0, -60.0f, 0.0f, -36.0f, 40), 30);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_volume_peq_cap_mark_percent(6.0, -60.0f, 0.0f, 0.0f, 40), -1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_volume_peq_cap_mark_percent(40.0, -60.0f, 0.0f, -12.0f, 80), 13);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_volume_peq_cap_mark_percent(80.0, -60.0f, 0.0f, -36.0f, 40), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_volume_peq_cap_mark_percent(nanSlider, -60.0f, 0.0f, 0.0f, 100), -1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_volume_peq_cap_mark_percent(6.0, 0.0f, -60.0f, -36.0f, 40), 30);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_volume_peq_cap_mark_percent(6.0, -60.0f, 0.0f, 10.0f, 100), 90);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_volume_peq_cap_mark_percent(6.0, -60.0f, 0.0f, std::numeric_limits<float>::quiet_NaN(), 100),
        90);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_volume_peq_cap_mark_percent(6.0, 0.0f, 0.0f, 0.0f, 100), -1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_volume_peq_cap_mark_percent(6.0, -60.0f, 0.0f, -36.0f, 90), 30);
}

void testSoftwareVolumeAppliesSamePEQBump() {
    const float lo = -60.0f;
    const float hi = 0.0f;
    const double slider = quantap_volume_scalar_from_decibels(-41.4f, lo, hi);
    const float current = quantap_volume_decibels(slider, lo, hi, 0.5f);
    double bump = 0;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_volume_bump_decision(1, 1, 1, -2.94, current, 0, &bump), quantapDACVolumeBumpBumped);
    const double makeupScalar = quantap_unit_volume_bump_scalar(slider, bump, lo, hi, 0.0f);
    const float plain = quantap_volume_linear_gain(slider, 0, lo, hi, 1);
    const float makeup = quantap_volume_linear_gain(makeupScalar, 0, lo, hi, 1);
    QUANTAP_NATIVE_EXPECT(makeup > plain);
    const float makeupDb = quantap_volume_decibels(makeupScalar, lo, hi, 0.5f);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(static_cast<double>(makeupDb - current), bump, 0.5);
}

void testUSBNudgeStaysAtATenthOnAHalfDecibelFloor() {
    const double mid = quantap_volume_scalar_from_decibels(-30.0f, -63.5f, 0.0f);
    const double next = quantap_volume_nudge_capped_scalar(mid, 1, 1, -63.5f, 0.0f, 100, 0.1f);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(static_cast<double>(quantap_volume_decibels(next, -63.5f, 0.0f, 0.1f)), -29.9, 0.05);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_volume_linear_gain(0.0, 0, -63.5f, 0.0f, 1), 0.0f);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_volume_linear_gain(1.0, 0, -63.5f, 0.0f, 1), 1.0f);
}

void testSliderZeroIsSilence() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_volume_slider_is_silent(0.0, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_volume_slider_is_silent(0.00005, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_volume_slider_is_silent(0.0002, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_volume_slider_is_silent(0.004, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_volume_slider_is_silent(0.01, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_volume_slider_is_silent(0.5, 1), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_volume_linear_gain(0.0, 0, -64.0f, 0.0f, 1), 0.0f);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_volume_linear_gain(0.00005, 0, -60.0f, 0.0f, 1), 0.0f);
    const float floorGain = quantap_volume_linear_gain(0.0002, 0, -63.5f, 0.0f, 1);
    QUANTAP_NATIVE_EXPECT(floorGain > 0.0f);
    const float onePercent = quantap_volume_linear_gain(0.01, 0, -60.0f, 0.0f, 1);
    QUANTAP_NATIVE_EXPECT(onePercent > 0.0f);
    QUANTAP_NATIVE_EXPECT(onePercent < 0.01f);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_volume_linear_gain(1.0, 0, -60.0f, 0.0f, 1), 1.0f);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_volume_linear_gain(0.5, 1, -60.0f, 0.0f, 1), 0.0f);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_unit_volume_bump_scalar(0.0, 6.0, -60.0f, 0.0f, 0.0f), 0.0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_unit_volume_bump_scalar(0.00005, 6.0, -60.0f, 0.0f, 0.0f), 0.00005);
}

void testKA3FloorAndOneStepBelowMute() {
    const float lo = -63.5f;
    const float hi = 0.0f;
    const double at633 = quantap_volume_scalar_from_decibels(-63.3f, lo, hi);
    const double at634 = quantap_volume_nudge_capped_scalar(at633, -1, 1, lo, hi, 40, 0.1f);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_volume_slider_is_silent(at634, 0), 0);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(static_cast<double>(quantap_volume_decibels(at634, lo, hi, 0.1f)), -63.4, 0.05);

    const double at635 = quantap_volume_nudge_capped_scalar(at634, -1, 1, lo, hi, 40, 0.1f);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_volume_slider_is_silent(at635, 0), 0);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(static_cast<double>(quantap_volume_decibels(at635, lo, hi, 0.1f)), -63.5, 0.05);

    const double atMute = quantap_volume_nudge_capped_scalar(at635, -1, 1, lo, hi, 40, 0.1f);
    QUANTAP_NATIVE_EXPECT_EQ(atMute, 0.0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_volume_slider_is_silent(atMute, 0), 1);

    const double backTo635 = quantap_volume_nudge_capped_scalar(atMute, 1, 1, lo, hi, 40, 0.1f);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_volume_slider_is_silent(backTo635, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_volume_set_clears_mute(backTo635), 1);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(static_cast<double>(quantap_volume_decibels(backTo635, lo, hi, 0.1f)), -63.5, 0.05);

    const double upTo634 = quantap_volume_nudge_capped_scalar(backTo635, 1, 1, lo, hi, 40, 0.1f);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(static_cast<double>(quantap_volume_decibels(upTo634, lo, hi, 0.1f)), -63.4, 0.05);
}

void testPEQBumpTaperAtFloorIsMonotonic() {
    const float lo = -63.5f;
    const float hi = 0.0f;
    const double bumpDb = 4.4;
    const double floorUnmuted = quantap_volume_nudge_capped_scalar(0.0, 1, 1, lo, hi, 40, 0.1f);
    const double outAtFloor = quantap_unit_volume_bump_scalar(floorUnmuted, bumpDb, lo, hi, 0.0f);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_volume_slider_is_silent(outAtFloor, 0), 0);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(static_cast<double>(quantap_volume_decibels(outAtFloor, lo, hi, 0.1f)), -63.5, 0.05);

    const double midTaper = quantap_volume_scalar_from_decibels(-61.0f, lo, hi);
    const double outMid = quantap_unit_volume_bump_scalar(midTaper, bumpDb, lo, hi, 0.0f);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(static_cast<double>(quantap_volume_decibels(outMid, lo, hi, 0.1f)), -58.5, 0.1);

    const double fullBumpStart = quantap_volume_scalar_from_decibels(-59.1f, lo, hi);
    const double outFull = quantap_unit_volume_bump_scalar(fullBumpStart, bumpDb, lo, hi, 0.0f);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(static_cast<double>(quantap_volume_decibels(outFull, lo, hi, 0.1f)), -54.7, 0.1);

    QUANTAP_NATIVE_EXPECT(outAtFloor < outMid);
    QUANTAP_NATIVE_EXPECT(outMid < outFull);
}

void testClientRestartPlan() {
    // No width → no restamp; same integer+live → none.
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_auhal_client_restart_plan(0, 0, 24, 1, 0, 0, 1, 0, kPCMRate44100, 1, 1),
        quantapDACAUHALClientRestartNone);
    // Want integer, have float, live → adopt.
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_auhal_client_restart_plan(0, 0, 24, 1, 0, 0, 0, 0, kPCMRate44100, 1, 1),
        quantapDACAUHALClientRestartAdoptInPlace);
    // Sticky decline, no restamp → skip.
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_auhal_client_restart_plan(0, 0, 24, 1, 1, 1, 0, kPCMRate44100, kPCMRate44100, 1, 1),
        quantapDACAUHALClientRestartSkipDeclined);
}

} // namespace

int runDACAUHALDoorSoftVolumePolicyTestsAnalog() {
    const int start = quantap::native_test::failureCount();
    testAnalogDecibelsAndBumpScalar();
    testPEQCapPinsDecibels();
    testSoftwareVolumeAppliesSamePEQBump();
    testUSBNudgeStaysAtATenthOnAHalfDecibelFloor();
    testSliderZeroIsSilence();
    testKA3FloorAndOneStepBelowMute();
    testPEQBumpTaperAtFloorIsMonotonic();
    testClientRestartPlan();
    return quantap::native_test::failureCount() - start;
}
} // namespace sub_DACAUHALDoorSoftVolumePolicyTestsAnalog
