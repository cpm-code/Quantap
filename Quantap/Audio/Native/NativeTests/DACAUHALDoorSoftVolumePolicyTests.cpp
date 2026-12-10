#include "NativeTestAssert.hpp"
#include "DACAUHALDoor.h"
#include "DACAUHALDoorTest.h"
#include "PolicyTables.h"

#include <AudioUnit/AudioUnit.h>
#include <limits>

namespace {

void testSoftReadyPlayRateChange() {
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_auhal_stops_without_uninitialize_on_play_rate_change(1, 1, 1), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_auhal_stops_without_uninitialize_on_play_rate_change(0, 1, 1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_auhal_stops_without_uninitialize_on_play_rate_change(1, 0, 1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_auhal_stops_without_uninitialize_on_play_rate_change(1, 1, 0), 0);

    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_auhal_runs_initialize_before_start_after_stream_format(), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_auhal_runs_initialize_before_start_after_stream_format(), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_auhal_reopens_egress_after_adopt_start(0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_auhal_reopens_egress_after_adopt_start(1), 0);

    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_auhal_initialize_succeeded(noErr), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_auhal_initialize_succeeded(kAudioUnitErr_Initialized), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_auhal_initialize_succeeded(kAudioUnitErr_InvalidProperty), 0);
}

void testSoftReadyStopPlan() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_auhal_soft_ready_stop_plan(1, 0, 1, 1), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_auhal_soft_ready_stop_plan(1, 1, 1, 1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_auhal_soft_ready_stop_plan(0, 0, 1, 1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_auhal_soft_ready_stop_plan(1, 0, 0, 1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_auhal_soft_ready_stop_plan(1, 0, 1, 0), 0);
}

void testClaimPlan() {
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_auhal_claim_plan(1, 0, 0, 0, 0) & quantapDACClaimWritesClock,
        quantapDACClaimWritesClock);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_auhal_claim_plan(1, 0, 0, 0, 0) & quantapDACClaimStopsUnit,
        quantapDACClaimStopsUnit);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_auhal_claim_plan(0, 0, 0, 0, 0) & quantapDACClaimStopsUnit, 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_auhal_claim_plan(0, 0, 0, 0, 0) & quantapDACClaimWritesClock,
        quantapDACClaimWritesClock);
    const int playFollow = quantap_dac_auhal_claim_plan(1, 1, 1, 0, 1);
    QUANTAP_NATIVE_EXPECT_EQ(playFollow & quantapDACClaimWritesClock, 0);
    QUANTAP_NATIVE_EXPECT_EQ(playFollow & quantapDACClaimStopsUnit, quantapDACClaimStopsUnit);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_auhal_claim_plan(1, 1, 1, 0, 0), 0);
    const int liveRate = quantap_dac_auhal_claim_plan(1, 1, 0, 0, 1);
    QUANTAP_NATIVE_EXPECT_EQ(liveRate & quantapDACClaimWritesClock, 0);
    QUANTAP_NATIVE_EXPECT_EQ(liveRate & quantapDACClaimStopsUnit, quantapDACClaimStopsUnit);
    const int park = quantap_dac_auhal_claim_plan(1, 1, 0, 1, 0);
    QUANTAP_NATIVE_EXPECT_EQ(park & quantapDACClaimWritesClock, quantapDACClaimWritesClock);
    QUANTAP_NATIVE_EXPECT_EQ(park & quantapDACClaimStopsUnit, quantapDACClaimStopsUnit);
}

void testPostStartPlan() {
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_auhal_post_start_plan(0),
        quantapDACPostStartRestoreGain | quantapDACPostStartReopenEgress);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_auhal_post_start_plan(1), 0);
}

void testParkSilentResumePlan() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_auhal_park_silent_resume_plan(0, 1, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_auhal_park_silent_resume_plan(1, 0, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_auhal_park_silent_resume_plan(1, 1, 0),
        quantapDACParkResumeDo | quantapDACParkResumeAcceptPCM);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_auhal_park_silent_resume_plan(1, 1, 1), quantapDACParkResumeDo);
}

