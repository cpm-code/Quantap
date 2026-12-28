#include <atomic>
#include <chrono>
#include <cstdint>
#include <thread>
#include <vector>

#include "Control.h"
#include "ControlClock.hpp"
#include "ControlCommandQueue.hpp"
#include "ControlLoop.hpp"
#include "ControlSnapshot.hpp"
#include "ControlTestHelpers.hpp"
#include "DACQuitClose.h"
#include "GridHuntPlayExecutionBridge.h"
#include "MusicPostLockBridge.h"
#include "NativeTestAssert.hpp"
#include "SourceToSinkInternal.hpp"
#include "TrackRateNotify.h"

namespace {

using quantap::control::CommandQueue;
using quantap::control::ControlLoop;
using quantap::control::PublishedSnapshot;
using quantap::control::VirtualClock;
using quantap::native_test::FakeHALPort;

QuantapControlCommand command(int32_t kind, uint64_t token, uint32_t device = 0) {
    QuantapControlCommand out{};
    out.kind = kind;
    out.token = token;
    out.device = device;
    return out;
}

void testQueueFIFOAndFull() {
    CommandQueue<uint64_t, 4> queue;
    for (uint64_t round = 0; round < 3; ++round) {
        for (uint64_t i = 0; i < 4; ++i) {
            QUANTAP_NATIVE_EXPECT(queue.push(round * 10 + i));
        }
        QUANTAP_NATIVE_EXPECT(!queue.push(99));
        uint64_t value = 0;
        for (uint64_t i = 0; i < 4; ++i) {
            QUANTAP_NATIVE_EXPECT(queue.pop(value));
            QUANTAP_NATIVE_EXPECT_EQ(value, round * 10 + i);
        }
        QUANTAP_NATIVE_EXPECT(!queue.pop(value));
    }
}

void testQueueManyProducersKeepPerProducerOrder() {
    constexpr uint64_t kProducers = 4;
    constexpr uint64_t kPerProducer = 20000;
    CommandQueue<uint64_t, 1024> queue;
    std::vector<std::thread> producers;
    producers.reserve(kProducers);
    for (uint64_t p = 0; p < kProducers; ++p) {
        producers.emplace_back([&queue, p] {
            for (uint64_t i = 0; i < kPerProducer; ++i) {
                while (!queue.push((p << 32) | i)) {
                    std::this_thread::yield();
                }
            }
        });
    }
    std::vector<uint64_t> next(kProducers, 0);
    uint64_t received = 0;
    bool ordered = true;
    while (received < kProducers * kPerProducer) {
        uint64_t value = 0;
        if (!queue.pop(value)) {
            std::this_thread::yield();
            continue;
        }
        const uint64_t producer = value >> 32;
        const uint64_t index = value & 0xFFFFFFFFU;
        ordered = ordered && producer < kProducers && next[producer] == index;
        if (producer < kProducers) {
            next[producer] = index + 1;
        }
        ++received;
    }
    for (auto& t : producers) {
        t.join();
    }
    QUANTAP_NATIVE_EXPECT(ordered);
    QUANTAP_NATIVE_EXPECT_EQ(received, kProducers * kPerProducer);
}

struct Words {
    uint64_t a;
    uint64_t b;
    uint64_t c;
    uint64_t d;
};

void testSnapshotReadsAreNeverTorn() {
    PublishedSnapshot<Words> snapshot;
    std::atomic<bool> done{false};
    std::thread writer([&] {
        for (uint64_t i = 1; i <= 200000; ++i) {
            snapshot.publish(Words{i, i, i, i});
        }
        done.store(true, std::memory_order_release);
    });
    bool consistent = true;
    uint64_t last = 0;
    bool monotonic = true;
    while (!done.load(std::memory_order_acquire)) {
        const Words w = snapshot.read();
        consistent = consistent && w.a == w.b && w.b == w.c && w.c == w.d;
        monotonic = monotonic && w.a >= last;
        last = w.a;
    }
    writer.join();
    QUANTAP_NATIVE_EXPECT(consistent);
    QUANTAP_NATIVE_EXPECT(monotonic);
    QUANTAP_NATIVE_EXPECT_EQ(snapshot.read().d, 200000U);
    QUANTAP_NATIVE_EXPECT_EQ(snapshot.publishes(), 200000U);
}

void testVirtualClockMovesOnlyByHand() {
    VirtualClock clock(5);
    QUANTAP_NATIVE_EXPECT_EQ(clock.nowNs(), 5U);
    clock.advance(1000);
    QUANTAP_NATIVE_EXPECT_EQ(clock.nowNs(), 1005U);
}

void testManualLoopAppliesOnlyWhenPumped() {
    FakeHALPort hal;
    VirtualClock clock(100);
    ControlLoop loop(ControlLoop::Mode::kManual, hal, clock);
    QUANTAP_NATIVE_EXPECT(loop.post(command(quantapControlCommandPing, 1)));
    QUANTAP_NATIVE_EXPECT(loop.post(command(quantapControlCommandPing, 2)));
    QUANTAP_NATIVE_EXPECT(loop.post(command(quantapControlCommandNop, 3)));
    QUANTAP_NATIVE_EXPECT_EQ(loop.snapshot().commandsApplied, 0U);
    QUANTAP_NATIVE_EXPECT_EQ(loop.pump(2), 2U);
    QuantapControlSnapshot snap = loop.snapshot();
    QUANTAP_NATIVE_EXPECT_EQ(snap.sequence, 1U);
    QUANTAP_NATIVE_EXPECT_EQ(snap.pings, 2U);
    QUANTAP_NATIVE_EXPECT_EQ(snap.lastToken, 2U);
    QUANTAP_NATIVE_EXPECT_EQ(snap.nowNs, 100U);
    clock.advance(50);
    QUANTAP_NATIVE_EXPECT_EQ(loop.pump(8), 1U);
    snap = loop.snapshot();
    QUANTAP_NATIVE_EXPECT_EQ(snap.sequence, 2U);
    QUANTAP_NATIVE_EXPECT_EQ(snap.commandsApplied, 3U);
    QUANTAP_NATIVE_EXPECT_EQ(snap.lastCommandKind, quantapControlCommandNop);
    QUANTAP_NATIVE_EXPECT_EQ(snap.nowNs, 150U);
    QUANTAP_NATIVE_EXPECT_EQ(loop.pump(8), 0U);
    QUANTAP_NATIVE_EXPECT_EQ(loop.snapshot().sequence, 2U);
    QUANTAP_NATIVE_EXPECT(hal.mCalls.empty());
}

void testManualLoopRejectsWhenFull() {
    FakeHALPort hal;
    VirtualClock clock;
    ControlLoop loop(ControlLoop::Mode::kManual, hal, clock);
    for (std::size_t i = 0; i < ControlLoop::kQueueCapacity; ++i) {
        QUANTAP_NATIVE_EXPECT(loop.post(command(quantapControlCommandPing, i)));
    }
    QUANTAP_NATIVE_EXPECT(!loop.post(command(quantapControlCommandPing, 0)));
    QUANTAP_NATIVE_EXPECT_EQ(loop.pump(UINT32_MAX), static_cast<uint32_t>(ControlLoop::kQueueCapacity));
}

void testProbeNominalRateGoesThroughHALPort() {
    FakeHALPort hal;
    hal.mRate = 96000;
    VirtualClock clock;
    ControlLoop loop(ControlLoop::Mode::kManual, hal, clock);
    loop.post(command(quantapControlCommandProbeNominalRate, 7, 42));
    loop.pump(1);
    QuantapControlSnapshot snap = loop.snapshot();
    QUANTAP_NATIVE_EXPECT_EQ(snap.lastNominalRate, 96000);
    QUANTAP_NATIVE_EXPECT_EQ(snap.lastDevice, 42U);
    QUANTAP_NATIVE_EXPECT_EQ(snap.lastHALStatus, 0);
    QUANTAP_NATIVE_EXPECT_EQ(hal.mCalls.size(), 1U);
    QUANTAP_NATIVE_EXPECT(hal.mCalls[0].kind == quantap::native_test::FakeHALCallKind::kNominalRate);
    QUANTAP_NATIVE_EXPECT_EQ(hal.mCalls[0].device, 42U);

    hal.mStatus = 560227702; // '!dev'
    loop.post(command(quantapControlCommandProbeNominalRate, 8, 43));
    loop.pump(1);
    snap = loop.snapshot();
    QUANTAP_NATIVE_EXPECT_EQ(snap.lastHALStatus, 560227702);
    QUANTAP_NATIVE_EXPECT_EQ(snap.lastNominalRate, 0);
}

void testThreadedLoopDrainsWithoutPump() {
    constexpr uint64_t kPings = 5000;
    FakeHALPort hal;
    VirtualClock clock;
    ControlLoop loop(ControlLoop::Mode::kThreaded, hal, clock);
    QUANTAP_NATIVE_EXPECT_EQ(loop.pump(10), 0U);
    for (uint64_t i = 1; i <= kPings; ++i) {
        while (!loop.post(command(quantapControlCommandPing, i))) {
            std::this_thread::yield();
        }
    }
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (loop.snapshot().pings < kPings && std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(std::chrono::microseconds(100));
    }
    QUANTAP_NATIVE_EXPECT_EQ(loop.snapshot().pings, kPings);
    QUANTAP_NATIVE_EXPECT_EQ(loop.snapshot().lastToken, kPings);
}

void testCAPIManualVirtual() {
    QUANTAP_NATIVE_EXPECT(quantap_control_create(7, quantapControlClockSteady) == nullptr);
    QUANTAP_NATIVE_EXPECT(quantap_control_create(quantapControlModeManual, 7) == nullptr);
    QuantapControl* control = quantap_control_create(quantapControlModeManual, quantapControlClockVirtual);
    QUANTAP_NATIVE_EXPECT(control != nullptr);
    const QuantapControlCommand ping = command(quantapControlCommandPing, 11);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_control_post(control, &ping), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_control_post(control, nullptr), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_control_advance(control, 2500), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_control_pump(control, 4), 1U);
    QuantapControlSnapshot snap{};
    quantap_control_read_snapshot(control, &snap);
    QUANTAP_NATIVE_EXPECT_EQ(snap.pings, 1U);
    QUANTAP_NATIVE_EXPECT_EQ(snap.lastToken, 11U);
    QUANTAP_NATIVE_EXPECT_EQ(snap.nowNs, 2500U);
    quantap_control_destroy(control);

