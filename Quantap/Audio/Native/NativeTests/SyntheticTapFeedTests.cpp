#include "AudioDeadlineShared.h"
#include "NativeTestAssert.hpp"
#include "PCMRateConverter.h"
#include "PCMRateConverterInternal.hpp"
#include "SourceToSink.h"
#include "SyntheticTapFeed.h"
#include "TapPath.h"
#include "TapPathTestSupport.hpp"
#include "LockFreePCMRingBuffer.h"
#include <AudioToolbox/AudioToolbox.h>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <functional>
#include <limits>
#include <vector>
#include "TrackRateStoreBridge.h"
#include <sqlite3.h>
#include <cstdio>
#include <filesystem>
#include <string>
#include <thread>
#include <unistd.h>
#include "UnfairLock.hpp"
#include <atomic>
#include "TapPackTestHelpers.hpp"
#include "TapPathInternal.hpp"
#include <algorithm>

namespace sub_0 {
namespace {

struct SynthPackFixture {
    QuantapPCMRing* ring = nullptr;
    QuantapTapPath* path = nullptr;
    QuantapSyntheticTapFeed* feed = nullptr;
    int bpf = 4;
    double rate = kPCMRate48000;

    ~SynthPackFixture() {
        if (feed != nullptr) quantap_synthetic_tap_feed_destroy(feed);
        if (path != nullptr) quantap_tap_path_destroy(path);
        if (ring != nullptr) quantap_pcm_ring_storage_destroy(ring);
    }

    bool open(int outBps, int loopFrames, int fpc) {
        bpf = outBps * 2;
        ring = quantap_pcm_ring_storage_create(8 * 1024 * 1024);
        path = quantap_tap_path_create();
        feed = quantap_synthetic_tap_feed_create(loopFrames, fpc);
        if (ring == nullptr || path == nullptr || feed == nullptr) return false;
        const int ceiling = loopFrames * bpf * 64;
        quantap_pcm_ring_storage_set_producer_ceiling(ring, ceiling);
        auto plan = quantap::native_test::makeDefaultTapPathPlan(
            nullptr, quantap_pcm_ring_storage_raw(ring), 1, 1, 4, 2, 32, rate, 1, 1);
        plan.outBytesPerSample = outBps;
        plan.outChannels = 2;
        plan.packedBytesPerFrame = bpf;
        plan.packedCeiling = ceiling;
        plan.ioStartArmed = 1;
        quantap_tap_path_set_plan(path, &plan);
        return true;
    }

    size_t ringBytes() const { return quantap_pcm_ring_storage_available(ring); }
};

void testSynthFeedNextDeadlinePacing() {
    const uint64_t period = 1000;
    const uint64_t deadline = 5000;
    const uint64_t onTime = deadline + period - 50;
    QUANTAP_NATIVE_EXPECT_EQ(synthFeedNextDeadline(deadline, onTime, period), deadline + period);
    const uint64_t slightlyLate = deadline + period + period / 2;
    QUANTAP_NATIVE_EXPECT_EQ(synthFeedNextDeadline(deadline, slightlyLate, period), deadline + period);
    const uint64_t veryLate = deadline + 4 * period;
    QUANTAP_NATIVE_EXPECT_EQ(synthFeedNextDeadline(deadline, veryLate, period), veryLate + period);
}

void testSyntheticTapFeedManualStepAndWrapBitExact() {
    SynthPackFixture fx;
    QUANTAP_NATIVE_EXPECT(fx.open(2, 100, 64));
    quantap_tap_path_disarm_egress_hold(fx.path);
    std::vector<float> left(100, 0.f);
    std::vector<float> right(100, 0.f);
    for (int i = 0; i < 100; ++i) {
        const int16_t sL = static_cast<int16_t>((i * 257) - 12000);
        const int16_t sR = static_cast<int16_t>(-sL);
        left[static_cast<size_t>(i)] = static_cast<float>(sL) / 32768.0f;
        right[static_cast<size_t>(i)] = static_cast<float>(sR) / 32768.0f;
    }
    QUANTAP_NATIVE_EXPECT_EQ(quantap_synthetic_tap_feed_load(fx.feed, left.data(), right.data(), 100), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_synthetic_tap_feed_start(fx.feed, fx.path, kPCMRate48000, 64, 1), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_synthetic_tap_feed_load(fx.feed, left.data(), right.data(), 100), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_synthetic_tap_feed_start(fx.feed, fx.path, kPCMRate48000, 64, 1), 0);

    QUANTAP_NATIVE_EXPECT_EQ(quantap_synthetic_tap_feed_step_manual(fx.feed), 64);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_synthetic_tap_feed_step_manual(fx.feed), 64);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_synthetic_tap_feed_step_manual(fx.feed), 64);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_synthetic_tap_feed_frames_pushed(fx.feed), 192ull);
    QUANTAP_NATIVE_EXPECT_EQ(fx.ringBytes(), static_cast<size_t>(192 * 4));

    std::vector<int16_t> packed(192 * 2, 0);
    const size_t got = quantap_pcm_ring_storage_read(fx.ring, packed.data(), static_cast<intptr_t>(packed.size() * sizeof(int16_t)));
    QUANTAP_NATIVE_EXPECT_EQ(got, static_cast<size_t>(192 * 4));
    for (int f = 0; f < 192; ++f) {
        const int idx = f % 100;
        const int16_t wantL = static_cast<int16_t>((idx * 257) - 12000);
        const int16_t wantR = static_cast<int16_t>(-wantL);
        QUANTAP_NATIVE_EXPECT_EQ(packed[static_cast<size_t>(f * 2)], wantL);
        QUANTAP_NATIVE_EXPECT_EQ(packed[static_cast<size_t>(f * 2 + 1)], wantR);
    }

    quantap_synthetic_tap_feed_stop(fx.feed);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_synthetic_tap_feed_step_manual(fx.feed), 0);
}

