#pragma once

#include "QuantapThreadPolicy.hpp"
#include "QuantapWake.hpp"
#include "RTHandoff.hpp"

#include <atomic>
#include <cstdint>
#include <cstring>
#include <memory>
#include <new>
#include <pthread.h>
#include <type_traits>
#include <utility>

// One feeder for a stereo stage on the DSP worker thread (never CoreAudio IOProcs).
// Intentionally keeps wait() so L and R run in parallel across two cores; do not serialize.
// Stage build calls prepare; process calls post and wait, falling back to caller if busy.
// The worker copies the caller's FTZ/DAZ. Process does not allocate.
namespace quantapOverlap {

inline bool rangesApart(const double* a, int na, const double* b, int nb) {
    if (a == nullptr || b == nullptr || na <= 0 || nb <= 0) return true;
    const auto aa = reinterpret_cast<uintptr_t>(a);
    const auto bb = reinterpret_cast<uintptr_t>(b);
    const uintptr_t aBytes = static_cast<uintptr_t>(na) * sizeof(double);
    const uintptr_t bBytes = static_cast<uintptr_t>(nb) * sizeof(double);
    if (aa < bb) return aa + aBytes <= bb;
    return bb + bBytes <= aa;
}

struct Range {
    const double* ptr = nullptr;
    int count = 0;
};

template <int NL, int NR>
inline bool allApart(const Range (&left)[NL], const Range (&right)[NR]) {
    for (int i = 0; i < NL; ++i) {
        for (int j = 0; j < NR; ++j) {
            if (!rangesApart(left[i].ptr, left[i].count, right[j].ptr, right[j].count)) return false;
        }
    }
    return true;
}

template <int NL, int NR>
inline bool allApart(const double* const (&left)[NL], const double* const (&right)[NR], int count) {
    for (int i = 0; i < NL; ++i) {
        for (int j = 0; j < NR; ++j) {
            if (!rangesApart(left[i], count, right[j], count)) return false;
        }
    }
    return true;
}

#if QUANTAP_TEST_HOOKS
#define QUANTAP_OVERLAP_TEST_HOOKS(serialFn, liveFn, postsFn, feeder) \
    extern "C" void serialFn(int on) { (feeder).setSerial(on); }      \
    extern "C" int liveFn(void) { return (feeder).workerLive(); }     \
    extern "C" int postsFn(void) { return (feeder).postCount(); }
#else
#define QUANTAP_OVERLAP_TEST_HOOKS(serialFn, liveFn, postsFn, feeder)
#endif

inline constexpr size_t kSharedPayloadBytes = 256;
inline constexpr int kSpinCheckStride = 64;
#if QUANTAP_TSAN_ENABLED
inline constexpr int kCallerDoneMaxIters = 256;
inline constexpr int kWorkerGoMaxIters = 1024;
inline constexpr uint64_t kCallerDoneSpinNs = 5000;
inline constexpr uint64_t kWorkerGoSpinNs = 20000;
#else
inline constexpr int kCallerDoneMaxIters = 16384;
inline constexpr int kWorkerGoMaxIters = 131072;
inline constexpr uint64_t kCallerDoneSpinNs = 50000;
inline constexpr uint64_t kWorkerGoSpinNs = 350000;
#endif

struct SharedFan {
    pthread_t thread{};
    // Read-mostly flags isolated from `claimed` so worker spin never bounces caller's RFO line.
    alignas(kQuantapCacheLineBytes) std::atomic<int> live{0};
    std::atomic<int> stop{0};
    alignas(kQuantapCacheLineBytes) std::atomic<int> claimed{0};
    // 0 = idle/consumed, 1 = job posted, 2 = worker sleeping on go.wait().
    alignas(kQuantapCacheLineBytes) std::atomic<int> goState{0};
    QuantapWake go;
    // 0 = running, 1 = finished, 2 = caller sleeping on done.wait().
    alignas(kQuantapCacheLineBytes) std::atomic<int> doneState{0};
    QuantapWake done;
    alignas(kQuantapCacheLineBytes) uint8_t payload[kSharedPayloadBytes]{};
    size_t payloadBytes = 0;
    void (*run)(const void*) = nullptr;
    int ftz = 0;
};

inline bool waitForSharedJob(SharedFan* fan) {
    for (;;) {
        const uint64_t startNs = quantap_wake_now_ns();
        for (int spin = 0; spin < kWorkerGoMaxIters; spin += kSpinCheckStride) {
            for (int k = 0; k < kSpinCheckStride; ++k) {
                if (fan->goState.load(std::memory_order_acquire) == 1) {
                    // Single consumer while caller holds `claimed == 1`; plain store avoids RMW.
                    fan->goState.store(0, std::memory_order_relaxed);
                    return true;
                }
                __builtin_arm_yield();
            }
            if (fan->stop.load(std::memory_order_acquire) != 0) return false;
            if (quantap_wake_now_ns() - startNs >= kWorkerGoSpinNs) break;
        }
        if (fan->stop.load(std::memory_order_acquire) != 0) return false;
        int expected = 0;
        if (fan->goState.compare_exchange_strong(
                expected, 2, std::memory_order_acq_rel, std::memory_order_acquire)) {
            fan->go.wait();
            if (fan->stop.load(std::memory_order_acquire) != 0) return false;
            if (fan->goState.load(std::memory_order_acquire) == 1) {
                fan->goState.store(0, std::memory_order_relaxed);
                return true;
            }
        } else if (expected == 1) {
            fan->goState.store(0, std::memory_order_relaxed);
            return true;
        }
    }
}

inline void* sharedWorker(void* arg) {
    auto* fan = static_cast<SharedFan*>(arg);
    int appliedPri = -1;
    int appliedFtz = -1;
    quantap_prefer_path_worker_refresh(&appliedPri);
    QuantapWorkgroupMember wg;
    wg.refresh();
    pthread_setname_np("Quantap.R");
    while (waitForSharedJob(fan)) {
        quantap_prefer_path_worker_refresh(&appliedPri);
        wg.refresh();
        alignas(16) uint8_t local[kSharedPayloadBytes];
        const size_t nBytes = fan->payloadBytes <= kSharedPayloadBytes ? fan->payloadBytes : kSharedPayloadBytes;
        if (nBytes > 0) std::memcpy(local, fan->payload, nBytes);
        void (*fn)(const void*) = fan->run;
        const int ftz = fan->ftz != 0 ? 1 : 0;
        if (ftz != appliedFtz) {
            appliedFtz = ftz;
            if (ftz != 0)
                quantap_prefer_ftz_daz();
            else
                quantap_clear_ftz_daz();
        }
        if (fn != nullptr) fn(local);
        if (fan->doneState.exchange(1, std::memory_order_acq_rel) == 2) {
            fan->done.signal();
        }
    }
    return nullptr;
}

inline SharedFan* ensureSharedFan() {
    static std::atomic<SharedFan*> sHeld{nullptr};
    SharedFan* cur = sHeld.load(std::memory_order_acquire);
    if (cur != nullptr) return cur;
    struct DestroyShared {
        void operator()(SharedFan* fan) const {
            fan->go.close();
            fan->done.close();
            auto owned = std::unique_ptr<SharedFan>(fan);
        }
    };
    auto owned = std::unique_ptr<SharedFan, DestroyShared>(new (std::nothrow) SharedFan());
    if (owned == nullptr || !owned->go.open() || !owned->done.open()) return nullptr;
    SharedFan* expected = nullptr;
    if (!sHeld.compare_exchange_strong(
            expected, owned.get(), std::memory_order_release, std::memory_order_acquire)) {
        return expected;
    }
    SharedFan* fan = owned.release();
    if (pthread_create(&fan->thread, nullptr, &sharedWorker, fan) == 0) {
        fan->live.store(1, std::memory_order_release);
    }
    return fan;
}

template <typename Job>
struct Feeder {
    std::atomic<SharedFan*> shared{nullptr};
    std::atomic<void (*)(const Job&)> runFn{nullptr};
#if QUANTAP_TEST_HOOKS
    std::atomic<int> serial{0};
    std::atomic<int> posts{0};
#endif