    QuantapControl* steady = quantap_control_create(quantapControlModeThreaded, quantapControlClockSteady);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_control_advance(steady, 1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_control_pump(steady, 1), 0U);
    quantap_control_destroy(steady);

    QUANTAP_NATIVE_EXPECT_EQ(quantap_control_post(nullptr, &ping), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_control_pump(nullptr, 1), 0U);
    snap.pings = 9;
    quantap_control_read_snapshot(nullptr, &snap);
    QUANTAP_NATIVE_EXPECT_EQ(snap.pings, 0U);
    quantap_control_destroy(nullptr);
}

struct DetachedProbe {
    QuantapControl* mControl = nullptr;
    int mRuns = 0;
    int mOnLoop = 0;
};

int32_t detachedRun(void* raw) {
    auto* probe = static_cast<DetachedProbe*>(raw);
    probe->mRuns += 1;
    probe->mOnLoop += quantap_control_is_loop_thread(probe->mControl);
    return 0;
}

struct SessionDSPProbe {
    int32_t clear = 0;
    int32_t keep = 0;
    int32_t scrub = 0;
    int32_t phase = -1;
    int32_t hold = -1;
    int32_t dsp = -1;
};

void testDetachedRunHasNoCompletionAndKnowsItsThread() {
    QuantapControl* control = quantap_control_create(quantapControlModeManual, quantapControlClockVirtual);
    QuantapControl* other = quantap_control_create(quantapControlModeManual, quantapControlClockVirtual);
    DetachedProbe probe;
    probe.mControl = control;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_control_post_run_detached(control, nullptr, &probe), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_control_post_run_detached(control, detachedRun, &probe), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_control_is_loop_thread(control), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_control_pump(control, 4), 1U);
    QUANTAP_NATIVE_EXPECT_EQ(probe.mRuns, 1);
    QUANTAP_NATIVE_EXPECT_EQ(probe.mOnLoop, 1);
    QuantapControlCompletion done{};
    QUANTAP_NATIVE_EXPECT_EQ(quantap_control_take_completion(control, &done), 0);
    probe.mControl = other;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_control_post_run_detached(control, detachedRun, &probe), 1);
    quantap_control_pump(control, 4);
    QUANTAP_NATIVE_EXPECT_EQ(probe.mOnLoop, 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_control_is_loop_thread(nullptr), 0);
    quantap_control_destroy(other);
    quantap_control_destroy(control);
}