void testAdoptUnitStopPlan() {
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_auhal_adopt_unit_stop_plan(0, 1, 1, 0), quantapDACAdoptUnitStopSkip);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_auhal_adopt_unit_stop_plan(1, 1, 1, 0), quantapDACAdoptUnitStopSoftReady);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_auhal_adopt_unit_stop_plan(1, 1, 1, 1), quantapDACAdoptUnitStopFull);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_auhal_adopt_unit_stop_plan(1, 1, 0, 0), quantapDACAdoptUnitStopFull);
}

void testAdoptSkipStopPlan() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_auhal_adopt_skip_stop_plan(0, 1, kPCMRate44100, kPCMRate44100), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_auhal_adopt_skip_stop_plan(1, 1, kPCMRate44100, kPCMRate44100), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_auhal_adopt_skip_stop_plan(0, 0, kPCMRate44100, kPCMRate44100), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_auhal_adopt_skip_stop_plan(0, 1, kPCMRate48000, kPCMRate44100), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_auhal_adopt_skip_stop_plan(0, 1, 0.0, kPCMRate44100), 0);
}

void testSilentSwitchEnterPlan() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_silent_switch_enter_plan(1, 1.0f), 0);
    const int audible = quantap_dac_silent_switch_enter_plan(0, 1.0f);
    QUANTAP_NATIVE_EXPECT_EQ(audible & quantapDACSilentEnterFadeOut, quantapDACSilentEnterFadeOut);
    QUANTAP_NATIVE_EXPECT_EQ(audible & quantapDACSilentEnterHold, quantapDACSilentEnterHold);
    QUANTAP_NATIVE_EXPECT_EQ(
        audible & quantapDACSilentEnterResumeAccepting, quantapDACSilentEnterResumeAccepting);
    const int zero = quantap_dac_silent_switch_enter_plan(0, 0.0001f);
    QUANTAP_NATIVE_EXPECT_EQ(zero & quantapDACSilentEnterFadeOut, 0);
    QUANTAP_NATIVE_EXPECT_EQ(zero & quantapDACSilentEnterHold, quantapDACSilentEnterHold);
    QUANTAP_NATIVE_EXPECT_EQ(
        zero & quantapDACSilentEnterResumeAccepting, quantapDACSilentEnterResumeAccepting);
}

void testSilentSwitchResumeGainPlan() {
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_silent_switch_resume_gain_plan(1, 0.0f), quantapDACSilentResumeBitPerfect);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_silent_switch_resume_gain_plan(0, 0.0f), quantapDACSilentResumeNone);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_silent_switch_resume_gain_plan(0, 0.5f), quantapDACSilentResumeFade);
}

void testMuteTeardownPlan() {
    const int silent = quantap_dac_mute_teardown_plan(1, 1.0f);
    QUANTAP_NATIVE_EXPECT_EQ(silent & quantapDACMuteTeardownFadeOut, 0);
    QUANTAP_NATIVE_EXPECT_EQ(silent & quantapDACMuteTeardownHold, quantapDACMuteTeardownHold);
    QUANTAP_NATIVE_EXPECT_EQ(silent & quantapDACMuteTeardownStop, quantapDACMuteTeardownStop);
    const int audible = quantap_dac_mute_teardown_plan(0, 1.0f);
    QUANTAP_NATIVE_EXPECT_EQ(
        audible & quantapDACMuteTeardownFadeOut, quantapDACMuteTeardownFadeOut);
    QUANTAP_NATIVE_EXPECT_EQ(audible & quantapDACMuteTeardownHold, quantapDACMuteTeardownHold);
    QUANTAP_NATIVE_EXPECT_EQ(audible & quantapDACMuteTeardownStop, quantapDACMuteTeardownStop);
    const int zero = quantap_dac_mute_teardown_plan(0, 0.0001f);
    QUANTAP_NATIVE_EXPECT_EQ(zero & quantapDACMuteTeardownFadeOut, 0);
    QUANTAP_NATIVE_EXPECT_EQ(zero & quantapDACMuteTeardownHold, quantapDACMuteTeardownHold);
    QUANTAP_NATIVE_EXPECT_EQ(zero & quantapDACMuteTeardownStop, quantapDACMuteTeardownStop);
}

} // namespace

