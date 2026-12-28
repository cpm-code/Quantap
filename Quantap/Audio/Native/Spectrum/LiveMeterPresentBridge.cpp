#include "LiveMeterPresentBridge.h"

#include "QuantapRTLog.h"

#include <atomic>
#include <cmath>

namespace {

std::atomic<double> gPresentStallLastLog{0.0};

int presentSkipCount(double previousTarget, double target, double preferredHertz) {
    if (!(preferredHertz > 0.0) || !(previousTarget > 0.0) || !(target > previousTarget)) return 0;
    const double period = 1.0 / preferredHertz;
    const double interval = target - previousTarget;
    if (interval <= period * 1.5) return 0;
    const int frames = static_cast<int>(std::llround(interval / period));
    const int skipped = frames - 1;
    return skipped > 0 ? skipped : 1;
}

const char* stopReasonText(int reason) {
    switch (reason) {
    case quantapDisplayClockStopHidden:
        return "hidden";
    case quantapDisplayClockStopScroll:
        return "scroll";
    case quantapDisplayClockStopOffscreen:
        return "offscreen";
    default:
        return "meter-shared";
    }
}

} // namespace

extern "C" {

int quantap_display_paint_rate_enabled(int32_t choice, int32_t screenMaximum) {
    if (choice == 0 || choice == 30) return 1;
    if (choice == 60) return (screenMaximum <= 0 || screenMaximum >= 60) ? 1 : 0;
    if (choice == 120) return screenMaximum >= 120 ? 1 : 0;
    return 0;
}

float quantap_display_paint_preferred_hertz(int32_t choice, int32_t screenMaximum, double hopCap) {
    const int hop = hopCap >= 1.0 ? static_cast<int>(std::llround(hopCap)) : 1;
    const int hopClamped = hop > 0 ? hop : 1;
    const int display = screenMaximum > 60 ? screenMaximum : 60;
    const int autoRate = display < hopClamped ? display : hopClamped;
    if (choice == 30) return 30.f;
    if (choice == 60 && quantap_display_paint_rate_enabled(60, screenMaximum) != 0) {
        return 60 < autoRate ? 60.f : static_cast<float>(autoRate);
    }
    if (choice == 120 && quantap_display_paint_rate_enabled(120, screenMaximum) != 0) {
        return 120 < autoRate ? 120.f : static_cast<float>(autoRate);
    }
    return static_cast<float>(autoRate);
}

double quantap_live_meter_frame_seconds(double previousTarget, double target, double duration) {
    const double lo = 1.0 / 240.0;
    const double hi = 0.04;
    const double delta = (target > 0.0 && previousTarget > 0.0) ? (target - previousTarget) : duration;
    if (!(delta > lo)) return delta > 0.0 ? lo : (1.0 / 60.0);
    if (delta > hi) return hi;
    return delta;
}

int quantap_display_link_interval_is_uncapped(double intervalSeconds, double preferredHertz) {
    if (!(intervalSeconds > 0.0) || !(preferredHertz > 0.0)) return 0;
    return intervalSeconds < (1.0 / preferredHertz) * 0.5 ? 1 : 0;
}

int quantap_window_surface_on_screen(int miniaturized, int occlusionVisible) {
    return (miniaturized == 0 && occlusionVisible != 0) ? 1 : 0;
}

int quantap_window_surface_holds_clock(
    int miniaturized,
    int windowVisible,
    int hasScreen,
    int occlusionVisible) {
    if (miniaturized != 0 || windowVisible == 0) return 0;
    return (hasScreen != 0 || occlusionVisible != 0) ? 1 : 0;
}

int quantap_display_link_callback_action(int onScreen) {
    if (onScreen == 0) return quantapDisplayLinkStop;
    // CADisplayLink unsyncs when the app is not frontmost, so an on-screen
    // window always leaves it for the display-tied vsync wait, front or back.
    return quantapDisplayLinkFallback;
}

int quantap_display_clock_source(int onScreen) {
    switch (quantap_display_link_callback_action(onScreen)) {
    case quantapDisplayLinkKeep:
        return quantapDisplayClockSourceDisplayLink;
    case quantapDisplayLinkFallback:
        return quantapDisplayClockSourceVsyncWait;
    default:
        return quantapDisplayClockSourceNone;
    }
}

int quantap_display_vsync_wait_should_tick(
    double lastTickHostTime,
    double vsyncHostTime,
    double preferredHertz) {
    if (!(preferredHertz > 0.0)) return 1;
    if (!(lastTickHostTime > 0.0) || !(vsyncHostTime > 0.0)) return 1;
    const double minInterval = 1.0 / preferredHertz;
    // Allow a quarter-frame of early vsync jitter so 120 Hz stays 120.
    return (vsyncHostTime - lastTickHostTime) + (minInterval * 0.25) >= minInterval ? 1 : 0;
}

double quantap_display_vsync_wait_stall_deadline(
    double lastTickHostTime,
    double nowHostTime,
    double preferredHertz) {
    const double hz = quantap_display_link_fallback_hertz(preferredHertz);
    const double period = hz > 0.0 ? (1.0 / hz) : (1.0 / 60.0);
    const double grace = period + period;
    if (lastTickHostTime > 0.0) return lastTickHostTime + grace;
    return nowHostTime + grace;
}

int quantap_display_vsync_wait_should_stall_tick(
    double lastTickHostTime,
    double nowHostTime,
    double preferredHertz) {
    if (!(nowHostTime > 0.0)) return 0;
    if (!(lastTickHostTime > 0.0)) return 1;
    const double deadline = quantap_display_vsync_wait_stall_deadline(
        lastTickHostTime, nowHostTime, preferredHertz);
    return nowHostTime >= deadline ? 1 : 0;
}

double quantap_display_vsync_wait_stall_tick_host_time(
    double lastTickHostTime,
    double nowHostTime,
    double preferredHertz) {
    const double hz = quantap_display_link_fallback_hertz(preferredHertz);
    const double period = hz > 0.0 ? (1.0 / hz) : (1.0 / 60.0);
    const double floorNow = nowHostTime > period ? (nowHostTime - period) : (nowHostTime > 0.0 ? nowHostTime : 0.0);
    if (lastTickHostTime > 0.0) {
        const double stepped = lastTickHostTime + period;
        return (nowHostTime - stepped > period * 1.5) ? floorNow : stepped;
    }
    return floorNow;
}

uint64_t quantap_display_vsync_wait_stall_repeat_ns(void) {
    return ~static_cast<uint64_t>(0);
}

void quantap_display_clock_note_source_change(
    int previousSource,
    int nextSource,
    double preferredHertz) {
    if (previousSource == nextSource) return;
    if (previousSource == quantapDisplayClockSourceDisplayLink) {
        quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentCPU, "meter-clock link torn down");
    }
    if (nextSource == quantapDisplayClockSourceVsyncWait) {
        const double hz = quantap_display_link_fallback_hertz(preferredHertz);
        quantap_rt_log_notef_at(
            quantapLogAmountGeneral,
            quantapLogComponentCPU,
            "meter-clock vsync-wait started at %.0f Hz",
            hz);
    }
    if (nextSource == quantapDisplayClockSourceDisplayLink &&
        previousSource == quantapDisplayClockSourceVsyncWait) {
        quantap_rt_log_notef_at(
            quantapLogAmountGeneral,
            quantapLogComponentCPU,
            "meter-clock link recreated on become-active");
    }
}

