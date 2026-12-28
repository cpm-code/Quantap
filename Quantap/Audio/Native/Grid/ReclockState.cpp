#include "MixPlaybackBridge.h"
#include "ReclockState.h"
#include "UnfairLock.hpp"

#include <memory>
#include <utility>

extern "C" {

uint64_t quantap_reclock_bump(QuantapReclockState* state) {
    if (state == nullptr) return 0;
    state->generation += 1;
    state->ingestEnabled = 0;
    if (state->phase != quantapReclockReclocking) state->phase = quantapReclockMatching;
    return state->generation;
}

int quantap_reclock_begin(QuantapReclockState* state, double targetRate, uint64_t expected) {
    if (state == nullptr || expected != state->generation) return 0;
    state->targetRate = targetRate;
    state->phase = quantapReclockReclocking;
    state->ingestEnabled = 0;
    return 1;
}

uint64_t quantap_reclock_begin_pipe(QuantapReclockState* state, double tapRate, double minRate) {
    if (state == nullptr) return 0;
    state->generation += 1;
    state->ingestEnabled = 0;
    if (tapRate >= minRate) state->targetRate = tapRate;
    state->phase = quantap_reclock_begin_phase(state->phase);
    return state->generation;
}

int quantap_reclock_mark_ready(
    QuantapReclockState* state,
    double observedRate,
    uint64_t expected,
    double minRate) {
    if (state == nullptr || expected != state->generation) return 0;
    if (!(state->targetRate >= minRate)) return 0;
    if (quantap_hal_rate_matches(observedRate, state->targetRate) == 0) return 0;
    state->phase = quantapReclockReady;
    state->ingestEnabled = 1;
    return 1;
}

int quantap_reclock_mark_unchecked(QuantapReclockState* state, uint64_t expected) {
    if (state == nullptr || expected != state->generation) return 0;
    state->phase = quantapReclockReady;
    state->ingestEnabled = 1;
    return 1;
}

int quantap_reclock_matches(const QuantapReclockState* state, double rate, double minRate) {
    if (state == nullptr) return 0;
    if (!(state->targetRate >= minRate)) return 0;
    return quantap_hal_rate_matches(rate, state->targetRate) != 0;
}

void quantap_reclock_disable_ingest(QuantapReclockState* state) {
    if (state != nullptr) state->ingestEnabled = 0;
}

void quantap_reclock_park(QuantapReclockState* state) {
    if (state == nullptr) return;
    state->ingestEnabled = 0;
    state->phase = quantapReclockMatching;
}

void quantap_reclock_set_streaming(QuantapReclockState* state, int streaming) {
    if (state != nullptr) state->streaming = streaming ? 1 : 0;
}

int quantap_reclock_ingest_on(const QuantapReclockState* state) {
    if (state == nullptr) return 0;
    return state->ingestEnabled && state->streaming;
}

int quantap_reclock_begin_phase(int current) {
    return current == quantapReclockReclocking ? quantapReclockReclocking : quantapReclockPipeRebuild;
}

int quantap_reclock_mutes_gain(int phase) {
    return phase == quantapReclockReclocking || phase == quantapReclockPipeRebuild;
}

int quantap_mix_hunt_packed_rebuild_may_run(int phase, int sessionSwitching, int holding) {
    if (sessionSwitching || holding) return 0;
    return phase == quantapReclockReady || phase == quantapReclockPipeRebuild;
}

struct QuantapReclockBox {
    quantap::support::UnfairLock lock;
    QuantapReclockState state;
    void (*onIngest)(void*, int);
    void* ingestCtx;
};

static void unlockNotify(QuantapReclockBox* box, int before) {
    const int after = quantap_reclock_ingest_on(&box->state);
    void (*fn)(void*, int) = box->onIngest;
    void* ctx = box->ingestCtx;
    box->lock.unlock();
    if (before != after && fn != nullptr) {
        fn(ctx, after);
    }
}

QuantapReclockBox* quantap_reclock_box_create(QuantapReclockIngestFn onIngest, void* ctx) {
    auto boxOwned = std::make_unique<QuantapReclockBox>();
    QuantapReclockBox* box = boxOwned.get();
    box->state = {};
    box->onIngest = onIngest;
    box->ingestCtx = ctx != nullptr ? ctx : static_cast<void*>(box);
    return boxOwned.release();
}

void quantap_reclock_box_destroy(QuantapReclockBox* box) {
    if (box == nullptr) return;
    {
        quantap::support::UnfairLockGuard guard(box->lock);
        box->onIngest = nullptr;
        box->ingestCtx = nullptr;
    }
    auto owned = std::unique_ptr<QuantapReclockBox>(box);
}

} // extern "C"