int runDACAUHALDoorSoftVolumePolicyTestsMore();

QUANTAP_NATIVE_BELT(DACAUHALDoorSoftVolumePolicyTests) {
    const int start = quantap::native_test::failureCount();
    testSoftReadyPlayRateChange();
    testSoftReadyStopPlan();
    testClaimPlan();
    testPostStartPlan();
    testParkSilentResumePlan();
    testAdoptUnitStopPlan();
    testAdoptSkipStopPlan();
    testSilentSwitchEnterPlan();
    testSilentSwitchResumeGainPlan();
    testMuteTeardownPlan();
    if (runDACAUHALDoorSoftVolumePolicyTestsMore() != 0) return 1;
    return quantap::native_test::failureCount() - start;
}

namespace more_section {

namespace {

void testIntegerClientCandidates() {
    AudioStreamBasicDescription floatClient{};
    floatClient.mFormatID = kAudioFormatLinearPCM;
    floatClient.mFormatFlags = kAudioFormatFlagIsFloat | kAudioFormatFlagIsPacked;
    floatClient.mChannelsPerFrame = 2;
    floatClient.mBitsPerChannel = 32;
    floatClient.mBytesPerFrame = 8;
    floatClient.mBytesPerPacket = 8;
    AudioStreamBasicDescription out[2]{};
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_integer_client_candidates(&floatClient, kPCMRate44100, out, 2), 0);

    AudioStreamBasicDescription packed{};
    packed.mFormatID = kAudioFormatLinearPCM;
    packed.mFormatFlags = kAudioFormatFlagIsSignedInteger | kAudioFormatFlagIsPacked;
    packed.mSampleRate = kPCMRate48000;
    packed.mChannelsPerFrame = 2;
    packed.mBitsPerChannel = 24;
    packed.mBytesPerFrame = 8;
    packed.mBytesPerPacket = 8;
    packed.mFramesPerPacket = 1;
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_integer_client_candidates(&packed, 96000.0, out, 2), 2);
    QUANTAP_NATIVE_EXPECT_EQ(out[0].mSampleRate, 96000.0);
    QUANTAP_NATIVE_EXPECT_EQ(
        (out[1].mFormatFlags & kAudioFormatFlagIsNonInterleaved) != 0, 1);
    QUANTAP_NATIVE_EXPECT_EQ(out[1].mBytesPerFrame, 4u);

    QuantapDACInputClientResult applied{};
    quantap_dac_auhal_apply_input_client(nullptr, kPCMRate48000, 1, &packed, &applied);
    QUANTAP_NATIVE_EXPECT_EQ(applied.status, kAudioHardwareIllegalOperationError);
    QUANTAP_NATIVE_EXPECT_EQ(applied.triedInteger, 0);
}