void testHeldCompletionSurvivesAFullQueue() {
    FakeHALPort hal;
    VirtualClock clock;
    ControlLoop loop(ControlLoop::Mode::kManual, hal, clock);
    for (std::size_t i = 1; i <= ControlLoop::kQueueCapacity; ++i) {
        QuantapControlCommand run{};
        run.kind = quantapControlCommandRun;
        run.token = i;
        QUANTAP_NATIVE_EXPECT(loop.post(run));
    }
    QUANTAP_NATIVE_EXPECT_EQ(loop.pump(UINT32_MAX), static_cast<uint32_t>(ControlLoop::kQueueCapacity));
    QuantapControlCommand dropped{};
    dropped.kind = quantapControlCommandRun;
    dropped.token = 0;
    QUANTAP_NATIVE_EXPECT(loop.post(dropped));
    QuantapControlCommand held{};
    held.kind = quantapControlCommandRun;
    held.token = 999;
    QUANTAP_NATIVE_EXPECT(loop.post(held));
    QUANTAP_NATIVE_EXPECT(loop.post(held));
    QUANTAP_NATIVE_EXPECT_EQ(loop.pump(8), 3u);
    int count = 0;
    int saw999 = 0;
    int saw0 = 0;
    QuantapControlCompletion done{};
    while (loop.takeCompletion(done)) {
        count += 1;
        if (done.token == 999) {
            saw999 += 1;
        }
        if (done.token == 0) {
            saw0 += 1;
        }
    }
    QUANTAP_NATIVE_EXPECT_EQ(count, static_cast<int>(ControlLoop::kQueueCapacity) + 1);
    QUANTAP_NATIVE_EXPECT_EQ(saw999, 1);
    QUANTAP_NATIVE_EXPECT_EQ(saw0, 0);
    QUANTAP_NATIVE_EXPECT_EQ(loop.snapshot().completionsDropped, 1u);
}

