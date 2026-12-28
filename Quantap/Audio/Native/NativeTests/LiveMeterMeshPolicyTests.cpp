#include "LiveMeterPresentationBridge.h"
#include "LiveMeterPresentBridge.h"
#include "QuantapRTLog.h"
#include "SpectrumPolicyBridge.h"
#include "NativeTestAssert.hpp"

#include <dispatch/dispatch.h>

#include <array>
#include <cmath>
#include <cstring>

namespace {

QuantapVUMeterBarsIn barsIn(float level, float hold) {
    QuantapVUMeterBarsIn in{};
    in.left = level;
    in.right = level;
    in.holdLeft = hold;
    in.holdRight = hold;
    in.trackL = {12, 18, 200, 8};
    in.trackR = {12, 32, 200, 8};
    in.scale = 2;
    in.floor = -60;
    in.ceiling = 0;
    return in;
}

void testVUBarsNullsAndGuards() {
    std::array<QuantapMeterVertex, quantapVUMeterBarsMaxVertices> out{};
    QuantapVUMeterBarsIn in = barsIn(0.5f, 0.9f);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_vu_meter_build_bars(nullptr, out.data(), 24), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_vu_meter_build_bars(&in, nullptr, 24), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_vu_meter_build_bars(&in, out.data(), 0), 0);
    in.scale = 0;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_vu_meter_build_bars(&in, out.data(), 24), 0);
    in.scale = NAN;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_vu_meter_build_bars(&in, out.data(), 24), 0);
}

void testVUBarsFillAndHold() {
    std::array<QuantapMeterVertex, quantapVUMeterBarsMaxVertices> out{};
    QuantapVUMeterBarsIn in = barsIn(0.5f, 0.9f);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_vu_meter_build_bars(&in, out.data(), 24), 24);
    QUANTAP_NATIVE_EXPECT(out[0].x == 24.0f);
    QUANTAP_NATIVE_EXPECT(out[0].y == 36.0f);
    QUANTAP_NATIVE_EXPECT(out[1].y == 52.0f);
    in.holdLeft = 0;
    in.holdRight = 0;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_vu_meter_build_bars(&in, out.data(), 24), 12);
    in = barsIn(0.5f, 0.9f);
    in.trackL.width = 4;
    in.trackR.width = 0;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_vu_meter_build_bars(&in, out.data(), 24), 6);
    in = barsIn(0.5f, 0.9f);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_vu_meter_build_bars(&in, out.data(), 7), 7);
}

void testFillBarLanes() {
    std::array<QuantapMeterVertex, 3 * quantapFillBarVerticesPerLane> out{};
    const QuantapMeterColor c{1, 0.5f, 0.25f, 1};
    std::array<QuantapFillBarLane, 2> lanes{
        QuantapFillBarLane{0.5, 0.75, 1, c, c, c},
        QuantapFillBarLane{0, 0, 0, c, c, c},
    };
    QUANTAP_NATIVE_EXPECT_EQ(quantap_fill_bar_build(nullptr, 2, 100, 20, 2, out.data(), 72), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_fill_bar_build(lanes.data(), 0, 100, 20, 2, out.data(), 72), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_fill_bar_build(lanes.data(), 2, 7, 20, 2, out.data(), 72), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_fill_bar_build(lanes.data(), 2, 100, 1, 2, out.data(), 72), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_fill_bar_build(lanes.data(), 2, 100, 20, 2, out.data(), 72), 36);
    QUANTAP_NATIVE_EXPECT(out[0].x == 6.0f);
    QUANTAP_NATIVE_EXPECT(out[1].y == 18.0f);
    QUANTAP_NATIVE_EXPECT(std::fabs(out[0].a - 0.18f) < 1e-6f);
}

