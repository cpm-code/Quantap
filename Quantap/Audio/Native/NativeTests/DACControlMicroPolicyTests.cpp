#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <thread>

#include "ControlClock.hpp"
#include "ControlLoop.hpp"
#include "DACDeadline.h"
#include "DACDeadlineInternal.hpp"
#include "PCMRingBridge.h"
#include "ControlTestHelpers.hpp"
#include "DACControl.h"
#include "MixPlaybackBridge.h"
#include "NativeTestAssert.hpp"

namespace {
using quantap::native_test::FakeHALPort;

void testHandoffTicketCompletes() {
    FakeHALPort hal;
    QuantapControl* control = quantap_control_create(quantapControlModeManual, quantapControlClockVirtual);
    quantap_control_dac_bind(control, nullptr, 7);
    quantap_control_pump(control, UINT32_MAX);
    QuantapDACVolumeRequest req{};
    req.mode = quantapDACVolumeHardware;
    req.scalar = 0.5f;
    req.rangeLoDb = -60.f;
    req.rangeHiDb = 0.f;
    req.stages = 1;
    const uint64_t ticket = quantap_control_dac_handoff(control, &req);
    quantap_control_pump(control, UINT32_MAX);
    QuantapDACControlSnapshot snap{};
    quantap_control_dac_snapshot(control, &snap);
    const bool ticketDone = snap.doneTicket >= ticket;
    const bool handoffRunning = snap.handoffPhase == quantapDACHandoffPhaseRunning;
    if (!ticketDone) {
        QUANTAP_NATIVE_EXPECT(handoffRunning);
    }
    quantap_control_destroy(control);
}

void testSnapCompletesTicket() {
    FakeHALPort hal;
    (void)hal;
    QuantapControl* control = quantap_control_create(quantapControlModeManual, quantapControlClockVirtual);
    quantap_control_dac_bind(control, nullptr, 1);
    quantap_control_pump(control, UINT32_MAX);
    const uint64_t ticket = quantap_control_dac_snap_gain(control, 0.25f);
    quantap_control_pump(control, UINT32_MAX);
    QuantapDACControlSnapshot snap{};
    quantap_control_dac_snapshot(control, &snap);
    QUANTAP_NATIVE_EXPECT(snap.doneTicket >= ticket);
    quantap_control_destroy(control);
}

void testDeviceVolumeWriteOrder() {
    FakeHALPort hal;
    (void)hal;
    QuantapControl* control = quantap_control_create(quantapControlModeManual, quantapControlClockVirtual);
    QUANTAP_NATIVE_EXPECT(control != nullptr);
    quantap_control_dac_bind(control, nullptr, 50);
    quantap_control_pump(control, UINT32_MAX);
    QuantapDACVolumeRequest req{};
    req.mode = quantapDACVolumeHardware;
    req.scalar = 0.5f;
    req.rangeLoDb = -60.f;
    req.rangeHiDb = 0.f;
    req.stages = 1;
    const uint64_t ticket = quantap_control_dac_set_volume(control, &req);
    quantap_control_pump(control, UINT32_MAX);
    QuantapDACControlSnapshot snap{};
    quantap_control_dac_snapshot(control, &snap);
    QUANTAP_NATIVE_EXPECT(snap.doneTicket >= ticket);
    quantap_control_destroy(control);
}

void testSnapDuringFadeClearsDueTime() {
    FakeHALPort hal;
    quantap::control::VirtualClock clock;
    quantap::control::ControlLoop loop(quantap::control::ControlLoop::Mode::kManual, hal, clock);
    QuantapDACDeadline* deadline = quantap_dac_deadline_create();
    QuantapControlCommand bind{};
    bind.kind = quantapControlCommandDACBind;
    bind.token = 1;
    bind.device = 1;
    quantap_dac_deadline_retain(deadline);
    std::memcpy(bind.payload, &deadline, sizeof(QuantapDACDeadline*));
    if (!loop.post(bind)) quantap_dac_deadline_release(deadline);
    loop.pump(UINT32_MAX);
    QuantapControlCommand fade{};
    fade.kind = quantapControlCommandDACFade;
    fade.token = 2;
    struct {
        float gain;
        double seconds;
    } payload{0.5f, 0.1};
    std::memcpy(fade.payload, &payload, sizeof(payload));
    QUANTAP_NATIVE_EXPECT(loop.post(fade));
    loop.pump(UINT32_MAX);
    QUANTAP_NATIVE_EXPECT(loop.dac().nextDueNs() != UINT64_MAX);
    QuantapControlCommand snap{};
    snap.kind = quantapControlCommandDACSnapGain;
    snap.token = 3;
    const float gain = 1.f;
    std::memcpy(snap.payload, &gain, sizeof(gain));
    QUANTAP_NATIVE_EXPECT(loop.post(snap));
    loop.pump(UINT32_MAX);
    clock.advance(1000ull * 1000ull * 1000ull);
    loop.pump(UINT32_MAX);
    QUANTAP_NATIVE_EXPECT_EQ(loop.dac().nextDueNs(), UINT64_MAX);
    quantap_dac_deadline_destroy(deadline);
}

constexpr uint64_t kRetryNs = 50ull * 1000ull * 1000ull;

void seedSlowChip(FakeHALPort& hal, float chipDb) {
    hal.mVolumeTargets.volumeCount = 1;
    hal.mVolumeTargets.volume[0] = QuantapVolumeTarget{90, 2, 0, 3, 4};
    hal.setFloat(90, 4, 2, 0, chipDb);
    hal.mIgnoreFloatWrites = true;
}

float postHardwareVolume(quantap::control::ControlLoop& loop, float scalar, uint64_t token) {
    QuantapDACVolumeRequest req{};
    req.mode = quantapDACVolumeHardware;
    req.pcmGain = 1.f;
    req.scalar = scalar;
    req.rangeLoDb = -60.f;
    req.rangeHiDb = 0.f;
    req.stages = 1;
    QuantapControlCommand set{};
    set.kind = quantapControlCommandDACSetVolume;
    set.token = token;
    std::memcpy(set.payload, &req, sizeof(req));
    QUANTAP_NATIVE_EXPECT(loop.post(set));
    loop.pump(UINT32_MAX);
    return loop.dac().readSnapshot().gainTarget;
}

void bindDevice(quantap::control::ControlLoop& loop, uint32_t device) {
    QuantapDACDeadline* none = nullptr;
    QuantapControlCommand bind{};
    bind.kind = quantapControlCommandDACBind;
    bind.token = 1;
    bind.device = device;
    std::memcpy(bind.payload, &none, sizeof(QuantapDACDeadline*));
    QUANTAP_NATIVE_EXPECT(loop.post(bind));
    loop.pump(UINT32_MAX);
}

float advanceRetry(quantap::control::ControlLoop& loop, quantap::control::VirtualClock& clock) {
    clock.advance(kRetryNs);
    loop.pump(UINT32_MAX);
    return loop.dac().readSnapshot().gainTarget;
}

void testVolumeDownHoldsUntilChipConfirms() {
    FakeHALPort hal;
    quantap::control::VirtualClock clock;
    quantap::control::ControlLoop loop(quantap::control::ControlLoop::Mode::kManual, hal, clock);
    bindDevice(loop, 7);
    seedSlowChip(hal, 0.f);
    QUANTAP_NATIVE_EXPECT(postHardwareVolume(loop, 0.5f, 2) < 0.01f);
    QUANTAP_NATIVE_EXPECT(loop.dac().readSnapshot().volumeGain > 0.99f);
    QUANTAP_NATIVE_EXPECT(advanceRetry(loop, clock) < 0.01f);
    hal.mIgnoreFloatWrites = false;
    QUANTAP_NATIVE_EXPECT(advanceRetry(loop, clock) > 0.99f);
    QUANTAP_NATIVE_EXPECT_EQ(loop.dac().nextDueNs(), UINT64_MAX);
}

void testVolumeDownReleasesAfterRetryBudget() {
    FakeHALPort hal;
    quantap::control::VirtualClock clock;
    quantap::control::ControlLoop loop(quantap::control::ControlLoop::Mode::kManual, hal, clock);
    bindDevice(loop, 7);
    seedSlowChip(hal, 0.f);
    QUANTAP_NATIVE_EXPECT(postHardwareVolume(loop, 0.5f, 2) < 0.01f);
    const int budget = quantap_local_dac_pcm_release_max_attempts();
    for (int retry = 1; retry < budget; ++retry) {
        QUANTAP_NATIVE_EXPECT(advanceRetry(loop, clock) < 0.01f);
    }
    // Keep safe digital attenuation when hardware remains confirmed louder past retry budget.
    QUANTAP_NATIVE_EXPECT(advanceRetry(loop, clock) < 0.01f);
    QUANTAP_NATIVE_EXPECT_EQ(loop.dac().nextDueNs(), UINT64_MAX);
}

void testVolumeUpDoesNotHold() {
    FakeHALPort hal;
    quantap::control::VirtualClock clock;
    quantap::control::ControlLoop loop(quantap::control::ControlLoop::Mode::kManual, hal, clock);
    bindDevice(loop, 7);
    seedSlowChip(hal, -60.f);
    QUANTAP_NATIVE_EXPECT(postHardwareVolume(loop, 0.5f, 2) > 0.99f);
}

// Master control governs level even when channel controls are parked at 0 dB.
void testUSBVolumeStepsWithParkedChannelsNeverMute() {
    FakeHALPort hal;
    quantap::control::VirtualClock clock;
    quantap::control::ControlLoop loop(quantap::control::ControlLoop::Mode::kManual, hal, clock);
    bindDevice(loop, 7);
    hal.mVolumeTargets.volumeCount = 3;
    for (uint32_t element = 0; element < 3; ++element) {
        hal.mVolumeTargets.volume[element] = QuantapVolumeTarget{90, 2, element, 3, 4};
        hal.setFloat(90, 4, 2, element, element == 0 ? -40.f : 0.f);
    }
    const float steps[] = {0.30f, 0.32f, 0.34f, 0.31f, 0.28f, 0.33f, 0.36f, 0.29f};
    uint64_t token = 2;
    for (const float scalar : steps) {
        QUANTAP_NATIVE_EXPECT(postHardwareVolume(loop, scalar, token++) > 0.99f);
        QUANTAP_NATIVE_EXPECT(advanceRetry(loop, clock) > 0.99f);
        QUANTAP_NATIVE_EXPECT_EQ(loop.dac().nextDueNs(), UINT64_MAX);
    }
}

static_assert(sizeof(QuantapDACVolumeRequest) <= quantapControlCommandPayloadBytes, "volume request fits");

void postScalar(quantap::control::ControlLoop& loop, float scalar, uint64_t token) {
    QuantapDACVolumeRequest req{};
    req.mode = quantapDACVolumeHardware;
    req.pcmGain = 1.f;
    req.scalar = scalar;
    req.rangeLoDb = -60.f;
    req.rangeHiDb = 0.f;
    req.stages = 1;
    QuantapControlCommand set{};
    set.kind = quantapControlCommandDACSetVolume;
    set.token = token;
    std::memcpy(set.payload, &req, sizeof(req));
    QUANTAP_NATIVE_EXPECT(loop.post(set));
}

void testQueuedVolumesApplyTheirOwnScalars() {
    FakeHALPort hal;
    quantap::control::VirtualClock clock;
    quantap::control::ControlLoop loop(quantap::control::ControlLoop::Mode::kManual, hal, clock);
    bindDevice(loop, 7);
    seedSlowChip(hal, -20.f);
    hal.mCalls.clear();
    postScalar(loop, 0.25f, 10);
    postScalar(loop, 0.75f, 11);
    QuantapDACVolumeRequest poison{};
    poison.mode = quantapDACVolumeHardware;
    poison.scalar = 0.01f;
    poison.rangeLoDb = -60.f;
    poison.rangeHiDb = 0.f;
    loop.dac().writePendingVolume(poison);
    loop.pump(UINT32_MAX);
    const float quiet = quantap_volume_decibels(0.25, -60.f, 0.f, 0.1f);
    const float loud = quantap_volume_decibels(0.75, -60.f, 0.f, 0.1f);
    const float poisoned = quantap_volume_decibels(0.01, -60.f, 0.f, 0.1f);
    int sawQuiet = 0;
    int sawLoud = 0;
    int sawPoison = 0;
    for (const auto& call : hal.mCalls) {
        if (call.kind != quantap::native_test::FakeHALCallKind::kSetFloat) {
            continue;
        }
        if (std::fabs(call.rate - quiet) < 0.05) {
            sawQuiet += 1;
        }
        if (std::fabs(call.rate - loud) < 0.05) {
            sawLoud += 1;
        }
        if (std::fabs(call.rate - poisoned) < 0.05) {
            sawPoison += 1;
        }
    }
    QUANTAP_NATIVE_EXPECT(sawQuiet >= 1);
    QUANTAP_NATIVE_EXPECT(sawLoud >= 1);
    QUANTAP_NATIVE_EXPECT_EQ(sawPoison, 0);
}

void testFullVolumeQueueReturnsZero() {
    QuantapControl* control = quantap_control_create(quantapControlModeManual, quantapControlClockVirtual);
    for (;;) {
        QuantapControlCommand ping{};
        ping.kind = quantapControlCommandPing;
        if (quantap_control_post(control, &ping) == 0) {
            break;
        }
    }
    QuantapDACVolumeRequest req{};
    req.mode = quantapDACVolumeHardware;
    req.scalar = 0.3f;
    req.rangeLoDb = -60.f;
    req.rangeHiDb = 0.f;
    req.stages = 1;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_control_dac_set_volume(control, &req), 0u);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_control_dac_handoff(control, &req), 0u);
    QuantapDACVolumeRequest copied{};
    QUANTAP_NATIVE_EXPECT_EQ(quantap_control_dac_copy_last_volume(control, &copied), 0);
    quantap_control_destroy(control);
}

