#include <CoreAudio/CoreAudio.h>

#include <atomic>
#include <cstring>
#include <thread>
#include <vector>

#include "AudioDeadlinePolicy.h"
#include "Control.h"
#include "ControlLoop.hpp"
#include "ControlTestHelpers.hpp"
#include "DACAUHALBridgeTest.h"
#include "DACClockIntent.h"
#include "DACControl.h"
#include "DeviceWatchBridge.h"
#include "DSPBlock.h"
#include "GridHuntInternal.hpp"
#include "GridHuntListen.h"
#include "LocalDACProgramTest.h"
#include "MixClockControl.h"
#include "MixHALBridge.h"
#include "MixHALFlow.h"
#include "NativeTestAssert.hpp"
#include "SourceToSinkInternal.hpp"
#include "SourceToSinkSessionPathTestSupport.hpp"
#include "USBChainBridge.h"

namespace {

using quantap::control::ControlLoop;
using quantap::control::VirtualClock;
using quantap::native_test::FakeHALCallKind;
using quantap::native_test::FakeHALPort;
using namespace quantap::sourcesink;
using namespace quantap::sourcesink::session_path_test;

void testUSBChainWatchConcurrentStartStop() {
    std::atomic<int> fires{0};
    auto cb = [](void* ctx) {
        if (ctx != nullptr) {
            static_cast<std::atomic<int>*>(ctx)->fetch_add(1, std::memory_order_relaxed);
        }
    };

    quantap_usb_chain_watch_stop();
    std::atomic<bool> done{false};
    std::thread starter([&] {
        for (int i = 0; i < 40; ++i) {
            (void)quantap_usb_chain_watch_start(cb, &fires);
            quantap_usb_chain_watch_test_fire();
        }
        done.store(true, std::memory_order_release);
    });
    std::thread stopper([&] {
        while (!done.load(std::memory_order_acquire)) {
            quantap_usb_chain_watch_stop();
        }
        quantap_usb_chain_watch_stop();
    });
    starter.join();
    stopper.join();

    quantap_usb_chain_watch_stop();
    const int settled = fires.load(std::memory_order_relaxed);
    quantap_usb_chain_watch_test_fire();
    QUANTAP_NATIVE_EXPECT_EQ(fires.load(std::memory_order_relaxed), settled);
}

void testLiveRateHandoffSetsUnitUninitializedOnFailurePaths() {
    enableHarness();
    // Keep Slot storage alive past disableHarness(), which drains queued listenEgressResume waits.
    Slot slot1{};
    Slot slot2{};
    // 1. rate-wait early return: halUninitAU succeeds, lag > 0 -> unitUninitialized == 1.
    {
        Slot& slot = slot1;
        initLockedSlot(slot, 0, kLock48, kL, 768000);
        AudioComponentInstance unit = nullptr;
        OSStatus status = noErr;
        QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_auhal_test_instance_new(&unit, &status), 1);
        QUANTAP_NATIVE_EXPECT(unit != nullptr);
        slot.hal.unit = unit;
        slot.hal.unitRunning = 1;
        slot.hal.unitUninitialized = 0;
        slot.hal.clientHz = kLock44;
        slot.hal.physicalHz = kLock44;
        slot.hal.auClientIsFloat = 0;
        quantap::sourcesink::musicState(&slot).liveRateHandoff = 1;
        slot.rateWaits = 0;
        quantap_local_dac_program_test_set_physical_follows_nominal(0);
        quantap_local_dac_program_test_set_physical(1, kLock44, 24);
        primeEgress(slot);
        halStepLiveRateHandoff(&slot);
        QUANTAP_NATIVE_EXPECT_EQ(slot.hal.unitUninitialized, 1);
        QUANTAP_NATIVE_EXPECT_EQ(slot.hal.unitRunning, 0);
        QUANTAP_NATIVE_EXPECT_EQ(slot.rateWaits, 1);
        quantap_local_dac_program_test_set_physical_follows_nominal(1);
        shutdownSlot(slot);
    }
    // 2. lag < 0 with handoffPacked != 0 -> halFailOpenDAC tears unit down, unitUninitialized == 1.
    {
        Slot& slot = slot2;
        initLockedSlot(slot, 1, kLock44, kL, 768000);
        AudioComponentInstance unit = nullptr;
        OSStatus status = noErr;
        QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_auhal_test_instance_new(&unit, &status), 1);
        QUANTAP_NATIVE_EXPECT(unit != nullptr);
        slot.hal.unit = unit;
        slot.hal.unitRunning = 1;
        slot.hal.unitUninitialized = 0;
        slot.hal.dspRun = quantap_dsp_run_create();
        QUANTAP_NATIVE_EXPECT(slot.hal.dspRun != nullptr);
        slot.hal.clientHz = kLock48;
        slot.hal.physicalHz = kLock48;
        slot.hal.auClientIsFloat = 0;
        quantap::sourcesink::musicState(&slot).liveRateHandoff = 1;
        slot.rateWaits = 10;
        quantap_local_dac_program_test_set_physical_follows_nominal(0);
        quantap_local_dac_program_test_set_physical(1, kLock48, 24);
        primeEgress(slot);
        halStepLiveRateHandoff(&slot);
        QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&slot).liveRateHandoff, 0);
        QUANTAP_NATIVE_EXPECT(slot.hal.unit == nullptr);
        QUANTAP_NATIVE_EXPECT_EQ(slot.hal.unitUninitialized, 1);
        quantap_local_dac_program_test_set_physical_follows_nominal(1);
        if (slot.hal.dspRun != nullptr) {
            quantap_dsp_run_destroy(slot.hal.dspRun);
            slot.hal.dspRun = nullptr;
        }
        shutdownSlot(slot);
    }
    disableHarness();
}