void testInitializeFloatFallbackOnNullUnit() {
    AudioStreamBasicDescription client{};
    client.mSampleRate = kPCMRate44100;
    AudioStreamBasicDescription fallback{};
    fallback.mSampleRate = kPCMRate48000;
    quantap_dac_auhal_initialize_with_float_fallback(
        nullptr, client, 0, 0, 0, &fallback, nullptr);
    QuantapDACInitFallback kept{};
    quantap_dac_auhal_initialize_with_float_fallback(
        nullptr, client, 0, 0, 1, &fallback, &kept);
    QUANTAP_NATIVE_EXPECT_EQ(kept.formatRejected, 0);
    QUANTAP_NATIVE_EXPECT_EQ(kept.triedInteger, 0);
    QUANTAP_NATIVE_EXPECT_EQ(kept.status, kAudioHardwareIllegalOperationError);
    QUANTAP_NATIVE_EXPECT_EQ(kept.client.mSampleRate, kPCMRate44100);

    QuantapDACInitFallback rejected{};
    quantap_dac_auhal_initialize_with_float_fallback(
        nullptr, client, 0, 1, 0, nullptr, &rejected);
    QUANTAP_NATIVE_EXPECT_EQ(rejected.formatRejected, 1);
    QUANTAP_NATIVE_EXPECT_EQ(rejected.triedInteger, 1);
    QUANTAP_NATIVE_EXPECT_EQ(rejected.client.mSampleRate, kPCMRate44100);

    QuantapDACInitFallback fell{};
    quantap_dac_auhal_initialize_with_float_fallback(
        nullptr, client, 0, 1, 1, &fallback, &fell);
    QUANTAP_NATIVE_EXPECT_EQ(fell.formatRejected, 1);
    QUANTAP_NATIVE_EXPECT_EQ(fell.triedInteger, 1);
    QUANTAP_NATIVE_EXPECT_EQ(fell.status, kAudioHardwareIllegalOperationError);
    QUANTAP_NATIVE_EXPECT_EQ(fell.client.mSampleRate, kPCMRate44100);
}

void testVolumeBumpDecide() {
    const double eps = quantap_dac_volume_bump_epsilon_db();
    QUANTAP_NATIVE_EXPECT(eps > 0.0);
    QUANTAP_NATIVE_EXPECT(eps < 0.1);
    QUANTAP_NATIVE_EXPECT(quantap_dac_volume_bump_peq_lowers_db(-3.0) > 2.9);
    QUANTAP_NATIVE_EXPECT(quantap_dac_volume_bump_peq_lowers_db(0.0) == 0.0);
    QUANTAP_NATIVE_EXPECT(quantap_dac_volume_bump_headroom_db(-6.0, 0.0) > 5.9);
    QUANTAP_NATIVE_EXPECT(
        std::fabs(quantap_dac_volume_bump_decibels(1, 3.0, 2.0) - 2.0) < 1e-9);

    double bump = -1;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_volume_bump_decision(0, 1, 1, -3, -6, 0, &bump), quantapDACVolumeBumpOff);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_volume_bump_decision(1, 1, 1, -3, -6, 0, &bump), quantapDACVolumeBumpBumped);
    QUANTAP_NATIVE_EXPECT(bump > 2.9);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_volume_bump_decision(1, 1, 1, 0, 0, 0, &bump), quantapDACVolumeBumpPEQNotLower);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_volume_bump_decision(1, 1, 1, -3, 0, 0, &bump), quantapDACVolumeBumpDACFull);
}

void testVolumeProfileResolve() {
    int stages = 0;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_volume_profile_resolve(0, 1, &stages), quantapDACVolumeProfileMeasured);
    QUANTAP_NATIVE_EXPECT_EQ(stages, 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_volume_profile_resolve(1, 0, &stages), quantapDACVolumeProfileBuiltin);
    QUANTAP_NATIVE_EXPECT_EQ(stages, 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_volume_profile_resolve(1, 1, &stages), quantapDACVolumeProfileBuiltin);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_volume_profile_resolve(0, 0, &stages), quantapDACVolumeProfileUnknown);
    QUANTAP_NATIVE_EXPECT_EQ(stages, 1);
    const uint32_t stacked[] = {0, 1, 2};
    const uint32_t masterOnly[] = {0};
    QUANTAP_NATIVE_EXPECT_EQ(quantap_volume_serial_attenuator_stages(), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_volume_serial_attenuator_stages(), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_volume_element_db(0, 1, -30.f), -30.f);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_volume_element_db(1, 1, -30.f), 0.f);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_volume_element_db(2, 1, -30.f), 0.f);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_volume_element_db(1, 0, -30.f), -30.f);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_volume_element_db(9, 1, -30.f), 0.f);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_volume_element_db(9, 0, -30.f), -30.f);

    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_volume_profile_analog_stages(quantapDACVolumeProfileMeasured, 2), 2);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_volume_profile_analog_stages(quantapDACVolumeProfileMeasured, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_volume_profile_analog_stages(quantapDACVolumeProfileBuiltin, 9), 1);
}

