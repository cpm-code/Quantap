#include "TapHALBridge.h"
#include "AudioDeadlinePolicy.h"
#include "PolicyTables.h"
#include "TapPathHandoff.h"
#include "NativeTestAssert.hpp"
#include <cmath>

namespace sub_AudioTapCanonicalPolicyTests {
namespace {

void expectPlanarFloat32(const AudioStreamBasicDescription& asbd, double rate, uint32_t channels) {
    QUANTAP_NATIVE_EXPECT_NEAR(asbd.mSampleRate, rate);
    QUANTAP_NATIVE_EXPECT_EQ(asbd.mFormatID, kAudioFormatLinearPCM);
    const AudioFormatFlags flags =
        static_cast<AudioFormatFlags>(kAudioFormatFlagIsFloat) |
        static_cast<AudioFormatFlags>(kAudioFormatFlagIsPacked) |
        static_cast<AudioFormatFlags>(kAudioFormatFlagIsNonInterleaved) |
        static_cast<AudioFormatFlags>(kAudioFormatFlagsNativeEndian);
    QUANTAP_NATIVE_EXPECT_EQ(asbd.mFormatFlags, flags);
    QUANTAP_NATIVE_EXPECT_EQ(asbd.mBitsPerChannel, 32u);
    QUANTAP_NATIVE_EXPECT_EQ(asbd.mChannelsPerFrame, channels);
    QUANTAP_NATIVE_EXPECT_EQ(asbd.mFramesPerPacket, 1u);
    QUANTAP_NATIVE_EXPECT_EQ(asbd.mBytesPerFrame, 4u);
    QUANTAP_NATIVE_EXPECT_EQ(asbd.mBytesPerPacket, 4u);
}

void testPlanarFloat32() {
    AudioStreamBasicDescription asbd{};
    asbd.mReserved = 7;
    quantap_audio_tap_canonical_planar_float32(kPCMRate44100, 2, &asbd);
    expectPlanarFloat32(asbd, kPCMRate44100, 2);
    quantap_audio_tap_canonical_planar_float32(96000.0, 1, &asbd);
    expectPlanarFloat32(asbd, 96000.0, 1);
    const AudioStreamBasicDescription kept = asbd;
    quantap_audio_tap_canonical_planar_float32(kPCMRate48000, 2, nullptr);
    QUANTAP_NATIVE_EXPECT_EQ(asbd.mSampleRate, kept.mSampleRate);
    QUANTAP_NATIVE_EXPECT_EQ(asbd.mChannelsPerFrame, kept.mChannelsPerFrame);
}

void testIntegerPCM() {
    AudioStreamBasicDescription asbd{};
    quantap_audio_tap_canonical_integer_pcm(kPCMRate44100, 2, 24, 1, &asbd);
    QUANTAP_NATIVE_EXPECT_NEAR(asbd.mSampleRate, kPCMRate44100);
    QUANTAP_NATIVE_EXPECT_EQ(asbd.mFormatID, kAudioFormatLinearPCM);
    const AudioFormatFlags packedFlags =
        static_cast<AudioFormatFlags>(kAudioFormatFlagIsSignedInteger) |
        static_cast<AudioFormatFlags>(kAudioFormatFlagsNativeEndian) |
        static_cast<AudioFormatFlags>(kAudioFormatFlagIsPacked);
    QUANTAP_NATIVE_EXPECT_EQ(asbd.mFormatFlags, packedFlags);
    QUANTAP_NATIVE_EXPECT_EQ(asbd.mBitsPerChannel, 24u);
    QUANTAP_NATIVE_EXPECT_EQ(asbd.mChannelsPerFrame, 2u);
    QUANTAP_NATIVE_EXPECT_EQ(asbd.mFramesPerPacket, 1u);
    QUANTAP_NATIVE_EXPECT_EQ(asbd.mBytesPerFrame, 6u);
    QUANTAP_NATIVE_EXPECT_EQ(asbd.mBytesPerPacket, 6u);

    quantap_audio_tap_canonical_integer_pcm(kPCMRate48000, 2, 24, 0, &asbd);
    const AudioFormatFlags unpackedFlags =
        static_cast<AudioFormatFlags>(kAudioFormatFlagIsSignedInteger) |
        static_cast<AudioFormatFlags>(kAudioFormatFlagsNativeEndian);
    QUANTAP_NATIVE_EXPECT_EQ(asbd.mFormatFlags, unpackedFlags);
    QUANTAP_NATIVE_EXPECT_EQ(asbd.mBytesPerFrame, 8u);
    QUANTAP_NATIVE_EXPECT_EQ(asbd.mBytesPerPacket, 8u);

    quantap_audio_tap_canonical_integer_pcm(192000.0, 2, 16, 1, &asbd);
    QUANTAP_NATIVE_EXPECT_EQ(asbd.mBitsPerChannel, 16u);
    QUANTAP_NATIVE_EXPECT_EQ(asbd.mBytesPerFrame, 4u);

    const AudioStreamBasicDescription kept = asbd;
    quantap_audio_tap_canonical_integer_pcm(kPCMRate44100, 2, 32, 1, nullptr);
    QUANTAP_NATIVE_EXPECT_EQ(asbd.mBitsPerChannel, kept.mBitsPerChannel);
}

} // namespace

int runAudioTapCanonicalPolicyTests() {
    const int start = quantap::native_test::failureCount();
    testPlanarFloat32();
    testIntegerPCM();
    return quantap::native_test::failureCount() - start;
}
} // namespace sub_AudioTapCanonicalPolicyTests

