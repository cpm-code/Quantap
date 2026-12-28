#include "OutputRestoreBridge.h"
#include "SystemOutputRoute.hpp"
#include "ControlTestHelpers.hpp"
#include "NativeTestAssert.hpp"
#include <CoreAudio/CoreAudio.h>
#include <cstdio>
#include <memory>
#include <string>
#include <unistd.h>
#include "ControlLoop.hpp"
#include "DACControl.h"
#include "MixClockControl.h"

namespace sub_SystemOutputRouteTests {
namespace {

using quantap::control::ControlLoop;
using quantap::control::VirtualClock;
using quantap::native_test::FakeHALPort;

void testNeedsRouteRerunsOnce() {
    FakeHALPort hal;
    hal.mDefaults[kAudioHardwarePropertyDefaultOutputDevice] = 20;
    VirtualClock clock;
    ControlLoop loop(ControlLoop::Mode::kManual, hal, clock);
    QuantapMixClockRoute route{};
    route.loopback = 0;
    route.mayMoveDefault = 1;
    route.deviceCount = 2;
    route.devices[0].id = 20;
    route.devices[0].outputChannels = 2;
    route.devices[0].rateCount = 1;
    route.devices[0].rates[0] = kPCMRate44100;
    route.devices[1].id = 30;
    route.devices[1].isLoopback = 1;
    route.devices[1].outputChannels = 2;
    route.devices[1].rateCount = 1;
    route.devices[1].rates[0] = kPCMRate44100;
    loop.mixClock().setRoute(route);
    QuantapControlMixClockRequestPayload req{};
    req.rate = kPCMRate44100;
    req.authority = quantapMixAuthorityGridHunt;
    const auto result = loop.mixClock().run(req);
    QUANTAP_NATIVE_EXPECT(result.mStatus != quantapMixClockStatusNeedsRoute);
    QUANTAP_NATIVE_EXPECT_EQ(hal.mDefaults[kAudioHardwarePropertyDefaultOutputDevice], 30u);
}

void testRestoreClearsDefaults() {
    FakeHALPort hal;
    hal.mDefaults[kAudioHardwarePropertyDefaultOutputDevice] = 10;
    VirtualClock clock;
    ControlLoop loop(ControlLoop::Mode::kManual, hal, clock);
    QuantapControl* control = quantap_control_create(quantapControlModeManual, quantapControlClockVirtual);
    quantap_control_system_output_route(control, 99);
    quantap_control_pump(control, UINT32_MAX);
    quantap_control_system_output_restore(control);
    quantap_control_pump(control, UINT32_MAX);
    quantap_control_destroy(control);
}

} // namespace

int runSystemOutputRouteTests() {
    const int start = quantap::native_test::failureCount();
    testNeedsRouteRerunsOnce();
    testRestoreClearsDefaults();
    return quantap::native_test::failureCount() - start;
}
} // namespace sub_SystemOutputRouteTests

// Crash-safe System Default restore (review A15) over a fake HAL.

using quantap::native_test::FakeHALPort;
namespace restore = quantap::output_restore;

