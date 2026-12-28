#include "AnalyserUtilityGatherBridge.h"
#include "Control.h"
#include "FormatCoordinatorBridge.h"
#include "MixHALFlow.h"
#include "NativeTestAssert.hpp"
#include "QuiescedGlobal.hpp"
#include "ReclockState.h"
#include "SerialQueueDispatch.hpp"
#include "SharedBufferTryLock.hpp"
#include "SharedMeterBufferBridge.h"
#include "SpectrumSharedBufferBridge.h"
#include "UPnPControlBridge.h"
#include "UPnPBridge.h"

#include <CoreAudio/AudioHardware.h>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <dispatch/dispatch.h>
#include <thread>

namespace {

struct TaggedFrame {
    uint64_t seq = 0;
    uint64_t a = 0;
    uint64_t b = 0;
    uint64_t checksum = 0;
};

uint64_t computeChecksum(uint64_t seq, uint64_t a, uint64_t b) {
    return (seq * 0x9E3779B97F4A7C15ULL) ^ (a + 0x517CC1B727220A95ULL) ^ (b << 7);
}

void testAtomicSeqlockSlotAndTryPublishContention() {
    quantapSharedBuffer::TryPublishSlot<TaggedFrame> slot;
    quantap::support::UnfairLock lock;
    const TaggedFrame seed{1, 10, 20, computeChecksum(1, 10, 20)};
    slot.seed(seed);

    std::atomic<bool> stop{false};
    std::atomic<int> readersReady{0};
    std::atomic<uint64_t> reads{0};

    auto readerBody = [&]() {
        readersReady.fetch_add(1, std::memory_order_release);
        do {
            TaggedFrame snap{};
            slot.trySnapshot(lock, snap, seed);
            QUANTAP_NATIVE_EXPECT_EQ(
                snap.checksum, computeChecksum(snap.seq, snap.a, snap.b));
            reads.fetch_add(1, std::memory_order_relaxed);
        } while (!stop.load(std::memory_order_acquire));
    };
    std::thread readerA(readerBody);
    std::thread readerB(readerBody);
    while (readersReady.load(std::memory_order_acquire) < 2) {
        std::this_thread::yield();
    }

    std::thread writer([&]() {
        for (uint64_t i = 2; i <= 3000; ++i) {
            const uint64_t a = i * 3;
            const uint64_t b = i * 7;
            const TaggedFrame next{i, a, b, computeChecksum(i, a, b)};
            quantap::support::UnfairLockGuard guard(lock);
            slot.live = next;
            slot.cached.store(next);
        }
        stop.store(true, std::memory_order_release);
    });
    writer.join();
    readerA.join();
    readerB.join();

    // Hold the lock explicitly to force the contention fallback path.
    lock.lock();
    TaggedFrame contended{};
    slot.trySnapshot(lock, contended, seed);
    QUANTAP_NATIVE_EXPECT_EQ(contended.seq, 3000u);
    QUANTAP_NATIVE_EXPECT_EQ(
        contended.checksum, computeChecksum(contended.seq, contended.a, contended.b));
    QUANTAP_NATIVE_EXPECT(!slot.tryPublish(lock, seed));
    lock.unlock();
    QUANTAP_NATIVE_EXPECT(reads.load(std::memory_order_relaxed) > 0u);
}

void testVUMeterAndSpectrumStoreConcurrentSnapshots() {
    QuantapVUMeterStore* vu = quantap_vu_meter_store_create();
    QuantapSpectrumStore* spec = quantap_spectrum_store_create();
    QUANTAP_NATIVE_EXPECT(vu != nullptr && spec != nullptr);

    std::atomic<bool> done{false};
    std::thread publisher([&]() {
        QuantapSpectrumLaneIn emptyLanes[quantapSpectrumLaneCount]{};
        for (uint64_t hop = 1; hop <= 400; ++hop) {
            QuantapVUMeterFrame f = quantap_vu_meter_frame_silent();
            f.tap.l = static_cast<float>(hop) * 0.001f;
            f.tap.r = f.tap.l;
            f.seconds = static_cast<double>(hop);
            quantap_vu_meter_store_publish(vu, &f);

            QuantapDelayFrameSnap d{1, static_cast<int>(hop), static_cast<int>(hop * 2), 2};
            quantap_vu_meter_store_publish_delay(vu, &d);

            QuantapSpectrumFrameScalars s = quantap_spectrum_frame_scalars_silent();
            s.hopSeq = hop;
            s.sourceOutBits = 24;
            quantap_spectrum_store_publish(spec, emptyLanes, &s);
        }
        done.store(true, std::memory_order_release);
    });

    auto readerFn = [&]() {
        while (!done.load(std::memory_order_acquire)) {
            QuantapVUMeterFrame disp{};
            QuantapVUMeterFrame snap{};
            QuantapDelayFrameSnap delay{};
            quantap_vu_meter_store_take_display(vu, &disp);
            quantap_vu_meter_store_snapshot(vu, &snap);
            quantap_vu_meter_store_snapshot_delay(vu, &delay);
            QUANTAP_NATIVE_EXPECT(disp.seconds >= 0.0);
            QUANTAP_NATIVE_EXPECT(snap.seconds >= 0.0);
            QUANTAP_NATIVE_EXPECT(delay.tapFrames >= 0);

            QuantapSpectrumChrome chrome{};
            quantap_spectrum_store_snapshot_chrome(spec, &chrome);
            const uint64_t hop = quantap_spectrum_store_hop_seq(spec);
            QUANTAP_NATIVE_EXPECT(chrome.hopSeq <= 400u);
            QUANTAP_NATIVE_EXPECT(hop <= 400u);
        }
    };
    std::thread r1(readerFn);
    std::thread r2(readerFn);
    publisher.join();
    r1.join();
    r2.join();

    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_store_hop_seq(spec), 400u);
    quantap_vu_meter_store_reset(vu);
    quantap_spectrum_store_reset(spec);
    quantap_vu_meter_store_destroy(vu);
    quantap_spectrum_store_destroy(spec);
}

