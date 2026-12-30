#include "SharedMeterBufferBridge.h"
#include "AnalyserUtilityGatherBridgeInternal.hpp"
#include <memory>
#include "VUMeterPeakDelay.h"

#include "SharedBufferTryLock.hpp"
#include "UnfairLock.hpp"

#include <cstring>
struct QuantapVUMeterStore {
    quantap::support::UnfairLock lock;
    quantap::support::UnfairLock dspDelayLock;
    quantapSharedBuffer::TryPublishSlot<QuantapVUMeterFrame> frame;
    quantapSharedBuffer::AtomicSeqlockSlot<QuantapVUMeterFrame> lastDisplay;
    quantapSharedBuffer::TryPublishSlot<QuantapDelayFrameSnap> delay;
    // Max of every frame published since the last display take (guarded by `lock`).
    QuantapVUMeterFrame peak{};
    bool peakArmed = false;
    QuantapVUMeterPeakDelay dspPeakDelay{};
    QuantapVUMeterPeakDelay dspOutGainDelay{};
};

namespace {

QuantapVUMeterLane silentLane() {
    return QuantapVUMeterLane{0, 0, 0, 0};
}

float peakOf(float have, float next) {
    return next > have ? next : have;
}

QuantapVUMeterLane mergeLane(QuantapVUMeterLane have, QuantapVUMeterLane next) {
    return QuantapVUMeterLane{
        peakOf(have.l, next.l),
        peakOf(have.r, next.r),
        peakOf(have.holdL, next.holdL),
        peakOf(have.holdR, next.holdR),
    };
}

/// Lanes keep their max; fill, seconds and holding take the newest frame.
QuantapVUMeterFrame mergeFrame(const QuantapVUMeterFrame& have, const QuantapVUMeterFrame& next) {
    QuantapVUMeterFrame out = next;
    out.tap = mergeLane(have.tap, next.tap);
    out.dsp = mergeLane(have.dsp, next.dsp);
    out.httpTx = mergeLane(have.httpTx, next.httpTx);
    out.httpRx = mergeLane(have.httpRx, next.httpRx);
    out.dac = mergeLane(have.dac, next.dac);
    return out;
}

} // namespace

extern "C" {

QuantapVUMeterFrame quantap_vu_meter_frame_silent(void) {
    QuantapVUMeterFrame f{};
    f.tap = silentLane();
    f.dsp = silentLane();
    f.httpTx = silentLane();
    f.httpRx = silentLane();
    f.dac = silentLane();
    f.fill = 0;
    f.seconds = 0;
    f.holding = 0;
    return f;
}

QuantapDelayFrameSnap quantap_vu_meter_delay_idle(void) {
    return QuantapDelayFrameSnap{0, 0, 0, 0};
}

QuantapVUMeterStore* quantap_vu_meter_store_create(void) {
    auto s = std::make_unique<QuantapVUMeterStore>();
    const QuantapVUMeterFrame silent = quantap_vu_meter_frame_silent();
    s->frame.seed(silent);
    s->lastDisplay.store(silent);
    const QuantapDelayFrameSnap idle = quantap_vu_meter_delay_idle();
    s->delay.seed(idle);
    return s.release();
}

void quantap_vu_meter_store_destroy(QuantapVUMeterStore* store) {
    auto owned = std::unique_ptr<QuantapVUMeterStore>(store);
}

void quantap_vu_meter_store_reset(QuantapVUMeterStore* store) {
    if (store == nullptr) {
        return;
    }
    const QuantapVUMeterFrame silent = quantap_vu_meter_frame_silent();
    const QuantapDelayFrameSnap idle = quantap_vu_meter_delay_idle();
    {
        quantap::support::UnfairLockGuard guard(store->lock);
        store->peakArmed = false;
        store->peak = silent;
        store->frame.seed(silent);
        store->lastDisplay.store(silent);
        store->delay.seed(idle);
    }
    {
        quantap::support::UnfairLockGuard delayGuard(store->dspDelayLock);
        quantap_vu_meter_peak_delay_reset(&store->dspPeakDelay);
        quantap_vu_meter_peak_delay_reset(&store->dspOutGainDelay);
    }
}

void quantap_vu_meter_store_publish(
    QuantapVUMeterStore* store, const QuantapVUMeterFrame* frame) {
    if (store == nullptr || frame == nullptr) {
        return;
    }
    // Drop the publish on contention; the cost is UI stutter only.
    if (!store->lock.tryLock()) {
        return;
    }
    store->frame.live = *frame;
    store->frame.cached.store(*frame);
    store->peak = store->peakArmed ? mergeFrame(store->peak, *frame) : *frame;
    store->peakArmed = true;
    store->lock.unlock();
}

void quantap_vu_meter_store_take_display(
    QuantapVUMeterStore* store, QuantapVUMeterFrame* out) {
    if (out == nullptr) {
        return;
    }
    if (store == nullptr) {
        *out = quantap_vu_meter_frame_silent();
        return;
    }
    if (!store->lock.tryLock()) {
        if (!store->lastDisplay.load(*out)) {
            *out = quantap_vu_meter_frame_silent();
        }
        return;
    }
    *out = store->peakArmed ? store->peak : store->frame.live;
    store->peakArmed = false;
    store->lastDisplay.store(*out);
    store->lock.unlock();
}

void quantap_vu_meter_store_snapshot(
    QuantapVUMeterStore* store, QuantapVUMeterFrame* out) {
    if (out == nullptr) {
        return;
    }
    if (store == nullptr) {
        *out = quantap_vu_meter_frame_silent();
        return;
    }
    store->frame.trySnapshot(store->lock, *out, quantap_vu_meter_frame_silent());
}

void quantap_vu_meter_store_publish_delay(
    QuantapVUMeterStore* store, const QuantapDelayFrameSnap* snap) {
    if (store == nullptr || snap == nullptr) {
        return;
    }
    store->delay.tryPublish(store->lock, *snap);
}

void quantap_vu_meter_store_snapshot_delay(
    QuantapVUMeterStore* store, QuantapDelayFrameSnap* out) {
    if (out == nullptr) {
        return;
    }
    if (store == nullptr) {
        *out = quantap_vu_meter_delay_idle();
        return;
    }
    store->delay.trySnapshot(store->lock, *out, quantap_vu_meter_delay_idle());
}

} // extern "C"