void testGridHuntMailboxOverflowDropsStaleTriedAndDedupe() {
    QuantapGridHunt* hunt = quantap_grid_hunt_create();
    QUANTAP_NATIVE_EXPECT(hunt != nullptr);
    hunt->leased.store(1, std::memory_order_release);

    QuantapGridHunt::HuntCmd filler{};
    filler.kind = kHuntCmdNone;
    for (size_t i = 0; i < QuantapGridHunt::kCmdSlots; ++i) {
        postHuntCmd(hunt, filler);
    }

    // Stale tried/dedupe overflow before a newer arm.
    QuantapGridHunt::HuntCmd staleTried{};
    staleTried.kind = kHuntCmdTried;
    staleTried.triedMask = 0x05u;
    postHuntCmd(hunt, staleTried);

    QuantapGridHunt::HuntCmd staleDedupe{};
    staleDedupe.kind = kHuntCmdDedupe;
    staleDedupe.onFlag = 1;
    postHuntCmd(hunt, staleDedupe);

    QuantapGridHunt::HuntCmd newerArm{};
    newerArm.kind = kHuntCmdArm;
    newerArm.state = quantapGridHuntStateHunting;
    newerArm.candidateHz = kPCMRate48000;
    newerArm.triedMask = 0x10u;
    postHuntCmd(hunt, newerArm);

    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_is_armed(hunt), 1);

    drainHuntCmds(hunt);
    QUANTAP_NATIVE_EXPECT_EQ(hunt->triedMask, 0x10u);
    QUANTAP_NATIVE_EXPECT_EQ(hunt->dedupedSameRateRepark, 0);

    // Newer tried/dedupe overflow after an older arm must still apply.
    for (size_t i = 0; i < QuantapGridHunt::kCmdSlots; ++i) {
        postHuntCmd(hunt, filler);
    }

    QuantapGridHunt::HuntCmd olderArm{};
    olderArm.kind = kHuntCmdArm;
    olderArm.state = quantapGridHuntStateHunting;
    olderArm.candidateHz = kPCMRate44100;
    olderArm.triedMask = 0x02u;
    postHuntCmd(hunt, olderArm);

    QuantapGridHunt::HuntCmd newerTried{};
    newerTried.kind = kHuntCmdTried;
    newerTried.triedMask = 0x0Au;
    postHuntCmd(hunt, newerTried);

    QuantapGridHunt::HuntCmd newerDedupe{};
    newerDedupe.kind = kHuntCmdDedupe;
    newerDedupe.onFlag = 1;
    postHuntCmd(hunt, newerDedupe);

    // Pending tried/dedupe must not clobber postedArm's armed prediction.
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_is_armed(hunt), 1);

    drainHuntCmds(hunt);
    QUANTAP_NATIVE_EXPECT_EQ(hunt->triedMask, 0x0Au);
    QUANTAP_NATIVE_EXPECT_EQ(hunt->dedupedSameRateRepark, 1);

    hunt->leased.store(0, std::memory_order_release);
    quantap_grid_hunt_destroy(hunt);
}