namespace {

template <typename Fn>
auto mutateBox(QuantapReclockBox* box, Fn&& fn) {
    box->lock.lock();
    const int before = quantap_reclock_ingest_on(&box->state);
    if constexpr (std::is_void_v<decltype(std::forward<Fn>(fn)(&box->state))>) {
        std::forward<Fn>(fn)(&box->state);
        unlockNotify(box, before);
    } else {
        auto result = std::forward<Fn>(fn)(&box->state);
        unlockNotify(box, before);
        return result;
    }
}

} // namespace

extern "C" {

uint64_t quantap_reclock_box_bump(QuantapReclockBox* box) {
    if (box == nullptr) return 0;
    return mutateBox(box, [](QuantapReclockState* s) { return quantap_reclock_bump(s); });
}

int quantap_reclock_box_begin(QuantapReclockBox* box, double targetRate, uint64_t expected) {
    if (box == nullptr) return 0;
    return mutateBox(box, [=](QuantapReclockState* s) { return quantap_reclock_begin(s, targetRate, expected); });
}

uint64_t quantap_reclock_box_begin_pipe(QuantapReclockBox* box, double tapRate, double minRate) {
    if (box == nullptr) return 0;
    return mutateBox(box, [=](QuantapReclockState* s) { return quantap_reclock_begin_pipe(s, tapRate, minRate); });
}

int quantap_reclock_box_mark_ready(
    QuantapReclockBox* box, double observedRate, uint64_t expected, double minRate) {
    if (box == nullptr) return 0;
    return mutateBox(box, [=](QuantapReclockState* s) {
        return quantap_reclock_mark_ready(s, observedRate, expected, minRate);
    });
}

int quantap_reclock_box_mark_unchecked(QuantapReclockBox* box, uint64_t expected) {
    if (box == nullptr) return 0;
    return mutateBox(box, [=](QuantapReclockState* s) { return quantap_reclock_mark_unchecked(s, expected); });
}

int quantap_reclock_box_matches(QuantapReclockBox* box, double rate, double minRate) {
    if (box == nullptr) return 0;
    quantap::support::UnfairLockGuard guard(box->lock);
    return quantap_reclock_matches(&box->state, rate, minRate);
}

void quantap_reclock_box_disable_ingest(QuantapReclockBox* box) {
    if (box == nullptr) return;
    mutateBox(box, [](QuantapReclockState* s) { quantap_reclock_disable_ingest(s); });
}

void quantap_reclock_box_park(QuantapReclockBox* box) {
    if (box == nullptr) return;
    mutateBox(box, [](QuantapReclockState* s) { quantap_reclock_park(s); });
}

void quantap_reclock_box_set_streaming(QuantapReclockBox* box, int streaming) {
    if (box == nullptr) return;
    mutateBox(box, [=](QuantapReclockState* s) { quantap_reclock_set_streaming(s, streaming); });
}

int quantap_reclock_box_ingest_on(QuantapReclockBox* box) {
    if (box == nullptr) return 0;
    quantap::support::UnfairLockGuard guard(box->lock);
    return quantap_reclock_ingest_on(&box->state);
}

int quantap_reclock_box_export(QuantapReclockBox* box, QuantapReclockState* out) {
    if (box == nullptr || out == nullptr) return 0;
    quantap::support::UnfairLockGuard guard(box->lock);
    *out = box->state;
    return 1;
}

uint64_t quantap_reclock_box_generation(QuantapReclockBox* box) {
    if (box == nullptr) return 0;
    quantap::support::UnfairLockGuard guard(box->lock);
    return box->state.generation;
}

} // extern "C"
