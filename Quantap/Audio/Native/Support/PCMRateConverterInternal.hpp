#pragma once

#pragma clang fp contract(off)
#include "PCMRateConverter.h"
#include "AudioDeadlineShared.h"
#include "QuantapDither.hpp"
#include "QuantapWake.hpp"
#include "UnfairLock.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <memory>
#include <mutex>
#include <pthread.h>
#include <pthread/qos.h>
#include <utility>
#include <vector>

inline constexpr double kStopbandDB = 180;
inline constexpr double kPassbandFraction = 0.95;
inline constexpr int kPhasesPerLobe = 256;
inline constexpr int kMinPhases = 16;
inline constexpr int kMaxPhases = 512;
inline constexpr int kMaxHalfWidth = 16384;
inline constexpr int kMaxInputFrames = 32768;
inline constexpr int kMaxOutputFrames = 65536;

// Same floor as StreamFormat.isLiveRate (`kPCMMinRate`, 44.1 kHz inclusive).
// The existing 0.5 Hz same-pair window still counts: 44099.8 is 44.1, not an
// 8–32 kHz product. 44099 (1 Hz under) stays unsupported.
static inline int liveRate(double rate) {
    if (!std::isfinite(rate)) return 0;
    if (rate >= kPCMMinRate) return 1;
    return std::fabs(rate - kPCMMinRate) < 0.5;
}

inline double besselI0(double x) {
    double sum = 1.0;
    double term = 1.0;
    double y = x * x / 4;
    for (int k = 1; k <= 400; k++) {
        term *= y / ((double)k * (double)k);
        sum += term;
        if (term < 1e-18 * sum) break;
    }
    return sum;
}

inline double kernelAt(double t, double cutoff, double half, double beta, double invI0) {
    double a = std::fabs(t);
    if (a > half) return 0;
    double x = 2 * cutoff * t;
    double sinc;
    if (std::fabs(x) < 1e-12) {
        sinc = 1;
    } else {
        // Exact `Double.pi`; a decimal `M_PI` can round differently.
        constexpr double kPi = 0x1.921fb54442d18p+1;
        double px = kPi * x;
        sinc = std::sin(px) / px;
    }
    double r = t / half;
    double inside = 1 - r * r;
    if (inside < 0) inside = 0;
    double w = besselI0(beta * std::sqrt(inside)) * invI0;
    return 2 * cutoff * sinc * w;
}

struct QuantapSRCTable {
    double inRate = 0;
    double outRate = 0;
    double cutoff = 0;
    double beta = 0;
    int halfWidth = 0;
    int taps = 0;
    int phases = 0;
    std::vector<double> table;
};

struct QuantapSRCStream {
    QuantapSRCTable* table = nullptr;
    bool ownsTable = false;
    QuantapSRCStream* nextRetired = nullptr;
    std::vector<double> historyL;
    std::vector<double> historyR;
    std::vector<double> kernel;
    int held = 0;
    double position = 0;
    int producedTotal = 0;
    int skippedOutputFrames = 0;
};

struct QuantapSRC {
    mutable quantap::support::UnfairLock lock;
    QuantapSRCStream* ready = nullptr;
    QuantapSRCStream* stream = nullptr;
    QuantapSRCStream* retired = nullptr;
    std::atomic<int> currentHalfWidth{0};
    std::atomic<bool> hasCurrentStream{false};
    bool hasDesignPair = false;
    double designIn = 0;
    double designOut = 0;
    int generation = 0;
    bool resetRequested = false;
    bool alive = true;
    std::atomic<bool> designBusy{false};
    std::vector<double> outBuffer;
    int designWaits = 0;
    /// Design worker: one pthread per converter, woken by `kickDesign`
    /// (a Mach semaphore signal, safe from the audio thread).
    QuantapWake designWake;
    QuantapWake designIdle;
    pthread_t designThread{};
    bool designThreadLive = false;
    std::atomic<bool> designStop{false};
};

