#include "MixHALBridge.h"
#include "AudioDeadlinePolicy.h"
#include "AudioDeadlineShared.h"
#include "AudioHALNominal.hpp"
#include "NativeTestAssert.hpp"
#include <CoreAudio/AudioHardware.h>
#include <cmath>
#include "Control.h"
#include "MixHALFlow.h"
#include "MixHALInternal.hpp"
#include "MixPlaybackBridge.h"
#include "PolicyTables.h"

namespace sub_0 {
namespace {

void testHopBufferRateMatchesSwiftTable() {
    // Mirrors CaptureTCCHALIOPeriodGrowsWithSampleRateTests mixHopBufferRate rows.
    struct Row {
        double phys;
        double mix;
        double expect;
    };
    static constexpr Row kRows[] = {
        {kPCMRate44100, kPCMRate192000, kPCMRate192000},
        {kPCMRate192000, kPCMRate44100, kPCMRate192000},
        {0.0, 192000.0, 192000.0},
        {kPCMRate48000, kPCMRate96000, kPCMRate96000},
        {kPCMRate96000, kPCMRate48000, kPCMRate96000},
    };
    for (const auto& row : kRows) {
        QUANTAP_NATIVE_EXPECT_DBL9(quantap_mix_hal_hop_buffer_rate(row.phys, row.mix), row.expect);
    }
}

void testGetNominalRejectsBadDevice() {
    double rate = 123.0;
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_mix_hal_get_nominal_sample_rate(0, &rate),
        static_cast<int32_t>(kAudioHardwareBadObjectError));
}

void testSystemDefaultRejectsNullOut() {
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_mix_hal_get_default_device(
            kAudioHardwarePropertyDefaultOutputDevice, nullptr),
        static_cast<int32_t>(kAudioHardwareIllegalOperationError));
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_mix_hal_set_default_device(
            kAudioHardwarePropertyDefaultOutputDevice, 0),
        static_cast<int32_t>(kAudioHardwareIllegalOperationError));
}

void testScriptedNominalHook() {
    for (double from : kPCMRates) {
        for (double to : kPCMRates) {
            quantap_mix_hal_test_enable(1);
            QUANTAP_NATIVE_EXPECT_EQ(quantap_mix_hal_test_set(41, from), noErr);
            double hz = 0;
            QUANTAP_NATIVE_EXPECT_EQ(quantap_mix_hal_get_nominal_sample_rate(41, &hz), noErr);
            QUANTAP_NATIVE_EXPECT_NEAR(hz, from);
            QUANTAP_NATIVE_EXPECT_EQ(quantap::hal::setNominalSampleRate(41, to), noErr);
            QUANTAP_NATIVE_EXPECT_EQ(quantap_mix_hal_get_nominal_sample_rate(41, &hz), noErr);
            QUANTAP_NATIVE_EXPECT_NEAR(hz, to);
            uint32_t devs[8] = {};
            double rates[8] = {};
            const int n = quantap_mix_hal_test_copy_sets(devs, rates, 8);
            QUANTAP_NATIVE_EXPECT_EQ(n, 2);
            if (n >= 2) {
                QUANTAP_NATIVE_EXPECT_EQ(devs[0], 41u);
                QUANTAP_NATIVE_EXPECT_NEAR(rates[0], from);
                QUANTAP_NATIVE_EXPECT_EQ(devs[1], 41u);
                QUANTAP_NATIVE_EXPECT_NEAR(rates[1], to);
            }
            double unknown = 0;
            QUANTAP_NATIVE_EXPECT(quantap_mix_hal_get_nominal_sample_rate(99, &unknown) != static_cast<int32_t>(noErr));
            QUANTAP_NATIVE_EXPECT(quantap_mix_hal_get_nominal_sample_rate(41, nullptr) != static_cast<int32_t>(noErr));
            quantap_mix_hal_test_enable(0);
        }
    }
}

