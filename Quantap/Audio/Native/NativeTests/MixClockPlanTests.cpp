#include <CoreAudio/CoreAudio.h>
#include <cstddef>

#include "AudioDeadlinePolicy.h"
#include "ControlLoop.hpp"
#include "ControlTestHelpers.hpp"
#include "ReclockState.h"
#include "MixClockControl.h"
#include "MixHALBridge.h"
#include "MixHALFlow.h"
#include "NativeTestAssert.hpp"
#include "TapHALBridge.h"
#include "TapPath.h"

namespace {

using quantap::control::ControlLoop;
using quantap::control::MixClockPlan;
using quantap::control::VirtualClock;
using quantap::native_test::FakeHALPort;

void testMixClockRequestStampOnly() {
    for (double rate : kPCMRates) {
        FakeHALPort hal;
        hal.mRate = rate;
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
        route.devices[0].rateCount = kPCMRateCount;
        for (int i = 0; i < kPCMRateCount; ++i) {
            route.devices[0].rates[i] = kPCMRates[i];
        }
        loop.mixClock().setRoute(route);
        loop.mixClock().noteLoopbackHz(rate);
        QuantapControlMixClockRequestPayload req{};
        req.rate = rate;
        req.authority = quantapMixAuthorityNone;
        req.path = quantapMixPathDisplayTimer;
        const auto result = loop.mixClock().run(req);
        QUANTAP_NATIVE_EXPECT_EQ(result.mDidSet, 0);
        QUANTAP_NATIVE_EXPECT(result.mix >= kPCMRate44100);
    }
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

void fillNoLoopbackRates(QuantapMixClockRoute& route) {
    for (int d = 0; d < route.deviceCount; ++d) {
        route.devices[d].rateCount = kPCMRateCount;
        for (int i = 0; i < kPCMRateCount; ++i) {
            route.devices[d].rates[i] = kPCMRates[i];
        }
    }
}

void testMixClockNeedsRouteWhenNoLoopback() {
    for (double want : kPCMRates) {
        FakeHALPort hal;
        hal.mStatus = 0;
        hal.mRate = quantap_hal_rate_matches(want, kPCMRate48000) != 0 ? kPCMRate44100 : kPCMRate48000;
        hal.mDevices = {20, 30};
        hal.mDefaults[kAudioHardwarePropertyDefaultOutputDevice] = 20;
        hal.mDefaults[kAudioHardwarePropertyDefaultSystemOutputDevice] = 20;
        VirtualClock clock;
        ControlLoop loop(ControlLoop::Mode::kManual, hal, clock);
        QuantapMixClockRoute route = routeWithNoLoopback();
        fillNoLoopbackRates(route);
        loop.mixClock().setRoute(route);
        QuantapControlMixClockRequestPayload req{};
        req.rate = want;
        req.authority = quantapMixAuthorityGridHunt;
        req.path = quantapMixPathGridHunt;
        const auto result = loop.mixClock().run(req);
        QUANTAP_NATIVE_EXPECT_EQ(result.mStatus, 0);
        QUANTAP_NATIVE_EXPECT_EQ(result.mDidSet, 1);
        QUANTAP_NATIVE_EXPECT_EQ(hal.mDefaults[kAudioHardwarePropertyDefaultOutputDevice], 30u);
        int sawSet = 0;
        for (const auto& call : hal.mCalls) {
            if (call.kind == quantap::native_test::FakeHALCallKind::kSetNominalRate && call.device == 30u &&
                call.rate == want) {
                sawSet = 1;
            }
        }
        QUANTAP_NATIVE_EXPECT_EQ(sawSet, 1);
    }
}

void testMixClockRefusedDefaultStaysNeedsRoute() {
    for (double want : kPCMRates) {
        FakeHALPort hal;
        hal.mStatus = 0;
        hal.mRate = quantap_hal_rate_matches(want, kPCMRate48000) != 0 ? kPCMRate44100 : kPCMRate48000;
        hal.mDefaults[kAudioHardwarePropertyDefaultOutputDevice] = 20;
        hal.mDefaults[kAudioHardwarePropertyDefaultSystemOutputDevice] = 20;
        VirtualClock clock;
        ControlLoop loop(ControlLoop::Mode::kManual, hal, clock);
        QuantapMixClockRoute route = routeWithNoLoopback();
        fillNoLoopbackRates(route);
        route.mayMoveDefault = 0;
        loop.mixClock().setRoute(route);
        QuantapControlMixClockRequestPayload req{};
        req.rate = want;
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
}

void testMixClockNeedsRouteWithoutOwner() {
    for (double want : kPCMRates) {
        FakeHALPort hal;
        hal.mStatus = 0;
        hal.mDefaults[kAudioHardwarePropertyDefaultOutputDevice] = 20;
        VirtualClock clock;
        MixClockPlan plan(hal, clock);
        QuantapMixClockRoute route = routeWithNoLoopback();
        fillNoLoopbackRates(route);
        plan.setRoute(route);
        QuantapControlMixClockRequestPayload req{};
        req.rate = want;
        req.authority = quantapMixAuthorityGridHunt;
        req.path = quantapMixPathGridHunt;
        const auto result = plan.run(req);
        QUANTAP_NATIVE_EXPECT_EQ(result.mStatus, quantapMixClockStatusNeedsRoute);
        QUANTAP_NATIVE_EXPECT_EQ(static_cast<uint32_t>(result.mix), 30u);
        QUANTAP_NATIVE_EXPECT_EQ(hal.mDefaults[kAudioHardwarePropertyDefaultOutputDevice], 20u);
    }
}

void testHuntEpochAbort() {
    for (double want : kPCMRates) {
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
        req.rate = want;
        req.huntEpoch = epoch;
        req.authority = quantapMixAuthorityGridHunt;
        const auto result = loop.mixClock().run(req);
        QUANTAP_NATIVE_EXPECT_EQ(result.mStatus, quantapMixClockStatusAborted);
    }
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

void fillHuntDevice(QuantapMixClockDeviceFacts& dev, uint32_t id) {
    dev.id = id;
    dev.outputChannels = 2;
    dev.rateCount = kPCMRateCount;
    for (int i = 0; i < kPCMRateCount; ++i) {
        dev.rates[i] = kPCMRates[i];
    }
}

void testMixClockHopDoesNotMutateHuntNativeWithoutEpoch() {
    for (double stamp : kPCMRates) {
        for (int i = 0; i < kPCMHuntRateCount; ++i) {
            for (int j = 0; j < kPCMHuntRateCount; ++j) {
                if (i == j) {
                    continue;
                }
                const double held = kPCMRates[i];
                const double want = kPCMRates[j];
                FakeHALPort hal;
                hal.mRate = held;
                hal.mStatus = 0;
                hal.mDevices = {10};
                hal.mTapSource.physHz = 176400.0;
                VirtualClock clock;
                ControlLoop loop(ControlLoop::Mode::kManual, hal, clock);
                QuantapTapPath* path = quantap_tap_path_create();
                QUANTAP_NATIVE_EXPECT(path != nullptr);
                if (path == nullptr) return;
                loop.mixClock().bindTap(path);
                loop.mixClock().setTapNativeHz(stamp, stamp);
                QUANTAP_NATIVE_EXPECT_NEAR(quantap_tap_path_hunt_tap_native_hz(path), stamp);
                QuantapMixClockRoute route{};
                route.loopback = 10;
                route.tapASBDHz = 176400.0;
                route.tapIOStartArmed = 0;
                route.deviceCount = 1;
                fillHuntDevice(route.devices[0], 10);
                loop.mixClock().setRoute(route);
                loop.mixClock().noteLoopbackHz(held);
                QuantapControlMixClockRequestPayload req{};
                req.rate = want;
                req.authority = quantapMixAuthorityGridHunt;
                req.path = quantapMixPathGridHunt;
                req.huntEpoch = 0;
                const auto result = loop.mixClock().run(req);
                QUANTAP_NATIVE_EXPECT_EQ(result.mDidSet, 1);
                // Leftover phys/ASBD disagree with want, so the old stamp would have
                // cleared native to 0. A non-hunt hop must leave it alone.
                QUANTAP_NATIVE_EXPECT_NEAR(quantap_tap_path_hunt_tap_native_hz(path), stamp);
                quantap_tap_path_destroy(path);
            }
        }
    }
}

QuantapControlMixClockRequestPayload huntTo(double hz) {
    QuantapControlMixClockRequestPayload req{};
    req.rate = hz;
    req.authority = quantapMixAuthorityGridHunt;
    req.path = quantapMixPathGridHunt;
    return req;
}

void expectFailedHuntKeepsLoopback(const MixClockPlan::Result& result, double loopbackHz, double heldHz) {
    QUANTAP_NATIVE_EXPECT_EQ(result.mDidSet, 0);
    QUANTAP_NATIVE_EXPECT(result.mStatus != 0);
    QUANTAP_NATIVE_EXPECT_NEAR(loopbackHz, heldHz);
}

void bindHuntLoop(ControlLoop& loop, uint32_t loopback, uint32_t output, double heldHz) {
    QuantapMixClockRoute route{};
    route.loopback = loopback;
    route.outputDevice = output;
    route.tapIOStartArmed = 0;
    route.deviceCount = output != 0 && output != loopback ? 2 : 1;
    fillHuntDevice(route.devices[0], loopback);
    if (route.deviceCount > 1) {
        fillHuntDevice(route.devices[1], output);
    }
    loop.mixClock().setRoute(route);
    loop.mixClock().noteLoopbackHz(heldHz);
}

void testMixClockFailedNominalSetDoesNotClaimDidSet() {
    for (double held : kPCMRates) {
        for (double want : kPCMRates) {
            if (quantap_hal_rate_matches(held, want) != 0) {
                continue;
            }
            FakeHALPort hal;
            hal.mRate = held;
            hal.mStatus = 0;
            hal.mDevices = {10};
            VirtualClock clock;
            ControlLoop loop(ControlLoop::Mode::kManual, hal, clock);
            bindHuntLoop(loop, 10, 0, held);
            hal.mStatus = kAudioHardwareUnsupportedOperationError;
            const auto result = loop.mixClock().run(huntTo(want));
            expectFailedHuntKeepsLoopback(result, loop.mixClock().loopbackHz(), held);
        }
    }
}

void testMixClockLoopbackSetFailDoesNotClaimDidSet() {
    for (double held : kPCMRates) {
        for (double want : kPCMRates) {
            if (quantap_hal_rate_matches(held, want) != 0) {
                continue;
            }
            FakeHALPort hal;
            hal.mRate = held;
            hal.mStatus = 0;
            hal.mFailSetDevice = 10;
            hal.mDevices = {10, 20};
            VirtualClock clock;
            ControlLoop loop(ControlLoop::Mode::kManual, hal, clock);
            bindHuntLoop(loop, 10, 20, held);
            const auto result = loop.mixClock().run(huntTo(want));
            expectFailedHuntKeepsLoopback(result, loop.mixClock().loopbackHz(), held);
            int outputSets = 0;
            for (const auto& call : hal.mCalls) {
                if (call.kind == quantap::native_test::FakeHALCallKind::kSetNominalRate && call.device == 20) {
                    outputSets += 1;
                }
            }
            QUANTAP_NATIVE_EXPECT_EQ(outputSets, 0);
        }
    }
}

void testMixClockLoopbackGetFailDoesNotHop() {
    for (double held : kPCMRates) {
        for (double want : kPCMRates) {
            if (quantap_hal_rate_matches(held, want) != 0) {
                continue;
            }
            FakeHALPort hal;
            hal.mRate = held;
            hal.mStatus = 0;
            hal.mDevices = {10};
            VirtualClock clock;
            ControlLoop loop(ControlLoop::Mode::kManual, hal, clock);
            bindHuntLoop(loop, 10, 0, held);
            hal.mNominalGetStatus = kAudioHardwareUnsupportedOperationError;
            const auto result = loop.mixClock().run(huntTo(want));
            expectFailedHuntKeepsLoopback(result, loop.mixClock().loopbackHz(), held);
            int sets = 0;
            for (const auto& call : hal.mCalls) {
                if (call.kind == quantap::native_test::FakeHALCallKind::kSetNominalRate) {
                    sets += 1;
                }
            }
            QUANTAP_NATIVE_EXPECT_EQ(sets, 0);
        }
    }
}

void testMixClockOutputSetFailStillNotesLoopback() {
    for (double held : kPCMRates) {
        for (double want : kPCMRates) {
            if (quantap_hal_rate_matches(held, want) != 0) {
                continue;
            }
            FakeHALPort hal;
            hal.mRate = held;
            hal.mStatus = 0;
            hal.mFailSetDevice = 20;
            hal.mDevices = {10, 20};
            VirtualClock clock;
            ControlLoop loop(ControlLoop::Mode::kManual, hal, clock);
            bindHuntLoop(loop, 10, 20, held);
            const auto result = loop.mixClock().run(huntTo(want));
            QUANTAP_NATIVE_EXPECT_EQ(result.mDidSet, 1);
            QUANTAP_NATIVE_EXPECT_EQ(result.mStatus, 0);
            QUANTAP_NATIVE_EXPECT_NEAR(loop.mixClock().loopbackHz(), want);
        }
    }
}

void bindHuntTap(ControlLoop& loop, uint32_t loopback, uint32_t tap, double heldHz, int armed) {
    QuantapMixClockRoute route{};
    route.loopback = loopback;
    route.tapDevice = tap;
    route.tapIOStartArmed = armed;
    route.deviceCount = 1;
    fillHuntDevice(route.devices[0], loopback);
    loop.mixClock().setRoute(route);
    loop.mixClock().noteLoopbackHz(heldHz);
}

void testMixClockTapBufferFailDoesNotHop() {
    for (double held : kPCMRates) {
        for (double want : kPCMRates) {
            if (quantap_hal_rate_matches(held, want) != 0) {
                continue;
            }
            FakeHALPort getFail;
            getFail.mRate = held;
            getFail.mDevices = {10};
            getFail.mBufferFrames = 128;
            VirtualClock clock;
            ControlLoop getLoop(ControlLoop::Mode::kManual, getFail, clock);
            bindHuntTap(getLoop, 10, 77, held, 0);
            getFail.mBufferGetStatus = kAudioHardwareUnsupportedOperationError;
            const auto getResult = getLoop.mixClock().run(huntTo(want));
            expectFailedHuntKeepsLoopback(getResult, getLoop.mixClock().loopbackHz(), held);
            QUANTAP_NATIVE_EXPECT_EQ(getFail.mBufferFrames, 128u);

            FakeHALPort setFail;
            setFail.mRate = held;
            setFail.mDevices = {10};
            setFail.mBufferFrames = 128;
            ControlLoop setLoop(ControlLoop::Mode::kManual, setFail, clock);
            bindHuntTap(setLoop, 10, 77, held, 0);
            setFail.mBufferSetStatus = kAudioHardwareUnsupportedOperationError;
            const auto setResult = setLoop.mixClock().run(huntTo(want));
            expectFailedHuntKeepsLoopback(setResult, setLoop.mixClock().loopbackHz(), held);

            FakeHALPort armed;
            armed.mRate = held;
            armed.mDevices = {10};
            armed.mBufferFrames = 128;
            ControlLoop armedLoop(ControlLoop::Mode::kManual, armed, clock);
            bindHuntTap(armedLoop, 10, 77, held, 1);
            armed.mBufferGetStatus = kAudioHardwareUnsupportedOperationError;
            armed.mBufferSetStatus = kAudioHardwareUnsupportedOperationError;
            const auto armedResult = armedLoop.mixClock().run(huntTo(want));
            QUANTAP_NATIVE_EXPECT_EQ(armedResult.mDidSet, 1);
            QUANTAP_NATIVE_EXPECT_EQ(armedResult.mStatus, 0);
            QUANTAP_NATIVE_EXPECT_NEAR(armedLoop.mixClock().loopbackHz(), want);
            QUANTAP_NATIVE_EXPECT_EQ(armed.mBufferFrames, 128u);
        }
    }
}

void testMixClockTapBufferFollowsHopRate() {
    for (double held : kPCMRates) {
        for (double want : kPCMRates) {
            if (quantap_hal_rate_matches(held, want) != 0) {
                continue;
            }
            FakeHALPort hal;
            hal.mRate = held;
            hal.mDevices = {10};
            hal.mBufferFrames = 128;
            VirtualClock clock;
            ControlLoop loop(ControlLoop::Mode::kManual, hal, clock);
            bindHuntTap(loop, 10, 77, held, 0);
            const auto result = loop.mixClock().run(huntTo(want));
            QUANTAP_NATIVE_EXPECT_EQ(result.mDidSet, 1);
            QUANTAP_NATIVE_EXPECT_EQ(result.mStatus, 0);
            const uint32_t frames = quantap_tap_hal_buffer_frames(quantap_mix_hal_hop_buffer_rate(held, want));
            QUANTAP_NATIVE_EXPECT_EQ(hal.mBufferFrames, frames);
        }
    }
}

void testFilledRouteHopsAboveFortyFourOne() {
    for (int i = 0; i < kPCMHuntRateCount; ++i) {
        for (int j = 0; j < kPCMHuntRateCount; ++j) {
            if (i == j) {
                continue;
            }
            const double held = kPCMRates[i];
            const double want = kPCMRates[j];
            quantap_mix_hal_test_enable(1);
            QUANTAP_NATIVE_EXPECT_EQ(quantap_mix_hal_test_set(41, held), noErr);
            QuantapMixClockRoute route{};
            route.loopback = 41;
            route.outputDevice = 41;
            route.tapIOStartArmed = 0;
            QUANTAP_NATIVE_EXPECT_EQ(quantap_mix_hal_fill_clock_route_devices(&route), 1);
            FakeHALPort hal;
            hal.mRate = held;
            hal.mStatus = 0;
            hal.mDevices = {41};
            VirtualClock clock;
            ControlLoop loop(ControlLoop::Mode::kManual, hal, clock);
            loop.mixClock().setRoute(route);
            loop.mixClock().noteLoopbackHz(held);
            const auto result = loop.mixClock().run(huntTo(want));
            QUANTAP_NATIVE_EXPECT_EQ(result.mDidSet, 1);
            QUANTAP_NATIVE_EXPECT_NEAR(loop.mixClock().loopbackHz(), want);
            quantap_mix_hal_test_enable(0);
        }
    }
}

void testContinuousRangeRouteHopsHuntRates() {
    for (int i = 0; i < kPCMHuntRateCount; ++i) {
        for (int j = 0; j < kPCMHuntRateCount; ++j) {
            if (i == j) {
                continue;
            }
            const double held = kPCMRates[i];
            const double want = kPCMRates[j];
            quantap_mix_hal_test_enable(1);
            QUANTAP_NATIVE_EXPECT_EQ(quantap_mix_hal_test_set(41, held), noErr);
            quantap_mix_hal_test_set_rate_range(kPCMRate44100, kPCMRate192000);
            QuantapMixClockRoute route{};
            route.loopback = 41;
            route.outputDevice = 41;
            route.tapIOStartArmed = 0;
            QUANTAP_NATIVE_EXPECT_EQ(quantap_mix_hal_fill_clock_route_devices(&route), 1);
            FakeHALPort hal;
            hal.mRate = held;
            hal.mStatus = 0;
            hal.mDevices = {41};
            VirtualClock clock;
            ControlLoop loop(ControlLoop::Mode::kManual, hal, clock);
            loop.mixClock().setRoute(route);
            loop.mixClock().noteLoopbackHz(held);
            const auto result = loop.mixClock().run(huntTo(want));
            QUANTAP_NATIVE_EXPECT_EQ(result.mDidSet, 1);
            QUANTAP_NATIVE_EXPECT_NEAR(loop.mixClock().loopbackHz(), want);
            quantap_mix_hal_test_enable(0);
        }
    }
}

void testWirelessRouteStillHopsLoopback() {
    for (int i = 0; i < kPCMHuntRateCount; ++i) {
        for (int j = 0; j < kPCMHuntRateCount; ++j) {
            if (i == j) {
                continue;
            }
            const double held = kPCMRates[i];
            const double want = kPCMRates[j];
            FakeHALPort hal;
            hal.mRate = held;
            hal.mDevices = {10};
            VirtualClock clock;
            ControlLoop loop(ControlLoop::Mode::kManual, hal, clock);
            QuantapMixClockRoute route{};
            route.loopback = 10;
            route.outputDevice = 10;
            route.outputIsWireless = 1;
            route.tapIOStartArmed = 0;
            route.deviceCount = 1;
            route.devices[0].id = 10;
            route.devices[0].outputChannels = 2;
            route.devices[0].rateCount = kPCMRateCount;
            for (int r = 0; r < kPCMRateCount; ++r) {
                route.devices[0].rates[r] = kPCMRates[r];
            }
            loop.mixClock().setRoute(route);
            loop.mixClock().noteLoopbackHz(held);
            const auto result = loop.mixClock().run(huntTo(want));
            QUANTAP_NATIVE_EXPECT_EQ(result.mDidSet, 1);
            QUANTAP_NATIVE_EXPECT_NEAR(loop.mixClock().loopbackHz(), want);
        }
    }
}

void testDefaultGetFailStaysNeedsRoute() {
    for (double want : kPCMRates) {
        FakeHALPort hal;
        hal.mStatus = 0;
        hal.mRate = quantap_hal_rate_matches(want, kPCMRate48000) != 0 ? kPCMRate44100 : kPCMRate48000;
        hal.mDevices = {20, 30};
        hal.mDefaults[kAudioHardwarePropertyDefaultOutputDevice] = 20;
        hal.mDefaults[kAudioHardwarePropertyDefaultSystemOutputDevice] = 20;
        hal.mDefaultGetStatus = kAudioHardwareUnsupportedOperationError;
        VirtualClock clock;
        ControlLoop loop(ControlLoop::Mode::kManual, hal, clock);
        QuantapMixClockRoute route = routeWithNoLoopback();
        fillNoLoopbackRates(route);
        loop.mixClock().setRoute(route);
        QuantapControlMixClockRequestPayload req{};
        req.rate = want;
        req.authority = quantapMixAuthorityGridHunt;
        req.path = quantapMixPathGridHunt;
        const auto result = loop.mixClock().run(req);
        QUANTAP_NATIVE_EXPECT_EQ(result.mStatus, quantapMixClockStatusNeedsRoute);
        QUANTAP_NATIVE_EXPECT_EQ(hal.mDefaults[kAudioHardwarePropertyDefaultOutputDevice], 20u);
        int sawSet = 0;
        for (const auto& call : hal.mCalls) {
            if (call.kind == quantap::native_test::FakeHALCallKind::kSetNominalRate) {
                sawSet = 1;
            }
        }
        QUANTAP_NATIVE_EXPECT_EQ(sawSet, 0);
    }
}

void testHuntBufferFailKeepsNativeStamp() {
    for (double stamp : kPCMRates) {
        for (int i = 0; i < kPCMHuntRateCount; ++i) {
            for (int j = 0; j < kPCMHuntRateCount; ++j) {
                if (i == j) {
                    continue;
                }
                const double held = kPCMRates[i];
                const double want = kPCMRates[j];
                FakeHALPort hal;
                hal.mRate = held;
                hal.mDevices = {10};
                hal.mBufferFrames = 128;
                VirtualClock clock;
                ControlLoop loop(ControlLoop::Mode::kManual, hal, clock);
                QuantapTapPath* path = quantap_tap_path_create();
                QUANTAP_NATIVE_EXPECT(path != nullptr);
                if (path == nullptr) return;
                loop.mixClock().bindTap(path);
                loop.mixClock().setTapNativeHz(stamp, stamp);
                bindHuntTap(loop, 10, 77, held, 0);
                hal.mBufferSetStatus = kAudioHardwareUnsupportedOperationError;
                QuantapControlMixClockRequestPayload req = huntTo(want);
                req.huntEpoch = loop.mixClock().mintHuntEpoch();
                const auto result = loop.mixClock().run(req);
                expectFailedHuntKeepsLoopback(result, loop.mixClock().loopbackHz(), held);
                QUANTAP_NATIVE_EXPECT_NEAR(quantap_tap_path_hunt_tap_native_hz(path), stamp);
                quantap_tap_path_destroy(path);
            }
        }
    }
}

void testFailedDefaultRouteStaysNeedsRoute() {
    for (double want : kPCMRates) {
        FakeHALPort hal;
        hal.mStatus = 0;
        hal.mRate = quantap_hal_rate_matches(want, kPCMRate48000) != 0 ? kPCMRate44100 : kPCMRate48000;
        hal.mDevices = {20, 30};
        hal.mDefaults[kAudioHardwarePropertyDefaultOutputDevice] = 20;
        hal.mDefaults[kAudioHardwarePropertyDefaultSystemOutputDevice] = 20;
        hal.mSetDefaultStatus = kAudioHardwareUnsupportedOperationError;
        VirtualClock clock;
        ControlLoop loop(ControlLoop::Mode::kManual, hal, clock);
        QuantapMixClockRoute route = routeWithNoLoopback();
        fillNoLoopbackRates(route);
        loop.mixClock().setRoute(route);
        QuantapControlMixClockRequestPayload req{};
        req.rate = want;
        req.authority = quantapMixAuthorityGridHunt;
        req.path = quantapMixPathGridHunt;
        const auto result = loop.mixClock().run(req);
        QUANTAP_NATIVE_EXPECT_EQ(result.mStatus, quantapMixClockStatusNeedsRoute);
        QUANTAP_NATIVE_EXPECT_EQ(hal.mDefaults[kAudioHardwarePropertyDefaultOutputDevice], 20u);
        int sawSet = 0;
        for (const auto& call : hal.mCalls) {
            if (call.kind == quantap::native_test::FakeHALCallKind::kSetNominalRate) {
                sawSet = 1;
            }
        }
        QUANTAP_NATIVE_EXPECT_EQ(sawSet, 0);
    }
}

void testHuntMixSetFailKeepsNativeStamp() {
    for (double stamp : kPCMRates) {
        for (int i = 0; i < kPCMHuntRateCount; ++i) {
            for (int j = 0; j < kPCMHuntRateCount; ++j) {
                if (i == j) {
                    continue;
                }
                const double held = kPCMRates[i];
                const double want = kPCMRates[j];
                FakeHALPort hal;
                hal.mRate = held;
                hal.mDevices = {10};
                hal.mFailSetDevice = 10;
                VirtualClock clock;
                ControlLoop loop(ControlLoop::Mode::kManual, hal, clock);
                QuantapTapPath* path = quantap_tap_path_create();
                QUANTAP_NATIVE_EXPECT(path != nullptr);
                if (path == nullptr) return;
                loop.mixClock().bindTap(path);
                loop.mixClock().setTapNativeHz(stamp, stamp);
                bindHuntTap(loop, 10, 77, held, 0);
                QuantapControlMixClockRequestPayload req = huntTo(want);
                req.huntEpoch = loop.mixClock().mintHuntEpoch();
                const auto result = loop.mixClock().run(req);
                expectFailedHuntKeepsLoopback(result, loop.mixClock().loopbackHz(), held);
                QUANTAP_NATIVE_EXPECT_NEAR(quantap_tap_path_hunt_tap_native_hz(path), stamp);
                quantap_tap_path_destroy(path);
            }
        }
    }
}

void testSetTapNativeHzClearsGuardDisagreeingStamp() {
    for (double stamp : kPCMRates) {
        for (double guardHz : kPCMRates) {
            FakeHALPort hal;
            VirtualClock clock;
            ControlLoop loop(ControlLoop::Mode::kManual, hal, clock);
            QuantapTapPath* path = quantap_tap_path_create();
            QUANTAP_NATIVE_EXPECT(path != nullptr);
            if (path == nullptr) return;
            loop.mixClock().bindTap(path);
            loop.mixClock().setTapNativeHz(stamp, stamp);
            QUANTAP_NATIVE_EXPECT_NEAR(quantap_tap_path_hunt_tap_native_hz(path), stamp);
            loop.mixClock().setTapNativeHz(stamp, guardHz);
            const double want = quantap_hal_rate_matches(stamp, guardHz) != 0 ? stamp : 0.0;
            QUANTAP_NATIVE_EXPECT_NEAR(quantap_tap_path_hunt_tap_native_hz(path), want);
            quantap_tap_path_destroy(path);
        }
    }
}

QUANTAP_NATIVE_TEST_VOID(MixClockPlanTests) {
    testMixClockRequestStampOnly();
    testMixClockNeedsRouteWhenNoLoopback();
    testMixClockRefusedDefaultStaysNeedsRoute();
    testMixClockNeedsRouteWithoutOwner();
    testHuntEpochAbort();
    testPackedRebuildMayRun();
    testTapCardAndBeginPhase();
    testMixClockHopDoesNotMutateHuntNativeWithoutEpoch();
    testMixClockFailedNominalSetDoesNotClaimDidSet();
    testMixClockLoopbackSetFailDoesNotClaimDidSet();
    testMixClockLoopbackGetFailDoesNotHop();
    testMixClockOutputSetFailStillNotesLoopback();
    testMixClockTapBufferFailDoesNotHop();
    testMixClockTapBufferFollowsHopRate();
    testFilledRouteHopsAboveFortyFourOne();
    testContinuousRangeRouteHopsHuntRates();
    testWirelessRouteStillHopsLoopback();
    testFailedDefaultRouteStaysNeedsRoute();
    testDefaultGetFailStaysNeedsRoute();
    testHuntBufferFailKeepsNativeStamp();
    testHuntMixSetFailKeepsNativeStamp();
    testSetTapNativeHzClearsGuardDisagreeingStamp();
}