void testSyntheticTapFeedGuardBranches() {
    QUANTAP_NATIVE_EXPECT(quantap_synthetic_tap_feed_create(0, 64) == nullptr);
    QUANTAP_NATIVE_EXPECT(quantap_synthetic_tap_feed_create(64, 0) == nullptr);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_synthetic_tap_feed_frames_pushed(nullptr), 0ull);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_synthetic_tap_feed_step_manual(nullptr), 0);
    quantap_synthetic_tap_feed_stop(nullptr);
    quantap_synthetic_tap_feed_destroy(nullptr);

    SynthPackFixture fx;
    QUANTAP_NATIVE_EXPECT(fx.open(2, 32, 16));
    const float sample = 0.25f;
    for (double rate : kPCMRates) {
        QUANTAP_NATIVE_EXPECT_EQ(quantap_synthetic_tap_feed_start(fx.feed, fx.path, rate, 16, 1), 0);
    }
    QUANTAP_NATIVE_EXPECT_EQ(quantap_synthetic_tap_feed_load(nullptr, &sample, &sample, 1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_synthetic_tap_feed_load(fx.feed, nullptr, &sample, 1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_synthetic_tap_feed_load(fx.feed, &sample, nullptr, 1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_synthetic_tap_feed_load(fx.feed, &sample, &sample, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_synthetic_tap_feed_load(fx.feed, &sample, &sample, 33), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_synthetic_tap_feed_load(fx.feed, &sample, &sample, 1), 1);
    const double badRates[] = {22050.0, 8000.0, 0.0, -1.0, NAN, INFINITY, -INFINITY};
    for (double rate : kPCMRates) {
        QUANTAP_NATIVE_EXPECT_EQ(quantap_synthetic_tap_feed_start(fx.feed, fx.path, rate, 16, 1), 1);
        quantap_synthetic_tap_feed_stop(fx.feed);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_synthetic_tap_feed_start(nullptr, fx.path, rate, 16, 1), 0);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_synthetic_tap_feed_start(fx.feed, nullptr, rate, 16, 1), 0);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_synthetic_tap_feed_start(fx.feed, fx.path, rate, 0, 1), 0);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_synthetic_tap_feed_start(fx.feed, fx.path, rate, 17, 1), 0);
        quantap_source_to_sink_test_clear_slots();
        QUANTAP_NATIVE_EXPECT_EQ(quantap_source_to_sink_begin_synthetic_tap(nullptr, &sample, 1, rate), 0);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_source_to_sink_begin_synthetic_tap(&sample, nullptr, 1, rate), 0);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_source_to_sink_begin_synthetic_tap(&sample, &sample, 0, rate), 0);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_source_to_sink_begin_synthetic_tap(&sample, &sample, 1, rate), 0);
        quantap_source_to_sink_end_synthetic_tap();
    }
    for (double rate : badRates) {
        QUANTAP_NATIVE_EXPECT_EQ(quantap_synthetic_tap_feed_start(fx.feed, fx.path, rate, 16, 1), 0);
        quantap_source_to_sink_test_clear_slots();
        QUANTAP_NATIVE_EXPECT_EQ(quantap_source_to_sink_begin_synthetic_tap(&sample, &sample, 1, rate), 0);
        quantap_source_to_sink_end_synthetic_tap();
    }
}

} // namespace

