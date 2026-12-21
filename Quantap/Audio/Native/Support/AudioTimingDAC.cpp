#include "AudioTimingAcc.hpp"
#include "AudioTimingDoor.h"
#include "HALPropertyDoor.h"
#include "LivePipelineDoor.h"
#include "QuantapRTLog.h"
#include "QuiescedGlobal.hpp"
#include "TapPathHandoff.h"

#include <CoreAudio/AudioHardware.h>
#include <algorithm>
#include <atomic>
#include "SerialQueueSources.hpp"

#include <dispatch/dispatch.h>
#include <os/log.h>
#include <os/signpost.h>

namespace {

const os_log_t gSignpostLog = []() {
    os_log_t log = os_log_create("com.quantap.audio", OS_LOG_CATEGORY_POINTS_OF_INTEREST);
    // Warm up libsystem_trace's preference watcher off-RT so os_signpost_enabled never allocates on audio threads.
    (void)os_signpost_enabled(log);
    return log;
}();

bool signpostEnabled() QUANTAP_RT {
#if defined(QUANTAP_NATIVE_RTSAN_BUILD)
    return false;
#else
    return os_signpost_enabled(gSignpostLog);
#endif
}

struct AudioTimingDACState {
    std::atomic<int> firFrames{-1};
    std::atomic<int> firMultiplier{1};
    std::atomic<int> limiterFrames{-1};
    std::atomic<int> deviceFrames{-1};
    std::atomic<int> deviceSafetyFrames{0};
    std::atomic<double> graphHz{0};
    std::atomic<double> deviceHz{0};
    std::atomic<uint64_t> tapOverloads{0};
    std::atomic<uint64_t> dacOverloads{0};
    std::atomic<uint64_t> renderUnderruns{0};
    std::atomic<uint64_t> abnormalStops{0};
    quantap::support::QuiescedGlobal<const QuantapTapHandoff> boundHandoff;
    std::atomic<uint64_t> tapDropsBaseline{0};
};

AudioTimingDACState gTiming;

uint64_t currentTapDrops(void) {
    uint64_t raw = 0;
    gTiming.boundHandoff.withBorrowed([&](const QuantapTapHandoff* h) {
        raw = quantap_tap_handoff_dropped(h);
    });
    const uint64_t base = gTiming.tapDropsBaseline.load(std::memory_order_relaxed);
    return raw >= base ? raw - base : raw;
}

QuantapHALHealthListenerStore gHealth{};
AudioObjectPropertyListenerBlock gTapBlock = nullptr;
AudioObjectPropertyListenerBlock gDACBlock = nullptr;

dispatch_queue_t healthQueue() {
    static quantap::support::OwnedSerialQueue queue("quantap.timing.health");
    return queue.get();
}

void ensureHealth(void) {
    static dispatch_once_t once = 0;
    dispatch_once(&once, ^{
      quantap_hal_health_listener_store_clear(&gHealth);
      gTapBlock = ^(UInt32 n, const AudioObjectPropertyAddress* addrs) {
        if (addrs == nullptr) return;
        for (UInt32 i = 0; i < n; ++i) quantap_timing_health_event(addrs[i].mSelector, 1);
      };
      gDACBlock = ^(UInt32 n, const AudioObjectPropertyAddress* addrs) {
        if (addrs == nullptr) return;
        for (UInt32 i = 0; i < n; ++i) quantap_timing_health_event(addrs[i].mSelector, 0);
      };
    });
}

void fillFixed(QuantapTimingRow* row, int stage, int thread, double ms) {
    row->stage = stage;
    row->thread = thread;
    row->present = 1;
    row->latMs = ms;
    row->latMinMs = ms;
    row->latMaxMs = ms;
}

double hzOr(double a, double b) { return a > 0.0 ? a : b; }

} // namespace

