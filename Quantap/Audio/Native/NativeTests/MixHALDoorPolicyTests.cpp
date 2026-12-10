#include "MixHALDoor.h"
#include "AudioDeadlinePolicy.h"
#include "AudioHALNominal.hpp"
#include "NativeTestAssert.hpp"
#include <CoreAudio/AudioHardware.h>
#include <cmath>
#include "MixPlaybackDoor.h"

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
    quantap_mix_hal_test_enable(1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_mix_hal_test_set(41, kPCMRate44100), noErr);
    double hz = 0;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_mix_hal_get_nominal_sample_rate(41, &hz), noErr);
    QUANTAP_NATIVE_EXPECT_NEAR(hz, kPCMRate44100);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::hal::setNominalSampleRate(41, kPCMRate48000), noErr);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_mix_hal_get_nominal_sample_rate(41, &hz), noErr);
    QUANTAP_NATIVE_EXPECT_NEAR(hz, kPCMRate48000);
    uint32_t devs[8] = {};
    double rates[8] = {};
    const int n = quantap_mix_hal_test_copy_sets(devs, rates, 8);
    QUANTAP_NATIVE_EXPECT_EQ(n, 2);
    if (n >= 2) {
        QUANTAP_NATIVE_EXPECT_EQ(devs[0], 41u);
        QUANTAP_NATIVE_EXPECT_NEAR(rates[0], kPCMRate44100);
        QUANTAP_NATIVE_EXPECT_EQ(devs[1], 41u);
        QUANTAP_NATIVE_EXPECT_NEAR(rates[1], kPCMRate48000);
    }
    double unknown = 0;
    QUANTAP_NATIVE_EXPECT(quantap_mix_hal_get_nominal_sample_rate(99, &unknown) != static_cast<int32_t>(noErr));
    quantap_mix_hal_test_enable(0);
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

QUANTAP_NATIVE_BELT_VOID(MixHALDoorPolicyTests) {
    testHopBufferRateMatchesSwiftTable();
    testGetNominalRejectsBadDevice();
    testSystemDefaultRejectsNullOut();
    testScriptedNominalHook();
    testHALPropertyGetsRejectNull();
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

QUANTAP_NATIVE_BELT_VOID(MixPlaybackDoorMonitorPickPolicyTests) {
    testMonitorMayPickNameAndTransport();
    testMonitorMayPickLeavesBuiltinStartRefusal();
}

} // namespace sub_1
