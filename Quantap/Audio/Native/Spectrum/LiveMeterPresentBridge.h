#pragma once

#include <stdint.h>

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

/// Clamped to 1/240…0.04 s; falls back to `duration` then 1/60 s.
double quantap_live_meter_frame_seconds(double previousTarget, double target, double duration);

int quantap_display_link_interval_is_uncapped(double intervalSeconds, double preferredHertz);

#if defined(__cplusplus) || !defined(__OBJC__)
/// Miniaturised windows can still report occlusion visible, so check both.
int quantap_window_surface_on_screen(int miniaturized, int occlusionVisible);
#endif

/// Occlusion alone can flap/drop in background and freeze meters; keep clock if ordered in and on-screen or visible.
int quantap_window_surface_holds_clock(
    int miniaturized,
    int windowVisible,
    int hasScreen,
    int occlusionVisible);

/// Always use display-tied vsync wait when on-screen (`CADisplayLink` unsyncs when inactive).
enum {
    quantapDisplayLinkKeep = 0,
    quantapDisplayLinkCountUncapped = 1,
    quantapDisplayLinkFallback = 2,
    quantapDisplayLinkStop = 3
};

int quantap_display_link_callback_action(int onScreen);

double quantap_display_link_fallback_hertz(double preferredHertz);

/// On-screen always uses display-tied vsync wait, never `CADisplayLink` or free timer.
enum {
    quantapDisplayClockSourceNone = 0,
    quantapDisplayClockSourceDisplayLink = 1,
    quantapDisplayClockSourceVsyncWait = 2
};

int quantap_display_clock_source(int onScreen);

#if defined(__cplusplus) || !defined(__OBJC__)
int quantap_display_vsync_wait_should_tick(
    double lastTickHostTime,
    double vsyncHostTime,
    double preferredHertz);

/// Two preferred-rate periods after last tick (or `nowHostTime` if none).
double quantap_display_vsync_wait_stall_deadline(
    double lastTickHostTime,
    double nowHostTime,
    double preferredHertz);

int quantap_display_vsync_wait_should_stall_tick(
    double lastTickHostTime,
    double nowHostTime,
    double preferredHertz);

/// Advances one period from last tick (or one period before `nowHostTime`) so next vsync still ticks.
double quantap_display_vsync_wait_stall_tick_host_time(
    double lastTickHostTime,
    double nowHostTime,
    double preferredHertz);

/// `DISPATCH_TIME_FOREVER`; repeating at preferred rate would create a second clock.
uint64_t quantap_display_vsync_wait_stall_repeat_ns(void);
#endif

void quantap_display_clock_note_source_change(
    int previousSource,
    int nextSource,
    double preferredHertz);

enum {
    quantapDisplayClockStopNone = 0,
    quantapDisplayClockStopHidden = 1,
    quantapDisplayClockStopScroll = 2,
    quantapDisplayClockStopOffscreen = 3
};

int quantap_display_clock_stop_reason(int appHidden, int allowsPaint, int onScreen);

void quantap_display_clock_note_vsync_stop(int previousSource, int nextSource, int reason);

int quantap_spectrum_present_note_stall(
    double previousTarget,
    double target,
    double workSeconds,
    double preferredHertz,
    int viewCount,
    double nowSeconds);

#if defined(__cplusplus) || !defined(__OBJC__)
void quantap_spectrum_present_stall_reset_for_tests(void);
#endif

typedef void (*QuantapDisplayVsyncTickFn)(
    double duration,
    double targetTimestamp,
    void* _Nullable context);

/// Start/restart CVDisplayLink wait (`displayID` 0 = active displays); stays display-capped when inactive.
void* _Nullable quantap_display_vsync_wait_start(
    void* _Nullable existing,
    uint32_t displayID,
    double preferredHertz,
    QuantapDisplayVsyncTickFn _Nullable tick,
    void* _Nullable context);

void quantap_display_vsync_wait_stop(void* _Nullable wait);

int quantap_meter_pump_should_run(int streamingOrMonitoring, int appHidden, int anyWindowVisible);

/// Chrome must not run a second spectrum display link while any meter is hosted.
int quantap_spectrum_plot_presents_on_meter_vsync(void);

/// Chrome must not run a second fill-bar display link while any meter is hosted; paint throttles on shared vsync.
int quantap_fill_bar_presents_on_meter_vsync(void);

int quantap_display_paint_rate_enabled(int32_t choice, int32_t screenMaximum);

#if defined(__cplusplus) || !defined(__OBJC__)
/// Choice 0=Auto (follows screen up to `hopCap`, min 60 if screen <= 60); 60/120 fall back to screen if unsupported.
float quantap_display_paint_preferred_hertz(int32_t choice, int32_t screenMaximum, double hopCap);
#endif

int quantap_fill_bar_should_paint_on_shared_vsync(
    double lastTarget,
    double target,
    double preferredHertz);

QUANTAP_C_BRIDGE_END