void testMixClockPlanDisplayTimerRouteRetryAndWriteFailSnapshot() {
    // Display-timer route-retry must not self-throttle on the recursive run().
    {
        FakeHALPort hal;
        hal.mStatus = 0;
        hal.mRate = kPCMRate44100;
        hal.mDevices = {20, 30};
        hal.mDefaults[kAudioHardwarePropertyDefaultOutputDevice] = 20;
        hal.mDefaults[kAudioHardwarePropertyDefaultSystemOutputDevice] = 20;
        VirtualClock clock(2'000'000'000ull);
        ControlLoop loop(ControlLoop::Mode::kManual, hal, clock);

        QuantapMixClockRoute route{};
        route.loopback = 0;
        route.mayMoveDefault = 1;
        route.deviceCount = 2;
        route.devices[0].id = 20;
        route.devices[0].outputChannels = 2;
        route.devices[0].rateCount = 1;
        route.devices[0].rates[0] = kPCMRate48000;
        route.devices[1].id = 30;
        route.devices[1].outputChannels = 2;
        route.devices[1].isLoopback = 1;
        route.devices[1].rateCount = 1;
        route.devices[1].rates[0] = kPCMRate48000;
        loop.mixClock().setRoute(route);

        QuantapControlMixClockRequestPayload req{};
        req.rate = kPCMRate48000;
        req.authority = quantapMixAuthorityGridHunt;
        req.path = quantapMixPathDisplayTimer;

        const auto first = loop.mixClock().run(req);
        QUANTAP_NATIVE_EXPECT_EQ(first.mStatus, 0);
        QUANTAP_NATIVE_EXPECT_EQ(first.mDidSet, 1);
        QUANTAP_NATIVE_EXPECT_EQ(hal.mDefaults[kAudioHardwarePropertyDefaultOutputDevice], 30u);

        int sawSet = 0;
        for (const auto& call : hal.mCalls) {
            if (call.kind == FakeHALCallKind::kSetNominalRate && call.device == 30u &&
                quantap_hal_rate_matches(call.rate, kPCMRate48000) != 0) {
                sawSet = 1;
            }
        }
        QUANTAP_NATIVE_EXPECT_EQ(sawSet, 1);

        const auto second = loop.mixClock().run(req);
        QUANTAP_NATIVE_EXPECT_EQ(second.mStatus, quantapMixClockStatusThrottled);
    }

    // Target-write failure must emit mix-clock log state and publish a snapshot.
    {
        FakeHALPort hal;
        hal.mStatus = 0;
        hal.mRate = kPCMRate44100;
        hal.mFailSetDevice = 10;
        hal.mDevices = {10};
        hal.mDefaults[kAudioHardwarePropertyDefaultOutputDevice] = 10;
        VirtualClock clock(5'000'000'000ull);
        ControlLoop loop(ControlLoop::Mode::kManual, hal, clock);

        QuantapMixClockRoute route{};
        route.loopback = 10;
        route.deviceCount = 1;
        route.devices[0].id = 10;
        route.devices[0].outputChannels = 2;
        route.devices[0].isLoopback = 1;
        route.devices[0].rateCount = 2;
        route.devices[0].rates[0] = kPCMRate44100;
        route.devices[0].rates[1] = kPCMRate48000;
        loop.mixClock().setRoute(route);
        loop.mixClock().noteLoopbackHz(kPCMRate44100);

        const auto before = loop.mixClock().readSnapshot();
        QuantapControlMixClockRequestPayload req{};
        req.rate = kPCMRate48000;
        req.authority = quantapMixAuthorityGridHunt;
        req.path = quantapMixPathGridHunt;
        const auto res = loop.mixClock().run(req);
        QUANTAP_NATIVE_EXPECT(res.mStatus != 0);
        const auto after = loop.mixClock().readSnapshot();
        QUANTAP_NATIVE_EXPECT(after.runs > before.runs);
        QUANTAP_NATIVE_EXPECT_NEAR(after.lastWant, kPCMRate48000);
        QUANTAP_NATIVE_EXPECT_EQ(after.lastDidSet, 0);
    }
}

void testDACClockIntentStoresMoreThanFourContexts() {
    int tags[8] = {};
    const double rates[8] = {
        44100.0, 48000.0, 88200.0, 96000.0, 176400.0, 192000.0, 352800.0, 384000.0};
    for (int i = 0; i < 8; ++i) {
        (void)quantap_dac_clock_intent_mix(&tags[i], rates[i], 1);
    }
    for (int i = 0; i < 8; ++i) {
        QUANTAP_NATIVE_EXPECT_NEAR(quantap_dac_clock_intent_mix(&tags[i], 0.0, 0), rates[i]);
        quantap_dac_clock_intent_forget(&tags[i]);
    }
}

void testFiiOHIDSummaryRejectsInvalidBuffers() {
    quantap_fiio_hid_summary(0, "00", 0, nullptr, 0);
    quantap_fiio_hid_summary(1, "AA", 0, nullptr, 64);
    quantap_fiio_hid_summary(2, nullptr, 1, nullptr, -1);

    char canary[8];
    std::memset(canary, 0x5A, sizeof(canary));
    for (int32_t kind : {0, 1, 2}) {
        quantap_fiio_hid_summary(kind, "01", 0, canary, 0);
        quantap_fiio_hid_summary(kind, "01", 0, canary, -16);
    }
    for (char byte : canary) {
        QUANTAP_NATIVE_EXPECT_EQ(static_cast<unsigned char>(byte), 0x5Au);
    }
}

void testSelectLoopbackPassesMayRemember() {
    quantap_mix_hal_test_enable(1);
    quantap_mix_hal_test_set_default(20);
    quantap_mix_hal_test_set_default_get_fails(1);
    quantap_mix_hal_test_set_name(41, "BlackHole 2ch");
    (void)quantap_mix_hal_test_set(41, kPCMRate48000);

    QuantapMixHALEngineIds ids{};
    ids.tapBoundOrMinted = 0;
    ids.tapIOStartArmed = 0;
    QuantapMixHALHijackResult result{};
    const int32_t rc = quantap_control_mix_hal_select_loopback(nullptr, 41, &ids, &result);
    QUANTAP_NATIVE_EXPECT_EQ(rc, 0);
    QUANTAP_NATIVE_EXPECT_EQ(result.kind, quantapMixHALHijackOk);
    // With mayRemember == 1 forwarded to fillHijack, systemOutputIsLoopback is 1 without calling get_default.
    QUANTAP_NATIVE_EXPECT_EQ(result.systemOutputIsLoopback, 1);

    quantap_mix_hal_test_set_default_get_fails(0);
    quantap_mix_hal_test_enable(0);
}

void testPostVolumeCommandFailsClosedOnFullManualQueue() {
    QuantapControl* control =
        quantap_control_create(quantapControlModeManual, quantapControlClockVirtual);
    QUANTAP_NATIVE_EXPECT(control != nullptr);
    for (;;) {
        QuantapControlCommand ping{};
        ping.kind = quantapControlCommandPing;
        if (quantap_control_post(control, &ping) == 0) {
            break;
        }
    }

    QuantapDACVolumeRequest req{};
    req.mode = 1;
    req.scalar = 0.42f;
    const uint64_t ticket = quantap_control_dac_set_volume(control, &req);
    QUANTAP_NATIVE_EXPECT_EQ(ticket, 0u);

    quantap_control_destroy(control);
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(HALGridConcurrencyAndClockTests) {
    testUSBChainWatchConcurrentStartStop();
    testLiveRateHandoffSetsUnitUninitializedOnFailurePaths();
    testGridHuntMailboxOverflowDropsStaleTriedAndDedupe();
    testMixClockPlanDisplayTimerRouteRetryAndWriteFailSnapshot();
    testDACClockIntentStoresMoreThanFourContexts();
    testFiiOHIDSummaryRejectsInvalidBuffers();
    testSelectLoopbackPassesMayRemember();
    testPostVolumeCommandFailsClosedOnFullManualQueue();
}