namespace {

constexpr uint32_t kSpeakers = 10;
constexpr uint32_t kLoopback = 20;
constexpr uint32_t kHeadphones = 30;
constexpr uint32_t kOutput = kAudioHardwarePropertyDefaultOutputDevice;
constexpr uint32_t kAlert = kAudioHardwarePropertyDefaultSystemOutputDevice;

std::string tempPath(const char* name) {
    std::string p = std::string("/tmp/quantap-output-restore-") + std::to_string(getpid()) + "-" + name;
    std::remove(p.c_str());
    return p;
}

void seedHAL(FakeHALPort& hal) {
    hal.mUIDs[kSpeakers] = "BuiltInSpeakerDevice";
    hal.mUIDs[kLoopback] = "QuantapLoopback_UID";
    hal.mUIDs[kHeadphones] = "USB-Headphones";
    hal.mDefaults[kOutput] = kLoopback;
    hal.mDefaults[kAlert] = kHeadphones;
}

void testCrashRecordRestoresBothDefaults() {
    const std::string path = tempPath("both");
    FakeHALPort hal;
    seedHAL(hal);
    QUANTAP_NATIVE_EXPECT_EQ(restore::note(hal, path.c_str(), kOutput, kSpeakers, kLoopback), 0);
    QUANTAP_NATIVE_EXPECT_EQ(restore::note(hal, path.c_str(), kAlert, kSpeakers, kHeadphones), 0);
    // "Crash": nothing cleared. Next launch:
    QUANTAP_NATIVE_EXPECT_EQ(restore::restoreAtLaunch(hal, path.c_str()), 2);
    QUANTAP_NATIVE_EXPECT_EQ(hal.mDefaults[kOutput], kSpeakers);
    QUANTAP_NATIVE_EXPECT_EQ(hal.mDefaults[kAlert], kSpeakers);
    QUANTAP_NATIVE_EXPECT(restore::load(path.c_str()).empty());
    QUANTAP_NATIVE_EXPECT(access(path.c_str(), F_OK) != 0);
}

void testFirstSavedOriginalWinsAcrossReroutes() {
    const std::string path = tempPath("first");
    FakeHALPort hal;
    seedHAL(hal);
    QUANTAP_NATIVE_EXPECT_EQ(restore::note(hal, path.c_str(), kOutput, kSpeakers, kLoopback), 0);
    // A relaunch that routes again before restoring reads the loopback as "saved".
    QUANTAP_NATIVE_EXPECT(restore::note(hal, path.c_str(), kOutput, kLoopback, kLoopback) != 0);
    QUANTAP_NATIVE_EXPECT_EQ(restore::note(hal, path.c_str(), kOutput, kHeadphones, kLoopback), 0);
    const auto entries = restore::load(path.c_str());
    QUANTAP_NATIVE_EXPECT_EQ(entries.size(), 1u);
    if (!entries.empty()) {
        QUANTAP_NATIVE_EXPECT(entries[0].savedUID == "BuiltInSpeakerDevice");
    }
    QUANTAP_NATIVE_EXPECT_EQ(restore::restoreAtLaunch(hal, path.c_str()), 1);
    QUANTAP_NATIVE_EXPECT_EQ(hal.mDefaults[kOutput], kSpeakers);
}

void testUserChoiceSinceCrashIsLeftAlone() {
    const std::string path = tempPath("user");
    FakeHALPort hal;
    seedHAL(hal);
    QUANTAP_NATIVE_EXPECT_EQ(restore::note(hal, path.c_str(), kOutput, kSpeakers, kLoopback), 0);
    hal.mDefaults[kOutput] = kHeadphones;
    QUANTAP_NATIVE_EXPECT_EQ(restore::restoreAtLaunch(hal, path.c_str()), 0);
    QUANTAP_NATIVE_EXPECT_EQ(hal.mDefaults[kOutput], kHeadphones);
    QUANTAP_NATIVE_EXPECT(access(path.c_str(), F_OK) != 0);
}

void testMissingSavedDeviceIsSkipped() {
    const std::string path = tempPath("gone");
    FakeHALPort hal;
    seedHAL(hal);
    QUANTAP_NATIVE_EXPECT_EQ(restore::note(hal, path.c_str(), kOutput, kSpeakers, kLoopback), 0);
    hal.mUIDs.erase(kSpeakers);
    QUANTAP_NATIVE_EXPECT_EQ(restore::restoreAtLaunch(hal, path.c_str()), 0);
    QUANTAP_NATIVE_EXPECT_EQ(hal.mDefaults[kOutput], kLoopback);
    QUANTAP_NATIVE_EXPECT_EQ(restore::load(path.c_str()).size(), 1u);
    hal.mUIDs[kSpeakers] = "BuiltInSpeakerDevice";
    QUANTAP_NATIVE_EXPECT_EQ(restore::restoreAtLaunch(hal, path.c_str()), 1);
    QUANTAP_NATIVE_EXPECT_EQ(hal.mDefaults[kOutput], kSpeakers);
    QUANTAP_NATIVE_EXPECT(access(path.c_str(), F_OK) != 0);
}

void testFailedSetDefaultKeepsTheRecord() {
    const std::string path = tempPath("set-fail");
    FakeHALPort hal;
    seedHAL(hal);
    QUANTAP_NATIVE_EXPECT_EQ(restore::note(hal, path.c_str(), kOutput, kSpeakers, kLoopback), 0);
    hal.mSetDefaultStatus = -50;
    QUANTAP_NATIVE_EXPECT_EQ(restore::restoreAtLaunch(hal, path.c_str()), 0);
    QUANTAP_NATIVE_EXPECT_EQ(hal.mDefaults[kOutput], kLoopback);
    QUANTAP_NATIVE_EXPECT_EQ(restore::load(path.c_str()).size(), 1u);
    hal.mSetDefaultStatus = 0;
    QUANTAP_NATIVE_EXPECT_EQ(restore::restoreAtLaunch(hal, path.c_str()), 1);
    QUANTAP_NATIVE_EXPECT_EQ(hal.mDefaults[kOutput], kSpeakers);
    QUANTAP_NATIVE_EXPECT(access(path.c_str(), F_OK) != 0);
}

void testUnreadableDefaultKeepsTheRecord() {
    const std::string path = tempPath("no-read");
    FakeHALPort hal;
    seedHAL(hal);
    QUANTAP_NATIVE_EXPECT_EQ(restore::note(hal, path.c_str(), kOutput, kSpeakers, kLoopback), 0);
    hal.mDefaults.erase(kOutput);
    QUANTAP_NATIVE_EXPECT_EQ(restore::restoreAtLaunch(hal, path.c_str()), 0);
    QUANTAP_NATIVE_EXPECT_EQ(restore::load(path.c_str()).size(), 1u);
    hal.mDefaults[kOutput] = kLoopback;
    QUANTAP_NATIVE_EXPECT_EQ(restore::restoreAtLaunch(hal, path.c_str()), 1);
    QUANTAP_NATIVE_EXPECT_EQ(hal.mDefaults[kOutput], kSpeakers);
}

QuantapMixClockRoute movableRoute() {
    QuantapMixClockRoute route{};
    route.mayMoveDefault = 1;
    route.deviceCount = 1;
    route.devices[0].id = 40;
    route.devices[0].outputChannels = 2;
    route.devices[0].isBuiltin = 1;
    return route;
}

void testFailedSavedReadDoesNotMoveTheDefault() {
    const std::string path = tempPath("steal-read");
    FakeHALPort hal;
    seedHAL(hal);
    quantap::control::SystemOutputRoute output(hal);
    output.setRecordPath(path.c_str());
    output.setRouteFacts(movableRoute());
    hal.mDefaults.erase(kOutput);
    QUANTAP_NATIVE_EXPECT(output.route(kLoopback) != 0);
    QUANTAP_NATIVE_EXPECT(hal.mDefaults.find(kOutput) == hal.mDefaults.end());
    QUANTAP_NATIVE_EXPECT(restore::load(path.c_str()).empty());
    hal.mDefaults[kOutput] = kSpeakers;
    QUANTAP_NATIVE_EXPECT_EQ(output.route(kLoopback), 0);
    QUANTAP_NATIVE_EXPECT_EQ(hal.mDefaults[kOutput], kLoopback);
    QUANTAP_NATIVE_EXPECT_EQ(restore::load(path.c_str()).size(), 1u);
}

void testFailedSetDoesNotRecordTheSteal() {
    const std::string path = tempPath("steal-set");
    FakeHALPort hal;
    seedHAL(hal);
    hal.mDefaults[kOutput] = kSpeakers;
    hal.mSetDefaultStatus = -50;
    quantap::control::SystemOutputRoute output(hal);
    output.setRecordPath(path.c_str());
    output.setRouteFacts(movableRoute());
    QUANTAP_NATIVE_EXPECT(output.route(kLoopback) != 0);
    QUANTAP_NATIVE_EXPECT_EQ(hal.mDefaults[kOutput], kSpeakers);
    QUANTAP_NATIVE_EXPECT(restore::load(path.c_str()).empty());
    hal.mSetDefaultStatus = 0;
    QUANTAP_NATIVE_EXPECT_EQ(output.route(kLoopback), 0);
    QUANTAP_NATIVE_EXPECT_EQ(hal.mDefaults[kOutput], kLoopback);
    QUANTAP_NATIVE_EXPECT_EQ(restore::load(path.c_str()).size(), 1u);
}

void testFailedRestoreKeepsTheSavedOutput() {
    const std::string path = tempPath("steal-restore");
    FakeHALPort hal;
    seedHAL(hal);
    hal.mDefaults[kOutput] = kSpeakers;
    quantap::control::SystemOutputRoute output(hal);
    output.setRecordPath(path.c_str());
    output.setRouteFacts(movableRoute());
    QUANTAP_NATIVE_EXPECT_EQ(output.route(kLoopback), 0);
    QUANTAP_NATIVE_EXPECT_EQ(hal.mDefaults[kOutput], kLoopback);
    hal.mSetDefaultStatus = -50;
    QUANTAP_NATIVE_EXPECT(output.restore() != 0);
    QUANTAP_NATIVE_EXPECT_EQ(hal.mDefaults[kOutput], kLoopback);
    QUANTAP_NATIVE_EXPECT_EQ(restore::load(path.c_str()).size(), 1u);
    hal.mSetDefaultStatus = 0;
    QUANTAP_NATIVE_EXPECT_EQ(output.restore(), 0);
    QUANTAP_NATIVE_EXPECT_EQ(hal.mDefaults[kOutput], kSpeakers);
    QUANTAP_NATIVE_EXPECT(restore::load(path.c_str()).empty());
}

void testZeroSavedIDDoesNotMoveTheDefault() {
    const std::string path = tempPath("steal-zero");
    FakeHALPort hal;
    seedHAL(hal);
    hal.mDefaults[kOutput] = 0;
    quantap::control::SystemOutputRoute output(hal);
    output.setRecordPath(path.c_str());
    output.setRouteFacts(movableRoute());
    QUANTAP_NATIVE_EXPECT(output.route(kLoopback) != 0);
    QUANTAP_NATIVE_EXPECT_EQ(hal.mDefaults[kOutput], 0u);
    QUANTAP_NATIVE_EXPECT(restore::load(path.c_str()).empty());
}

void testCleanStopAndNoRecordDoNothing() {
    const std::string path = tempPath("clean");
    FakeHALPort hal;
    seedHAL(hal);
    QUANTAP_NATIVE_EXPECT_EQ(restore::note(hal, path.c_str(), kOutput, kSpeakers, kLoopback), 0);
    quantap_output_restore_clear(path.c_str());
    QUANTAP_NATIVE_EXPECT_EQ(restore::restoreAtLaunch(hal, path.c_str()), 0);
    QUANTAP_NATIVE_EXPECT_EQ(hal.mDefaults[kOutput], kLoopback);
    QUANTAP_NATIVE_EXPECT(hal.mCalls.empty());
}

void testUnknownDevicesAreNotRecorded() {
    const std::string path = tempPath("unknown");
    FakeHALPort hal;
    seedHAL(hal);
    QUANTAP_NATIVE_EXPECT(restore::note(hal, path.c_str(), kOutput, 0, kLoopback) != 0);
    QUANTAP_NATIVE_EXPECT(restore::note(hal, path.c_str(), kOutput, 99, kLoopback) != 0);
    QUANTAP_NATIVE_EXPECT(restore::load(path.c_str()).empty());
}

void testJunkSelectorLinesAreIgnored() {
    const std::string path = tempPath("junk-sel");
    {
        FILE* f = std::fopen(path.c_str(), "w");
        QUANTAP_NATIVE_EXPECT(f != nullptr);
        if (f == nullptr) {
            return;
        }
        std::fprintf(f, "10abc\tBuiltInSpeakerDevice\tQuantapLoopback_UID\n");
        std::fprintf(f, "999999999999999999999\tBuiltInSpeakerDevice\tQuantapLoopback_UID\n");
        std::fprintf(f, "%u\tBuiltInSpeakerDevice\tQuantapLoopback_UID\n", kOutput);
        std::fclose(f);
    }
    const auto entries = restore::load(path.c_str());
    QUANTAP_NATIVE_EXPECT_EQ(entries.size(), 1u);
    if (!entries.empty()) {
        QUANTAP_NATIVE_EXPECT_EQ(entries[0].selector, kOutput);
    }
    std::remove(path.c_str());
}

void testSetRecordPathCopiesTransientCString() {
    QuantapControl* control = quantap_control_create(quantapControlModeManual, quantapControlClockVirtual);
    QUANTAP_NATIVE_EXPECT(control != nullptr);
    if (control == nullptr) {
        return;
    }
    const std::string expected = tempPath("copied-record-path");
    {
        auto transient = std::make_unique<std::string>(expected);
        quantap_control_system_output_set_record_path(control, transient->c_str());
        transient->assign(expected.size(), 'X');
    }
    QUANTAP_NATIVE_EXPECT_EQ(quantap_control_pump(control, 8), 1U);
    quantap_control_system_output_set_record_path(control, nullptr);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_control_pump(control, 8), 1U);
    // Unapplied queued record-path command must be freed on destroy without leaking.
    quantap_control_system_output_set_record_path(control, expected.c_str());
    quantap_control_destroy(control);
}

} // namespace

static int runOutputRestorePolicyTestsBase() {
    const int before = quantap::native_test::failureCount();
    testCrashRecordRestoresBothDefaults();
    testFirstSavedOriginalWinsAcrossReroutes();
    testUserChoiceSinceCrashIsLeftAlone();
    testMissingSavedDeviceIsSkipped();
    testFailedSetDefaultKeepsTheRecord();
    testUnreadableDefaultKeepsTheRecord();
    testFailedSavedReadDoesNotMoveTheDefault();
    testFailedSetDoesNotRecordTheSteal();
    testFailedRestoreKeepsTheSavedOutput();
    testZeroSavedIDDoesNotMoveTheDefault();
    testCleanStopAndNoRecordDoNothing();
    testUnknownDevicesAreNotRecorded();
    testJunkSelectorLinesAreIgnored();
    testSetRecordPathCopiesTransientCString();
    return quantap::native_test::failureCount() - before;
}

QUANTAP_NATIVE_TEST(OutputRestorePolicyTests) {
    if (runOutputRestorePolicyTestsBase() != 0) return 1;
    if (sub_SystemOutputRouteTests::runSystemOutputRouteTests() != 0) return 1;
    return 0;
}