void expectIRBits(const float* src, int count) {
    std::vector<double> dst(static_cast<size_t>(count));
    quantap_ir_copy_float(src, dst.data(), count);
    for (int i = 0; i < count; ++i) {
        const double want = static_cast<double>(src[i]);
        uint64_t gotBits = 0;
        uint64_t wantBits = 0;
        std::memcpy(&gotBits, &dst[static_cast<size_t>(i)], 8);
        std::memcpy(&wantBits, &want, 8);
        QUANTAP_NATIVE_EXPECT_EQ(gotBits, wantBits);
    }
}

void testIRCopyFloat() {
    const float src[] = {0.f, -1.f, 0.5f};
    double dst[3] = {1, 1, 1};
    quantap_ir_copy_float(src, dst, 3);
    QUANTAP_NATIVE_EXPECT_EQ(dst[0], 0.0);
    QUANTAP_NATIVE_EXPECT_EQ(dst[1], -1.0);
    QUANTAP_NATIVE_EXPECT_EQ(dst[2], 0.5);
    quantap_ir_copy_float(nullptr, dst, 3);
    QUANTAP_NATIVE_EXPECT_EQ(dst[0], 0.0);
    quantap_ir_copy_float(src, nullptr, 3);
    quantap_ir_copy_float(src, dst, 0);

    float wide[9] = {
        0.f,
        -0.f,
        1.f,
        -1.f,
        3.14159265f,
        std::numeric_limits<float>::min(),
        std::numeric_limits<float>::denorm_min(),
        std::numeric_limits<float>::max(),
        std::numeric_limits<float>::quiet_NaN()};
    expectIRBits(wide, 1);
    expectIRBits(wide, 4);
    expectIRBits(wide, 5);
    expectIRBits(wide, 9);
}

void testTapContainerBytes() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_container_bytes(1, 1, 0, 0, 2), 4);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_container_bytes(1, 0, 0, 0, 2), 2);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_container_bytes(1, 1, 24, 0, 2), 4);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_container_bytes(1, 0, 32, 0, 2), 4);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_container_bytes(0, 0, 24, 8, 2), 4);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_container_bytes(0, 0, 24, 1, 2), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_container_bytes(0, 1, 24, 0, 2), 3);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_container_bytes(0, 0, 0, 0, 0), 2);
}

QUANTAP_NATIVE_TEST_VOID(SyntheticTapFeedTests) {
    testSynthFeedNextDeadlinePacing();
    testSyntheticTapFeedManualStepAndWrapBitExact();
    testSyntheticTapFeedGuardBranches();
    testIRCopyFloat();
    testTapContainerBytes();
}

} // namespace sub_0

namespace sub_1 {
namespace {

std::filesystem::path makeTempDir() {
    auto path = std::filesystem::temp_directory_path() / "quantap-track-rate-XXXXXX";
    std::string tmpl = path.string();
    std::vector<char> buf(tmpl.begin(), tmpl.end());
    buf.push_back('\0');
    char* created = mkdtemp(buf.data());
    QUANTAP_NATIVE_EXPECT(created != nullptr);
    return created != nullptr ? std::filesystem::path(created) : std::filesystem::path();
}

void removeTree(const std::filesystem::path& dir) {
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
}

QuantapTrackRateStore* openStore(const std::filesystem::path& url) {
    return quantap_track_rate_store_create(url.c_str());
}

void testCreateRejectsNullAndEmptyPath() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_track_rate_store_create(nullptr), nullptr);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_track_rate_store_create(""), nullptr);
    quantap_track_rate_store_close(nullptr);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_track_rate_store_warm_open(nullptr), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_track_rate_store_is_ready(nullptr), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_track_rate_store_lookup(nullptr, 1, nullptr), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_track_rate_store_remember(nullptr, 1, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_track_rate_store_remove(nullptr, 1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_track_rate_store_clear_all(nullptr), 0);
}

