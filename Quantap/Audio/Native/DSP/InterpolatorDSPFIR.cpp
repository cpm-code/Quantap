#include "QuantapTestHooks.h"
#include "InterpolatorDSP.hpp"
#include "InterpolatorDSP.h"
#include "QuantapWake.hpp"
#include "RTHandoff.hpp"
#include <atomic>
#include <memory>
#include <mutex>
#include <new>
#include <pthread.h>

/// L/R (and hybrid quad) FIR fanout on 3 private THREAD_TIME_CONSTRAINT workers + caller (never global queue).
/// Per-lane mailbox avoids process-wide mutexes; failed pthread_create or busy claim falls back to caller.

namespace {

constexpr int kFIRWorkers = 3;
constexpr int kFIRLanes = 4;

enum class FIRLaneKind : uint8_t {
    kProcess,
    kProcessDual,
    kPrepareInput,
    kApplyPrimary,
    kApplySecondary,
};

struct FIRLane {
    InterpolatorDSP* dsp = nullptr;
    const double* in = nullptr;
    double* outA = nullptr;
    double* outB = nullptr;
    FIRLaneKind kind = FIRLaneKind::kProcess;
};

struct FIRFanout;
struct WorkerArg {
    FIRFanout* fan = nullptr;
    int id = 0;
};

struct FIRFanout {
    pthread_t thread[kFIRWorkers]{};
    WorkerArg workerArg[kFIRWorkers]{};
    std::atomic<int> threadLive[kFIRWorkers]{};
    QuantapWake go[kFIRWorkers];
    QuantapWake done;
    alignas(kQuantapCacheLineBytes) std::atomic<int> live{0};
    std::atomic<int> stop{0};
    std::atomic<int> claimed{0};
    FIRLane lane[kFIRLanes]{};
    struct alignas(kQuantapCacheLineBytes) PaddedFlag {
        std::atomic<int> v{0};
    };
    PaddedFlag posted[kFIRLanes]{};
};

std::atomic<FIRFanout*> held{nullptr};
std::once_flag firInitOnce;

void firRunLane(const FIRLane& lane) {
    if (lane.dsp == nullptr) return;
    switch (lane.kind) {
    case FIRLaneKind::kProcess:
        if (lane.in != nullptr && lane.outA != nullptr) lane.dsp->process(lane.in, lane.outA);
        break;
    case FIRLaneKind::kProcessDual:
        if (lane.in != nullptr && lane.outA != nullptr) lane.dsp->processDual(lane.in, lane.outA, lane.outB);
        break;
    case FIRLaneKind::kPrepareInput:
        if (lane.in != nullptr) lane.dsp->prepareInput(lane.in);
        break;
    case FIRLaneKind::kApplyPrimary:
        if (lane.outA != nullptr) lane.dsp->applyPrimary(lane.outA);
        break;
    case FIRLaneKind::kApplySecondary:
        if (lane.outA != nullptr) lane.dsp->applySecondary(lane.outA);
        break;
    }
}

void* firWorker(void* rawArg) {
    const auto* worker = static_cast<const WorkerArg*>(rawArg);
    if (worker == nullptr || worker->fan == nullptr) return nullptr;
    FIRFanout* self = worker->fan;
    const int id = worker->id;
    int appliedPri = -1;
    quantap_prefer_path_worker_refresh(&appliedPri);
    QuantapWorkgroupMember wg;
    wg.refresh();
    pthread_setname_np("Quantap.FIR");
    while (self->stop.load(std::memory_order_acquire) == 0) {
        self->go[id].wait();
        if (self->stop.load(std::memory_order_acquire) != 0) return nullptr;
        quantap_prefer_path_worker_refresh(&appliedPri);
        wg.refresh();
        int lane = id + 1;
        if (self->posted[lane].v.exchange(0, std::memory_order_acquire) != 0) {
            firRunLane(self->lane[lane]);
            if (self->live.fetch_sub(1, std::memory_order_acq_rel) == 1) {
                self->done.signal();
            }
        }
    }
    return nullptr;
}

void firEnsure(void) {
    std::call_once(firInitOnce, []() {
        auto owned = std::unique_ptr<FIRFanout>(new (std::nothrow) FIRFanout());
        if (owned == nullptr || !owned->done.open()) return;
        FIRFanout* fan = owned.release();
        for (int i = 0; i < kFIRWorkers; i++) {
            fan->workerArg[i] = {fan, i};
            if (!fan->go[i].open()) continue;
            if (pthread_create(&fan->thread[i], nullptr, firWorker, &fan->workerArg[i]) == 0) {
                fan->threadLive[i].store(1, std::memory_order_release);
            }
        }
        held.store(fan, std::memory_order_release);
    });
}

FIRFanout* firFanout(void) {
    return held.load(std::memory_order_acquire);
}

void firPublishRun(FIRFanout* fan, const FIRLane* lanes, int n) {
    if (lanes == nullptr || n <= 0) return;
    if (n > kFIRLanes) n = kFIRLanes;
    if (fan == nullptr || n == 1) {
        for (int i = 0; i < n; i++) firRunLane(lanes[i]);
        return;
    }
    int expected = 0;
    if (!fan->claimed.compare_exchange_strong(
            expected, 1, std::memory_order_acq_rel, std::memory_order_acquire)) {
        for (int i = 0; i < n; i++) firRunLane(lanes[i]);
        return;
    }
    for (int i = 0; i < n; i++) fan->lane[i] = lanes[i];
    int workers = n - 1;
    if (workers > kFIRWorkers) workers = kFIRWorkers;
    bool dispatch[kFIRWorkers] = {};
    int posted = 0;
    for (int i = 0; i < workers; i++) {
        if (fan->threadLive[i].load(std::memory_order_acquire) != 0) {
            dispatch[i] = true;
            posted++;
        }
    }
    fan->live.store(posted, std::memory_order_release);
    for (int i = 0; i < workers; i++) {
        if (dispatch[i]) {
            fan->posted[i + 1].v.store(1, std::memory_order_release);
            fan->go[i].signal();
        } else {
            firRunLane(fan->lane[i + 1]);
        }
    }
    firRunLane(fan->lane[0]);
    if (posted > 0) fan->done.wait();
    for (int i = 1; i <= workers; i++) {
        fan->posted[i].v.store(0, std::memory_order_release);
    }
    fan->claimed.store(0, std::memory_order_release);
}

InterpolatorDSP* asInterp(QuantapInterpolator* dsp) {
    return reinterpret_cast<InterpolatorDSP*>(dsp);
}

} // namespace