    bool serialOn() const {
#if QUANTAP_TEST_HOOKS
        return serial.load(std::memory_order_acquire) != 0;
#else
        return false;
#endif
    }

    void prepare(void (*run)(const Job&)) {
        static_assert(sizeof(Job) <= kSharedPayloadBytes);
        static_assert(std::is_trivially_copyable_v<Job>);
        runFn.store(run, std::memory_order_release);
        if (shared.load(std::memory_order_acquire) != nullptr) return;
        if (SharedFan* fan = ensureSharedFan()) {
            shared.store(fan, std::memory_order_release);
        }
    }

    bool post(const Job& job) {
        SharedFan* fan = shared.load(std::memory_order_acquire);
        void (*fn)(const Job&) = runFn.load(std::memory_order_acquire);
        if (fan == nullptr || fn == nullptr || fan->live.load(std::memory_order_acquire) == 0) {
            return false;
        }
        int expected = 0;
        if (!fan->claimed.compare_exchange_strong(
                expected, 1, std::memory_order_acq_rel, std::memory_order_acquire)) {
            return false;
        }
        struct Thunk {
            Job job;
            void (*fn)(const Job&);
            static void call(const void* raw) {
                Thunk t{};
                std::memcpy(&t, raw, sizeof(Thunk));
                t.fn(t.job);
            }
        };
        static_assert(sizeof(Thunk) <= kSharedPayloadBytes);
        Thunk thunk{job, fn};
        std::memcpy(fan->payload, &thunk, sizeof(Thunk));
        fan->payloadBytes = sizeof(Thunk);
        fan->run = &Thunk::call;
        fan->ftz = quantap_ftz_daz_enabled();
        if (fan->goState.exchange(1, std::memory_order_acq_rel) == 2) {
            fan->go.signal();
        }
#if QUANTAP_TEST_HOOKS
        posts.fetch_add(1, std::memory_order_relaxed);
#endif
        return true;
    }