struct MixHALCallbackCanary {
    std::atomic<int> hits{0};
    std::atomic<double> lastHz{0.0};
    bool removeReentrantly = false;
};

void onMixHALFired(void* ctx, double hz) {
    auto* canary = static_cast<MixHALCallbackCanary*>(ctx);
    if (canary == nullptr) return;
    canary->lastHz.store(hz, std::memory_order_release);
    canary->hits.fetch_add(1, std::memory_order_release);
    if (canary->removeReentrantly) {
        quantap_mix_hal_listener_remove();
    }
}

void testMixHALListenerAndAnalyserPumpAndReclockBox() {
    MixHALCallbackCanary canary{};
    canary.removeReentrantly = true;
    const int32_t installStatus = quantap_mix_hal_listener_install(
        AudioObjectID(kAudioObjectSystemObject), nullptr, onMixHALFired, &canary);
    if (installStatus == 0) {
        quantap_mix_hal_listener_test_fire(96000.0);
        QUANTAP_NATIVE_EXPECT_EQ(canary.hits.load(std::memory_order_acquire), 1);
        QUANTAP_NATIVE_EXPECT_EQ(canary.lastHz.load(std::memory_order_acquire), 96000.0);
    }
    quantap_mix_hal_listener_remove();

    for (int iter = 0; iter < 10; ++iter) {
        std::atomic<int> vuTicks{0};
        std::atomic<int> specTicks{0};
        dispatch_queue_t vuQ = dispatch_queue_create("com.quantap.test.vu", DISPATCH_QUEUE_SERIAL);
        dispatch_queue_t spQ = dispatch_queue_create("com.quantap.test.spec", DISPATCH_QUEUE_SERIAL);
        QuantapAnalyserUtilityPump* pump = quantap_analyser_utility_pump_create();
        quantap_analyser_utility_pump_set_tap_vu_tick(
            pump,
            [](void* raw) { static_cast<std::atomic<int>*>(raw)->fetch_add(1, std::memory_order_relaxed); },
            &vuTicks);
        quantap_analyser_utility_pump_set_spectrum_tick(
            pump,
            [](void* raw) { static_cast<std::atomic<int>*>(raw)->fetch_add(1, std::memory_order_relaxed); },
            &specTicks);
        quantap_analyser_utility_pump_start_tap_vu(pump, vuQ);
        quantap_analyser_utility_pump_start_spectrum(pump, spQ);
        quantap_analyser_utility_pump_start_tap_vu(pump, vuQ);
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
        quantap_analyser_utility_pump_stop_tap_vu(pump);
        quantap_analyser_utility_pump_stop_spectrum(pump);
        quantap_analyser_utility_pump_destroy(pump);
        dispatch_release(vuQ);
        dispatch_release(spQ);
    }

    std::atomic<int> flips{0};
    QuantapReclockBox* box = quantap_reclock_box_create(
        [](void* raw, int) { static_cast<std::atomic<int>*>(raw)->fetch_add(1, std::memory_order_relaxed); },
        &flips);
    quantap_reclock_box_set_streaming(box, 1);
    std::thread t1([&]() {
        for (int i = 0; i < 300; ++i) {
            const uint64_t g = quantap_reclock_box_bump(box);
            (void)quantap_reclock_box_begin(box, kPCMRate48000, g);
            (void)quantap_reclock_box_mark_ready(box, kPCMRate48000, g, kPCMRate44100);
        }
    });
    std::thread t2([&]() {
        for (int i = 0; i < 300; ++i) {
            QuantapReclockState out{};
            QUANTAP_NATIVE_EXPECT_EQ(quantap_reclock_box_export(box, &out), 1);
            (void)quantap_reclock_box_ingest_on(box);
            (void)quantap_reclock_box_matches(box, kPCMRate48000, kPCMRate44100);
        }
    });
    t1.join();
    t2.join();
    QUANTAP_NATIVE_EXPECT(flips.load(std::memory_order_relaxed) > 0);
    quantap_reclock_box_destroy(box);

    QuantapFormatCoordinator* fc = quantap_format_coordinator_create();
    QUANTAP_NATIVE_EXPECT_EQ(quantap_format_coordinator_notified_playing(fc), -1);
    std::thread fcWriter([&]() {
        for (int i = 0; i < 200; ++i) {
            (void)quantap_format_coordinator_apply_playback(fc, i & 1);
        }
    });
    std::thread fcReader([&]() {
        for (int i = 0; i < 200; ++i) {
            const int playing = quantap_format_coordinator_is_playing(fc);
            const int notified = quantap_format_coordinator_notified_playing(fc);
            QUANTAP_NATIVE_EXPECT(playing == 0 || playing == 1);
            QUANTAP_NATIVE_EXPECT(notified == -1 || notified == 0 || notified == 1);
        }
    });
    fcWriter.join();
    fcReader.join();
    quantap_format_coordinator_destroy(fc);
}

