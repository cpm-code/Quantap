#include <CoreAudio/CoreAudio.h>
#include <cstddef>

#include "ControlLoop.hpp"
#include "ControlTestHelpers.hpp"
#include "ReclockState.h"
#include "MixClockControl.h"
#include "NativeTestAssert.hpp"
#include "TapPath.h"

namespace {

using quantap::control::ControlLoop;
using quantap::control::MixClockPlan;
using quantap::control::VirtualClock;
using quantap::native_test::FakeHALPort;

void testMixClockRequestStampOnly() {
    FakeHALPort hal;
    hal.mRate = kPCMRate48000;
    hal.mStatus = 0;
    hal.mDevices = {10};
    hal.mDefaults[kAudioHardwarePropertyDefaultOutputDevice] = 10;
    VirtualClock clock;
    ControlLoop loop(ControlLoop::Mode::kManual, hal, clock);
    QuantapMixClockRoute route{};
    route.loopback = 10;
    route.tapIOStartArmed = 0;
    route.deviceCount = 1;
    route.devices[0].id = 10;
    route.devices[0].outputChannels = 2;
    route.devices[0].rateCount = 1;
    route.devices[0].rates[0] = kPCMRate48000;
    loop.mixClock().setRoute(route);
    loop.mixClock().noteLoopbackHz(kPCMRate48000);
    QuantapControlMixClockRequestPayload req{};
    req.rate = kPCMRate48000;
    req.authority = quantapMixAuthorityNone;
    req.path = quantapMixPathDisplayTimer;
    const auto result = loop.mixClock().run(req);
    QUANTAP_NATIVE_EXPECT_EQ(result.mDidSet, 0);
    QUANTAP_NATIVE_EXPECT(result.mix >= kPCMRate44100);
}

QuantapMixClockRoute routeWithNoLoopback() {
    QuantapMixClockRoute route{};
    route.loopback = 0;
    route.outputIsWireless = 0;
    route.mayMoveDefault = 1;
    route.deviceCount = 2;
    route.devices[0].id = 20;
    route.devices[0].outputChannels = 2;
    route.devices[0].rateCount = 1;
    route.devices[0].rates[0] = kPCMRate44100;
    route.devices[1].id = 30;
    route.devices[1].outputChannels = 2;
    route.devices[1].isLoopback = 1;
    route.devices[1].rateCount = 1;
    route.devices[1].rates[0] = kPCMRate44100;
    return route;
}

void testMixClockNeedsRouteWhenNoLoopback() {
    FakeHALPort hal;
    hal.mStatus = 0;
    hal.mRate = kPCMRate48000;
    hal.mDevices = {20, 30};
    hal.mDefaults[kAudioHardwarePropertyDefaultOutputDevice] = 20;
    VirtualClock clock;
    ControlLoop loop(ControlLoop::Mode::kManual, hal, clock);
    const QuantapMixClockRoute route = routeWithNoLoopback();
    loop.mixClock().setRoute(route);
    QuantapControlMixClockRequestPayload req{};
    req.rate = kPCMRate44100;
    req.authority = quantapMixAuthorityGridHunt;
    req.path = quantapMixPathGridHunt;
    const auto result = loop.mixClock().run(req);
    QUANTAP_NATIVE_EXPECT_EQ(result.mStatus, 0);
    QUANTAP_NATIVE_EXPECT_EQ(result.mDidSet, 1);
    QUANTAP_NATIVE_EXPECT_EQ(hal.mDefaults[kAudioHardwarePropertyDefaultOutputDevice], 30u);
    int sawSet = 0;
    for (const auto& call : hal.mCalls) {
        if (call.kind == quantap::native_test::FakeHALCallKind::kSetNominalRate && call.device == 30u &&
            call.rate == kPCMRate44100) {
            sawSet = 1;
        }
    }
    QUANTAP_NATIVE_EXPECT_EQ(sawSet, 1);
}

void testMixClockRefusedDefaultStaysNeedsRoute() {
    FakeHALPort hal;
    hal.mStatus = 0;
    hal.mRate = kPCMRate48000;
    hal.mDefaults[kAudioHardwarePropertyDefaultOutputDevice] = 20;
    VirtualClock clock;
    ControlLoop loop(ControlLoop::Mode::kManual, hal, clock);
    QuantapMixClockRoute route = routeWithNoLoopback();
    route.mayMoveDefault = 0;
    loop.mixClock().setRoute(route);
    QuantapControlMixClockRequestPayload req{};
    req.rate = kPCMRate44100;
    req.authority = quantapMixAuthorityGridHunt;
    req.path = quantapMixPathGridHunt;
    const auto result = loop.mixClock().run(req);
    QUANTAP_NATIVE_EXPECT_EQ(result.mStatus, quantapMixClockStatusNeedsRoute);
    QUANTAP_NATIVE_EXPECT_EQ(static_cast<uint32_t>(result.mix), 30u);
    QUANTAP_NATIVE_EXPECT_EQ(hal.mDefaults[kAudioHardwarePropertyDefaultOutputDevice], 20u);
    int sawSet = 0;
    for (const auto& call : hal.mCalls) {
        if (call.kind == quantap::native_test::FakeHALCallKind::kSetNominalRate) {
            sawSet = 1;
        }
    }
    QUANTAP_NATIVE_EXPECT_EQ(sawSet, 0);
}

void testMixClockNeedsRouteWithoutOwner() {
    FakeHALPort hal;
    hal.mStatus = 0;
    hal.mDefaults[kAudioHardwarePropertyDefaultOutputDevice] = 20;
    VirtualClock clock;
    MixClockPlan plan(hal, clock);
    plan.setRoute(routeWithNoLoopback());
    QuantapControlMixClockRequestPayload req{};
    req.rate = kPCMRate44100;
    req.authority = quantapMixAuthorityGridHunt;
    req.path = quantapMixPathGridHunt;
    const auto result = plan.run(req);
    QUANTAP_NATIVE_EXPECT_EQ(result.mStatus, quantapMixClockStatusNeedsRoute);
    QUANTAP_NATIVE_EXPECT_EQ(static_cast<uint32_t>(result.mix), 30u);
    QUANTAP_NATIVE_EXPECT_EQ(hal.mDefaults[kAudioHardwarePropertyDefaultOutputDevice], 20u);
}

void testHuntEpochAbort() {
    FakeHALPort hal;
    VirtualClock clock;
    ControlLoop loop(ControlLoop::Mode::kManual, hal, clock);
    const uint64_t epoch = loop.mixClock().mintHuntEpoch();
    QUANTAP_NATIVE_EXPECT_EQ(loop.mixClock().huntEpoch(), epoch);
    QUANTAP_NATIVE_EXPECT(loop.mixClock().huntEpochMatches(epoch));
    loop.mixClock().mintHuntEpoch();
    QUANTAP_NATIVE_EXPECT(loop.mixClock().huntEpoch() != epoch);
    QUANTAP_NATIVE_EXPECT(!loop.mixClock().huntEpochMatches(epoch));
    QuantapControlMixClockRequestPayload req{};
    req.rate = kPCMRate48000;
    req.huntEpoch = epoch;
    req.authority = quantapMixAuthorityGridHunt;
    const auto result = loop.mixClock().run(req);
    QUANTAP_NATIVE_EXPECT_EQ(result.mStatus, quantapMixClockStatusAborted);
}

void testPackedRebuildMayRun() {
    struct Row {
        int phase;
        int hop;
        int seeded;
        int expect;
    };
    static const Row kRows[] = {
        {quantapReclockReady, 0, 0, 1},
        {quantapReclockPipeRebuild, 0, 0, 1},
        {quantapReclockMatching, 0, 0, 0},
        {quantapReclockReclocking, 0, 0, 0},
        {quantapReclockReady, 1, 0, 0},
        {quantapReclockReady, 0, 1, 0},
        {quantapReclockPipeRebuild, 1, 1, 0},
    };
    for (const Row& row : kRows) {
        QUANTAP_NATIVE_EXPECT_EQ(quantap_mix_hunt_packed_rebuild_may_run(row.phase, row.hop, row.seeded), row.expect);
    }
}

void testTapCardAndBeginPhase() {
    struct Row {
        int phase;
        int expectBegin;
        int expectMute;
    };
    static const Row kRows[] = {
        {quantapReclockReady, quantapReclockPipeRebuild, 0},
        {quantapReclockMatching, quantapReclockPipeRebuild, 0},
        {quantapReclockReclocking, quantapReclockReclocking, 1},
        {quantapReclockPipeRebuild, -1, 1},
        {quantapReclockReclocking, -1, 1},
    };
    for (const auto& row : kRows) {
        if (row.expectBegin >= 0) {
            QUANTAP_NATIVE_EXPECT_EQ(quantap_reclock_begin_phase(row.phase), row.expectBegin);
        }
        QUANTAP_NATIVE_EXPECT_EQ(quantap_reclock_mutes_gain(row.phase), row.expectMute);
    }
}

} // namespace