void QuantapTimingAcc::reset() QUANTAP_RT {
    winStartNs = 0;
    periodNs = 0;
    threadSessMaxNs = 0;
    starve0 = 0;
    starveNow = 0;
    lastBlockNs = 0;
    xfeedPresent = 0;
    blockFrames = 0;
    armed = 0;
    seenSessReset = sessResetEpoch.load(std::memory_order_relaxed);
    zeroWindow();
    for (int i = 0; i < kTStCount; ++i) sessMaxNs[i] = 0;
    seq.fetch_add(1, std::memory_order_relaxed);
    std::atomic_thread_fence(std::memory_order_release);
    pWinStartNs.store(0, std::memory_order_relaxed);
    pPeriodNs.store(0, std::memory_order_relaxed);
    pPublishedAtNs.store(0, std::memory_order_relaxed);
    pCalls.store(0, std::memory_order_relaxed);
    pOverBudget.store(0, std::memory_order_relaxed);
    for (int i = 0; i < kTStCount; ++i) {
        pSumNs[i].store(0, std::memory_order_relaxed);
        pMaxNs[i].store(0, std::memory_order_relaxed);
        pSessMaxNs[i].store(0, std::memory_order_relaxed);
    }
    pThreadSumNs.store(0, std::memory_order_relaxed);
    pThreadMaxNs.store(0, std::memory_order_relaxed);
    pThreadSessMaxNs.store(0, std::memory_order_relaxed);
    pQSum.store(0, std::memory_order_relaxed);
    pQMin.store(0, std::memory_order_relaxed);
    pQMax.store(0, std::memory_order_relaxed);
    pStarveDelta.store(0, std::memory_order_relaxed);
    pXfeedPresent.store(0, std::memory_order_relaxed);
    pBlockFrames.store(0, std::memory_order_relaxed);
    pHaveQ.store(0, std::memory_order_relaxed);
    pSessResetEpoch.store(seenSessReset, std::memory_order_relaxed);
    pLive.store(0, std::memory_order_relaxed);
    seq.fetch_add(1, std::memory_order_release);
}

void quantap_timing_reset_side(void) {
    gTiming.firFrames.store(-1, std::memory_order_relaxed);
    gTiming.firMultiplier.store(1, std::memory_order_relaxed);
    gTiming.limiterFrames.store(-1, std::memory_order_relaxed);
    gTiming.deviceFrames.store(-1, std::memory_order_relaxed);
    gTiming.deviceSafetyFrames.store(0, std::memory_order_relaxed);
    gTiming.graphHz.store(0, std::memory_order_relaxed);
    gTiming.deviceHz.store(0, std::memory_order_relaxed);
    gTiming.tapOverloads.store(0, std::memory_order_relaxed);
    gTiming.dacOverloads.store(0, std::memory_order_relaxed);
    gTiming.renderUnderruns.store(0, std::memory_order_relaxed);
    gTiming.abnormalStops.store(0, std::memory_order_relaxed);
    gTiming.boundHandoff.clearAndWait();
    gTiming.tapDropsBaseline.store(0, std::memory_order_relaxed);
}

void quantap_timing_bind_handoff(const QuantapTapHandoff* handoff) {
    gTiming.tapDropsBaseline.store(0, std::memory_order_relaxed);
    gTiming.boundHandoff.replaceAndWait(handoff);
}

void quantap_timing_reset_health_peaks(void) {
    gTiming.tapOverloads.store(0, std::memory_order_relaxed);
    gTiming.dacOverloads.store(0, std::memory_order_relaxed);
    gTiming.renderUnderruns.store(0, std::memory_order_relaxed);
    gTiming.abnormalStops.store(0, std::memory_order_relaxed);
    uint64_t dropped = 0;
    gTiming.boundHandoff.withBorrowed([&](const QuantapTapHandoff* h) {
        dropped = quantap_tap_handoff_dropped(h);
    });
    gTiming.tapDropsBaseline.store(dropped, std::memory_order_relaxed);
}

void quantap_timing_set_dsp_graph(const QuantapDSPLiveGraph* graph) {
    if (graph == nullptr) {
        gTiming.firFrames.store(-1, std::memory_order_relaxed);
        gTiming.firMultiplier.store(1, std::memory_order_relaxed);
        gTiming.limiterFrames.store(-1, std::memory_order_relaxed);
        gTiming.graphHz.store(0, std::memory_order_relaxed);
        return;
    }
    QuantapDSPLiveGraphInfo info{};
    quantap_dsp_live_graph_read(graph, &info);
    // The peak index counts output (×L) samples; the row divides by L before the Source rate.
    gTiming.firMultiplier.store(std::max(info.snap.multiplier, 1), std::memory_order_relaxed);
    gTiming.firFrames.store(quantap_dsp_live_graph_peak_index(graph), std::memory_order_relaxed);
    gTiming.limiterFrames.store(quantap_dsp_live_graph_look_ahead_tap_frames(graph), std::memory_order_relaxed);
    gTiming.graphHz.store(info.sampleRate, std::memory_order_relaxed);
}

