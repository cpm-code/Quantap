#pragma once

#include "QuantapWake.hpp"
#include "RTHandoff.hpp"

#include <atomic>
#include <cstdint>
#include <memory>
#include <new>
#include <pthread.h>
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

template <typename Job>
struct Fan {
    pthread_t thread{};
    alignas(kQuantapCacheLineBytes) std::atomic<int> live{0};
    std::atomic<int> stop{0};
    std::atomic<int> claimed{0};
    std::atomic<int> posted{0};
    alignas(kQuantapCacheLineBytes) QuantapWake go;
    QuantapWake done;
    Job job{};
    void (*run)(const Job&) = nullptr;
    const char* name = "";
};

template <typename Job>
void* worker(void* arg) {
    auto* fan = static_cast<Fan<Job>*>(arg);
    int appliedPri = -1;
    int appliedFtz = -1;
    quantap_prefer_path_worker_refresh(&appliedPri);
    pthread_setname_np(fan->name);
    while (fan->stop.load(std::memory_order_acquire) == 0) {
        fan->go.wait();
        if (fan->stop.load(std::memory_order_acquire) != 0) return nullptr;
        quantap_prefer_path_worker_refresh(&appliedPri);
        if (fan->posted.exchange(0, std::memory_order_acq_rel) == 0) continue;
        const Job job = fan->job;
        const int ftz = job.ftz != 0 ? 1 : 0;
        if (ftz != appliedFtz) {
            appliedFtz = ftz;
            if (ftz != 0)
                quantap_prefer_ftz_daz();
            else
                quantap_clear_ftz_daz();
        }
        fan->run(job);
        fan->done.signal();
    }
    return nullptr;
}

template <typename Job>
struct Feeder {
    std::atomic<Fan<Job>*> held{nullptr};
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

    void prepare(void (*run)(const Job&), const char* threadName) {
        if (held.load(std::memory_order_acquire) != nullptr) return;
        auto owned = std::unique_ptr<Fan<Job>, Destroy>(new (std::nothrow) Fan<Job>());
        if (owned == nullptr) return;
        owned->run = run;
        owned->name = threadName != nullptr ? threadName : "";
        if (!owned->go.open() || !owned->done.open()) return;
        Fan<Job>* expected = nullptr;
        if (!held.compare_exchange_strong(
                expected, owned.get(), std::memory_order_release, std::memory_order_acquire)) {
            return;
        }
        Fan<Job>* fan = owned.release();
        if (pthread_create(&fan->thread, nullptr, &worker<Job>, fan) == 0)
            fan->live.store(1, std::memory_order_release);
    }

    bool post(const Job& job) {
        Fan<Job>* fan = held.load(std::memory_order_acquire);
        if (fan == nullptr || fan->live.load(std::memory_order_acquire) == 0) return false;
        int expected = 0;
        if (!fan->claimed.compare_exchange_strong(
                expected, 1, std::memory_order_acq_rel, std::memory_order_acquire)) {
            return false;
        }
        fan->job = job;
        fan->job.ftz = quantap_ftz_daz_enabled();
        fan->posted.store(1, std::memory_order_release);
        fan->go.signal();
#if QUANTAP_TEST_HOOKS
        posts.fetch_add(1, std::memory_order_relaxed);
#endif
        return true;
    }

    void wait() {
        Fan<Job>* fan = held.load(std::memory_order_acquire);
        if (fan == nullptr) return;
        fan->done.wait();
        fan->posted.store(0, std::memory_order_release);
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
        Fan<Job>* fan = held.load(std::memory_order_acquire);
        if (fan == nullptr) return 0;
        return fan->live.load(std::memory_order_acquire) != 0 ? 1 : 0;
    }

    int postCount() const { return posts.load(std::memory_order_relaxed); }
#endif

    struct Destroy {
        void operator()(Fan<Job>* fan) const {
            fan->go.close();
            fan->done.close();
            auto owned = std::unique_ptr<Fan<Job>>(fan);
        }
    };
};

} // namespace quantapOverlap
