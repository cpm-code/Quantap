#include "PCMRingMeterDoor.h"
#include "NativeTestAssert.hpp"
#include "KeepLeaveDoor.h"
#include "GridHuntListen.h"
#include "AudioDeadlinePolicy.h"
#include "PolicyTables.h"

#include <cmath>
#include <cstring>

namespace {

void testFanoutEmptyPollAndFillCeiling() {
    QUANTAP_NATIVE_EXPECT(quantap_fanout_max_chunk_frames() == 1024);
    QUANTAP_NATIVE_EXPECT(quantap_audio_tap_min_callback_frames() == 32);
    QUANTAP_NATIVE_EXPECT(quantap_audio_tap_default_callback_frames() == 512);
    QUANTAP_NATIVE_EXPECT(quantap_audio_tap_timer_leeway_milliseconds() == 1);
    {
        int percentMin = -1, percentMax = -1, safety = -1, unknownFirst = -1;
        float res = -1.f, softLo = 1.f, softHi = 1.f, tol = -1.f;
        double chip = -1.0;
        quantap_volume_chrome_defaults(&percentMin, &percentMax, &safety, &unknownFirst, &res, &softLo, &softHi, &tol, &chip);
        QUANTAP_NATIVE_EXPECT(percentMin == 0);
        QUANTAP_NATIVE_EXPECT(percentMax == 100);
        QUANTAP_NATIVE_EXPECT(safety == 40);
        QUANTAP_NATIVE_EXPECT(quantap_volume_clamp_safety_percent(40) == 40);
        QUANTAP_NATIVE_EXPECT(quantap_volume_clamp_safety_percent(60) == 60);
        QUANTAP_NATIVE_EXPECT(quantap_volume_clamp_safety_percent(80) == 80);
        QUANTAP_NATIVE_EXPECT(quantap_volume_clamp_safety_percent(100) == 100);
        QUANTAP_NATIVE_EXPECT(quantap_volume_clamp_safety_percent(90) == 40);
        QUANTAP_NATIVE_EXPECT(quantap_volume_clamp_percent_at(90, 0, 100) == 90);
        QUANTAP_NATIVE_EXPECT(quantap_volume_clamp_percent_at(90, 0, 40) == 40);
        QUANTAP_NATIVE_EXPECT(quantap_volume_clamp_safety_percent(50) == 40);
        QUANTAP_NATIVE_EXPECT(quantap_volume_clamp_percent_at(100, 0, 40) == 40);
        QUANTAP_NATIVE_EXPECT(quantap_volume_clamp_percent_at(100, 0, 80) == 80);
        QUANTAP_NATIVE_EXPECT(quantap_volume_clamp_percent_at(100, 1, 40) == 100);
        QUANTAP_NATIVE_EXPECT(quantap_volume_clamp_percent(100, 0) == 40);
        QUANTAP_NATIVE_EXPECT(unknownFirst == 10);
        QUANTAP_NATIVE_EXPECT(res == 0.1f);
        QUANTAP_NATIVE_EXPECT(softLo == -60.0f);
        QUANTAP_NATIVE_EXPECT(softHi == 0.0f);
        QUANTAP_NATIVE_EXPECT(tol == 1.5f);
        QUANTAP_NATIVE_EXPECT(chip == 0.0001);
        QUANTAP_NATIVE_EXPECT(quantap_volume_default_percent() == 25);
    }
    QUANTAP_NATIVE_EXPECT(quantap_fanout_empty_poll_floor_seconds() == 0.002);
    const double poll48 = quantap_fanout_empty_poll_seconds(kPCMRate48000);
    QUANTAP_NATIVE_EXPECT(poll48 >= 0.002);
    QUANTAP_NATIVE_EXPECT(poll48 < 0.05);
    QUANTAP_NATIVE_EXPECT(quantap_fanout_empty_poll_seconds(0.0) >= 0.002);
    QUANTAP_NATIVE_EXPECT(quantap_fanout_wipe_barrier_sleep_usec() == 1000u);
    QUANTAP_NATIVE_EXPECT(quantap_fanout_idle_sleep_usec() == 2000u);
    QUANTAP_NATIVE_EXPECT(quantap_fanout_empty_poll_usec(0.002) == 2000u);
    QUANTAP_NATIVE_EXPECT(quantap_fanout_empty_poll_usec(0.0001) == 1000u);
    QUANTAP_NATIVE_EXPECT(quantap_fanout_empty_poll_usec(1.0) == 50000u);
    QUANTAP_NATIVE_EXPECT(quantap_fanout_scratch_chunk_multiplier() == 16);

    const double dac = quantap_clock_domain_fill_ceiling_seconds(0.05, 2.0, 1, 1);
    QUANTAP_NATIVE_EXPECT(dac > 0.05); // slack, ignore HTTP lead
    QUANTAP_NATIVE_EXPECT(dac < 1.0);
    const double http = quantap_clock_domain_fill_ceiling_seconds(0.05, 2.0, 1, 0);
    QUANTAP_NATIVE_EXPECT(http >= 1.9); // LAN lead wins
    const double local = quantap_clock_domain_fill_ceiling_seconds(0.05, 2.0, 0, 0);
    QUANTAP_NATIVE_EXPECT(local > 0.05);
    QUANTAP_NATIVE_EXPECT(local < 1.0);

    QUANTAP_NATIVE_EXPECT(quantap_pcm_ring_hold_seconds() == 8.0);
    QUANTAP_NATIVE_EXPECT(quantap_pcm_ring_min_live_seconds() == 0.05);
    QUANTAP_NATIVE_EXPECT(quantap_pcm_ring_live_slack_seconds() == 0.35);
    QUANTAP_NATIVE_EXPECT(quantap_pcm_ring_clamp_live_seconds(0.01) == 0.05);
    QUANTAP_NATIVE_EXPECT(quantap_pcm_ring_clamp_live_seconds(9.0) == 8.0);
    QUANTAP_NATIVE_EXPECT(quantap_pcm_ring_clamp_live_seconds(1.0) == 1.0);
    QUANTAP_NATIVE_EXPECT(
        quantap_pcm_ring_live_fill_ceiling_seconds(1.0, 0, 0) == 1.35);
    QUANTAP_NATIVE_EXPECT(
        quantap_pcm_ring_live_fill_ceiling_seconds(1.0, 2.0, 1) == 2.0);
    double live = -1, ceil = -1;
    int reduced = -1;
    quantap_pcm_ring_set_live_seconds_plan(1.0, 0, 0, 2.0, &live, &ceil, &reduced);
    QUANTAP_NATIVE_EXPECT(live == 1.0);
    QUANTAP_NATIVE_EXPECT(ceil == 1.35);
    QUANTAP_NATIVE_EXPECT(reduced == 1);
    quantap_pcm_ring_set_live_seconds_plan(0.01, 2.0, 1, 0.05, &live, &ceil, &reduced);
    QUANTAP_NATIVE_EXPECT(live == 0.05);
    QUANTAP_NATIVE_EXPECT(ceil == 2.0);
    QUANTAP_NATIVE_EXPECT(reduced == 0);
    QUANTAP_NATIVE_EXPECT(
        quantap_pcm_ring_default_live_fill_ceiling_seconds() == quantap_pcm_ring_min_live_seconds() + quantap_pcm_ring_live_slack_seconds());
    QUANTAP_NATIVE_EXPECT(quantap_pcm_ring_bytes_min_frames() == 64);
    QUANTAP_NATIVE_EXPECT(quantap_pcm_ring_ingest_has_signal(0.001f, 0.0f) == 1);
    QUANTAP_NATIVE_EXPECT(quantap_pcm_ring_ingest_has_signal(0.0001f, 0.0001f) == 0);
}

void testLeftoverHuntParkDecide() {
    const double hz = kPCMRate44100;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_has_tap_data(hz, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_has_tap_data(0.0, 1), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_has_tap_data(0.0, 0), 0);

    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_grid_hunt_should_listen_on_sensor_publish(1, 0, 0, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_grid_hunt_should_listen_on_sensor_publish(0, 1, 0, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_grid_hunt_should_listen_on_sensor_publish(1, 0, 1, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_grid_hunt_should_listen_on_sensor_publish(1, 0, 0, 1), 0);

    QUANTAP_NATIVE_EXPECT_DBL9(
        quantap_grid_hunt_follow_music_clock_hz(quantapKeepLeavePhasePlaying, hz, 0.0, 0.0), hz);
    QUANTAP_NATIVE_EXPECT_DBL9(
        quantap_grid_hunt_follow_music_clock_hz(quantapKeepLeavePhaseHunting, 0.0, 96000.0, 0.0),
        96000.0);
    QUANTAP_NATIVE_EXPECT_DBL9(
        quantap_grid_hunt_follow_music_clock_hz(quantapKeepLeavePhaseIdle, 0.0, 0.0, hz), hz);
    QUANTAP_NATIVE_EXPECT_DBL9(
        quantap_grid_hunt_follow_music_clock_hz(quantapKeepLeavePhaseIdle, 0.0, 0.0, 0.0),
        quantap_grid_hunt_cold_start_hz());

    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_grid_hunt_should_enter_on_tap_data(1, quantapKeepLeavePhaseIdle), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_grid_hunt_should_enter_on_tap_data(1, quantapKeepLeavePhasePlaying), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_grid_hunt_should_enter_on_tap_data(0, quantapKeepLeavePhaseIdle), 0);

    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_may_park_from_tap(1, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_may_park_from_tap(0, 1), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_may_park_from_tap(0, 0), 0);

    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_may_drive_hunt(1), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_may_drive_hunt(0), 0);

    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_preserves_monitoring_hunt_on_stop(quantapKeepLeavePhasePlaying), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_preserves_monitoring_hunt_on_stop(quantapKeepLeavePhaseHunting), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_preserves_monitoring_hunt_on_stop(quantapKeepLeavePhaseHeld), 0);

    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_should_cancel_for_user_override(quantapKeepLeavePhaseHunting), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_should_cancel_for_user_override(quantapKeepLeavePhasePlaying), 0);

    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_should_resume_from_held(quantapKeepLeavePhaseHeld, hz, 0, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_should_resume_from_held(quantapKeepLeavePhaseHeld, hz, 0, 1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_should_resume_from_held(quantapKeepLeavePhaseIdle, hz, 0, 0), 0);

    QUANTAP_NATIVE_EXPECT_DBL9(quantap_grid_hunt_park_start_hz(hz, 1, 0.0, 0), hz);
    QUANTAP_NATIVE_EXPECT_DBL9(quantap_grid_hunt_park_start_hz(12000.0, 1, hz, 1), hz);
    QUANTAP_NATIVE_EXPECT_DBL9(
        quantap_grid_hunt_park_start_hz(0.0, 0, 0.0, 0), quantap_grid_hunt_order_first_hz());

    QUANTAP_NATIVE_EXPECT_DBL9(quantap_grid_hunt_park_candidate_hz(hz, 1, 0, 0.0, 0), hz);
    QUANTAP_NATIVE_EXPECT_DBL9(quantap_grid_hunt_park_candidate_hz(0.0, 0, 1, hz, 1), quantap_grid_hunt_order_first_hz());
    QUANTAP_NATIVE_EXPECT_DBL9(quantap_grid_hunt_park_candidate_hz(0.0, 0, 0, hz, 1), hz);

    QUANTAP_NATIVE_EXPECT_DBL9(quantap_grid_hunt_park_from_tap_rearm_hz(hz), hz);
    QUANTAP_NATIVE_EXPECT_DBL9(
        quantap_grid_hunt_park_from_tap_rearm_hz(0.0), quantap_grid_hunt_order_first_hz());
}

