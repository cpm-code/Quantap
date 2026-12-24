#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <thread>

#include "Control.h"
#include "ControlClock.hpp"
#include "ControlLoop.hpp"
#include "ControlTestHelpers.hpp"
#include "NativeTestAssert.hpp"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <thread>

#include "Control.h"
#include "ControlClock.hpp"
#include "ControlLoop.hpp"
#include "ControlTestHelpers.hpp"
#include "NativeTestAssert.hpp"

namespace ControlWaitTestsSupport {
using quantap::control::ControlLoop;
using quantap::control::SteadyClock;
using quantap::control::VirtualClock;
using quantap::native_test::FakeHALPort;

constexpr uint64_t kMs = 1000ull * 1000ull;

struct Probe {
    int mPolls = 0;
    int mReadyOnPoll = 0;
    int mReleases = 0;
};

inline int32_t probePoll(void* raw) {
    auto* probe = static_cast<Probe*>(raw);
    probe->mPolls += 1;
    return probe->mReadyOnPoll != 0 && probe->mPolls >= probe->mReadyOnPoll ? 1 : 0;
}

inline void probeRelease(void* raw) {
    static_cast<Probe*>(raw)->mReleases += 1;
}

inline QuantapControlCommand waitCommand(Probe* probe, bool polls, uint64_t periodNs, uint64_t timeoutNs, uint64_t token) {
    QuantapControlCommand out{};
    out.kind = quantapControlCommandWait;
    out.token = token;
    const QuantapControlWaitPayload payload{polls ? probePoll : nullptr, probeRelease, probe, periodNs, timeoutNs};
    std::memcpy(out.payload, static_cast<const void*>(&payload), sizeof(payload));
    return out;
}

inline QuantapControlCommand cancelCommand(uint64_t token) {
    QuantapControlCommand out{};
    out.kind = quantapControlCommandCancelWait;
    out.token = token;
    return out;
}

} // namespace ControlWaitTestsSupport