void testMixClockHopDoesNotMutateHuntNativeWithoutEpoch() {
    FakeHALPort hal;
    hal.mRate = kPCMRate48000;
    hal.mStatus = 0;
    hal.mDevices = {10};
    hal.mTapSource.physHz = 176400.0;
    VirtualClock clock;
    ControlLoop loop(ControlLoop::Mode::kManual, hal, clock);
    QuantapTapPath* path = quantap_tap_path_create();
    QUANTAP_NATIVE_EXPECT(path != nullptr);
    if (path == nullptr) return;
    loop.mixClock().bindTap(path);
    loop.mixClock().setTapNativeHz(kPCMRate44100, kPCMRate44100);
    QUANTAP_NATIVE_EXPECT_NEAR(quantap_tap_path_hunt_tap_native_hz(path), kPCMRate44100);
    QuantapMixClockRoute route{};
    route.loopback = 10;
    route.tapASBDHz = 176400.0;
    route.tapIOStartArmed = 0;
    route.deviceCount = 1;
    route.devices[0].id = 10;
    route.devices[0].outputChannels = 2;
    route.devices[0].rateCount = 2;
    route.devices[0].rates[0] = kPCMRate48000;
    route.devices[0].rates[1] = kPCMRate192000;
    loop.mixClock().setRoute(route);
    loop.mixClock().noteLoopbackHz(kPCMRate48000);
    QuantapControlMixClockRequestPayload req{};
    req.rate = kPCMRate192000;
    req.authority = quantapMixAuthorityGridHunt;
    req.path = quantapMixPathGridHunt;
    req.huntEpoch = 0;
    const auto result = loop.mixClock().run(req);
    QUANTAP_NATIVE_EXPECT_EQ(result.mDidSet, 1);
    // Leftover phys/ASBD disagree with want, so the old stamp would have
    // cleared native to 0. A non-hunt hop must leave it alone.
    QUANTAP_NATIVE_EXPECT_NEAR(quantap_tap_path_hunt_tap_native_hz(path), kPCMRate44100);
    quantap_tap_path_destroy(path);
}

