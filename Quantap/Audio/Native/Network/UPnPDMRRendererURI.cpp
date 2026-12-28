#include "UPnPDMRRendererInternal.hpp"

#include "TextOps.hpp"
#include <memory>
#include "FixedText.hpp"
#include "SerialQueueDispatch.hpp"
#include <algorithm>
#include "AudioDeadlineShared.h"
#include "HTTPStreamMath.h"
#include "HTTPStreamPresentationBridge.h"
#include "HTTPStreamPump.h"
#include "HTTPWireBridge.h"
#include <cstring>

extern "C" {

QuantapDMRRenderer* quantap_dmr_renderer_create(dispatch_queue_t queue, QuantapDMRRendererEventFn eventFn, void* ctx) {
    auto r = std::make_unique<QuantapDMRRenderer>();
    if (queue != nullptr) {
        dispatch_retain(queue);
        quantap::support::tagSerialQueue(queue);
    }
    r->state->queue = queue;
    r->state->eventFn = eventFn;
    r->state->ctx = ctx;
    return r.release();
}

void quantap_dmr_renderer_destroy(QuantapDMRRenderer* renderer) {
    if (renderer == nullptr) return;
    QuantapDMRState* s = renderer->state.get();
    s->alive.store(false, std::memory_order_release);
    {
        std::lock_guard<std::mutex> cbGuard(s->callbackLock);
        s->eventFn = nullptr;
        s->ctx = nullptr;
    }
    quantap_dmr::stopPull(s);
    if (s->queue != nullptr && s->queue != dispatch_get_main_queue()) {
        quantap::support::drainSerialQueue(s->queue);
    }
    auto owned = std::unique_ptr<QuantapDMRRenderer>(renderer);
}

void quantap_dmr_renderer_set_frame(QuantapDMRRenderer* renderer, int bytesPerFrame, int clearCarry) {
    if (renderer == nullptr) return;
    QuantapDMRState* s = renderer->state.get();
    std::lock_guard<std::mutex> guard(s->lock);
    if (bytesPerFrame > 0) s->bytesPerFrame = bytesPerFrame;
    if (clearCarry != 0) s->carry.clear();
}

void quantap_dmr_renderer_halt(QuantapDMRRenderer* renderer) {
    if (renderer == nullptr) return;
    QuantapDMRState* s = renderer->state.get();
    {
        std::lock_guard<std::mutex> guard(s->lock);
        s->generation += 1;
        s->state = quantapDMRStateStopped;
        s->publishedState.store(quantapDMRStateStopped, std::memory_order_release);
        s->transportOk.store(1, std::memory_order_release);
        s->headerReady = false;
        s->header.clear();
        s->carry.clear();
        s->bytesReceived = 0;
        s->publishedBytes.store(0, std::memory_order_release);
        s->streamRate = s->hintRate.load(std::memory_order_relaxed);
    }
    quantap_dmr::stopPull(s);
}

int64_t quantap_dmr_renderer_bytes_received(QuantapDMRRenderer* renderer) {
    if (renderer == nullptr) return 0;
    return renderer->state->publishedBytes.load(std::memory_order_acquire);
}

int32_t quantap_dmr_renderer_state(QuantapDMRRenderer* renderer, int blocking) {
    if (renderer == nullptr) return quantapDMRStateStopped;
    QuantapDMRState* s = renderer->state.get();
    if (blocking != 0) {
        std::lock_guard<std::mutex> guard(s->lock);
        return s->state;
    }
    return s->publishedState.load(std::memory_order_acquire);
}

int32_t quantap_dmr_renderer_uri(QuantapDMRRenderer* renderer, char* out, int32_t cap) {
    if (renderer == nullptr || out == nullptr || cap <= 0) return 0;
    QuantapDMRState* s = renderer->state.get();
    std::lock_guard<std::mutex> guard(s->lock);
    const char* raw = s->hasURI ? s->uri.c_str() : "";
    const int32_t len = s->hasURI ? static_cast<int32_t>(s->uri.size()) : 0;
    copyCStr(out, static_cast<size_t>(cap), raw);
    // Bytes written, excluding the NUL. -1 when the URI does not fit.
    if (len >= cap) return -1;
    return len;
}

void quantap_dmr_renderer_set_output_device(QuantapDMRRenderer* renderer, uint32_t deviceID) {
    if (renderer == nullptr) return;
    renderer->state->outputDeviceID.store(deviceID, std::memory_order_release);
}

uint32_t quantap_dmr_renderer_output_device(QuantapDMRRenderer* renderer) {
    if (renderer == nullptr) return 0;
    return renderer->state->outputDeviceID.load(std::memory_order_acquire);
}

void quantap_dmr_renderer_set_format_hint(
    QuantapDMRRenderer* renderer, double rate, int32_t bits, int32_t channels) {
    if (renderer == nullptr) return;
    renderer->state->hintRate.store(rate, std::memory_order_relaxed);
    renderer->state->hintBits.store(bits, std::memory_order_relaxed);
    renderer->state->hintChannels.store(channels, std::memory_order_release);
    std::lock_guard<std::mutex> guard(renderer->state->lock);
    if (bits > 0) renderer->state->streamBits = bits;
    if (channels > 0) renderer->state->streamChannels = channels;
    if (rate > 0) renderer->state->streamRate = rate;
}

void quantap_dmr_renderer_format_hint(
    QuantapDMRRenderer* renderer,
    double* outRate,
    int32_t* outBits,
    int32_t* outChannels) {
    if (renderer == nullptr) {
        *outRate = kPCMMinRate;
        *outBits = 16;
        *outChannels = 2;
        return;
    }
    *outChannels = renderer->state->hintChannels.load(std::memory_order_acquire);
    *outRate = renderer->state->hintRate.load(std::memory_order_relaxed);
    *outBits = renderer->state->hintBits.load(std::memory_order_relaxed);
}

} // extern "C"