void testBusyTimeoutAndRecreatePolicy() {
    QUANTAP_NATIVE_EXPECT(quantap_track_rate_store_busy_timeout_ms() > 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_track_rate_store_recreates_after_open_failure(SQLITE_CORRUPT), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_track_rate_store_recreates_after_open_failure(SQLITE_NOTADB), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_track_rate_store_recreates_after_open_failure(SQLITE_CORRUPT | (1 << 8)), 1);
    const int keep[] = {
        SQLITE_BUSY,
        SQLITE_LOCKED,
        SQLITE_IOERR,
        SQLITE_FULL,
        SQLITE_CANTOPEN,
        SQLITE_READONLY,
        SQLITE_PERM,
        SQLITE_NOMEM,
        SQLITE_BUSY | (2 << 8),
        SQLITE_OK,
    };
    for (int code : keep) {
        QUANTAP_NATIVE_EXPECT_EQ(quantap_track_rate_store_recreates_after_open_failure(code), 0);
    }
}

void testInitDoesNotOpenUntilWarmOpenOrFirstUse() {
    const auto dir = makeTempDir();
    const auto url = dir / "track-rate.sqlite";
    auto* store = openStore(url);
    QUANTAP_NATIVE_EXPECT(store != nullptr);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_track_rate_store_is_ready(store), 0);
    QUANTAP_NATIVE_EXPECT(!std::filesystem::exists(url));
    QUANTAP_NATIVE_EXPECT_EQ(quantap_track_rate_store_warm_open(store), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_track_rate_store_is_ready(store), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_track_rate_store_warm_open(store), 1);
    quantap_track_rate_store_close(store);
    removeTree(dir);
}

void testMissHitOverwriteAndInvalidRate() {
    const auto dir = makeTempDir();
    const auto url = dir / "track-rate.sqlite";
    auto* store = openStore(url);
    int64_t rate = -1;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_track_rate_store_lookup(store, 11, &rate), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_track_rate_store_remember(store, 11, 3), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_track_rate_store_lookup(store, 11, &rate), 1);
    QUANTAP_NATIVE_EXPECT_EQ(rate, 3);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_track_rate_store_remember(store, 11, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_track_rate_store_lookup(store, 11, &rate), 1);
    QUANTAP_NATIVE_EXPECT_EQ(rate, 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_track_rate_store_remember(store, 11, 6), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_track_rate_store_remember(store, 11, -1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_track_rate_store_lookup(store, 11, &rate), 1);
    QUANTAP_NATIVE_EXPECT_EQ(rate, 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_track_rate_store_is_ready(store), 1);
    quantap_track_rate_store_close(store);
    removeTree(dir);
}

void testEmptyAndCorruptRecreate() {
    const auto dir = makeTempDir();
    const auto corruptURL = dir / "corrupt.sqlite";
    {
        std::FILE* fp = std::fopen(corruptURL.c_str(), "w");
        QUANTAP_NATIVE_EXPECT(fp != nullptr);
        if (fp != nullptr) {
            std::fputs("not-sqlite", fp);
            std::fclose(fp);
        }
    }
    auto* corrupt = openStore(corruptURL);
    int64_t rate = -1;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_track_rate_store_lookup(corrupt, 7, &rate), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_track_rate_store_remember(corrupt, 7, 1), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_track_rate_store_lookup(corrupt, 7, &rate), 1);
    QUANTAP_NATIVE_EXPECT_EQ(rate, 1);
    quantap_track_rate_store_close(corrupt);

    const auto emptyURL = dir / "empty.sqlite";
    {
        std::FILE* fp = std::fopen(emptyURL.c_str(), "w");
        QUANTAP_NATIVE_EXPECT(fp != nullptr);
        if (fp != nullptr) {
            std::fclose(fp);
        }
    }
    auto* empty = openStore(emptyURL);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_track_rate_store_lookup(empty, 7, &rate), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_track_rate_store_remember(empty, 7, 5), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_track_rate_store_lookup(empty, 7, &rate), 1);
    QUANTAP_NATIVE_EXPECT_EQ(rate, 5);
    quantap_track_rate_store_close(empty);
    removeTree(dir);
}