void testBallisticsAttackHoldAndFall() {
    quantap_live_meter_ballistics_step(nullptr, 1, 0.01, 0);
    QuantapLiveMeterChannel ch{};
    quantap_live_meter_ballistics_step(&ch, 0.5f, 1.0 / 60, 10);
    QUANTAP_NATIVE_EXPECT(ch.level > 0.2f);
    QUANTAP_NATIVE_EXPECT(ch.level < 0.5f);
    QUANTAP_NATIVE_EXPECT(ch.hold == 0.5f);
    QUANTAP_NATIVE_EXPECT(ch.holdUntil == 11.7);
    quantap_live_meter_ballistics_step(&ch, 0.95f, 1.0 / 60, 11);
    QUANTAP_NATIVE_EXPECT(ch.holdUntil == 14.0);
    quantap_live_meter_ballistics_step(&ch, 0.1f, 1.0 / 60, 13);
    QUANTAP_NATIVE_EXPECT(ch.hold == 0.95f);
    quantap_live_meter_ballistics_step(&ch, 0.1f, 0.5, 15);
    QUANTAP_NATIVE_EXPECT(ch.hold < 0.95f);
    QUANTAP_NATIVE_EXPECT(ch.hold >= ch.level);
    for (int i = 0; i < 200; ++i) quantap_live_meter_ballistics_step(&ch, 0, 0.1, 20 + i);
    QUANTAP_NATIVE_EXPECT(ch.level == 0.0f);
    QUANTAP_NATIVE_EXPECT(ch.hold == 0.0f);
}