void testScriptedDefaultHook() {
    static constexpr uint32_t kIds[] = {7u, 11u, 41u, 73u};
    for (uint32_t device : kIds) {
        quantap_mix_hal_test_enable(1);
        quantap_mix_hal_test_set_default(device);
        uint32_t current = 0;
        QUANTAP_NATIVE_EXPECT_EQ(
            quantap_mix_hal_get_default_device(kAudioHardwarePropertyDefaultOutputDevice, &current),
            noErr);
        QUANTAP_NATIVE_EXPECT_EQ(current, device);
        quantap_mix_hal_test_set_default_fails(1);
        QUANTAP_NATIVE_EXPECT(
            quantap_mix_hal_set_default_device(kAudioHardwarePropertyDefaultOutputDevice, 99) !=
            static_cast<int32_t>(noErr));
        QUANTAP_NATIVE_EXPECT_EQ(
            quantap_mix_hal_get_default_device(kAudioHardwarePropertyDefaultOutputDevice, &current),
            noErr);
        QUANTAP_NATIVE_EXPECT_EQ(current, device);
        quantap_mix_hal_test_set_default_fails(0);
        quantap_mix_hal_test_set_default_get_fails(1);
        QUANTAP_NATIVE_EXPECT(
            quantap_mix_hal_get_default_device(kAudioHardwarePropertyDefaultOutputDevice, &current) !=
            static_cast<int32_t>(noErr));
        QUANTAP_NATIVE_EXPECT_EQ(current, device);
        quantap_mix_hal_test_set_default_get_fails(0);
        QUANTAP_NATIVE_EXPECT_EQ(
            quantap_mix_hal_set_default_device(kAudioHardwarePropertyDefaultOutputDevice, 41), noErr);
        QUANTAP_NATIVE_EXPECT_EQ(
            quantap_mix_hal_get_default_device(kAudioHardwarePropertyDefaultOutputDevice, &current),
            noErr);
        QUANTAP_NATIVE_EXPECT_EQ(current, 41u);
        quantap_mix_hal_test_enable(0);
    }
}

} // namespace

void testHALPropertyGetsRejectNull() {
    const int32_t illegal =
        static_cast<int32_t>(kAudioHardwareIllegalOperationError);
    const int32_t bad =
        static_cast<int32_t>(kAudioHardwareBadObjectError);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_mix_hal_get_transport_type(0, nullptr), illegal);
    uint32_t transport = 0;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_mix_hal_get_transport_type(0, &transport), bad);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_mix_hal_copy_device_name(0, nullptr, 0), illegal);
    char name[8] = {};
    QUANTAP_NATIVE_EXPECT_EQ(quantap_mix_hal_copy_device_name(0, name, 8), bad);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_mix_hal_get_stream_format(0, 0, nullptr), illegal);
    QuantapPhysicalASBD pod{};
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_mix_hal_get_stream_format(0, kAudioDevicePropertyScopeInput, &pod), bad);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_mix_hal_copy_stream_ids(0, kAudioDevicePropertyScopeOutput, nullptr, 1, nullptr),
        illegal);
    uint32_t count = 0;
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_mix_hal_copy_stream_ids(0, kAudioDevicePropertyScopeOutput, nullptr, 1, &count),
        illegal);
    uint32_t id = 0;
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_mix_hal_copy_stream_ids(0, kAudioDevicePropertyScopeOutput, &id, 1, &count), bad);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_mix_hal_copy_available_nominal_rate_ranges(0, nullptr, 1, nullptr), illegal);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_mix_hal_copy_available_nominal_rate_ranges(0, nullptr, 1, &count), illegal);
    AudioValueRange range{};
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_mix_hal_copy_available_nominal_rate_ranges(0, &range, 1, &count), bad);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_mix_hal_copy_device_ids(nullptr, 1, nullptr), illegal);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_mix_hal_copy_device_ids(nullptr, 1, &count), illegal);
}

void testFillClockRouteKeepsCatalogRates() {
    static constexpr uint32_t kIds[] = {41u, 42u, 73u};
    for (uint32_t device : kIds) {
        quantap_mix_hal_test_enable(1);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_mix_hal_test_set(device, kPCMRate48000), noErr);
        QuantapMixClockRoute route{};
        QUANTAP_NATIVE_EXPECT_EQ(quantap_mix_hal_fill_clock_route_devices(&route), 1);
        QUANTAP_NATIVE_EXPECT(route.deviceCount >= 1);
        int found = 0;
        for (int i = 0; i < route.deviceCount; ++i) {
            if (route.devices[i].id != device) {
                continue;
            }
            found = 1;
            QUANTAP_NATIVE_EXPECT_EQ(route.devices[i].isWireless, 0);
            QUANTAP_NATIVE_EXPECT_EQ(route.devices[i].rateCount, kPCMRateCount);
            for (int r = 0; r < kPCMRateCount; ++r) {
                int matched = 0;
                for (int j = 0; j < route.devices[i].rateCount; ++j) {
                    if (quantap_hal_rate_matches(route.devices[i].rates[j], kPCMRates[r]) != 0) {
                        matched = 1;
                    }
                }
                QUANTAP_NATIVE_EXPECT_EQ(matched, 1);
            }
        }
        QUANTAP_NATIVE_EXPECT_EQ(found, 1);
        quantap_mix_hal_test_set_copy_device_ids_fails(1);
        QuantapMixClockRoute failed{};
        failed.deviceCount = 3;
        QUANTAP_NATIVE_EXPECT_EQ(quantap_mix_hal_fill_clock_route_devices(&failed), 0);
        QUANTAP_NATIVE_EXPECT_EQ(failed.deviceCount, 0);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_mix_hal_fill_clock_route_devices(nullptr), 0);
        quantap_mix_hal_test_set_copy_device_ids_fails(0);
        quantap_mix_hal_test_enable(0);
    }
}