inline void destroyStream(QuantapSRCStream* stream) {
    if (stream == nullptr) return;
    auto owned = std::unique_ptr<QuantapSRCStream>(stream);
    if (owned->ownsTable) quantap_src_table_kernel_table_destroy(owned->table);
}

inline void retireStreamLocked(QuantapSRC* converter, QuantapSRCStream* stream) {
    if (stream == nullptr) return;
    stream->nextRetired = converter->retired;
    converter->retired = stream;
}

inline void destroyRetiredChain(QuantapSRCStream* head) {
    while (head != nullptr) {
        QuantapSRCStream* next = head->nextRetired;
        head->nextRetired = nullptr;
        destroyStream(head);
        head = next;
    }
}

inline void runDesignJob(void* ctx) {
    auto* converter = static_cast<QuantapSRC*>(ctx);
    for (;;) {
        double inRate = 0;
        double outRate = 0;
        int gen = 0;
        QuantapSRCStream* retiredToFree = nullptr;
        bool stop = false;
        {
            quantap::support::UnfairLockGuard guard(converter->lock);
            retiredToFree = std::exchange(converter->retired, nullptr);
            if (!converter->alive || !converter->hasDesignPair) {
                converter->designBusy.store(false, std::memory_order_release);
                stop = true;
            } else {
                inRate = converter->designIn;
                outRate = converter->designOut;
                gen = converter->generation;
            }
        }
        destroyRetiredChain(retiredToFree);
        if (stop) return;

        QuantapSRCTable* table = quantap_src_kernel_table_create(inRate, outRate);
        QuantapSRCStream* built = quantap_src_table_stream_create(table);
        if (built != nullptr)
            built->ownsTable = true;
        else
            quantap_src_table_kernel_table_destroy(table);

        bool again = false;
        retiredToFree = nullptr;
        QuantapSRCStream* discardBuilt = nullptr;
        {
            quantap::support::UnfairLockGuard guard(converter->lock);
            if (converter->alive && converter->generation == gen && built != nullptr) {
                retireStreamLocked(converter, converter->ready);
                converter->ready = built;
            } else {
                discardBuilt = built;
            }
            retiredToFree = std::exchange(converter->retired, nullptr);
            again = converter->alive && converter->hasDesignPair && converter->generation != gen;
            if (!again) converter->designBusy.store(false, std::memory_order_release);
        }
        destroyRetiredChain(retiredToFree);
        destroyStream(discardBuilt);
        if (!again) return;
    }
}

inline void kickDesign(QuantapSRC* converter) {
    if (converter == nullptr || !converter->designThreadLive) return;
    bool expected = false;
    if (!converter->designBusy.compare_exchange_strong(
            expected, true, std::memory_order_acq_rel)) {
        return;
    }
    converter->designWake.signal();
}

inline void* designThreadMain(void* ctx) {
    auto* converter = static_cast<QuantapSRC*>(ctx);
    pthread_setname_np("Quantap.SRCDesign");
    pthread_set_qos_class_self_np(QOS_CLASS_USER_INITIATED, 0);
    while (!converter->designStop.load(std::memory_order_acquire)) {
        converter->designWake.wait();
        if (converter->designStop.load(std::memory_order_acquire)) break;
        if (converter->designBusy.load(std::memory_order_acquire)) runDesignJob(converter);
        converter->designIdle.signal();
    }
    converter->designIdle.signal();
    return nullptr;
}

inline void startDesignThread(QuantapSRC* converter) {
    if (!converter->designWake.open() || !converter->designIdle.open()) return;
    converter->designThreadLive = pthread_create(&converter->designThread, nullptr, designThreadMain, converter) == 0;
}

/// Control: return once no design job is queued or running.
inline void waitDesignIdle(QuantapSRC* converter) {
    if (!converter->designThreadLive) return;
    while (converter->designBusy.load(std::memory_order_acquire)) {
        (void)converter->designIdle.waitFor(1000000LL);
    }
}

