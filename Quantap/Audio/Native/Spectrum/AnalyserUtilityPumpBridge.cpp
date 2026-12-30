#include "AnalyserUtilityGatherBridge.h"
#include <memory>
#include "AnalyserUtilityGatherBridgeInternal.hpp"
#include "DACDeadline.h"
#include "MeterSyntheticBridge.h"
#include "QuantapNow.h"
#include "SerialQueueDispatch.hpp"
#include "SharedMeterBufferBridge.h"
#include "VUMeterPeakDelay.h"
#include "SpectrumPumpExecuteBridge.h"
#include "SpectrumPumpExecuteBridgeInternal.hpp"
#include "SpectrumPumpPublishBridgeInternal.hpp"

#include <cmath>
#include <time.h>
#include <cstring>

namespace VUMeterGather {

inline void gatherTick(QuantapVUMeterGatherTickIn* inOut) {
    if (inOut == nullptr || inOut->store == nullptr) {
        return;
    }
    if (inOut->captureRingMeter != nullptr) {
        float l = 0;
        float r = 0;
        quantap_pcm_ring_meter_take_ingest(inOut->captureRingMeter, &l, &r);
    }
    const int dspOn = inOut->dspOn != 0;
    const float dspInputL = dspOn ? quantap_dsp_meter_magnitude(inOut->dspPeakL) : 0.0f;
    const float dspInputR = dspOn ? quantap_dsp_meter_magnitude(inOut->dspPeakR) : 0.0f;
    float httpL = 0;
    float httpR = 0;
    if (inOut->httpRingMeter != nullptr) {
        quantap_pcm_ring_meter_take_display(inOut->httpRingMeter, &httpL, &httpR);
    }
    float rxL = 0;
    float rxR = 0;
    if (inOut->playRingMeter != nullptr) {
        quantap_pcm_ring_meter_take_ingest(inOut->playRingMeter, &rxL, &rxR);
    }
    float dacL = 0;
    float dacR = 0;
    const bool dacLive = inOut->dacDeadline != nullptr && quantap_dac_deadline_hal_live(inOut->dacDeadline) != 0;
    if (dacLive) {
        quantap_dac_deadline_take_peaks(inOut->dacDeadline, &dacL, &dacR);
    } else if (inOut->dacFallbackMeter != nullptr) {
        quantap_pcm_ring_meter_take_display(inOut->dacFallbackMeter, &dacL, &dacR);
    }
    QuantapVUMeterTickInputs tick{};
    uint64_t delayNs = 0;
    int dacStatusReason = -1;
    if (dspOn && inOut->dacDeadline != nullptr) {
        QuantapDACStatus status{};
        if (quantap_dac_deadline_status(inOut->dacDeadline, &status) != 0) {
            dacStatusReason = status.reason;
            if (status.sampleRate > 0.0) {
                int lag = 0;
                if (status.availFrames >= 0) {
                    lag = status.availFrames;
                } else if (status.leadFrames > 0) {
                    lag = status.leadFrames;
                }
                delayNs = quantap_vu_meter_peak_delay_ns(lag, status.sampleRate);
            }
        }
    }
    const uint64_t nowNs = quantap_now_ns();
    float delayedL = 0.0f;
    float delayedR = 0.0f;
    quantap_vu_meter_store_align_dsp(
        inOut->store,
        nowNs,
        delayNs,
        dspOn,
        dspInputL,
        dspInputR,
        &delayedL,
        &delayedR);
    const float gainInL = inOut->dspOutGainActive != 0 ? inOut->dspOutGainL : 1.0f;
    const float gainInR = inOut->dspOutGainActive != 0 ? inOut->dspOutGainR : 1.0f;
    float delayedGainL = 1.0f;
    float delayedGainR = 1.0f;
    alignOutGain(
        inOut->store,
        nowNs,
        delayNs,
        dspOn,
        gainInL,
        gainInR,
        &delayedGainL,
        &delayedGainR);
    if (dacLive && dspOn != 0 && (delayedGainL < 0.9999f || delayedGainR < 0.9999f)) {
        // Egress ring peaks are post-dspBlockApplyOutGainRT; restore pre-volume level for the DAC VU meter.
        auto restorePreVol = [dacStatusReason](float dacPeak, float gain, float fallbackDSP) -> float {
            if (gain >= 0.9999f) {
                return dacPeak;
            }
            if (gain >= 1e-4f) {
                return std::min(1.0f, dacPeak / gain);
            }
            return dacStatusReason == quantapDACStatusPlayed ? fallbackDSP : 0.0f;
        };
        dacL = restorePreVol(dacL, delayedGainL, delayedL);
        dacR = restorePreVol(dacR, delayedGainR, delayedR);
    }

    tick.tapL = inOut->rawTapL;
    tick.tapR = inOut->rawTapR;
    tick.dspOn = dspOn ? 1 : 0;
    tick.dspInputL = delayedL;
    tick.dspInputR = delayedR;
    tick.httpTxL = httpL;
    tick.httpTxR = httpR;
    tick.httpRxL = rxL;
    tick.httpRxR = rxR;
    tick.dacL = dacL;
    tick.dacR = dacR;
    tick.fill = inOut->fill;
    tick.seconds = inOut->seconds;
    tick.holding = inOut->holding;
    tick.delayDSPOn = inOut->delayDSPOn;
    tick.delayTapFrames = inOut->delayTapFrames;
    tick.delayCompareFrames = inOut->delayCompareFrames;
    tick.delayMultiplier = inOut->delayMultiplier;
    quantap_vu_meter_store_display_tick(inOut->store, &tick);
}

} // namespace VUMeterGather