void testFanoutFlushBarrierPolicy() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_fanout_live_pack_wipe_requires_barrier(), 1);
    QUANTAP_NATIVE_EXPECT(
        std::strcmp(
            quantap_fanout_live_pack_wipe_barrier_check_script(),
            "scripts/check-fanout-live-pack-wipe-barrier.py") == 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_fanout_off_tail_barrier_before_stop(), 1);
}

void testKeepProvePlanLeaveTick() {
    QuantapKeepProveLeaveTickPlan plan{};
    quantap_keep_prove_plan_leave_tick(
        quantapKeepProveVerdictDrop, 1, 0, 0, kPCMRate44100, 0.0, 0, &plan);
    QUANTAP_NATIVE_EXPECT_EQ(plan.action, quantapKeepProveLeaveTickArmHardLeave);
    QUANTAP_NATIVE_EXPECT_EQ(plan.logWhy, quantapKeepProveLeaveLogWrongRate);

    quantap_keep_prove_plan_leave_tick(
        quantapKeepProveVerdictLeave, 0, 0, 0, kPCMRate44100, 0.0, 0, &plan);
    QUANTAP_NATIVE_EXPECT_EQ(plan.action, quantapKeepProveLeaveTickArmHardLeave);

    quantap_keep_prove_plan_leave_tick(
        quantapKeepProveVerdictLeave, 1, 0, 1, kPCMRate44100, 0.0, 0, &plan);
    QUANTAP_NATIVE_EXPECT_EQ(plan.action, quantapKeepProveLeaveTickHold);

    quantap_keep_prove_plan_leave_tick(
        quantapKeepProveVerdictLeave, 1, 1, 0, kPCMRate44100, 0.0, 0, &plan);
    QUANTAP_NATIVE_EXPECT_EQ(plan.action, quantapKeepProveLeaveTickArmHardLeave);
    QUANTAP_NATIVE_EXPECT_EQ(plan.dirtyCold, 1);

    quantap_keep_prove_plan_leave_tick(
        quantapKeepProveVerdictLeave, 1, 0, 0, kPCMRate44100, kPCMRate192000, 1, &plan);
    QUANTAP_NATIVE_EXPECT_EQ(plan.action, quantapKeepProveLeaveTickArmHardLeave);
    QUANTAP_NATIVE_EXPECT_EQ(plan.hasPreselectedHz, 1);
    QUANTAP_NATIVE_EXPECT(
        std::fabs(plan.preselectedHz - 192000.0) < 0.5);
}