void testFrameSecondsAndPumpVisibility() {
    const double sixtieth = 1.0 / 60.0;
    const double previous = 8.0;
    const double target = 8.0 + sixtieth;
    QUANTAP_NATIVE_EXPECT(quantap_live_meter_frame_seconds(previous, target, 0) == target - previous);
    QUANTAP_NATIVE_EXPECT(quantap_live_meter_frame_seconds(0, 0, sixtieth) == sixtieth);
    QUANTAP_NATIVE_EXPECT(quantap_live_meter_frame_seconds(0, 0, 0) == sixtieth);
    QUANTAP_NATIVE_EXPECT(quantap_live_meter_frame_seconds(1.0, 1.000001, 0) == 1.0 / 240.0);
    QUANTAP_NATIVE_EXPECT(quantap_live_meter_frame_seconds(1.0, 1.5, 0) == 0.04);
    QUANTAP_NATIVE_EXPECT(quantap_display_link_interval_is_uncapped(sixtieth, 60) == 0);
    QUANTAP_NATIVE_EXPECT(quantap_display_link_interval_is_uncapped(1.0 / 120.0, 60) == 0);
    QUANTAP_NATIVE_EXPECT(quantap_display_link_interval_is_uncapped(0.001, 60) == 1);
    QUANTAP_NATIVE_EXPECT(quantap_display_link_interval_is_uncapped(0, 60) == 0);
    QUANTAP_NATIVE_EXPECT(quantap_window_surface_on_screen(0, 1) == 1);
    QUANTAP_NATIVE_EXPECT(quantap_window_surface_on_screen(1, 1) == 0);
    QUANTAP_NATIVE_EXPECT(quantap_window_surface_on_screen(0, 0) == 0);
    QUANTAP_NATIVE_EXPECT(quantap_window_surface_holds_clock(0, 1, 1, 0) == 1);
    QUANTAP_NATIVE_EXPECT(quantap_window_surface_holds_clock(0, 1, 1, 1) == 1);
    QUANTAP_NATIVE_EXPECT(quantap_window_surface_holds_clock(1, 1, 1, 1) == 0);
    QUANTAP_NATIVE_EXPECT(quantap_window_surface_holds_clock(0, 0, 1, 1) == 0);
    QUANTAP_NATIVE_EXPECT(quantap_window_surface_holds_clock(0, 1, 0, 0) == 0);
    QUANTAP_NATIVE_EXPECT(quantap_window_surface_holds_clock(0, 1, 0, 1) == 1);
    QUANTAP_NATIVE_EXPECT(quantap_display_link_callback_action(0) == quantapDisplayLinkStop);
    // On-screen meters always use vsync wait, never CADisplayLink.
    QUANTAP_NATIVE_EXPECT(quantap_display_link_callback_action(1) == quantapDisplayLinkFallback);
    QUANTAP_NATIVE_EXPECT(quantap_display_clock_source(0) == quantapDisplayClockSourceNone);
    QUANTAP_NATIVE_EXPECT(quantap_display_clock_source(1) == quantapDisplayClockSourceVsyncWait);
    QUANTAP_NATIVE_EXPECT(quantap_display_clock_source(1) != quantapDisplayClockSourceDisplayLink);
    QUANTAP_NATIVE_EXPECT(quantap_display_link_interval_is_uncapped(1.0 / 120.0, 120) == 0);
    QUANTAP_NATIVE_EXPECT(quantap_display_link_fallback_hertz(120) == 120);
    QUANTAP_NATIVE_EXPECT(quantap_display_link_fallback_hertz(60) == 60);
    QUANTAP_NATIVE_EXPECT(quantap_display_link_fallback_hertz(144) == 120);
    QUANTAP_NATIVE_EXPECT(quantap_display_link_fallback_hertz(0) == 120);
    QUANTAP_NATIVE_EXPECT(quantap_display_link_fallback_hertz(-4) == 120);
    // Slightly early vsyncs still fire so 120 Hz stays 120.
    QUANTAP_NATIVE_EXPECT(quantap_display_vsync_wait_should_tick(0, 1.0, 120) == 1);
    QUANTAP_NATIVE_EXPECT(quantap_display_vsync_wait_should_tick(1.0, 1.0 + 1.0 / 120.0, 120) == 1);
    QUANTAP_NATIVE_EXPECT(quantap_display_vsync_wait_should_tick(1.0, 1.0 + 1.0 / 120.0 - 0.0005, 120) == 1);
    QUANTAP_NATIVE_EXPECT(quantap_display_vsync_wait_should_tick(1.0, 1.0 + 1.0 / 120.0, 60) == 0);
    QUANTAP_NATIVE_EXPECT(quantap_display_vsync_wait_should_tick(1.0, 1.0 + 1.0 / 60.0, 60) == 1);
    const double period120 = 1.0 / 120.0;
    const double grace120 = period120 + period120;
    const double period60 = 1.0 / 60.0;
    const double grace60 = period60 + period60;
    QUANTAP_NATIVE_EXPECT(
        quantap_display_vsync_wait_stall_deadline(1.0, 10.0, 120) == 1.0 + grace120);
    QUANTAP_NATIVE_EXPECT(
        quantap_display_vsync_wait_stall_deadline(0.0, 10.0, 120) == 10.0 + grace120);
    QUANTAP_NATIVE_EXPECT(
        quantap_display_vsync_wait_stall_deadline(1.0, 10.0, 60) == 1.0 + grace60);
    // Stall watchdog makeup must not stamp a host time that drops the next vsync.
    QUANTAP_NATIVE_EXPECT(
        quantap_display_vsync_wait_should_stall_tick(1.0, 1.0 + period120, 120) == 0);
    QUANTAP_NATIVE_EXPECT(
        quantap_display_vsync_wait_should_stall_tick(1.0, 1.0 + grace120 - 1e-12, 120) == 0);
    QUANTAP_NATIVE_EXPECT(
        quantap_display_vsync_wait_should_stall_tick(1.0, 1.0 + grace120, 120) == 1);
    QUANTAP_NATIVE_EXPECT(quantap_display_vsync_wait_should_stall_tick(0.0, 10.0, 120) == 1);
    QUANTAP_NATIVE_EXPECT(quantap_display_vsync_wait_should_stall_tick(1.0, 0.0, 120) == 0);
    const double stallStamp120 =
        quantap_display_vsync_wait_stall_tick_host_time(1.0, 1.0 + grace120, 120);
    QUANTAP_NATIVE_EXPECT(stallStamp120 == 1.0 + period120);
    QUANTAP_NATIVE_EXPECT(
        quantap_display_vsync_wait_should_tick(1.0 + grace120, 1.0 + grace120, 120) == 0);
    QUANTAP_NATIVE_EXPECT(
        quantap_display_vsync_wait_should_tick(stallStamp120, 1.0 + grace120, 120) == 1);
    QUANTAP_NATIVE_EXPECT(
        quantap_display_vsync_wait_should_stall_tick(1.0, 1.0 + period60, 60) == 0);
    QUANTAP_NATIVE_EXPECT(
        quantap_display_vsync_wait_should_stall_tick(1.0, 1.0 + grace60, 60) == 1);
    const double stallStamp60 =
        quantap_display_vsync_wait_stall_tick_host_time(1.0, 1.0 + grace60, 60);
    QUANTAP_NATIVE_EXPECT(stallStamp60 == 1.0 + period60);
    QUANTAP_NATIVE_EXPECT(
        quantap_display_vsync_wait_should_tick(stallStamp60, 1.0 + grace60, 60) == 1);
    const double firstStall =
        quantap_display_vsync_wait_stall_tick_host_time(0.0, 10.0, 120);
    QUANTAP_NATIVE_EXPECT(firstStall == 10.0 - period120);
    QUANTAP_NATIVE_EXPECT(quantap_display_vsync_wait_should_tick(firstStall, 10.0, 120) == 1);
    const double farStall =
        quantap_display_vsync_wait_stall_tick_host_time(1.0, 1.0 + period120 * 4.0, 120);
    QUANTAP_NATIVE_EXPECT_DBL(farStall, 1.0 + period120 * 3.0);
    QUANTAP_NATIVE_EXPECT(
        quantap_display_vsync_wait_should_tick(farStall, 1.0 + period120 * 4.0, 120) == 1);
    QUANTAP_NATIVE_EXPECT(
        quantap_display_vsync_wait_stall_repeat_ns() == static_cast<uint64_t>(DISPATCH_TIME_FOREVER));
    quantap_rt_log_reset_for_tests();
    quantap_display_clock_note_source_change(
        quantapDisplayClockSourceNone, quantapDisplayClockSourceNone, 120);
    QUANTAP_NATIVE_EXPECT(quantap_rt_log_pending() == 0);
    quantap_display_clock_note_source_change(
        quantapDisplayClockSourceDisplayLink, quantapDisplayClockSourceVsyncWait, 120);
    QuantapRTLogRecord rec = quantap_rt_log_record_zero();
    QUANTAP_NATIVE_EXPECT(quantap_rt_log_pop(&rec));
    QUANTAP_NATIVE_EXPECT(std::strcmp(rec.text, "meter-clock link torn down") == 0);
    QUANTAP_NATIVE_EXPECT(rec.component == quantapLogComponentCPU);
    QUANTAP_NATIVE_EXPECT(quantap_rt_log_pop(&rec));
    QUANTAP_NATIVE_EXPECT(std::strcmp(rec.text, "meter-clock vsync-wait started at 120 Hz") == 0);
    QUANTAP_NATIVE_EXPECT(rec.component == quantapLogComponentCPU);
    QUANTAP_NATIVE_EXPECT(quantap_rt_log_pending() == 0);
    quantap_display_clock_note_source_change(
        quantapDisplayClockSourceVsyncWait, quantapDisplayClockSourceDisplayLink, 120);
    QUANTAP_NATIVE_EXPECT(quantap_rt_log_pop(&rec));
    QUANTAP_NATIVE_EXPECT(std::strcmp(rec.text, "meter-clock link recreated on become-active") == 0);
    QUANTAP_NATIVE_EXPECT(rec.component == quantapLogComponentCPU);
    QUANTAP_NATIVE_EXPECT(quantap_rt_log_pending() == 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_display_clock_stop_reason(1, 1, 1), quantapDisplayClockStopHidden);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_display_clock_stop_reason(0, 0, 1), quantapDisplayClockStopScroll);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_display_clock_stop_reason(0, 1, 0), quantapDisplayClockStopOffscreen);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_display_clock_stop_reason(0, 1, 1), quantapDisplayClockStopNone);
    quantap_display_clock_note_vsync_stop(
        quantapDisplayClockSourceVsyncWait, quantapDisplayClockSourceVsyncWait, quantapDisplayClockStopHidden);
    QUANTAP_NATIVE_EXPECT(quantap_rt_log_pending() == 0);
    quantap_display_clock_note_vsync_stop(
        quantapDisplayClockSourceNone, quantapDisplayClockSourceVsyncWait, quantapDisplayClockStopHidden);
    QUANTAP_NATIVE_EXPECT(quantap_rt_log_pending() == 0);
    quantap_display_clock_note_vsync_stop(
        quantapDisplayClockSourceVsyncWait, quantapDisplayClockSourceNone, quantapDisplayClockStopHidden);
    QUANTAP_NATIVE_EXPECT(quantap_rt_log_pop(&rec));
    QUANTAP_NATIVE_EXPECT(std::strcmp(rec.text, "meter-clock vsync-wait stopped reason=hidden") == 0);
    quantap_display_clock_note_vsync_stop(
        quantapDisplayClockSourceVsyncWait, quantapDisplayClockSourceNone, quantapDisplayClockStopScroll);
    QUANTAP_NATIVE_EXPECT(quantap_rt_log_pop(&rec));
    QUANTAP_NATIVE_EXPECT(std::strcmp(rec.text, "meter-clock vsync-wait stopped reason=scroll") == 0);
    quantap_display_clock_note_vsync_stop(
        quantapDisplayClockSourceVsyncWait, quantapDisplayClockSourceNone, quantapDisplayClockStopOffscreen);
    QUANTAP_NATIVE_EXPECT(quantap_rt_log_pop(&rec));
    QUANTAP_NATIVE_EXPECT(std::strcmp(rec.text, "meter-clock vsync-wait stopped reason=offscreen") == 0);
    quantap_display_clock_note_vsync_stop(
        quantapDisplayClockSourceVsyncWait, quantapDisplayClockSourceNone, quantapDisplayClockStopNone);
    QUANTAP_NATIVE_EXPECT(quantap_rt_log_pop(&rec));
    QUANTAP_NATIVE_EXPECT(std::strcmp(rec.text, "meter-clock vsync-wait stopped reason=meter-shared") == 0);
    quantap_spectrum_present_stall_reset_for_tests();
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_spectrum_present_note_stall(1.0, 1.0 + (1.0 / 120.0), 0.004, 120.0, 2, 10.0), 0);
    QUANTAP_NATIVE_EXPECT(quantap_rt_log_pending() == 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_spectrum_present_note_stall(1.0, 1.02, 0.004, 120.0, 2, 10.0), 1);
    QUANTAP_NATIVE_EXPECT(quantap_rt_log_pop(&rec));
    QUANTAP_NATIVE_EXPECT(std::strcmp(rec.text, "spectrum present stall interval=20ms skipped=1 work=4ms views=2") == 0);
    QUANTAP_NATIVE_EXPECT(rec.component == quantapLogComponentCPU);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_spectrum_present_note_stall(1.0, 1.04, 0.008, 120.0, 2, 10.2), 0);
    QUANTAP_NATIVE_EXPECT(quantap_rt_log_pending() == 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_spectrum_present_note_stall(1.0, 1.04, 0.008, 120.0, 2, 10.6), 1);
    QUANTAP_NATIVE_EXPECT(quantap_rt_log_pop(&rec));
    QUANTAP_NATIVE_EXPECT(std::strcmp(rec.text, "spectrum present stall interval=40ms skipped=4 work=8ms views=2") == 0);
    quantap_spectrum_present_stall_reset_for_tests();
    quantap_rt_log_reset_for_tests();
    QUANTAP_NATIVE_EXPECT(quantap_meter_pump_should_run(1, 0, 1) == 1);
    QUANTAP_NATIVE_EXPECT(quantap_meter_pump_should_run(1, 1, 1) == 0);
    QUANTAP_NATIVE_EXPECT(quantap_meter_pump_should_run(1, 0, 0) == 0);
    QUANTAP_NATIVE_EXPECT(quantap_meter_pump_should_run(0, 0, 1) == 0);
    QUANTAP_NATIVE_EXPECT(quantap_spectrum_plot_presents_on_meter_vsync() == 1);
    // Meter and spectrum share preferred rate on 60/120/144 Hz to share one vsync.
    const double fft = 120.0;
    QUANTAP_NATIVE_EXPECT(
        quantap_spectrum_plot_preferred_frame_hertz(60, fft, 0) == quantap_live_meter_preferred_frame_hertz(60, 0));
    QUANTAP_NATIVE_EXPECT(
        quantap_spectrum_plot_preferred_frame_hertz(120, fft, 0) == quantap_live_meter_preferred_frame_hertz(120, 0));
    QUANTAP_NATIVE_EXPECT(
        quantap_spectrum_plot_preferred_frame_hertz(144, fft, 0) == quantap_live_meter_preferred_frame_hertz(144, 0));
    QUANTAP_NATIVE_EXPECT(
        quantap_spectrum_plot_preferred_frame_hertz(120, fft, 30) == quantap_live_meter_preferred_frame_hertz(120, 30));
    QUANTAP_NATIVE_EXPECT(quantap_live_meter_preferred_frame_hertz(120, 30) == 30.0f);
    QUANTAP_NATIVE_EXPECT(quantap_live_meter_preferred_frame_hertz(120, 60) == 60.0f);
    QUANTAP_NATIVE_EXPECT(quantap_live_meter_preferred_frame_hertz(60, 120) == 60.0f);

    QUANTAP_NATIVE_EXPECT(quantap_fill_bar_presents_on_meter_vsync() == 1);
    QUANTAP_NATIVE_EXPECT(quantap_fill_bar_preferred_frame_hertz(0, 30.0) == 30.0f);
    QUANTAP_NATIVE_EXPECT(quantap_fill_bar_preferred_frame_hertz(60, 30.0) == 30.0f);
    QUANTAP_NATIVE_EXPECT(quantap_fill_bar_preferred_frame_hertz(120, 30.0) == 30.0f);
    QUANTAP_NATIVE_EXPECT(quantap_fill_bar_preferred_frame_hertz(144, 30.0) == 30.0f);
    QUANTAP_NATIVE_EXPECT(quantap_fill_bar_should_paint_on_shared_vsync(1.0, 1.0 + 1.0 / 120.0, 30.0) == 0);
    QUANTAP_NATIVE_EXPECT(quantap_fill_bar_should_paint_on_shared_vsync(1.0, 1.0 + 1.0 / 30.0, 30.0) == 1);
    QUANTAP_NATIVE_EXPECT(quantap_fill_bar_should_paint_on_shared_vsync(0, 1.0, 60.0) == 1);
    QUANTAP_NATIVE_EXPECT(quantap_fill_bar_should_paint_on_shared_vsync(1.0, 1.0 + 1.0 / 120.0, 60.0) == 0);
    QUANTAP_NATIVE_EXPECT(quantap_fill_bar_should_paint_on_shared_vsync(1.0, 1.0 + 1.0 / 60.0, 60.0) == 1);
    QUANTAP_NATIVE_EXPECT(quantap_fill_bar_should_paint_on_shared_vsync(1.0, 1.0 + 1.0 / 120.0, 120.0) == 1);
    const int screens[] = {-4, 0, 59, 60, 90, 120, 144};
    for (int screen : screens) {
        QUANTAP_NATIVE_EXPECT(quantap_display_paint_rate_enabled(0, screen) == 1);
        QUANTAP_NATIVE_EXPECT(quantap_display_paint_rate_enabled(30, screen) == 1);
        const int sixty = (screen <= 0 || screen >= 60) ? 1 : 0;
        QUANTAP_NATIVE_EXPECT(quantap_display_paint_rate_enabled(60, screen) == sixty);
        QUANTAP_NATIVE_EXPECT(quantap_display_paint_rate_enabled(120, screen) == (screen >= 120 ? 1 : 0));
        QUANTAP_NATIVE_EXPECT(quantap_display_paint_rate_enabled(7, screen) == 0);
        const float automatic = quantap_display_paint_preferred_hertz(0, screen, 120.0);
        QUANTAP_NATIVE_EXPECT(quantap_live_meter_preferred_frame_hertz(screen, 0) == automatic);
        QUANTAP_NATIVE_EXPECT(quantap_display_paint_preferred_hertz(30, screen, 120.0) == 30.0f);
        QUANTAP_NATIVE_EXPECT(quantap_display_paint_preferred_hertz(7, screen, 120.0) == automatic);
        if (sixty != 0) {
            QUANTAP_NATIVE_EXPECT(quantap_display_paint_preferred_hertz(60, screen, 120.0) == 60.0f);
        } else {
            QUANTAP_NATIVE_EXPECT(quantap_display_paint_preferred_hertz(60, screen, 120.0) == automatic);
        }
        if (screen >= 120) {
            QUANTAP_NATIVE_EXPECT(quantap_display_paint_preferred_hertz(120, screen, 120.0) == 120.0f);
        } else {
            QUANTAP_NATIVE_EXPECT(quantap_display_paint_preferred_hertz(120, screen, 120.0) == automatic);
        }
    }
}