void testSetTapNativeHzClearsGuardDisagreeingStamp() {
    FakeHALPort hal;
    VirtualClock clock;
    ControlLoop loop(ControlLoop::Mode::kManual, hal, clock);
    QuantapTapPath* path = quantap_tap_path_create();
    QUANTAP_NATIVE_EXPECT(path != nullptr);
    if (path == nullptr) return;
    loop.mixClock().bindTap(path);
    loop.mixClock().setTapNativeHz(kPCMRate44100, kPCMRate44100);
    QUANTAP_NATIVE_EXPECT_NEAR(quantap_tap_path_hunt_tap_native_hz(path), kPCMRate44100);
    // A stamp that disagrees with the guard is unset, not left at the old native.
    loop.mixClock().setTapNativeHz(kPCMRate48000, kPCMRate44100);
    QUANTAP_NATIVE_EXPECT_NEAR(quantap_tap_path_hunt_tap_native_hz(path), 0.0);
    quantap_tap_path_destroy(path);
}

QUANTAP_NATIVE_BELT_VOID(MixClockPlanTests) {
    testMixClockRequestStampOnly();
    testMixClockNeedsRouteWhenNoLoopback();
    testMixClockRefusedDefaultStaysNeedsRoute();
    testMixClockNeedsRouteWithoutOwner();
    testHuntEpochAbort();
    testPackedRebuildMayRun();
    testTapCardAndBeginPhase();
    testMixClockHopDoesNotMutateHuntNativeWithoutEpoch();
    testSetTapNativeHzClearsGuardDisagreeingStamp();
}