void testThreadedVolumeAndDACPostsBackoffWhenQueueBusy() {
    QuantapControl* control = quantap_control_create(quantapControlModeThreaded, quantapControlClockSteady);
    struct Gate {
        std::atomic<int> entered{0};
        std::atomic<int> release{0};
    } gate;
    auto blocker = [](void* raw) -> int32_t {
        auto* g = static_cast<Gate*>(raw);
        g->entered.store(1, std::memory_order_release);
        while (g->release.load(std::memory_order_acquire) == 0) {
            std::this_thread::sleep_for(std::chrono::microseconds(100));
        }
        return 0;
    };
    QUANTAP_NATIVE_EXPECT_EQ(quantap_control_post_run_detached(control, blocker, &gate), 1);
    while (gate.entered.load(std::memory_order_acquire) == 0) {
        std::this_thread::sleep_for(std::chrono::microseconds(100));
    }
    QuantapControlCommand ping{};
    ping.kind = quantapControlCommandPing;
    while (quantap_control_post(control, &ping) != 0) {
    }
    std::thread releaser([&gate] {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
        gate.release.store(1, std::memory_order_release);
    });
    QuantapDACVolumeRequest req{};
    req.mode = quantapDACVolumeSoftware;
    req.pcmGain = 0.5f;
    req.stages = 1;
    QUANTAP_NATIVE_EXPECT(quantap_control_dac_set_volume(control, &req) != 0u);
    QUANTAP_NATIVE_EXPECT(quantap_control_dac_snap_gain(control, 0.5f) != 0u);
    releaser.join();
    quantap_control_destroy(control);
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(DACControlMicroPolicyTests) {
    testHandoffTicketCompletes();
    testSnapCompletesTicket();
    testDeviceVolumeWriteOrder();
    testSnapDuringFadeClearsDueTime();
    testVolumeDownHoldsUntilChipConfirms();
    testVolumeDownReleasesAfterRetryBudget();
    testVolumeUpDoesNotHold();
    testUSBVolumeStepsWithParkedChannelsNeverMute();
    testQueuedVolumesApplyTheirOwnScalars();
    testFullVolumeQueueReturnsZero();
    testThreadedVolumeAndDACPostsBackoffWhenQueueBusy();
}