void testVolumeStoreMutationDecide() {
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_volume_store_raw_source(0, 1, 0, 1), quantapDACVolumeStoreRawNone);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_volume_store_raw_source(1, 1, 0, 1), quantapDACVolumeStoreRawUID);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_volume_store_raw_source(1, 0, 1, 1), quantapDACVolumeStoreRawLegacy);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_volume_store_raw_source(1, 0, 0, 1), quantapDACVolumeStoreRawNone);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_volume_store_raw_source(1, 0, 1, 0), quantapDACVolumeStoreRawNone);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_volume_store_may_mutate(1), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_volume_store_may_mutate(0), 0);
}

void testClaimAdoptExecRejectsNull() {
    const OSStatus illegal = static_cast<OSStatus>(kAudioHardwareIllegalOperationError);
    using Fn = OSStatus (*)(AudioUnit);
    for (Fn fn : {
             quantap_dac_auhal_stop,
             quantap_dac_auhal_uninitialize,
             quantap_dac_auhal_initialize,
             quantap_dac_auhal_start,
             quantap_dac_auhal_stop_uninitialize,
         }) {
        QUANTAP_NATIVE_EXPECT_EQ(fn(nullptr), illegal);
    }
    AudioStreamBasicDescription asbd{};
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_auhal_set_stream_format_input(nullptr, &asbd), illegal);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_auhal_get_stream_format_input(nullptr, &asbd), illegal);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_auhal_set_stream_format_input(reinterpret_cast<AudioUnit>(1), nullptr), illegal);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_auhal_get_stream_format_input(reinterpret_cast<AudioUnit>(1), nullptr), illegal);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_auhal_enable_output_io(nullptr), illegal);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_auhal_set_current_device(nullptr, 0), illegal);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_auhal_set_max_frames_per_slice(nullptr, 8192), illegal);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_auhal_register_render_callback(nullptr, nullptr, nullptr), illegal);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_auhal_dispose(nullptr), illegal);
    AudioComponent found = nullptr;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_auhal_find_hal_output(nullptr), illegal);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_auhal_find_hal_output(&found), noErr);
    QUANTAP_NATIVE_EXPECT(found != nullptr);
    AudioComponentInstance out = nullptr;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_auhal_instance_new(nullptr, &out), illegal);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_auhal_instance_new(reinterpret_cast<AudioComponent>(1), nullptr), illegal);
}

void testVolumeNudgeCap() {
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(quantap_volume_at_cap_slop(), 0.0005, 1e-12);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_volume_louder_blocked(0.0, 40), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_volume_louder_blocked(0.4, 40), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_volume_louder_blocked(0.5, 100), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_volume_louder_blocked(1.0, 100), 1);
    const double nan = std::numeric_limits<double>::quiet_NaN();
    QUANTAP_NATIVE_EXPECT_EQ(quantap_volume_louder_blocked(nan, 40), 1);
    const double held = quantap_volume_nudge_capped_scalar(0.4, 1, 1, -60.0f, 0.0f, 40, 0.1f);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(held, 0.4, 1e-12);
    const double fromNan = quantap_volume_nudge_capped_scalar(nan, 1, 1, -60.0f, 0.0f, 40, 0.1f);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(fromNan, 0.4, 1e-12);
    const double down = quantap_volume_nudge_capped_scalar(0.4, -1, 1, -60.0f, 0.0f, 40, 0.1f);
    QUANTAP_NATIVE_EXPECT(down < 0.4);
}