int32_t dmrEventStub(int32_t kind, const QuantapDMREvent*, void*) {
    if (kind == quantapDMREventStreamPort) {
        return 19555;
    }
    return 4;
}

void testDMRRendererConcurrentURIAndQueueDrainLifetime() {
    for (int iter = 0; iter < 12; ++iter) {
        dispatch_queue_t q = dispatch_queue_create("com.quantap.test.dmr", DISPATCH_QUEUE_SERIAL);
        QuantapDMRRenderer* dmr = quantap_dmr_renderer_create(q, dmrEventStub, nullptr);
        QUANTAP_NATIVE_EXPECT(dmr != nullptr);

        // Hammer uri/state/bytes_received while halt mutates state on another thread.
        std::atomic<bool> stop{false};
        std::thread mutator([&]() {
            for (int i = 0; i < 150; ++i) {
                quantap_dmr_renderer_set_frame(dmr, 8, 1);
                quantap_dmr_renderer_set_format_hint(dmr, 96000.0, 24, 2);
                quantap_dmr_renderer_halt(dmr);
            }
            stop.store(true, std::memory_order_release);
        });
        std::thread readerA([&]() {
            char uriBuf[256]{};
            while (!stop.load(std::memory_order_acquire)) {
                (void)quantap_dmr_renderer_uri(dmr, uriBuf, sizeof(uriBuf));
                (void)quantap_dmr_renderer_state(dmr, 0);
                (void)quantap_dmr_renderer_bytes_received(dmr);
            }
        });
        std::thread readerB([&]() {
            char uriBuf[256]{};
            while (!stop.load(std::memory_order_acquire)) {
                (void)quantap_dmr_renderer_uri(dmr, uriBuf, sizeof(uriBuf));
                (void)quantap_dmr_renderer_state(dmr, 1);
            }
        });
        mutator.join();
        readerA.join();
        readerB.join();

        // Release caller reference to `q` before destroy to verify renderer retains/drains it.
        dispatch_release(q);
        quantap_dmr_renderer_destroy(dmr);
    }
}

struct QuiescedTarget {
    std::atomic<uint64_t> counter{0};
    std::atomic<bool> destroyed{false};
};

void testQuiescedGlobalConcurrentBorrowAndUnpublish() {
    quantap::support::QuiescedGlobal<QuiescedTarget> slot;
    QUANTAP_NATIVE_EXPECT_EQ(slot.peek(), nullptr);
    QUANTAP_NATIVE_EXPECT(!slot.withBorrowed([](QuiescedTarget*) {}));

    for (int iter = 0; iter < 64; ++iter) {
        auto* target = new QuiescedTarget();
        slot.publish(target);
        QUANTAP_NATIVE_EXPECT_EQ(slot.peek(), target);

        std::atomic<bool> stop{false};
        auto readerFn = [&]() {
            while (!stop.load(std::memory_order_acquire)) {
                slot.withBorrowed([](QuiescedTarget* t) {
                    QUANTAP_NATIVE_EXPECT(!t->destroyed.load(std::memory_order_acquire));
                    t->counter.fetch_add(1, std::memory_order_relaxed);
                });
            }
        };
        std::thread r1(readerFn);
        std::thread r2(readerFn);
        while (target->counter.load(std::memory_order_relaxed) < 8) {
            std::this_thread::yield();
        }

        QUANTAP_NATIVE_EXPECT(slot.unpublishAndWait(target));
        QUANTAP_NATIVE_EXPECT_EQ(slot.peek(), nullptr);
        QUANTAP_NATIVE_EXPECT(!slot.unpublishAndWait(target));
        target->destroyed.store(true, std::memory_order_release);
        delete target;

        stop.store(true, std::memory_order_release);
        r1.join();
        r2.join();
        QUANTAP_NATIVE_EXPECT(!slot.withBorrowed([](QuiescedTarget*) {}));
    }
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(SeqlockAndUnifiedBridgeLifetimeTests) {
    testAtomicSeqlockSlotAndTryPublishContention();
    testVUMeterAndSpectrumStoreConcurrentSnapshots();
    testMixHALListenerAndAnalyserPumpAndReclockBox();
    testDMRRendererConcurrentURIAndQueueDrainLifetime();
    testQuiescedGlobalConcurrentBorrowAndUnpublish();
}