void testSyncFillSmoothHoldsAGapAndBlendsAShortStep() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_delay_fill_fraction(0, 4, 1000), 0.0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_delay_fill_fraction(100, 4, 1000), 0.4);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_delay_fill_fraction(500, 4, 1000), 1.0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_delay_fill_fraction(-3, 2, 0), 0.0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_delay_fill_sync(0.05, 0.2), 0.25);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_delay_fill_sync(1.0, 0.2), 1.0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_delay_fill_sync(std::nan(""), 0.2), 0.0);
    double shown = 0.2;
    int primed = 0;
    quantap_sync_fill_smooth_step(&shown, &primed, std::nan(""), 0.01, 0.80, 0.12);
    QUANTAP_NATIVE_EXPECT_EQ(shown, 0.2);
    QUANTAP_NATIVE_EXPECT_EQ(primed, 0);
    shown = 0.1;
    primed = 1;
    const double dt = 0.08;
    const double alpha = 1.0 - std::exp(-dt / 0.80);
    quantap_sync_fill_smooth_step(&shown, &primed, 0.4, dt, 0.80, 0.12);
    QUANTAP_NATIVE_EXPECT(std::fabs(shown - (0.1 + (0.4 - 0.1) * alpha)) < 1e-12);
    shown = 0.20;
    quantap_sync_fill_smooth_step(&shown, &primed, 0.05, 0.4, 0.80, 0.12);
    QUANTAP_NATIVE_EXPECT_EQ(shown, 0.20);
    shown = 0.0;
    primed = 0;
    int clock = 0;
    double last = 0.0;
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_sync_fill_smooth_push(&shown, &primed, &clock, &last, std::nan(""), 1.0, 0.80, 0.12), 0.0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_sync_fill_smooth_push(&shown, &primed, &clock, &last, 0.5, std::nan(""), 0.80, 0.12), 0.5);
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(LiveMeterMeshPolicyTests) {
    testVUBarsNullsAndGuards();
    testVUBarsFillAndHold();
    testFillBarLanes();
    testBallisticsAttackHoldAndFall();
    testFrameSecondsAndPumpVisibility();
    testSyncFillSmoothHoldsAGapAndBlendsAShortStep();
}