void quantap_timing_set_device_latency(int frames, int safetyFrames, double dacHz) {
    gTiming.deviceFrames.store(frames, std::memory_order_relaxed);
    gTiming.deviceSafetyFrames.store(frames >= 0 && safetyFrames > 0 ? safetyFrames : 0, std::memory_order_relaxed);
    gTiming.deviceHz.store(dacHz, std::memory_order_relaxed);
}

double quantap_timing_device_safety_ms(double dacHz) {
    const int safety = gTiming.deviceSafetyFrames.load(std::memory_order_relaxed);
    if (safety <= 0 || !(dacHz > 0.0)) return 0.0;
    return ((double)safety / dacHz) * 1000.0;
}

void quantap_signpost_tap_begin(void) QUANTAP_RT {
    if (signpostEnabled()) {
        os_signpost_interval_begin(gSignpostLog, OS_SIGNPOST_ID_EXCLUSIVE, "TAP_IOProc");
    }
}

void quantap_signpost_tap_end(void) QUANTAP_RT {
    if (signpostEnabled()) {
        os_signpost_interval_end(gSignpostLog, OS_SIGNPOST_ID_EXCLUSIVE, "TAP_IOProc");
    }
}

void quantap_signpost_dsp_begin(void) QUANTAP_RT {
    if (signpostEnabled()) {
        os_signpost_interval_begin(gSignpostLog, OS_SIGNPOST_ID_EXCLUSIVE, "DSP_Block");
    }
}

void quantap_signpost_dsp_end(void) QUANTAP_RT {
    if (signpostEnabled()) {
        os_signpost_interval_end(gSignpostLog, OS_SIGNPOST_ID_EXCLUSIVE, "DSP_Block");
    }
}

void quantap_signpost_dac_begin(void) QUANTAP_RT {
    if (signpostEnabled()) {
        os_signpost_interval_begin(gSignpostLog, OS_SIGNPOST_ID_EXCLUSIVE, "DAC_Render");
    }
}

void quantap_signpost_dac_end(void) QUANTAP_RT {
    if (signpostEnabled()) {
        os_signpost_interval_end(gSignpostLog, OS_SIGNPOST_ID_EXCLUSIVE, "DAC_Render");
    }
}

void quantap_signpost_event_underrun(void) QUANTAP_RT {
    if (signpostEnabled()) {
        os_signpost_event_emit(gSignpostLog, OS_SIGNPOST_ID_EXCLUSIVE, "DAC_Underrun");
    }
}

void quantap_signpost_event_overload(int tap) QUANTAP_RT {
    if (signpostEnabled()) {
        if (tap != 0) {
            os_signpost_event_emit(gSignpostLog, OS_SIGNPOST_ID_EXCLUSIVE, "TAP_Overload");
        } else {
            os_signpost_event_emit(gSignpostLog, OS_SIGNPOST_ID_EXCLUSIVE, "DAC_Overload");
        }
    }
}

void quantap_timing_note_skip(int tap) QUANTAP_RT {
    (tap != 0 ? gTiming.tapOverloads : gTiming.dacOverloads).fetch_add(1, std::memory_order_relaxed);
    quantap_signpost_event_overload(tap);
}

void quantap_timing_note_underrun(void) QUANTAP_RT {
    gTiming.renderUnderruns.fetch_add(1, std::memory_order_relaxed);
    quantap_signpost_event_underrun();
}