void testConcurrentStopThreadAndQuitCloseDoNotRace() {
    for (int round = 0; round < 8; ++round) {
        QuantapControl* control = quantap_control_create(quantapControlModeThreaded, quantapControlClockSteady);
        QUANTAP_NATIVE_EXPECT(control != nullptr);
        if (control == nullptr) {
            return;
        }
        std::atomic<int> ready{0};
        std::thread t1([&] {
            ready.fetch_add(1, std::memory_order_release);
            while (ready.load(std::memory_order_acquire) < 2) {
            }
            quantap_control_stop(control);
        });
        std::thread t2([&] {
            ready.fetch_add(1, std::memory_order_release);
            while (ready.load(std::memory_order_acquire) < 2) {
            }
            quantap_control_stop(control);
        });
        t1.join();
        t2.join();
        quantap_control_destroy(control);
    }

    quantap::sourcesink::testClearSlots();
    quantap::sourcesink::gQuitCloseStarted.store(0, std::memory_order_release);
    QuantapControl* control = quantap_control_create(quantapControlModeThreaded, quantapControlClockSteady);
    QUANTAP_NATIVE_EXPECT(control != nullptr);
    if (control != nullptr) {
        QUANTAP_NATIVE_EXPECT(quantap::sourcesink::claim(control) != nullptr);
        std::atomic<int> ready{0};
        std::thread quitThread([&] {
            ready.fetch_add(1, std::memory_order_release);
            while (ready.load(std::memory_order_acquire) < 2) {
            }
            quantap_dac_quit_close();
        });
        std::thread destroyThread([&] {
            ready.fetch_add(1, std::memory_order_release);
            while (ready.load(std::memory_order_acquire) < 2) {
            }
            quantap_control_destroy(control);
        });
        quitThread.join();
        destroyThread.join();
    }
    quantap::sourcesink::gQuitCloseStarted.store(0, std::memory_order_release);
    quantap::sourcesink::testClearSlots();
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(ControlPolicyTests) {
    testQueueFIFOAndFull();
    testQueueManyProducersKeepPerProducerOrder();
    testSnapshotReadsAreNeverTorn();
    testVirtualClockMovesOnlyByHand();
    testManualLoopAppliesOnlyWhenPumped();
    testManualLoopRejectsWhenFull();
    testProbeNominalRateGoesThroughHALPort();
    testThreadedLoopDrainsWithoutPump();
    testCAPIManualVirtual();
    testDetachedRunHasNoCompletionAndKnowsItsThread();
    testHeldCompletionSurvivesAFullQueue();
    testConcurrentStopThreadAndQuitCloseDoNotRace();
}