extern "C" {

void quantap_fir_ensure(void) {
    firEnsure();
}

QuantapInterpolator* quantap_interpolator_create(
    intptr_t filterLength,
    intptr_t inputBlockSize,
    intptr_t multiplier) {
    try {
        auto dsp = std::make_unique<InterpolatorDSP>(
            static_cast<int>(filterLength),
            static_cast<int>(inputBlockSize),
            static_cast<int>(multiplier));
        return reinterpret_cast<QuantapInterpolator*>(dsp.release());
    } catch (...) {
        return nullptr;
    }
}

void quantap_interpolator_destroy(QuantapInterpolator* dsp) {
    auto owned = std::unique_ptr<InterpolatorDSP>(reinterpret_cast<InterpolatorDSP*>(dsp));
}

void* quantap_interpolator_raw(QuantapInterpolator* dsp) {
    return reinterpret_cast<InterpolatorDSP*>(dsp);
}

int quantap_interpolator_load_kernel(
    QuantapInterpolator* dsp,
    const double* taps,
    intptr_t count) {
    if (!dsp || !taps || count <= 0) return 0;
    return asInterp(dsp)->loadKernel(taps, static_cast<int>(count)) ? 1 : 0;
}

int quantap_interpolator_adopt_primary(QuantapInterpolator* dst, QuantapInterpolator* src) {
    if (dst == nullptr || src == nullptr) return 0;
    return asInterp(dst)->adoptPrimaryKernel(*asInterp(src)) ? 1 : 0;
}

int quantap_interpolator_load_second_kernel(
    QuantapInterpolator* dsp,
    const double* taps,
    intptr_t count) {
    if (!dsp || !taps || count <= 0) return 0;
    return asInterp(dsp)->loadSecondKernel(taps, static_cast<int>(count)) ? 1 : 0;
}

void quantap_interpolator_process(
    QuantapInterpolator* dsp,
    const double* inAudio,
    double* outAudio) {
    if (!dsp || !inAudio || !outAudio) return;
    asInterp(dsp)->process(inAudio, outAudio);
}

void quantap_interpolator_process_dual(
    QuantapInterpolator* dsp,
    const double* inAudio,
    double* outA,
    double* outB) {
    if (!dsp || !inAudio || !outA || !outB) return;
    asInterp(dsp)->processDual(inAudio, outA, outB);
}

void quantap_interpolator_reset(QuantapInterpolator* dsp) {
    if (dsp) asInterp(dsp)->resetRuntime();
}

InterpolatorDSP* quantap_interpolator_backing(void* ptr) {
    return reinterpret_cast<InterpolatorDSP*>(ptr);
}

void quantap_interpolator_reset_dsp(InterpolatorDSP* dsp) {
    if (dsp != nullptr) dsp->resetRuntime();
}

void quantap_fir_stereo(
    InterpolatorDSP* left, InterpolatorDSP* right,
    const double* inL, const double* inR, double* outL, double* outR) {
    if (!left || !right || !inL || !inR || !outL || !outR) return;
    const FIRLane lanes[2] = {
        {left, inL, outL, nullptr},
        {right, inR, outR, nullptr},
    };
    firPublishRun(firFanout(), lanes, 2);
}

void quantap_fir_quad(
    InterpolatorDSP* a, InterpolatorDSP* b, InterpolatorDSP* c, InterpolatorDSP* d,
    const double* inA, const double* inB, const double* inC, const double* inD,
    double* outA, double* outB, double* outC, double* outD) {
    if (!a || !b || !c || !d || !inA || !inB || !inC || !inD || !outA || !outB || !outC || !outD) return;
    const FIRLane lanes[4] = {
        {a, inA, outA, nullptr},
        {b, inB, outB, nullptr},
        {c, inC, outC, nullptr},
        {d, inD, outD, nullptr},
    };
    firPublishRun(firFanout(), lanes, 4);
}

void quantap_fir_dual(
    InterpolatorDSP* left, InterpolatorDSP* right,
    const double* inL, const double* inR,
    double* outLinL, double* outMinL, double* outLinR, double* outMinR) {
    if (!left || !right || !inL || !inR || !outLinL || !outMinL || !outLinR || !outMinR) return;
    if (left == right) {
        left->processDual(inL, outLinL, outMinL);
        right->processDual(inR, outLinR, outMinR);
        return;
    }
    FIRFanout* fan = firFanout();
    const FIRLane prepLanes[2] = {
        {left, inL, nullptr, nullptr, FIRLaneKind::kPrepareInput},
        {right, inR, nullptr, nullptr, FIRLaneKind::kPrepareInput},
    };
    firPublishRun(fan, prepLanes, 2);
    const FIRLane applyLanes[4] = {
        {left, nullptr, outLinL, nullptr, FIRLaneKind::kApplyPrimary},
        {right, nullptr, outLinR, nullptr, FIRLaneKind::kApplyPrimary},
        {left, nullptr, outMinL, nullptr, FIRLaneKind::kApplySecondary},
        {right, nullptr, outMinR, nullptr, FIRLaneKind::kApplySecondary},
    };
    firPublishRun(fan, applyLanes, 4);
}

} // extern "C"