void testFillClockRouteMarksUnknownTransportWireless() {
    static constexpr uint32_t kIds[] = {9001u, 9002u, 9003u};
    for (uint32_t device : kIds) {
        quantap_mix_hal_test_enable(1);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_mix_hal_test_set(device, kPCMRate48000), noErr);
        quantap_mix_hal_test_set_transport_get_fails(1);
        QuantapMixClockRoute unknown{};
        QUANTAP_NATIVE_EXPECT_EQ(quantap_mix_hal_fill_clock_route_devices(&unknown), 1);
        int saw = 0;
        for (int i = 0; i < unknown.deviceCount; ++i) {
            if (unknown.devices[i].id != device) {
                continue;
            }
            saw = 1;
            QUANTAP_NATIVE_EXPECT_EQ(unknown.devices[i].isLoopback, 0);
            QUANTAP_NATIVE_EXPECT_EQ(unknown.devices[i].isWireless, 1);
            QUANTAP_NATIVE_EXPECT_EQ(unknown.devices[i].looksLikeExternalDAC, 0);
            QUANTAP_NATIVE_EXPECT_EQ(unknown.devices[i].isBuiltin, 0);
        }
        QUANTAP_NATIVE_EXPECT_EQ(saw, 1);
        quantap_mix_hal_test_enable(0);
    }
}

void testFillClockRouteMarksUnknownNameWireless() {
    static constexpr uint32_t kIds[] = {9001u, 9002u, 9003u};
    for (uint32_t device : kIds) {
        quantap_mix_hal_test_enable(1);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_mix_hal_test_set(device, kPCMRate48000), noErr);
        quantap_mix_hal_test_set_name_copy_fails(1);
        QuantapMixClockRoute unknown{};
        QUANTAP_NATIVE_EXPECT_EQ(quantap_mix_hal_fill_clock_route_devices(&unknown), 1);
        int saw = 0;
        for (int i = 0; i < unknown.deviceCount; ++i) {
            if (unknown.devices[i].id != device) {
                continue;
            }
            saw = 1;
            QUANTAP_NATIVE_EXPECT_EQ(unknown.devices[i].isLoopback, 0);
            QUANTAP_NATIVE_EXPECT_EQ(unknown.devices[i].isWireless, 1);
            QUANTAP_NATIVE_EXPECT_EQ(unknown.devices[i].looksLikeExternalDAC, 0);
        }
        QUANTAP_NATIVE_EXPECT_EQ(saw, 1);
        quantap_mix_hal_test_enable(0);
    }
}

void testFillClockRouteSkipsUnknownChannelCounts() {
    static constexpr uint32_t kIds[] = {9001u, 9002u, 9003u};
    for (uint32_t device : kIds) {
        quantap_mix_hal_test_enable(1);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_mix_hal_test_set(device, kPCMRate48000), noErr);
        quantap_mix_hal_test_set_channel_get_fails(1);
        QuantapMixClockRoute unknown{};
        QUANTAP_NATIVE_EXPECT_EQ(quantap_mix_hal_fill_clock_route_devices(&unknown), 1);
        int saw = 0;
        for (int i = 0; i < unknown.deviceCount; ++i) {
            if (unknown.devices[i].id == device) {
                saw = 1;
            }
        }
        QUANTAP_NATIVE_EXPECT_EQ(saw, 0);
        quantap_mix_hal_test_enable(0);
    }
}