int quantap_display_clock_stop_reason(int appHidden, int allowsPaint, int onScreen) {
    if (appHidden != 0) return quantapDisplayClockStopHidden;
    if (allowsPaint == 0) return quantapDisplayClockStopScroll;
    if (onScreen == 0) return quantapDisplayClockStopOffscreen;
    return quantapDisplayClockStopNone;
}

void quantap_display_clock_note_vsync_stop(int previousSource, int nextSource, int reason) {
    if (previousSource != quantapDisplayClockSourceVsyncWait || previousSource == nextSource) return;
    quantap_rt_log_notef_at(
        quantapLogAmountGeneral,
        quantapLogComponentCPU,
        "meter-clock vsync-wait stopped reason=%s",
        stopReasonText(reason));
}

int quantap_spectrum_present_note_stall(
    double previousTarget,
    double target,
    double workSeconds,
    double preferredHertz,
    int viewCount,
    double nowSeconds) {
    const int skipped = presentSkipCount(previousTarget, target, preferredHertz);
    if (skipped == 0) return 0;
    const double lastLog = gPresentStallLastLog.load(std::memory_order_relaxed);
    if (lastLog > 0.0 && nowSeconds > 0.0 && (nowSeconds - lastLog) < 0.5) {
        return 0;
    }
    const auto intervalMs = static_cast<int>(std::llround((target - previousTarget) * 1000.0));
    const auto workMs = static_cast<int>(std::llround((workSeconds > 0.0 ? workSeconds : 0.0) * 1000.0));
    const int views = viewCount > 0 ? viewCount : 0;
    quantap_rt_log_notef_at(
        quantapLogAmountGeneral,
        quantapLogComponentCPU,
        "spectrum present stall interval=%dms skipped=%d work=%dms views=%d",
        intervalMs,
        skipped,
        workMs,
        views);
    if (nowSeconds > 0.0) gPresentStallLastLog.store(nowSeconds, std::memory_order_relaxed);
    return 1;
}

void quantap_spectrum_present_stall_reset_for_tests(void) {
    gPresentStallLastLog.store(0.0, std::memory_order_relaxed);
}

double quantap_display_link_fallback_hertz(double preferredHertz) {
    const double cap = 120.0;
    if (!(preferredHertz > 0.0)) return cap;
    return preferredHertz < cap ? preferredHertz : cap;
}

int quantap_meter_pump_should_run(int streamingOrMonitoring, int appHidden, int anyWindowVisible) {
    return (streamingOrMonitoring != 0 && appHidden == 0 && anyWindowVisible != 0) ? 1 : 0;
}

int quantap_spectrum_plot_presents_on_meter_vsync(void) { return 1; }

int quantap_fill_bar_presents_on_meter_vsync(void) { return 1; }

int quantap_fill_bar_should_paint_on_shared_vsync(
    double lastTarget,
    double target,
    double preferredHertz) {
    if (!(preferredHertz > 0.0)) return 1;
    if (!(lastTarget > 0.0) || !(target > 0.0)) return 1;
    const double minInterval = 1.0 / preferredHertz;
    return (target - lastTarget) + 1e-9 >= minInterval ? 1 : 0;
}

} // extern "C"