void quantap_timing_health_event(uint32_t selector, int tap) {
    if (selector == kAudioDeviceProcessorOverload) {
        quantap_timing_note_skip(tap);
        const uint64_t count =
            (tap != 0 ? gTiming.tapOverloads : gTiming.dacOverloads).load(std::memory_order_relaxed);
        quantap_rt_log_notef_at(
            quantapLogAmountGeneral,
            tap != 0 ? quantapLogComponentSource : quantapLogComponentDAC,
            "%s overload count=%llu",
            tap != 0 ? "tap" : "dac",
            (unsigned long long)count);
        return;
    }
    if (selector == kAudioDevicePropertyIOStoppedAbnormally) {
        const uint64_t count = gTiming.abnormalStops.fetch_add(1, std::memory_order_relaxed) + 1;
        quantap_rt_log_notef_at(
            quantapLogAmountGeneral,
            tap != 0 ? quantapLogComponentSource : quantapLogComponentDAC,
            "%s io stopped abnormally count=%llu",
            tap != 0 ? "tap" : "dac",
            (unsigned long long)count);
    }
}

void quantap_timing_copy_health(QuantapTimingHealthCounts* out) {
    if (out == nullptr) return;
    out->tapOverloads = gTiming.tapOverloads.load(std::memory_order_relaxed);
    out->dacOverloads = gTiming.dacOverloads.load(std::memory_order_relaxed);
    out->renderUnderruns = gTiming.renderUnderruns.load(std::memory_order_relaxed);
    out->abnormalStops = gTiming.abnormalStops.load(std::memory_order_relaxed);
    out->tapDrops = currentTapDrops();
}

void quantap_timing_health_listen(uint32_t id, int tap) {
    if (id == 0) return;
    ensureHealth();
    AudioObjectPropertyListenerBlock block = tap != 0 ? gTapBlock : gDACBlock;
    (void)quantap_hal_health_listener_listen(
        &gHealth, id, kAudioDeviceProcessorOverload, tap, healthQueue(), block);
    (void)quantap_hal_health_listener_listen(
        &gHealth, id, kAudioDevicePropertyIOStoppedAbnormally, tap, healthQueue(), block);
}

void quantap_timing_health_detach(uint32_t id) {
    if (id == 0 || gTapBlock == nullptr) return;
    quantap_hal_health_listener_detach(&gHealth, id, healthQueue(), gTapBlock, gDACBlock);
}

void quantap_timing_health_detach_all(void) {
    if (gTapBlock == nullptr) return;
    quantap_hal_health_listener_detach_all(&gHealth, healthQueue(), gTapBlock, gDACBlock);
}

void quantap_timing_apply_health(QuantapTimingTable* out) {
    if (out == nullptr) return;
    out->skips = gTiming.tapOverloads.load(std::memory_order_relaxed) + gTiming.dacOverloads.load(std::memory_order_relaxed);
    out->underruns = gTiming.renderUnderruns.load(std::memory_order_relaxed) + gTiming.abnormalStops.load(std::memory_order_relaxed);
    out->tapDrops = currentTapDrops();
}

void quantap_timing_fill_fixed_latency(QuantapTimingTable* out) {
    if (out == nullptr) return;
    const int fir = gTiming.firFrames.load(std::memory_order_relaxed);
    const int limiter = gTiming.limiterFrames.load(std::memory_order_relaxed);
    const int device = gTiming.deviceFrames.load(std::memory_order_relaxed);
    const double tapHz = hzOr(out->tapHz, gTiming.graphHz.load(std::memory_order_relaxed));
    const double dacHz = hzOr(out->dacHz, gTiming.deviceHz.load(std::memory_order_relaxed));
    if (fir >= 0 && tapHz > 0.0) {
        const double firHz = tapHz * (double)gTiming.firMultiplier.load(std::memory_order_relaxed);
        fillFixed(&out->rows[kTStFIR], kTStFIR, kTThDSP, ((double)fir / firHz) * 1000.0);
    }
    if (limiter >= 0 && tapHz > 0.0) {
        fillFixed(&out->rows[kTStLimiter], kTStLimiter, kTThDSP, ((double)limiter / tapHz) * 1000.0);
    }
    if (device >= 0 && dacHz > 0.0) {
        fillFixed(&out->rows[kTStDevice], kTStDevice, kTThDAC, ((double)device / dacHz) * 1000.0);
        if (out->dacHz <= 0.0) out->dacHz = dacHz;
    }
    if (tapHz > 0.0 && out->tapHz <= 0.0) out->tapHz = tapHz;
}