void testFillClockRouteExpandsContinuousRange() {
    static constexpr uint32_t kIds[] = {41u, 42u, 73u};
    for (uint32_t device : kIds) {
        for (int hi = 0; hi < kPCMHuntRateCount; ++hi) {
            quantap_mix_hal_test_enable(1);
            QUANTAP_NATIVE_EXPECT_EQ(quantap_mix_hal_test_set(device, kPCMRate48000), noErr);
            quantap_mix_hal_test_set_rate_range(kPCMRate44100, kPCMRates[hi]);
            QuantapMixClockRoute route{};
            QUANTAP_NATIVE_EXPECT_EQ(quantap_mix_hal_fill_clock_route_devices(&route), 1);
            int found = 0;
            for (int i = 0; i < route.deviceCount; ++i) {
                if (route.devices[i].id != device) {
                    continue;
                }
                found = 1;
                QUANTAP_NATIVE_EXPECT_EQ(route.devices[i].rateCount, hi + 1);
                for (int r = 0; r <= hi; ++r) {
                    int matched = 0;
                    for (int j = 0; j < route.devices[i].rateCount; ++j) {
                        if (quantap_hal_rate_matches(route.devices[i].rates[j], kPCMRates[r]) != 0) {
                            matched = 1;
                        }
                    }
                    QUANTAP_NATIVE_EXPECT_EQ(matched, 1);
                }
            }
            QUANTAP_NATIVE_EXPECT_EQ(found, 1);
            quantap_mix_hal_test_enable(0);
        }
    }
}

void testPreferredLoopbackRejectsFailedChannelProbe() {
    static constexpr uint32_t kPreferred[] = {9001u, 9002u, 9003u};
    for (uint32_t preferred : kPreferred) {
        quantap_mix_hal_test_enable(1);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_mix_hal_test_set(preferred, kPCMRate48000), noErr);
        quantap_mix_hal_test_set_name(preferred, "USB DAC");
        quantap_mix_hal_test_set_channel_get_fails(1);
        QuantapMixHALHijackResult out{};
        QUANTAP_NATIVE_EXPECT_EQ(
            quantap_control_mix_hal_hijack_loopback(nullptr, preferred, nullptr, &out), 1);
        QUANTAP_NATIVE_EXPECT_EQ(out.kind, quantapMixHALHijackMissing);
        QUANTAP_NATIVE_EXPECT_EQ(out.loopback, 0u);
        quantap_mix_hal_test_set_copy_device_ids_fails(1);
        QuantapMixHALHijackResult copyFailed{};
        QUANTAP_NATIVE_EXPECT_EQ(
            quantap_control_mix_hal_hijack_loopback(nullptr, preferred, nullptr, &copyFailed), 1);
        QUANTAP_NATIVE_EXPECT_EQ(copyFailed.kind, quantapMixHALHijackMissing);
        quantap_mix_hal_test_enable(0);
    }
}

void testPreferredLoopbackFallsBackWhenChannelProbeFails() {
    static constexpr uint32_t kPreferred[] = {9001u, 9002u, 9003u};
    static constexpr uint32_t kFallback[] = {41u, 42u, 73u};
    for (int i = 0; i < 3; ++i) {
        quantap_mix_hal_test_enable(1);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_mix_hal_test_set(kPreferred[i], kPCMRate48000), noErr);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_mix_hal_test_set(kFallback[i], kPCMRate48000), noErr);
        quantap_mix_hal_test_set_name(kPreferred[i], "BlackHole 2ch");
        quantap_mix_hal_test_set_name(kFallback[i], "BlackHole 2ch");
        quantap_mix_hal_test_set_channels(kPreferred[i], 2, 2);
        quantap_mix_hal_test_set_channels(kFallback[i], 2, 2);
        quantap_mix_hal_test_set_channel_get_fails_for(kPreferred[i], 1);
        QuantapMixHALHijackResult out{};
        QUANTAP_NATIVE_EXPECT_EQ(
            quantap_control_mix_hal_hijack_loopback(nullptr, kPreferred[i], nullptr, &out), 0);
        QUANTAP_NATIVE_EXPECT_EQ(out.kind, quantapMixHALHijackOk);
        QUANTAP_NATIVE_EXPECT_EQ(out.loopback, kFallback[i]);
        quantap_mix_hal_test_enable(0);
    }
}

void testHijackAndKeepLayoutFailClosed() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_control_mix_hal_hijack_loopback(nullptr, 0, nullptr, nullptr), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_control_mix_hal_select_loopback(nullptr, 0, nullptr, nullptr), 1);
    QuantapMixHALHijackResult missing{};
    QUANTAP_NATIVE_EXPECT_EQ(quantap_control_mix_hal_select_loopback(nullptr, 0, nullptr, &missing), 1);
    QUANTAP_NATIVE_EXPECT_EQ(missing.kind, quantapMixHALHijackMissing);

    QuantapControl* control = quantap_control_create(quantapControlModeManual, quantapControlClockVirtual);
    QUANTAP_NATIVE_EXPECT(control != nullptr);
    QuantapMixHALEngineIds minted{};
    minted.tapBoundOrMinted = 1;
    minted.tapIOStartArmed = 1;
    minted.loopback = 41;
    minted.processTapCapture = 1;
    QuantapMixHALHijackResult skipped{};
    QUANTAP_NATIVE_EXPECT_EQ(quantap_control_mix_hal_select_loopback(control, 41, &minted, &skipped), 0);
    QUANTAP_NATIVE_EXPECT_EQ(skipped.skippedAfterAllow, 1);

    QuantapMixHALEngineIds live{};
    live.loopback = 0xFFFFFFFEu;
    live.outputDevice = 0xFFFFFFFEu;
    live.processTapCapture = 1;
    QUANTAP_NATIVE_EXPECT(mixhal::applyPhysical(0xFFFFFFFEu, kPCMRate48000, &live) != 0);
    for (double rate : kPCMRates) {
        QUANTAP_NATIVE_EXPECT(mixhal::applyPhysical(0xFFFFFFFEu, rate, &live) != 0);
        QUANTAP_NATIVE_EXPECT_EQ(mixhal::applyPhysical(0, rate, &live), 0);
    }
    quantap_control_destroy(control);
}