namespace {
using namespace ControlWaitTestsSupport;

using quantap::control::ControlLoop;
using quantap::control::SteadyClock;
using quantap::control::VirtualClock;
using quantap::native_test::FakeHALPort;

void testTimerFiresAtDeadline() {
    FakeHALPort hal;
    VirtualClock clock;
    ControlLoop loop(ControlLoop::Mode::kManual, hal, clock);
    Probe probe;
    QUANTAP_NATIVE_EXPECT(loop.post(waitCommand(&probe, false, 0, 100 * kMs, 7)));
    loop.pump(8);
    QuantapControlCompletion done{};
    QUANTAP_NATIVE_EXPECT(!loop.takeCompletion(done));
    QUANTAP_NATIVE_EXPECT_EQ(loop.snapshot().waitsPending, 1U);
    clock.advance(99 * kMs);
    loop.pump(8);
    QUANTAP_NATIVE_EXPECT(!loop.takeCompletion(done));
    clock.advance(1 * kMs);
    loop.pump(8);
    QUANTAP_NATIVE_EXPECT(loop.takeCompletion(done));
    QUANTAP_NATIVE_EXPECT_EQ(done.token, 7U);
    QUANTAP_NATIVE_EXPECT_EQ(done.kind, quantapControlCommandWait);
    QUANTAP_NATIVE_EXPECT_EQ(done.status, quantapControlWaitTimedOut);
    QUANTAP_NATIVE_EXPECT_EQ(probe.mPolls, 0);
    QUANTAP_NATIVE_EXPECT_EQ(probe.mReleases, 1);
    QUANTAP_NATIVE_EXPECT_EQ(loop.snapshot().waitsPending, 0U);
}

void testPollReadyOnPeriod() {
    FakeHALPort hal;
    VirtualClock clock;
    ControlLoop loop(ControlLoop::Mode::kManual, hal, clock);
    Probe probe;
    probe.mReadyOnPoll = 3;
    QUANTAP_NATIVE_EXPECT(loop.post(waitCommand(&probe, true, 10 * kMs, 1000 * kMs, 1)));
    loop.pump(8);
    QUANTAP_NATIVE_EXPECT_EQ(probe.mPolls, 1);
    clock.advance(5 * kMs);
    loop.pump(8);
    QUANTAP_NATIVE_EXPECT_EQ(probe.mPolls, 1);
    clock.advance(5 * kMs);
    loop.pump(8);
    QUANTAP_NATIVE_EXPECT_EQ(probe.mPolls, 2);
    QuantapControlCompletion done{};
    QUANTAP_NATIVE_EXPECT(!loop.takeCompletion(done));
    clock.advance(10 * kMs);
    loop.pump(8);
    QUANTAP_NATIVE_EXPECT_EQ(probe.mPolls, 3);
    QUANTAP_NATIVE_EXPECT(loop.takeCompletion(done));
    QUANTAP_NATIVE_EXPECT_EQ(done.status, quantapControlWaitReady);
    QUANTAP_NATIVE_EXPECT_EQ(probe.mReleases, 1);
}

void testPollReadyAtOnceTakesNoSlot() {
    FakeHALPort hal;
    VirtualClock clock;
    ControlLoop loop(ControlLoop::Mode::kManual, hal, clock);
    Probe probe;
    probe.mReadyOnPoll = 1;
    QUANTAP_NATIVE_EXPECT(loop.post(waitCommand(&probe, true, 10 * kMs, 100 * kMs, 2)));
    loop.pump(8);
    QuantapControlCompletion done{};
    QUANTAP_NATIVE_EXPECT(loop.takeCompletion(done));
    QUANTAP_NATIVE_EXPECT_EQ(done.status, quantapControlWaitReady);
    QUANTAP_NATIVE_EXPECT_EQ(loop.snapshot().waitsPending, 0U);
    QUANTAP_NATIVE_EXPECT_EQ(probe.mReleases, 1);
}

void testPollTimesOutAfterLastPoll() {
    FakeHALPort hal;
    VirtualClock clock;
    ControlLoop loop(ControlLoop::Mode::kManual, hal, clock);
    Probe probe;
    QUANTAP_NATIVE_EXPECT(loop.post(waitCommand(&probe, true, 30 * kMs, 100 * kMs, 3)));
    loop.pump(8);
    for (int i = 0; i < 3; ++i) {
        clock.advance(30 * kMs);
        loop.pump(8);
    }
    QUANTAP_NATIVE_EXPECT_EQ(probe.mPolls, 4);
    QuantapControlCompletion done{};
    QUANTAP_NATIVE_EXPECT(!loop.takeCompletion(done));
    clock.advance(10 * kMs);
    loop.pump(8);
    QUANTAP_NATIVE_EXPECT_EQ(probe.mPolls, 5);
    QUANTAP_NATIVE_EXPECT(loop.takeCompletion(done));
    QUANTAP_NATIVE_EXPECT_EQ(done.status, quantapControlWaitTimedOut);
    QUANTAP_NATIVE_EXPECT_EQ(probe.mReleases, 1);
}

void testCancelFinishesOnceAndLateCancelIsIgnored() {
    FakeHALPort hal;
    VirtualClock clock;
    ControlLoop loop(ControlLoop::Mode::kManual, hal, clock);
    Probe probe;
    QUANTAP_NATIVE_EXPECT(loop.post(waitCommand(&probe, true, 10 * kMs, 100 * kMs, 4)));
    loop.pump(8);
    QUANTAP_NATIVE_EXPECT(loop.post(cancelCommand(99)));
    loop.pump(8);
    QuantapControlCompletion done{};
    QUANTAP_NATIVE_EXPECT(!loop.takeCompletion(done));
    QUANTAP_NATIVE_EXPECT(loop.post(cancelCommand(4)));
    loop.pump(8);
    QUANTAP_NATIVE_EXPECT(loop.takeCompletion(done));
    QUANTAP_NATIVE_EXPECT_EQ(done.token, 4U);
    QUANTAP_NATIVE_EXPECT_EQ(done.status, quantapControlWaitCancelled);
    QUANTAP_NATIVE_EXPECT_EQ(probe.mReleases, 1);
    QUANTAP_NATIVE_EXPECT(loop.post(cancelCommand(4)));
    clock.advance(200 * kMs);
    loop.pump(8);
    QUANTAP_NATIVE_EXPECT(!loop.takeCompletion(done));
    QUANTAP_NATIVE_EXPECT_EQ(probe.mPolls, 1);
}

void testFullTableRefuses() {
    FakeHALPort hal;
    VirtualClock clock;
    ControlLoop loop(ControlLoop::Mode::kManual, hal, clock);
    Probe probe;
    for (uint64_t i = 0; i <= quantapControlWaitSlots; ++i) {
        QUANTAP_NATIVE_EXPECT(loop.post(waitCommand(&probe, false, 0, 100 * kMs, 100 + i)));
    }
    loop.pump(UINT32_MAX);
    QUANTAP_NATIVE_EXPECT_EQ(loop.snapshot().waitsPending, static_cast<uint64_t>(quantapControlWaitSlots));
    QuantapControlCompletion done{};
    QUANTAP_NATIVE_EXPECT(loop.takeCompletion(done));
    QUANTAP_NATIVE_EXPECT_EQ(done.token, 100U + quantapControlWaitSlots);
    QUANTAP_NATIVE_EXPECT_EQ(done.status, quantapControlWaitRefused);
    QUANTAP_NATIVE_EXPECT_EQ(probe.mReleases, 1);
    clock.advance(100 * kMs);
    loop.pump(UINT32_MAX);
    int timedOut = 0;
    while (loop.takeCompletion(done)) {
        timedOut += done.status == quantapControlWaitTimedOut ? 1 : 0;
    }
    QUANTAP_NATIVE_EXPECT_EQ(timedOut, quantapControlWaitSlots);
    QUANTAP_NATIVE_EXPECT_EQ(probe.mReleases, quantapControlWaitSlots + 1);
}

} // namespace