struct ParkFromTapRow {
    int32_t huntPhase;
    int32_t streaming;
    int32_t tapIOArmed;
    int32_t followsMusic;
    double measuredHz;
    int32_t cadenceLost;
    int32_t silent;
    int32_t armed;
    int32_t parkTaskInFlight;
    int32_t expect;
};

void testParkFromTapAndStartSkip() {
    const double hz = quantap_pcm_min_rate();
    static const ParkFromTapRow kParkRows[] = {
        {quantapKeepLeavePhaseIdle, 1, 0, 1, hz, 0, 0, 0, 0, quantapParkFromTapParkIdle},
        {quantapKeepLeavePhaseIdle, 0, 0, 1, hz, 0, 0, 0, 0, quantapParkFromTapNone},
        {quantapKeepLeavePhaseIdle, 0, 1, 1, hz, 0, 0, 0, 0, quantapParkFromTapParkIdle},
        {quantapKeepLeavePhaseIdle, 1, 0, 0, hz, 0, 0, 0, 0, quantapParkFromTapNone},
        {quantapKeepLeavePhaseIdle, 1, 0, 1, hz, 0, 0, 0, 1, quantapParkFromTapNone},
        {quantapKeepLeavePhaseIdle, 1, 0, 1, 0.0, 0, 0, 0, 0, quantapParkFromTapNone},
        {quantapKeepLeavePhaseIdle, 1, 0, 1, 0.0, 1, 0, 0, 0, quantapParkFromTapParkIdle},
        {quantapKeepLeavePhaseHeld, 1, 0, 1, hz, 0, 0, 0, 0, quantapParkFromTapParkResumeHeld},
        {quantapKeepLeavePhaseHeld, 1, 0, 1, hz, 0, 1, 0, 0, quantapParkFromTapNone},
        {quantapKeepLeavePhaseHunting, 1, 0, 1, hz, 0, 0, 0, 0, quantapParkFromTapRearmHunting},
        {quantapKeepLeavePhaseHunting, 1, 0, 1, hz, 0, 0, 1, 0, quantapParkFromTapNone},
        {quantapKeepLeavePhasePlaying, 1, 0, 1, hz, 0, 0, 0, 0, quantapParkFromTapNone},
    };
    for (const auto& row : kParkRows) {
        QUANTAP_NATIVE_EXPECT_EQ(
            quantap_park_from_tap_action(
                row.huntPhase, row.streaming, row.tapIOArmed, row.followsMusic, row.measuredHz,
                row.cadenceLost, row.silent, row.armed, row.parkTaskInFlight),
            row.expect);
    }
    QUANTAP_NATIVE_EXPECT(
        std::fabs(
            quantap_monitoring_start_park_hz(
                quantapKeepLeavePhasePlaying, hz, 0.0, hz, 1, 0, 0) -
            hz) < 0.5);
    QUANTAP_NATIVE_EXPECT(quantap_monitoring_start_park_hz(quantapKeepLeavePhasePlaying, hz, 0.0, 96000.0, 1, 0, 0) == 0.0);
    QUANTAP_NATIVE_EXPECT(
        std::fabs(
            quantap_monitoring_start_park_hz(
                quantapKeepLeavePhaseHunting, 0.0, hz, hz, 1, 1, 2) -
            hz) < 0.5);
    QUANTAP_NATIVE_EXPECT(quantap_monitoring_start_park_hz(quantapKeepLeavePhaseHunting, 0.0, hz, hz, 1, 0, 2) == 0.0);
    QUANTAP_NATIVE_EXPECT(quantap_monitoring_start_park_hz(quantapKeepLeavePhaseIdle, hz, hz, hz, 1, 1, 2) == 0.0);
    struct StartParkSkipRow {
        int32_t huntPhase;
        double measuredHz;
        double loopbackHz;
        double packHz;
        double musicHz;
        int32_t followsMusic;
        int32_t huntGridOff;
        int32_t deadCleanWindows;
        int32_t expect;
    };
    static const StartParkSkipRow kSkipRows[] = {
        {quantapKeepLeavePhasePlaying, hz, hz, hz, hz, 1, 0, 0, quantapStartParkSkipPreserveLock},
        {quantapKeepLeavePhaseHandingOff, hz, hz, hz, hz, 1, 0, 0, quantapStartParkSkipPreserveLock},
        {quantapKeepLeavePhaseHunting, hz, 0.0, hz, hz, 1, 1, 2, quantapStartParkSkipPreserveHunt},
        {quantapKeepLeavePhaseIdle, hz, hz, hz, hz, 1, 1, 3, quantapStartParkSkipNone},
        {quantapKeepLeavePhasePlaying, hz, hz, hz, hz, 0, 0, 0, quantapStartParkSkipNone},
        {quantapKeepLeavePhasePlaying, hz, 96000.0, hz, hz, 1, 0, 0, quantapStartParkSkipNone},
        {quantapKeepLeavePhaseHunting, hz, 0.0, hz, hz, 1, 0, 2, quantapStartParkSkipNone},
    };
    for (const auto& row : kSkipRows) {
        QUANTAP_NATIVE_EXPECT_EQ(
            quantap_start_park_skip(
                row.huntPhase, row.measuredHz, row.loopbackHz, row.packHz, row.musicHz,
                row.followsMusic, row.huntGridOff, row.deadCleanWindows),
            row.expect);
    }
}

} // namespace

QUANTAP_NATIVE_BELT_VOID(KeepLeaveDoorFanoutParkPolicyTests) {
    testFanoutEmptyPollAndFillCeiling();
    testLeftoverHuntParkDecide();
    testFanoutFlushBarrierPolicy();
    testKeepProvePlanLeaveTick();
    testParkFromTapAndStartSkip();
}