QUANTAP_NATIVE_TEST_VOID(MixHALBridgePolicyTests) {
    testHopBufferRateMatchesSwiftTable();
    testGetNominalRejectsBadDevice();
    testSystemDefaultRejectsNullOut();
    testScriptedNominalHook();
    testScriptedDefaultHook();
    testHALPropertyGetsRejectNull();
    testFillClockRouteKeepsCatalogRates();
    testFillClockRouteMarksUnknownTransportWireless();
    testFillClockRouteMarksUnknownNameWireless();
    testFillClockRouteSkipsUnknownChannelCounts();
    testFillClockRouteExpandsContinuousRange();
    testPreferredLoopbackRejectsFailedChannelProbe();
    testPreferredLoopbackFallsBackWhenChannelProbeFails();
    testHijackAndKeepLayoutFailClosed();
}

} // namespace sub_0

namespace sub_1 {
namespace {

struct PickRow {
    const char* name;
    uint32_t transport;
    int mayPick;
};

void expectPick(const PickRow& row) {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hal_monitor_may_pick(row.name, row.transport), row.mayPick);
}

void testMonitorMayPickNameAndTransport() {
    // 'usb ' 'hdmi' 'dprt' 'blue' 'blea' 'airp' 'bltn'
    constexpr PickRow kRows[] = {
        {nullptr, 0u, 1},
        {"", 0u, 1},
        {"USB DAC", 0u, 1},
        {"USB DAC", 0x75736220u, 1},
        {"Headphones", 0u, 1},
        {"MacBook Pro Speakers", 0u, 1},
        {"Mac mini Speakers", 0x626C746Eu, 1},
        {"Studio Monitors", 0x626C746Eu, 1},
        {"Built-in Output", 0u, 1},
        {"HDMI", 0u, 0},
        {"hdmi", 0u, 0},
        {"Living Room HDMI", 0x75736220u, 0},
        {"DisplayPort", 0u, 0},
        {"displayport", 0u, 0},
        {"USB DAC", 0x68646D69u, 0},
        {"USB DAC", 0x64707274u, 0},
        {"Living Room AirPlay", 0u, 0},
        {"airplay", 0x75736220u, 0},
        {"AIRPLAY", 0u, 0},
        {"My Bluetooth Speaker", 0u, 0},
        {"BLUETOOTH", 0u, 0},
        {"AirPods Pro", 0u, 0},
        {"USB DAC", 0x626C7565u, 0},
        {"USB DAC", 0x626C6561u, 0},
        {"USB DAC", 0x61697270u, 0},
    };
    for (const PickRow& row : kRows) {
        expectPick(row);
    }
}

void testMonitorMayPickLeavesBuiltinStartRefusal() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hal_monitor_may_pick("MacBook Pro Speakers", 0u), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hal_monitor_output_is_unsafe("MacBook Pro Speakers", 0u), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hal_monitor_may_pick("USB DAC", 0x75736220u), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hal_monitor_output_is_unsafe("USB DAC", 0x75736220u), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hal_monitor_may_pick("HDMI", 0u), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hal_monitor_output_is_unsafe("HDMI", 0u), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hal_monitor_may_pick("Living Room AirPlay", 0u), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hal_monitor_output_is_unsafe("Living Room AirPlay", 0u), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hal_monitor_may_pick("Bluetooth Speaker", 0x626C7565u), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hal_monitor_output_is_unsafe("Bluetooth Speaker", 0x626C7565u), 1);
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(MixPlaybackBridgeMonitorPickPolicyTests) {
    testMonitorMayPickNameAndTransport();
    testMonitorMayPickLeavesBuiltinStartRefusal();
}

} // namespace sub_1