void testClearAllWipesRowsKeepsReadyAndMissingFile() {
    const auto dir = makeTempDir();
    const auto url = dir / "track-rate.sqlite";
    auto* store = openStore(url);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_track_rate_store_remember(store, 1, 2), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_track_rate_store_remember(store, 2, 4), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_track_rate_store_clear_all(store), 1);
    int64_t rate = -1;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_track_rate_store_lookup(store, 1, &rate), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_track_rate_store_lookup(store, 2, &rate), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_track_rate_store_is_ready(store), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_track_rate_store_remember(store, 1, 0), 1);
    quantap_track_rate_store_close(store);

    const auto missing = dir / "missing.sqlite";
    auto* cold = openStore(missing);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_track_rate_store_clear_all(cold), 1);
    QUANTAP_NATIVE_EXPECT(!std::filesystem::exists(missing));
    QUANTAP_NATIVE_EXPECT_EQ(quantap_track_rate_store_is_ready(cold), 0);
    quantap_track_rate_store_close(cold);
    removeTree(dir);
}

void testRemovePresentAbsentAndMissingFile() {
    const auto dir = makeTempDir();
    const auto url = dir / "track-rate.sqlite";
    auto* store = openStore(url);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_track_rate_store_remember(store, 9, 4), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_track_rate_store_remove(store, 9), 1);
    int64_t rate = -1;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_track_rate_store_lookup(store, 9, &rate), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_track_rate_store_remove(store, 9), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_track_rate_store_is_ready(store), 1);
    quantap_track_rate_store_close(store);

    const auto missing = dir / "gone.sqlite";
    auto* cold = openStore(missing);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_track_rate_store_remove(cold, 9), 1);
    QUANTAP_NATIVE_EXPECT(!std::filesystem::exists(missing));
    quantap_track_rate_store_close(cold);
    removeTree(dir);
}

void testConcurrentRememberLookup() {
    const auto dir = makeTempDir();
    const auto url = dir / "track-rate.sqlite";
    auto* store = openStore(url);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_track_rate_store_warm_open(store), 1);
    constexpr int kWriters = 8;
    constexpr int kIters = 40;
    std::vector<std::thread> threads;
    threads.reserve(static_cast<size_t>(kWriters * 2));
    for (int i = 0; i < kWriters; ++i) {
        const int64_t key = 100 + i;
        threads.emplace_back([store, key]() {
            for (int n = 0; n < kIters; ++n) {
                (void)quantap_track_rate_store_remember(store, key, n % 6);
            }
        });
        threads.emplace_back([store, key]() {
            int64_t rate = -1;
            for (int n = 0; n < kIters; ++n) {
                (void)quantap_track_rate_store_lookup(store, key, &rate);
            }
        });
    }
    for (auto& thread : threads) {
        thread.join();
    }
    QUANTAP_NATIVE_EXPECT_EQ(quantap_track_rate_store_is_ready(store), 1);
    int64_t rate = -1;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_track_rate_store_lookup(store, 100, &rate), 1);
    QUANTAP_NATIVE_EXPECT(rate >= 0);
    QUANTAP_NATIVE_EXPECT(rate <= 5);
    quantap_track_rate_store_close(store);
    removeTree(dir);
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(TrackRateStoreBridgePolicyTests) {
    testCreateRejectsNullAndEmptyPath();
    testBusyTimeoutAndRecreatePolicy();
    testInitDoesNotOpenUntilWarmOpenOrFirstUse();
    testMissHitOverwriteAndInvalidRate();
    testEmptyAndCorruptRecreate();
    testClearAllWipesRowsKeepsReadyAndMissingFile();
    testRemovePresentAbsentAndMissingFile();
    testConcurrentRememberLookup();
}

} // namespace sub_1