void testManualWaitSleepPolicy() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_control_manual_advance_ns(), 50000000ull);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_control_manual_idle_sleep_ns(), 1000000ull);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_control_manual_sleep_ns(0), 1000000ull);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_control_manual_sleep_ns(1), 1ull);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_control_manual_sleep_ns(10000000ull), 10000000ull);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_control_manual_sleep_ns(10000001ull), 10000000ull);
}

int runControlWaitTestsMore();

QUANTAP_NATIVE_BELT(ControlWaitTests) {
    const int start = quantap::native_test::failureCount();
    testTimerFiresAtDeadline();
    testPollReadyOnPeriod();
    testPollReadyAtOnceTakesNoSlot();
    testPollTimesOutAfterLastPoll();
    testCancelFinishesOnceAndLateCancelIsIgnored();
    testFullTableRefuses();
    testManualWaitSleepPolicy();
    if (runControlWaitTestsMore() != 0) return 1;
    return quantap::native_test::failureCount() - start;
}

namespace more_section {

namespace {
using namespace ControlWaitTestsSupport;
using quantap::control::ControlLoop;
using quantap::control::SteadyClock;
using quantap::control::VirtualClock;
using quantap::native_test::FakeHALPort;

bool takeWithin(ControlLoop& loop, QuantapControlCompletion& out, std::chrono::milliseconds limit) {
    const auto deadline = std::chrono::steady_clock::now() + limit;
    while (std::chrono::steady_clock::now() < deadline) {
        if (loop.takeCompletion(out)) {
            return true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return false;
}

struct LoopNotifyProbe {
    QuantapControl* mControl = nullptr;
    std::atomic<int> mTimedOut{0};
    std::thread::id mCaller = std::this_thread::get_id();
    std::atomic<int> mOnCaller{0};
};

void loopNotify(void* raw) {
    auto* probe = static_cast<LoopNotifyProbe*>(raw);
    if (std::this_thread::get_id() == probe->mCaller) {
        probe->mOnCaller.fetch_add(1);
    }
    QuantapControlCompletion done{};
    while (quantap_control_take_completion(probe->mControl, &done) == 1) {
        probe->mTimedOut.fetch_add(done.status == quantapControlWaitTimedOut ? 1 : 0);
    }
}

void testThreadedTimerWakesOnItsOwn() {
    FakeHALPort hal;
    SteadyClock clock;
    ControlLoop loop(ControlLoop::Mode::kThreaded, hal, clock);
    std::atomic<int> releases{0};
    QuantapControlCommand timer{};
    timer.kind = quantapControlCommandWait;
    timer.token = 5;
    const QuantapControlWaitPayload payload{
        nullptr, [](void* raw) { static_cast<std::atomic<int>*>(raw)->fetch_add(1); }, &releases, 0, 20 * kMs};
    std::memcpy(timer.payload, static_cast<const void*>(&payload), sizeof(payload));
    const auto start = std::chrono::steady_clock::now();
    QUANTAP_NATIVE_EXPECT(loop.post(timer));
    QuantapControlCompletion done{};
    QUANTAP_NATIVE_EXPECT(takeWithin(loop, done, std::chrono::seconds(5)));
    QUANTAP_NATIVE_EXPECT(std::chrono::steady_clock::now() - start >= std::chrono::milliseconds(20));
    QUANTAP_NATIVE_EXPECT_EQ(done.status, quantapControlWaitTimedOut);
    QUANTAP_NATIVE_EXPECT_EQ(releases.load(), 1);
}

void testThreadedCancelFromAnotherThread() {
    FakeHALPort hal;
    SteadyClock clock;
    ControlLoop loop(ControlLoop::Mode::kThreaded, hal, clock);
    Probe probe;
    QUANTAP_NATIVE_EXPECT(loop.post(waitCommand(&probe, false, 0, 60ull * 1000ull * kMs, 6)));
    std::thread canceller([&loop] { loop.post(cancelCommand(6)); });
    canceller.join();
    QuantapControlCompletion done{};
    QUANTAP_NATIVE_EXPECT(takeWithin(loop, done, std::chrono::seconds(5)));
    QUANTAP_NATIVE_EXPECT_EQ(done.status, quantapControlWaitCancelled);
}

void testSignalWaitMakesPollDue() {
    QuantapControl* control = quantap_control_create(quantapControlModeManual, quantapControlClockVirtual);
    QUANTAP_NATIVE_EXPECT(control != nullptr);
    Probe probe;
    // period 0 → due only at deadline unless signaled.
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_control_post_wait(control, probePoll, probeRelease, &probe, 0, 60ull * 1000ull * kMs, 11), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_control_pump(control, 8), 1U);
    QuantapControlCompletion none{};
    QUANTAP_NATIVE_EXPECT_EQ(quantap_control_take_completion(control, &none), 0);
    // Next poll (from signal) should see ready.
    probe.mReadyOnPoll = 1;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_control_signal_wait(control, 11), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_control_pump(control, 8), 1U);
    QuantapControlCompletion done{};
    QUANTAP_NATIVE_EXPECT_EQ(quantap_control_take_completion(control, &done), 1);
    QUANTAP_NATIVE_EXPECT_EQ(done.token, 11U);
    QUANTAP_NATIVE_EXPECT_EQ(done.status, quantapControlWaitReady);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_control_signal_wait(nullptr, 1), 0);
    quantap_control_destroy(control);
}

void testCAPIWaitAndAdvance() {
    QuantapControl* control = quantap_control_create(quantapControlModeManual, quantapControlClockVirtual);
    QUANTAP_NATIVE_EXPECT(control != nullptr);
    Probe probe;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_control_post_wait(control, nullptr, probeRelease, &probe, 0, 50 * kMs, 8), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_control_post_wait(control, probePoll, probeRelease, &probe, 10 * kMs, 50 * kMs, 9), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_control_pump(control, 8), 2U);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_control_cancel_wait(control, 9), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_control_pump(control, 8), 1U);
    QuantapControlCompletion done{};
    QUANTAP_NATIVE_EXPECT_EQ(quantap_control_take_completion(control, &done), 1);
    QUANTAP_NATIVE_EXPECT_EQ(done.token, 9U);
    QUANTAP_NATIVE_EXPECT_EQ(done.status, quantapControlWaitCancelled);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_control_advance(control, 50 * kMs), 1);
    quantap_control_pump(control, 8);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_control_take_completion(control, &done), 1);
    QUANTAP_NATIVE_EXPECT_EQ(done.token, 8U);
    QUANTAP_NATIVE_EXPECT_EQ(done.status, quantapControlWaitTimedOut);
    QUANTAP_NATIVE_EXPECT_EQ(probe.mReleases, 2);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_control_cancel_wait(nullptr, 1), 0);
    quantap_control_destroy(control);
}