void testVolumeOutputSnap() {
    const double nan = std::numeric_limits<double>::quiet_NaN();
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(quantap_volume_clamped_output_scalar(0.394, 40), 0.39, 1e-6);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(quantap_volume_clamped_output_scalar(0.405, 40), 0.40, 1e-6);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(quantap_volume_clamped_output_scalar(0.4, 40), 0.40, 1e-6);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(quantap_volume_clamped_output_scalar(0.25, 100), 0.25, 1e-6);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(quantap_volume_clamped_output_scalar(nan, 40), 0.40, 1e-6);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_volume_set_clears_mute(0.0005), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_volume_set_clears_mute(0.0005001), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_volume_set_clears_mute(0.0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_volume_set_clears_mute(nan), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_volume_above_safety_slop(0.4005, 40), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_volume_above_safety_slop(0.4005001, 40), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_volume_above_safety_slop(0.4, 40), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_volume_above_safety_slop(nan, 40), 0);
}

void testVolumeUnitGain() {
    const float nan = std::numeric_limits<float>::quiet_NaN();
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(static_cast<double>(quantap_volume_clamp_unit_gain(1.5f)), 1.0, 1e-6);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(static_cast<double>(quantap_volume_clamp_unit_gain(-1.f)), 0.0, 1e-6);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(static_cast<double>(quantap_volume_clamp_unit_gain(0.25f)), 0.25, 1e-6);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(static_cast<double>(quantap_volume_clamp_unit_gain(nan)), 0.0, 1e-6);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(static_cast<double>(quantap_volume_clamp_unit_scalar_or_unity(nan)), 1.0, 1e-6);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(static_cast<double>(quantap_volume_clamp_unit_scalar_or_unity(1.5f)), 1.0, 1e-6);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(static_cast<double>(quantap_volume_clamp_unit_scalar_or_unity(-0.2f)), 0.0, 1e-6);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_volume_scalar_moved(0.4, 0.4 + 0.0004), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_volume_scalar_moved(0.4, 0.4 + 0.001), 1);
    const double dnan = std::numeric_limits<double>::quiet_NaN();
    QUANTAP_NATIVE_EXPECT_EQ(quantap_volume_scalar_moved(dnan, 0.4), 0);
}

void testSetMaxFramesPerSliceRecordsOnFakeUnit() {
    quantap_dac_auhal_test_enable(1);
    AudioComponent component = nullptr;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_auhal_find_hal_output(&component), noErr);
    AudioComponentInstance unit = nullptr;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_auhal_instance_new(component, &unit), noErr);
    QUANTAP_NATIVE_EXPECT(unit != nullptr);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_auhal_test_max_frames(unit), 0u);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_auhal_set_max_frames_per_slice(unit, 8192u), noErr);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_auhal_test_max_frames(unit), 8192u);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_auhal_dispose(unit), noErr);
    quantap_dac_auhal_test_enable(0);
}

} // namespace

int runDACAUHALDoorSoftVolumePolicyTestsMore() {
    const int start = quantap::native_test::failureCount();
    testIntegerClientCandidates();
    testInitializeFloatFallbackOnNullUnit();
    testVolumeBumpDecide();
    testVolumeProfileResolve();
    testVolumeStoreMutationDecide();
    testClaimAdoptExecRejectsNull();
    testVolumeNudgeCap();
    testVolumeOutputSnap();
    testVolumeUnitGain();
    testSetMaxFramesPerSliceRecordsOnFakeUnit();
    return quantap::native_test::failureCount() - start;
}

} // namespace more_section

namespace sub_DACAUHALDoorSoftVolumePolicyTestsAnalog {
int runDACAUHALDoorSoftVolumePolicyTestsAnalog();
}

int runDACAUHALDoorSoftVolumePolicyTestsMore() {
    if (more_section::runDACAUHALDoorSoftVolumePolicyTestsMore() != 0) return 1;
    return sub_DACAUHALDoorSoftVolumePolicyTestsAnalog::runDACAUHALDoorSoftVolumePolicyTestsAnalog();
}