namespace {

constexpr const char* kVUQueueLabel = "com.quantap.meters";
constexpr const char* kSpectrumQueueLabel = "com.quantap.spectrum";

uint64_t cadenceIntervalNs(void) {
    const double hz = quantap_spectrum_pump_cadence_hz();
    const double seconds = hz > 0.0 ? 1.0 / hz : 1.0 / 120.0;
    return static_cast<uint64_t>(seconds * static_cast<double>(NSEC_PER_SEC));
}

constexpr int kScratchFloats = quantapSpectrumGatherMaxScratchFloats;

} // namespace

struct QuantapAnalyserUtilityPump {
    quantap::support::SerialRepeatingTimer vuTimer;
    quantap::support::SerialRepeatingTimer spectrumTimer;
};

extern "C" {

QuantapAnalyserUtilityPump* quantap_analyser_utility_pump_create(void) {
    return std::make_unique<QuantapAnalyserUtilityPump>().release();
}

void quantap_analyser_utility_pump_destroy(QuantapAnalyserUtilityPump* pump) {
    auto owned = std::unique_ptr<QuantapAnalyserUtilityPump>(pump);
}

void quantap_analyser_utility_pump_set_tap_vu_tick(
    QuantapAnalyserUtilityPump* pump,
    QuantapAnalyserUtilityTickFn fn,
    void* context) {
    if (pump != nullptr) {
        pump->vuTimer.setCallback(fn, context);
    }
}

void quantap_analyser_utility_pump_set_spectrum_tick(
    QuantapAnalyserUtilityPump* pump,
    QuantapAnalyserUtilityTickFn fn,
    void* context) {
    if (pump != nullptr) {
        pump->spectrumTimer.setCallback(fn, context);
    }
}

void quantap_analyser_utility_pump_start_tap_vu(
    QuantapAnalyserUtilityPump* pump, dispatch_queue_t queue) {
    if (pump != nullptr) {
        pump->vuTimer.start(queue, 0, cadenceIntervalNs(), 1 * NSEC_PER_MSEC, true);
    }
}

void quantap_analyser_utility_pump_stop_tap_vu(QuantapAnalyserUtilityPump* pump) {
    if (pump != nullptr) {
        pump->vuTimer.stop();
    }
}

void quantap_analyser_utility_pump_start_spectrum(
    QuantapAnalyserUtilityPump* pump, dispatch_queue_t queue) {
    if (pump != nullptr) {
        pump->spectrumTimer.start(queue, 0, cadenceIntervalNs(), 1 * NSEC_PER_MSEC, true);
    }
}

void quantap_analyser_utility_pump_stop_spectrum(QuantapAnalyserUtilityPump* pump) {
    if (pump != nullptr) {
        pump->spectrumTimer.stop();
    }
}

double quantap_analyser_utility_pump_cadence_hz(void) {
    return quantap_spectrum_pump_cadence_hz();
}

const char* quantap_analyser_utility_pump_vu_queue_label(void) {
    return kVUQueueLabel;
}

const char* quantap_analyser_utility_pump_spectrum_queue_label(void) {
    return kSpectrumQueueLabel;
}

void quantap_vu_meter_gather_tick(QuantapVUMeterGatherTickIn* inOut) {
    VUMeterGather::gatherTick(inOut);
}

float* quantap_spectrum_pump_context_utility_scratch(
    QuantapSpectrumPumpContext* ctx, int scratchID) {
    SpectrumPumpGatherState* state = SpectrumPumpExecute::gatherAt(ctx);
    if (state == nullptr || scratchID < 0 || scratchID >= quantapSpectrumGatherScratchCount) {
        return nullptr;
    }
    return state->scratch[scratchID].data();
}

void quantap_spectrum_pump_context_utility_tick(
    QuantapSpectrumPumpContext* ctx,
    const QuantapSpectrumPumpUtilityTickIn* in,
    QuantapSpectrumPumpUtilityTickOut* out) {
    if (out != nullptr) {
        std::memset(out, 0, sizeof(*out));
    }
    if (ctx == nullptr || in == nullptr || out == nullptr) {
        return;
    }
    SpectrumPumpGatherState* state = SpectrumPumpExecute::gatherAt(ctx);
    if (state == nullptr) {
        return;
    }
    if (in->runsFFT == 0) {
        out->idle = 1;
        return;
    }

    SpectrumPumpGather::HopGates gates{};
    if (SpectrumPumpGather::hopGatesDecide(in, state, &gates, &out->gates) == 0) {
        out->idle = 1;
        return;
    }

    SpectrumPumpGather::HopBuild build{};
    using AppendFn = void (*)(
        const SpectrumPumpGather::HopGates&, SpectrumPumpGatherState*, SpectrumPumpGather::HopBuild*);
    constexpr AppendFn kAppends[] = {
        SpectrumPumpGather::appendShapedHop,
        SpectrumPumpGather::appendDSPHop,
        SpectrumPumpGather::appendTapHop,
        SpectrumPumpGather::appendCompareHop,
        SpectrumPumpGather::appendHoldHop,
        SpectrumPumpGather::appendToneHop,
        SpectrumPumpGather::appendSoloHop,
    };
    for (AppendFn append : kAppends) {
        append(gates, state, &build);
        if (build.overrun != 0) {
            // A lane fell off its ring: every cursor was reset together, so
            // publish nothing and restart all lanes aligned next tick.
            build.hopCount = 0;
            break;
        }
    }

    SpectrumPumpGather::fillTickOut(state, build, out);
    if (build.overrun != 0) {
        out->idle = 1;
    }
}

void quantap_spectrum_pump_context_utility_reset(QuantapSpectrumPumpContext* ctx) {
    SpectrumPumpGatherState* state = SpectrumPumpExecute::gatherAt(ctx);
    if (state == nullptr) {
        return;
    }
    state->resetCursors(static_cast<size_t>(kScratchFloats));
    quantap_spectrum_pump_context_execute_reset(ctx);
}
} // extern "C"