namespace {

void testBufferFramesMatchesSwiftTable() {
    // Mirrors CaptureTCCHALIOPeriodGrowsWithSampleRateTests.
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_hal_buffer_frames(kPCMRate44100), 512u);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_hal_buffer_frames(kPCMRate48000), 512u);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_hal_buffer_frames(88200.0), 1024u);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_hal_buffer_frames(96000.0), 1024u);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_hal_buffer_frames(176400.0), 2048u);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_hal_buffer_frames(192000.0), 2048u);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_hal_buffer_frames(352800.0), 4096u);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_hal_buffer_frames(384000.0), 4096u);
}

void testBufferFramesHostileFloorsTo512() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_hal_buffer_frames(NAN), 512u);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_hal_buffer_frames(INFINITY), 512u);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_hal_buffer_frames(-INFINITY), 512u);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_hal_buffer_frames(0.0), 512u);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_hal_buffer_frames(-kPCMRate48000), 512u);
}

void testCreateRejectsNullArgs() {
    AudioObjectID id = 0;
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_tap_create_process_tap(nullptr, &id),
        static_cast<OSStatus>(kAudioHardwareIllegalOperationError));
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_tap_create_process_tap(&id, nullptr),
        static_cast<OSStatus>(kAudioHardwareIllegalOperationError));
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_tap_create_aggregate(nullptr, &id),
        static_cast<OSStatus>(kAudioHardwareIllegalOperationError));
    // Non-null description + null out — reject before CoreAudio.
    CFMutableDictionaryRef empty = CFDictionaryCreateMutable(
        kCFAllocatorDefault, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    QUANTAP_NATIVE_EXPECT(empty != nullptr);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_tap_create_aggregate(empty, nullptr),
        static_cast<OSStatus>(kAudioHardwareIllegalOperationError));
    CFRelease(empty);
}

} // namespace

void testIOProcOutputEnabledRejectsBadArgs() {
    const OSStatus illegal =
        static_cast<OSStatus>(kAudioHardwareIllegalOperationError);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_set_ioproc_output_enabled(kAudioObjectUnknown, nullptr, 0), illegal);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_tap_set_ioproc_output_enabled(1, nullptr, 0), illegal);
}

void testCreateIOProcRejectsBadArgs() {
    const OSStatus illegal =
        static_cast<OSStatus>(kAudioHardwareIllegalOperationError);
    AudioDeviceIOProcID out = nullptr;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_create_io_proc(kAudioObjectUnknown, nullptr, nullptr, &out), illegal);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_tap_create_io_proc(1, nullptr, nullptr, &out), illegal);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_tap_create_io_proc(1, nullptr, nullptr, nullptr), illegal);
}

void testBufferFrameSizeRejectsBad() {
    const OSStatus illegal =
        static_cast<OSStatus>(kAudioHardwareIllegalOperationError);
    const OSStatus bad =
        static_cast<OSStatus>(kAudioHardwareBadObjectError);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_get_buffer_frame_size(0, nullptr), illegal);
    UInt32 frames = 0;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_get_buffer_frame_size(0, &frames), bad);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_tap_get_buffer_frame_size_range(0, nullptr, nullptr), illegal);
    Float64 lo = 0;
    Float64 hi = 0;
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_tap_get_buffer_frame_size_range(0, &lo, nullptr), illegal);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_tap_get_buffer_frame_size_range(0, nullptr, &hi), illegal);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_tap_get_buffer_frame_size_range(0, &lo, &hi), bad);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_get_device_is_running(0, nullptr), illegal);
    UInt32 running = 0;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_get_device_is_running(0, &running), bad);

    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_tap_get_process_is_running_output(0, nullptr), illegal);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_tap_get_process_is_running_output(0, &running), bad);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_get_format(0, nullptr), illegal);
    QuantapPhysicalASBD asbd{};
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_get_format(0, &asbd), bad);
}

void testTranslatePIDRejectsBad() {
    const OSStatus illegal =
        static_cast<OSStatus>(kAudioHardwareIllegalOperationError);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_tap_translate_pid_to_process(0, nullptr), illegal);
    AudioObjectID process = kAudioObjectUnknown;
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_tap_translate_pid_to_process(0, &process), illegal);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_tap_translate_pid_to_process(-1, &process), illegal);
}