    void wait() {
        SharedFan* fan = shared.load(std::memory_order_acquire);
        if (fan == nullptr) return;
        bool finished = (fan->doneState.load(std::memory_order_acquire) == 1);
        if (!finished) {
            const uint64_t startNs = quantap_wake_now_ns();
            for (int spin = 0; spin < kCallerDoneMaxIters; spin += kSpinCheckStride) {
                for (int k = 0; k < kSpinCheckStride; ++k) {
                    __builtin_arm_yield();
                    if (fan->doneState.load(std::memory_order_acquire) == 1) {
                        finished = true;
                        break;
                    }
                }
                if (finished || quantap_wake_now_ns() - startNs >= kCallerDoneSpinNs) break;
            }
        }
        if (!finished) {
            int expected = 0;
            if (fan->doneState.compare_exchange_strong(
                    expected, 2, std::memory_order_acq_rel, std::memory_order_acquire)) {
                fan->done.wait();
            }
        }
        fan->doneState.store(0, std::memory_order_relaxed);
        fan->claimed.store(0, std::memory_order_release);
    }

    template <typename LeftFn, typename RightFn>
    void runPair(bool canOverlap, const Job& rightJob, LeftFn&& runLeft, RightFn&& runRight) {
        if (!canOverlap || serialOn() || !post(rightJob)) {
            std::forward<LeftFn>(runLeft)();
            std::forward<RightFn>(runRight)();
            return;
        }
        std::forward<LeftFn>(runLeft)();
        wait();
    }

#if QUANTAP_TEST_HOOKS
    void setSerial(int on) { serial.store(on != 0 ? 1 : 0, std::memory_order_release); }

    int workerLive() const {
        SharedFan* fan = shared.load(std::memory_order_acquire);
        if (fan == nullptr) return 0;
        return fan->live.load(std::memory_order_acquire) != 0 ? 1 : 0;
    }

    int postCount() const { return posts.load(std::memory_order_relaxed); }
#endif
};

} // namespace quantapOverlap