namespace sub_2 {
namespace {

void testGuardUnlocksOnScopeExit() {
    quantap::support::UnfairLock lock;
    {
        quantap::support::UnfairLockGuard guard(lock);
        QUANTAP_NATIVE_EXPECT(!lock.tryLock());
    }
    QUANTAP_NATIVE_EXPECT(lock.tryLock());
    lock.unlock();
}

void testEarlyUnlockLetsTheSameThreadLockAgain() {
    quantap::support::UnfairLock lock;
    quantap::support::UnfairLockGuard guard(lock);
    guard.unlock();
    QUANTAP_NATIVE_EXPECT(lock.tryLock());
    lock.unlock();
    guard.unlock();
}

void testTwoThreadsCannotOverlapTheCriticalSection() {
    quantap::support::UnfairLock lock;
    std::atomic<int> inside{0};
    std::atomic<int> overlap{0};
    std::atomic<int> total{0};
    auto worker = [&]() {
        for (int i = 0; i < 200; ++i) {
            quantap::support::UnfairLockGuard guard(lock);
            const int now = inside.fetch_add(1, std::memory_order_acq_rel);
            if (now != 0) {
                overlap.fetch_add(1, std::memory_order_relaxed);
            }
            total.fetch_add(1, std::memory_order_relaxed);
            inside.fetch_sub(1, std::memory_order_acq_rel);
        }
    };
    std::thread a(worker);
    std::thread b(worker);
    a.join();
    b.join();
    QUANTAP_NATIVE_EXPECT_EQ(overlap.load(std::memory_order_acquire), 0);
    QUANTAP_NATIVE_EXPECT_EQ(total.load(std::memory_order_acquire), 400);
}

void testTryLockFailsWhileAnotherThreadHoldsIt() {
    quantap::support::UnfairLock lock;
    std::atomic<int> held{0};
    std::atomic<int> sawBusy{0};
    std::thread holder([&]() {
        lock.lock();
        held.store(1, std::memory_order_release);
        while (sawBusy.load(std::memory_order_acquire) == 0) {
        }
        lock.unlock();
    });
    while (held.load(std::memory_order_acquire) == 0) {
    }
    QUANTAP_NATIVE_EXPECT(!lock.tryLock());
    sawBusy.store(1, std::memory_order_release);
    holder.join();
    QUANTAP_NATIVE_EXPECT(lock.tryLock());
    lock.unlock();
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(UnfairLockLifetimeTests) {
    testGuardUnlocksOnScopeExit();
    testEarlyUnlockLetsTheSameThreadLockAgain();
    testTwoThreadsCannotOverlapTheCriticalSection();
    testTryLockFailsWhileAnotherThreadHoldsIt();
}

} // namespace sub_2

namespace sub_3 {
namespace {

using quantap::native_test::tap_pack::scalarWordIngress;
inline auto scalarWord(auto... a) { return scalarWordIngress(a...); }
using quantap::native_test::tap_pack::expectFloatBits;
inline void expectBits(float g, float w) { expectFloatBits(g, w); }

struct StereoList {
    UInt32 mNumberBuffers;
    AudioBuffer mBuffers[2];
};

void fillBytes(uint8_t* p, int n, int seed) {
    for (int i = 0; i < n; ++i) p[i] = (uint8_t)(seed + i * 13);
}

void storePacked24(uint8_t* p, int32_t native) {
    const uint32_t u = (uint32_t)native & 0x00FFFFFFu;
    p[0] = (uint8_t)u;
    p[1] = (uint8_t)(u >> 8);
    p[2] = (uint8_t)(u >> 16);
}

void expectWiden(
    int planar,
    int container,
    int bits,
    int alignedHigh,
    int channels,
    int frames,
    int seed,
    int pad) {
    const int ch = channels < 1 ? 1 : channels;
    const int planeBytes = frames * container;
    const int srcBytes = planar ? planeBytes : planeBytes * ch;
    std::vector<uint8_t> left((size_t)srcBytes + (size_t)pad + 16, 0xA5);
    std::vector<uint8_t> right((size_t)planeBytes + (size_t)pad + 16, 0xA5);
    uint8_t* lBase = left.data() + pad;
    uint8_t* rBase = right.data() + pad;
    fillBytes(lBase, srcBytes, seed);
    fillBytes(rBase, planeBytes, seed + 91);

    std::vector<float> wantL((size_t)std::max(frames, 0), 0);
    std::vector<float> wantR((size_t)std::max(frames, 0), 0);
    for (int i = 0; i < frames; ++i) {
        const uint8_t* lp = planar ? lBase + i * container : lBase + i * container * ch;
        const uint8_t* rp = planar
                                ? (ch > 1 ? rBase + i * container : lp)
                                : (ch > 1 ? lp + container : lp);
        wantL[(size_t)i] = (float)scalarWord(lp, container, bits, alignedHigh) / 2147483648.f;
        wantR[(size_t)i] = (float)scalarWord(rp, container, bits, alignedHigh) / 2147483648.f;
    }

    StereoList list{};
    list.mNumberBuffers = planar && ch > 1 ? 2 : 1;
    list.mBuffers[0] = {(UInt32)(planar ? 1 : ch), (UInt32)srcBytes, lBase};
    list.mBuffers[1] = {1, (UInt32)planeBytes, rBase};
    const auto plan = quantap::native_test::makeIntegerTapPlan(channels, container, bits, alignedHigh, planar ? 1 : 0);

    std::vector<float> gotL((size_t)std::max(frames, 0) + 2, 7.f);
    std::vector<float> gotR((size_t)std::max(frames, 0) + 2, 7.f);
    const bool ok = widenTapIntegerABLToPlanarFloatNeon(
        reinterpret_cast<AudioBufferList*>(&list),
        plan,
        frames,
        gotL.data(),
        gotR.data());
    if (frames <= 0) {
        QUANTAP_NATIVE_EXPECT(!ok);
        return;
    }
    QUANTAP_NATIVE_EXPECT(ok);
    for (int i = 0; i < frames; ++i) {
        expectBits(gotL[(size_t)i], wantL[(size_t)i]);
        expectBits(gotR[(size_t)i], wantR[(size_t)i]);
    }
    QUANTAP_NATIVE_EXPECT_FLOAT6(gotL[(size_t)frames], 7.f);
    QUANTAP_NATIVE_EXPECT_FLOAT6(gotR[(size_t)frames], 7.f);
}

void testPackedInt24MatchesScalarOnRemaindersAndUnaligned() {
    const int lengths[] = {0, 1, 2, 3, 4, 5, 7, 8, 11, 16};
    for (int frames : lengths) {
        expectWiden(0, 3, 24, 0, 2, frames, 3, 0);
        expectWiden(1, 3, 24, 0, 2, frames, 11, 0);
        expectWiden(0, 3, 24, 0, 1, frames, 17, 0);
        expectWiden(0, 3, 24, 0, 2, frames, 23, 1);
        expectWiden(1, 3, 24, 0, 2, frames, 29, 1);
        expectWiden(0, 3, 24, 0, 3, frames, 71, 0);
        expectWiden(1, 3, 24, 0, 1, frames, 73, 0);
    }
}

void testPlanarInt16And24In32MatchScalar() {
    const int lengths[] = {1, 3, 5, 8, 11};
    for (int frames : lengths) {
        expectWiden(1, 2, 16, 0, 2, frames, 41, 0);
        expectWiden(1, 4, 24, 0, 2, frames, 43, 0);
        expectWiden(1, 4, 24, 1, 2, frames, 47, 0);
        expectWiden(0, 2, 16, 0, 2, frames, 53, 0);
        expectWiden(0, 4, 24, 0, 2, frames, 59, 0);
        expectWiden(0, 4, 24, 1, 2, frames, 61, 0);
    }
}

void testPackedInt24FullScaleNegative() {
    constexpr int frames = 5;
    std::vector<uint8_t> src((size_t)frames * 6, 0);
    for (int i = 0; i < frames; ++i) {
        storePacked24(src.data() + i * 6, i == 0 ? -8388608 : 1000 * i);
        storePacked24(src.data() + i * 6 + 3, i == 4 ? -8388608 : -1000 * i);
    }
    StereoList list{};
    list.mNumberBuffers = 1;
    list.mBuffers[0] = {2, (UInt32)(frames * 6), src.data()};
    const auto plan = quantap::native_test::makeIntegerTapPlan(2, 3, 24);
    float gotL[frames]{};
    float gotR[frames]{};
    QUANTAP_NATIVE_EXPECT(widenTapIntegerABLToPlanarFloatNeon(
        reinterpret_cast<AudioBufferList*>(&list), plan, frames, gotL, gotR));
    expectBits(gotL[0], -1.f);
    expectBits(gotR[4], -1.f);
    expectBits(gotL[1], (float)((int32_t)1000 << 8) / 2147483648.f);
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(WidenTapIntegerABLPolicyTests) {
    testPackedInt24MatchesScalarOnRemaindersAndUnaligned();
    testPlanarInt16And24In32MatchScalar();
    testPackedInt24FullScaleNegative();
}

} // namespace sub_3