void testDestroyReleasesPendingWaits() {
    Probe probe;
    {
        FakeHALPort hal;
        VirtualClock clock;
        ControlLoop loop(ControlLoop::Mode::kManual, hal, clock);
        QUANTAP_NATIVE_EXPECT(loop.post(waitCommand(&probe, true, 10 * kMs, 100 * kMs, 10)));
        loop.pump(8);
    }
    QUANTAP_NATIVE_EXPECT_EQ(probe.mReleases, 1);
}

void testLoopNotifyRunsOnTheLoopThread() {
    LoopNotifyProbe probe;
    probe.mControl = quantap_control_create(quantapControlModeThreaded, quantapControlClockSteady);
    QUANTAP_NATIVE_EXPECT(probe.mControl != nullptr);
    quantap_control_set_loop_notify(probe.mControl, loopNotify, &probe);
    Probe waits;
    for (uint64_t token = 1; token <= 3; ++token) {
        QUANTAP_NATIVE_EXPECT_EQ(
            quantap_control_post_wait(probe.mControl, nullptr, probeRelease, &waits, 0, token * kMs, token), 1);
    }
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (probe.mTimedOut.load() < 3 && std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    QUANTAP_NATIVE_EXPECT_EQ(probe.mTimedOut.load(), 3);
    QUANTAP_NATIVE_EXPECT_EQ(probe.mOnCaller.load(), 0);
    quantap_control_destroy(probe.mControl);
    QUANTAP_NATIVE_EXPECT_EQ(waits.mReleases, 3);
}

void testPeriodZeroEarlySignalReschedulesToDeadline() {
    Probe probe;
    FakeHALPort hal;
    VirtualClock clock;
    ControlLoop loop(ControlLoop::Mode::kManual, hal, clock);
    QuantapControlCommand cmd = waitCommand(&probe, true, 0, 60ull * 1000ull * kMs, 77);
    QUANTAP_NATIVE_EXPECT(loop.post(cmd));
    loop.pump(8);

    QuantapControlCommand sig{};
    sig.kind = quantapControlCommandSignalWait;
    sig.token = 77;
    QUANTAP_NATIVE_EXPECT(loop.post(sig));
    loop.pump(8);

    // Poll returned 0 with periodNs == 0: advancing 10 ms must NOT re-poll (no busy-spin).
    const int pollsAfterSignal = probe.mPolls;
    clock.advance(10 * kMs);
    loop.pump(8);
    QUANTAP_NATIVE_EXPECT_EQ(probe.mPolls, pollsAfterSignal);
}

void testWakeDispatchTimeClampsLargeDeltas() {
    QUANTAP_NATIVE_EXPECT_EQ(ControlLoop::wakeDispatchTime(UINT64_MAX, 100), DISPATCH_TIME_FOREVER);
    QUANTAP_NATIVE_EXPECT_EQ(ControlLoop::wakeDispatchTime(UINT64_MAX - 1, 100), DISPATCH_TIME_FOREVER);
    QUANTAP_NATIVE_EXPECT_EQ(ControlLoop::wakeDispatchTime(100, 100), DISPATCH_TIME_NOW);
    QUANTAP_NATIVE_EXPECT_EQ(ControlLoop::wakeDispatchTime(50, 100), DISPATCH_TIME_NOW);
    const uint64_t hugeDue = 1000ull + static_cast<uint64_t>(INT64_MAX) + 12345ull;
    const dispatch_time_t clamped = ControlLoop::wakeDispatchTime(hugeDue, 1000ull);
    QUANTAP_NATIVE_EXPECT(clamped != DISPATCH_TIME_NOW);
    dispatch_semaphore_t sem = dispatch_semaphore_create(0);
    std::thread waker([sem] {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
        dispatch_semaphore_signal(sem);
    });
    QUANTAP_NATIVE_EXPECT_EQ(dispatch_semaphore_wait(sem, clamped), 0);
    waker.join();
    dispatch_release(sem);
}

void testLargeTimeoutDoesNotBusySpinOrOverflowPeriod() {
    {
        FakeHALPort hal;
        VirtualClock clock;
        clock.advance(1000ull);
        Probe probe;
        ControlLoop loop(ControlLoop::Mode::kManual, hal, clock);
        QUANTAP_NATIVE_EXPECT(loop.post(waitCommand(&probe, true, UINT64_MAX - 1, UINT64_MAX, 80)));
        loop.pump(8);
        QUANTAP_NATIVE_EXPECT_EQ(probe.mPolls, 1);
        clock.advance(10 * kMs);
        loop.pump(8);
        QUANTAP_NATIVE_EXPECT_EQ(probe.mPolls, 1);
    }
    {
        FakeHALPort hal;
        SteadyClock clock;
        Probe p1;
        Probe p2;
        ControlLoop loop(ControlLoop::Mode::kThreaded, hal, clock);
        QUANTAP_NATIVE_EXPECT(loop.post(waitCommand(&p1, true, 0, UINT64_MAX, 81)));
        QUANTAP_NATIVE_EXPECT(
            loop.post(waitCommand(&p2, true, 0, static_cast<uint64_t>(INT64_MAX) + 1000000ull, 82)));
        std::this_thread::sleep_for(std::chrono::milliseconds(25));
        QUANTAP_NATIVE_EXPECT(loop.post(cancelCommand(81)));
        QUANTAP_NATIVE_EXPECT(loop.post(cancelCommand(82)));
        QuantapControlCompletion done{};
        int cancelled = 0;
        for (int i = 0; i < 2; ++i) {
            QUANTAP_NATIVE_EXPECT(takeWithin(loop, done, std::chrono::seconds(2)));
            cancelled += done.status == quantapControlWaitCancelled ? 1 : 0;
        }
        QUANTAP_NATIVE_EXPECT_EQ(cancelled, 2);
        QUANTAP_NATIVE_EXPECT_EQ(p1.mPolls, 1);
        QUANTAP_NATIVE_EXPECT_EQ(p2.mPolls, 1);
    }
}

} // namespace

int runControlWaitTestsMore() {
    const int start = quantap::native_test::failureCount();
    testThreadedTimerWakesOnItsOwn();
    testThreadedCancelFromAnotherThread();
    testSignalWaitMakesPollDue();
    testCAPIWaitAndAdvance();
    testDestroyReleasesPendingWaits();
    testLoopNotifyRunsOnTheLoopThread();
    testPeriodZeroEarlySignalReschedulesToDeadline();
    testWakeDispatchTimeClampsLargeDeltas();
    testLargeTimeoutDoesNotBusySpinOrOverflowPeriod();
    return quantap::native_test::failureCount() - start;
}

} // namespace more_section

int runControlWaitTestsMore() { return more_section::runControlWaitTestsMore(); }
