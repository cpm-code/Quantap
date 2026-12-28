#include "DSPBlockInternal.hpp"
#include "DSPBlockXInternal.h"
#include "NativeTestAssert.hpp"
#include "TapPath.h"

#include <atomic>
#include <chrono>
#include <thread>
#include <vector>

namespace {

void testNullptrGuards() {
    quantap_dsp_run_retain(nullptr);
    quantap_dsp_run_release(nullptr);
    quantap_dsp_run_wait_readers(nullptr);
    quantap_tap_path_retain(nullptr);
    quantap_tap_path_release(nullptr);
    quantap_tap_path_destroy(nullptr);
}

void testDSPRunWaitZeroReadersReturnsImmediately() {
    QuantapDSPRun* run = quantap_dsp_run_create();
    QUANTAP_NATIVE_EXPECT(run != nullptr);
    if (run == nullptr) {
        return;
    }
    const auto t0 = std::chrono::steady_clock::now();
    quantap_dsp_run_wait_readers(run);
    const auto elapsedMs =
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
    QUANTAP_NATIVE_EXPECT(elapsedMs < 200);
    quantap_dsp_run_destroy(run);
}

void testDSPRunWaitBlocksUntilLastReaderReleases() {
    QuantapDSPRun* run = quantap_dsp_run_create();
    QUANTAP_NATIVE_EXPECT(run != nullptr);
    if (run == nullptr) {
        return;
    }
    quantap_dsp_run_retain(run);
    quantap_dsp_run_retain(run);

    std::atomic<bool> waitFinished{false};
    std::thread waiter([&] {
        quantap_dsp_run_wait_readers(run);
        waitFinished.store(true, std::memory_order_release);
    });

    std::this_thread::sleep_for(std::chrono::milliseconds(15));
    QUANTAP_NATIVE_EXPECT(!waitFinished.load(std::memory_order_acquire));

    quantap_dsp_run_release(run);
    std::this_thread::sleep_for(std::chrono::milliseconds(15));
    QUANTAP_NATIVE_EXPECT(!waitFinished.load(std::memory_order_acquire));

    quantap_dsp_run_release(run);
    waiter.join();
    QUANTAP_NATIVE_EXPECT(waitFinished.load(std::memory_order_acquire));
    quantap_dsp_run_destroy(run);
}

void testDSPRunMultiThreadReaderStress() {
    QuantapDSPRun* run = quantap_dsp_run_create();
    QUANTAP_NATIVE_EXPECT(run != nullptr);
    if (run == nullptr) {
        return;
    }
    std::atomic<bool> stop{false};
    std::vector<std::thread> readers;
    readers.reserve(4);
    for (int t = 0; t < 4; ++t) {
        readers.emplace_back([&] {
            while (!stop.load(std::memory_order_acquire)) {
                quantap_dsp_run_retain(run);
                std::this_thread::yield();
                quantap_dsp_run_release(run);
            }
        });
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    stop.store(true, std::memory_order_release);
    for (auto& r : readers) {
        r.join();
    }
    quantap_dsp_run_wait_readers(run);
    QUANTAP_NATIVE_EXPECT_EQ(run->readers.load(std::memory_order_acquire), 0);
    quantap_dsp_run_destroy(run);
}

void testTapPathDestroyBlocksUntilReaderReleases() {
    QuantapTapPath* path = quantap_tap_path_create();
    QUANTAP_NATIVE_EXPECT(path != nullptr);
    if (path == nullptr) {
        return;
    }
    quantap_tap_path_retain(path);

    std::atomic<bool> destroyed{false};
    std::thread destroyer([&] {
        quantap_tap_path_destroy(path);
        destroyed.store(true, std::memory_order_release);
    });

    std::this_thread::sleep_for(std::chrono::milliseconds(15));
    QUANTAP_NATIVE_EXPECT(!destroyed.load(std::memory_order_acquire));

    quantap_tap_path_release(path);
    destroyer.join();
    QUANTAP_NATIVE_EXPECT(destroyed.load(std::memory_order_acquire));
}

void testTapPathMultiThreadReaderStress() {
    QuantapTapPath* path = quantap_tap_path_create();
    QUANTAP_NATIVE_EXPECT(path != nullptr);
    if (path == nullptr) {
        return;
    }
    std::atomic<bool> stop{false};
    std::vector<std::thread> readers;
    readers.reserve(4);
    for (int t = 0; t < 4; ++t) {
        readers.emplace_back([&] {
            while (!stop.load(std::memory_order_acquire)) {
                quantap_tap_path_retain(path);
                std::this_thread::yield();
                quantap_tap_path_release(path);
            }
        });
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    stop.store(true, std::memory_order_release);
    for (auto& r : readers) {
        r.join();
    }
    quantap_tap_path_destroy(path);
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(ReaderDrainConcurrencyTests) {
    testNullptrGuards();
    testDSPRunWaitZeroReadersReturnsImmediately();
    testDSPRunWaitBlocksUntilLastReaderReleases();
    testDSPRunMultiThreadReaderStress();
    testTapPathDestroyBlocksUntilReaderReleases();
    testTapPathMultiThreadReaderStress();
}