void testTapIOMayConsume() {
    // 44.1 live → 512-frame quantum.
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_io_read_quantum(kPCMRate44100), 512u);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_io_may_consume(511, kPCMRate44100), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_io_may_consume(512, kPCMRate44100), 1);
    // Sub-floor → PCM min quantum (same as 44.1).
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_io_read_quantum(0.0), 512u);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_io_may_consume(512, 0.0), 1);
    // 176.4 → 2048.
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_io_read_quantum(176400.0), 2048u);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_io_may_consume(2047, 176400.0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_io_may_consume(2048, 176400.0), 1);
}

void testBufferFramesDoublePeriodTable() {
    struct Row {
        double hz;
        uint32_t off;
        uint32_t on;
    };
    const Row rows[] = {
        {kPCMRate44100, 512u, 1024u},
        {kPCMRate48000, 512u, 1024u},
        {88200.0, 1024u, 2048u},
        {96000.0, 1024u, 2048u},
        {176400.0, 2048u, 4096u},
        {192000.0, 2048u, 4096u},
        {352800.0, 4096u, 8192u},
        {384000.0, 4096u, 8192u},
    };
    quantap_tap_hal_buffer_double_set(0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_hal_buffer_double_enabled(), 0);
    for (const Row& row : rows) {
        QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_hal_buffer_frames(row.hz), row.off);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_io_read_quantum(row.hz), row.off);
    }
    quantap_tap_hal_buffer_double_set(1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_hal_buffer_double_enabled(), 1);
    for (const Row& row : rows) {
        QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_hal_buffer_frames(row.hz), row.on);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_io_read_quantum(row.hz), row.on);
        QUANTAP_NATIVE_EXPECT(row.on <= static_cast<uint32_t>(quantapTapMaxIOFrames));
    }
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_io_may_consume(1023, kPCMRate44100), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_io_may_consume(1024, kPCMRate44100), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_io_may_consume(4095, 176400.0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_io_may_consume(4096, 176400.0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_hal_buffer_frames(NAN), 1024u);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_io_read_quantum(0.0), 1024u);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_hal_buffer_frames(768000.0), 8192u);
    quantap_tap_hal_buffer_double_set(0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_hal_buffer_double_enabled(), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_hal_buffer_frames(kPCMRate44100), 512u);
}

void testTapTeardownAdmits() {
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_tap_teardown_admits(quantapTapTeardownCallerWorker, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_tap_teardown_admits(quantapTapTeardownCallerWorker, 1), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_tap_teardown_admits(quantapTapTeardownCallerTerminate, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_tap_teardown_admits(quantapTapTeardownCallerTerminate, 1), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_teardown_admits(-1, 1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_teardown_admits(2, 1), 0);
}

void testTapInstallCreateRejectsNull() {
    QuantapTapInstallCreateResult result{};
    result.tap = 7;
    quantap_tap_install_create(nullptr, nullptr, &result);
    const OSStatus illegal = static_cast<OSStatus>(kAudioHardwareIllegalOperationError);
    QUANTAP_NATIVE_EXPECT_EQ(result.tapStatus, illegal);
    QUANTAP_NATIVE_EXPECT_EQ(result.tap, static_cast<AudioObjectID>(0));
    QUANTAP_NATIVE_EXPECT_EQ(result.aggregateStatus, illegal);
    quantap_tap_install_create(nullptr, nullptr, nullptr);
}

void testTapAllowOnceGateForwarders() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_io_buffer_may_set(0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_io_buffer_may_set(1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_device_start_may(0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_device_start_may(1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_format_write_may_set(0, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_format_write_may_set(1, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_format_write_may_set(0, 1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_format_write_may_set(1, 1), 0);
}

static int runTapHALBridgePolicyTestsBase() {
    const int start = quantap::native_test::failureCount();
    testBufferFrameSizeRejectsBad();
    testBufferFramesMatchesSwiftTable();
    testBufferFramesHostileFloorsTo512();
    testCreateRejectsNullArgs();
    testIOProcOutputEnabledRejectsBadArgs();
    testCreateIOProcRejectsBadArgs();
    testTranslatePIDRejectsBad();
    testTapIOMayConsume();
    testBufferFramesDoublePeriodTable();
    testTapInstallCreateRejectsNull();
    testTapTeardownAdmits();
    testTapAllowOnceGateForwarders();
    return quantap::native_test::failureCount() - start;
}

QUANTAP_NATIVE_TEST(TapHALBridgePolicyTests) {
    if (runTapHALBridgePolicyTestsBase() != 0) return 1;
    if (sub_AudioTapCanonicalPolicyTests::runAudioTapCanonicalPolicyTests() != 0) return 1;
    return 0;
}
