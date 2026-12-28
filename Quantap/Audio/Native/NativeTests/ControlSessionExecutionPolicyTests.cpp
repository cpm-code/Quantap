#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <thread>

#include "Control.h"
#include "ControlClock.hpp"
#include "ControlLoop.hpp"
#include "ControlTestHelpers.hpp"
#include "GridHuntPlayExecutionBridge.h"
#include "NativeTestAssert.hpp"
#include "SessionExecutionRunHandle.h"
#include "SessionExecutionRunnerRun.h"

namespace {

using quantap::control::ControlLoop;
using quantap::control::VirtualClock;
using quantap::native_test::FakeHALPort;

QuantapControlCommand stepCommand(QuantapSessionExecutionRunHandle* handle, uint64_t token) {
    QuantapControlCommand out{};
    out.kind = quantapControlCommandSessionExecutionStep;
    out.token = token;
    std::memcpy(out.payload, static_cast<const void*>(&handle), sizeof(QuantapSessionExecutionRunHandle*));
    return out;
}

/// One-op apply-wake plan: one handle step finishes with a capture patch set.
QuantapSessionExecutionRunHandle* beginApplyWake() {
    QuantapSessionExecutionRunHandle* handle = quantap_session_execution_run_handle_create();
    QuantapGridHuntApplyWakePlan plan{};
    plan.count = 1;
    plan.ops[0] = quantapGridHuntApplyWakeOpTickProveRelease;
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_session_execution_run_handle_begin(
            handle,
            quantapSessionExecutionPlanGridHuntApplyWake,
            0,
            &plan,
            static_cast<uint32_t>(sizeof(plan))),
        1);
    return handle;
}

void testManualStepCompletesThroughPump() {
    QuantapControl* control = quantap_control_create(quantapControlModeManual, quantapControlClockVirtual);
    QuantapSessionExecutionRunHandle* handle = beginApplyWake();
    QuantapControlCompletion done{};
    QUANTAP_NATIVE_EXPECT_EQ(quantap_control_take_completion(control, &done), 0);

    QUANTAP_NATIVE_EXPECT_EQ(quantap_control_post_session_execution_step(control, handle, 7), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_control_take_completion(control, &done), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_control_pump(control, 8), 1U);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_control_take_completion(control, &done), 1);
    QUANTAP_NATIVE_EXPECT_EQ(done.token, 7U);
    QUANTAP_NATIVE_EXPECT_EQ(done.kind, quantapControlCommandSessionExecutionStep);
    QUANTAP_NATIVE_EXPECT_EQ(done.status, quantapSessionExecRunFinished);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_session_execution_run_handle_shared(handle)->pipeModeEffect.pendingStep, -1);

    QuantapControlSnapshot snap{};
    quantap_control_read_snapshot(control, &snap);
    QUANTAP_NATIVE_EXPECT_EQ(snap.sessionExecutionSteps, 1U);
    QUANTAP_NATIVE_EXPECT_EQ(snap.lastSessionExecutionStatus, quantapSessionExecRunFinished);
    QUANTAP_NATIVE_EXPECT_EQ(snap.lastToken, 7U);
    QUANTAP_NATIVE_EXPECT_EQ(snap.completionsDropped, 0U);

    quantap_session_execution_run_handle_destroy(handle);
    quantap_control_destroy(control);
}

void testNullHandleCompletesStopped() {
    FakeHALPort hal;
    VirtualClock clock;
    ControlLoop loop(ControlLoop::Mode::kManual, hal, clock);
    QUANTAP_NATIVE_EXPECT(loop.post(stepCommand(nullptr, 3)));
    QUANTAP_NATIVE_EXPECT_EQ(loop.pump(1), 1U);
    QuantapControlCompletion done{};
    QUANTAP_NATIVE_EXPECT(loop.takeCompletion(done));
    QUANTAP_NATIVE_EXPECT_EQ(done.token, 3U);
    QUANTAP_NATIVE_EXPECT_EQ(done.status, quantapSessionExecRunStopped);
}

std::atomic<uint32_t>& wakeCount() {
    static std::atomic<uint32_t> count{0};
    return count;
}

void countWake(void*) {
    wakeCount().fetch_add(1, std::memory_order_relaxed);
}

/// Spins on the consumer side only; the loop thread never waits on it.
bool takeWithin(ControlLoop& loop, QuantapControlCompletion& out) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (std::chrono::steady_clock::now() < deadline) {
        if (loop.takeCompletion(out)) {
            return true;
        }
        std::this_thread::yield();
    }
    return false;
}

bool wakesReach(uint32_t count) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (std::chrono::steady_clock::now() < deadline) {
        if (wakeCount().load(std::memory_order_relaxed) >= count) {
            return true;
        }
        std::this_thread::yield();
    }
    return false;
}

void testThreadedStepWakesOnceUntilDrained() {
    FakeHALPort hal;
    VirtualClock clock;
    wakeCount().store(0);
    QuantapSessionExecutionRunHandle* handle = beginApplyWake();
    {
        ControlLoop loop(ControlLoop::Mode::kThreaded, hal, clock);
        loop.setCompletionWake(countWake, nullptr);
        QUANTAP_NATIVE_EXPECT(loop.post(stepCommand(handle, 1)));
        QuantapControlCompletion done{};
        QUANTAP_NATIVE_EXPECT(takeWithin(loop, done));
        QUANTAP_NATIVE_EXPECT_EQ(done.status, quantapSessionExecRunFinished);
        QUANTAP_NATIVE_EXPECT(wakesReach(1));
        QUANTAP_NATIVE_EXPECT(!loop.takeCompletion(done));
    }
    QUANTAP_NATIVE_EXPECT_EQ(wakeCount().load(), 1U);
    quantap_session_execution_run_handle_destroy(handle);
}

} // namespace

QUANTAP_NATIVE_TEST(ControlSessionExecutionPolicyTests) {
    testManualStepCompletesThroughPump();
    testNullHandleCompletesStopped();
    testThreadedStepWakesOnceUntilDrained();
    return 0;
}