/// Control: finish any job, then join the worker.
inline void stopDesignThread(QuantapSRC* converter) {
    if (converter->designThreadLive) {
        converter->designStop.store(true, std::memory_order_release);
        converter->designWake.signal();
        pthread_join(converter->designThread, nullptr);
        converter->designThreadLive = false;
    }
    converter->designWake.close();
    converter->designIdle.close();
}

inline QuantapSRCStream* checkoutStream(QuantapSRC* converter, double inRate, double outRate) {
    if (!converter->lock.tryLock()) {
        converter->designWaits += 1;
        return nullptr;
    }
    if (converter->resetRequested) {
        retireStreamLocked(converter, converter->stream);
        converter->stream = nullptr;
        converter->hasCurrentStream.store(false, std::memory_order_release);
        converter->currentHalfWidth.store(0, std::memory_order_release);
        converter->resetRequested = false;
    }
    bool needKick = false;
    if (converter->ready != nullptr && quantap_src_table_kernel_matches(converter->ready->table, inRate, outRate)) {
        retireStreamLocked(converter, converter->stream);
        converter->stream = converter->ready;
        converter->ready = nullptr;
        converter->hasDesignPair = false;
        converter->currentHalfWidth.store(
            converter->stream->table != nullptr ? converter->stream->table->halfWidth : 0,
            std::memory_order_release);
        converter->hasCurrentStream.store(true, std::memory_order_release);
        needKick = true;
    }
    QuantapSRCStream* stream = converter->stream;
    if (stream != nullptr && quantap_src_table_kernel_matches(stream->table, inRate, outRate)) {
        converter->lock.unlock();
        if (needKick) kickDesign(converter);
        return stream;
    }
    if (stream != nullptr) {
        retireStreamLocked(converter, converter->stream);
        converter->stream = nullptr;
        converter->hasCurrentStream.store(false, std::memory_order_release);
        converter->currentHalfWidth.store(0, std::memory_order_release);
    }
    if (!converter->hasDesignPair || !quantap_src_same_rate(converter->designIn, inRate) ||
        !quantap_src_same_rate(converter->designOut, outRate)) {
        converter->hasDesignPair = true;
        converter->designIn = inRate;
        converter->designOut = outRate;
        retireStreamLocked(converter, converter->ready);
        converter->ready = nullptr;
        converter->generation += 1;
    }
    converter->designWaits += 1;
    converter->lock.unlock();
    kickDesign(converter);
    return nullptr;
}

inline std::shared_ptr<const QuantapSRCTable> cachedIRKernelTable(double inRate, double outRate) {
    constexpr size_t kMaxCachedIRTables = 8;
    static quantap::support::UnfairLock sLock;
    static std::vector<std::shared_ptr<const QuantapSRCTable>> sCache;
    {
        quantap::support::UnfairLockGuard guard(sLock);
        for (size_t i = 0; i < sCache.size(); ++i) {
            if (quantap_src_table_kernel_matches(sCache[i].get(), inRate, outRate) != 0) {
                auto hit = sCache[i];
                if (i + 1 < sCache.size()) {
                    sCache.erase(sCache.begin() + static_cast<ptrdiff_t>(i));
                    sCache.push_back(hit);
                }
                return hit;
            }
        }
    }
    std::shared_ptr<const QuantapSRCTable> built(
        quantap_src_kernel_table_create(inRate, outRate),
        [](const QuantapSRCTable* t) { auto owned = std::unique_ptr<const QuantapSRCTable>(t); });
    std::shared_ptr<const QuantapSRCTable> evicted;
    {
        quantap::support::UnfairLockGuard guard(sLock);
        for (const auto& entry : sCache) {
            if (quantap_src_table_kernel_matches(entry.get(), inRate, outRate) != 0) {
                return entry;
            }
        }
        if (sCache.size() >= kMaxCachedIRTables) {
            evicted = std::move(sCache.front());
            sCache.erase(sCache.begin());
        }
        sCache.push_back(built);
    }
    return built;
}