#include "MeterSyntheticBridge.h"

namespace {

QuantapVUMeterLane instantLane(float l, float r) {
    return QuantapVUMeterLane{l, r, l, r};
}

QuantapVUMeterLane dspLane(const QuantapVUMeterTickInputs* in) {
    const QuantapMeterPeaks peaks = quantap_dsp_meter_lane(in->dspOn, in->dspInputL, in->dspInputR);
    return instantLane(peaks.l, peaks.r);
}

} // namespace

extern "C" {

void quantap_vu_meter_store_align_dsp(
    QuantapVUMeterStore* store,
    uint64_t nowNs,
    uint64_t delayNs,
    int dspOn,
    float inL,
    float inR,
    float* outL,
    float* outR) {
    float delayedL = 0.0f;
    float delayedR = 0.0f;
    if (store != nullptr) {
        quantap::support::UnfairLockGuard delayGuard(store->dspDelayLock);
        if (!dspOn) {
            quantap_vu_meter_peak_delay_reset(&store->dspPeakDelay);
        } else {
            const uint64_t slewed = quantap_vu_meter_peak_delay_slew(
                &store->dspPeakDelay, nowNs, delayNs);
            quantap_vu_meter_peak_delay_push(&store->dspPeakDelay, nowNs, inL, inR);
            quantap_vu_meter_peak_delay_read(
                &store->dspPeakDelay, nowNs, slewed, &delayedL, &delayedR);
        }
    }
    if (outL) {
        *outL = delayedL;
    }
    if (outR) {
        *outR = delayedR;
    }
}

} // extern "C"

namespace VUMeterGather {

void alignOutGain(
    QuantapVUMeterStore* store,
    uint64_t nowNs,
    uint64_t delayNs,
    int active,
    float inL,
    float inR,
    float* outL,
    float* outR) {
    float delayedL = 1.0f;
    float delayedR = 1.0f;
    if (store != nullptr) {
        quantap::support::UnfairLockGuard delayGuard(store->dspDelayLock);
        if (!active) {
            quantap_vu_meter_peak_delay_reset(&store->dspOutGainDelay);
        } else {
            const uint64_t slewed = quantap_vu_meter_peak_delay_slew(
                &store->dspOutGainDelay, nowNs, delayNs);
            quantap_vu_meter_peak_delay_push(&store->dspOutGainDelay, nowNs, inL, inR);
            quantap_vu_meter_peak_delay_read(
                &store->dspOutGainDelay, nowNs, slewed, &delayedL, &delayedR);
            if (store->dspOutGainDelay.held == 0) {
                delayedL = inL;
                delayedR = inR;
            }
        }
    }
    if (outL) {
        *outL = delayedL;
    }
    if (outR) {
        *outR = delayedR;
    }
}

} // namespace VUMeterGather

extern "C" {

void quantap_vu_meter_store_display_tick(
    QuantapVUMeterStore* store, const QuantapVUMeterTickInputs* inputs) {
    if (store == nullptr || inputs == nullptr) {
        return;
    }

    QuantapVUMeterFrame frame = quantap_vu_meter_frame_silent();
    frame.tap = instantLane(inputs->tapL, inputs->tapR);
    frame.dsp = dspLane(inputs);
    frame.httpTx = instantLane(inputs->httpTxL, inputs->httpTxR);
    frame.httpRx = instantLane(inputs->httpRxL, inputs->httpRxR);
    frame.dac = instantLane(inputs->dacL, inputs->dacR);
    frame.fill = inputs->fill;
    frame.seconds = inputs->seconds;
    frame.holding = inputs->holding;
    QuantapDelayFrameSnap delay{};
    delay.dspOn = inputs->delayDSPOn;
    delay.tapFrames = inputs->delayTapFrames;
    delay.compareFrames = inputs->delayCompareFrames;
    delay.multiplier = inputs->delayMultiplier;
    if (store->lock.tryLock()) {
        store->frame.seed(frame);
        store->peak = store->peakArmed ? mergeFrame(store->peak, frame) : frame;
        store->peakArmed = true;
        store->delay.seed(delay);
        store->lock.unlock();
    }
}

} // extern "C"
