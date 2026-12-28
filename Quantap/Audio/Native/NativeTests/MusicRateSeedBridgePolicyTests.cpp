#include "NativeTestAssert.hpp"
#include "MusicRateSeedBridge.h"
#include "GridHuntListen.h"
#include <cmath>

namespace {

void testNormalizeRate() {
    double out = 0.0;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_music_normalize_rate(1, 44.1, &out), 1);
    QUANTAP_NATIVE_EXPECT_NEAR(out, kPCMRate44100);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_music_normalize_rate(1, 96000.0, &out), 1);
    QUANTAP_NATIVE_EXPECT_NEAR(out, 96000.0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_music_normalize_rate(1, 0.0, &out), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_music_normalize_rate(1, 8.0, &out), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_music_normalize_rate(0, kPCMRate44100, &out), 0);
}

void testInferredAndLoopback() {
    QuantapInferredFormat fmt;
    quantap_music_inferred_format(
        "AAC audio file", 1, kPCMRate44100, 0, 0, 0, 0, 1, kPCMRate44100, &fmt);
    QUANTAP_NATIVE_EXPECT_EQ(fmt.bitDepth, 16);
    QUANTAP_NATIVE_EXPECT_NEAR(fmt.sampleRate, kPCMRate44100);
    double drive = 0.0;
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_music_loopback_drive_rate(
            "AAC audio file", 1, kPCMRate44100, 0, 0, 0, 0, 1, kPCMRate44100, &drive),
        1);
    QUANTAP_NATIVE_EXPECT_NEAR(drive, kPCMRate44100);

    quantap_music_inferred_format(
        "Apple Lossless audio file", 1, kPCMRate44100, 0, 0, 1, 24, 1, kPCMRate96000, &fmt);
    QUANTAP_NATIVE_EXPECT_EQ(fmt.bitDepth, 24);
    QUANTAP_NATIVE_EXPECT_NEAR(fmt.sampleRate, 96000.0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_music_loopback_drive_rate(
            "Apple Lossless audio file", 1, kPCMRate44100, 0, 0, 1, 24, 1, kPCMRate96000,
            &drive),
        1);
    QUANTAP_NATIVE_EXPECT_NEAR(drive, 96000.0);

    quantap_music_inferred_format(
        "Hi-Res Lossless", 1, kPCMRate44100, 0, 0, 0, 0, 0, 0.0, &fmt);
    QUANTAP_NATIVE_EXPECT_EQ(fmt.bitDepth, 24);
    QUANTAP_NATIVE_EXPECT_NEAR(fmt.sampleRate, kPCMRate48000);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_music_loopback_drive_rate(
            "Hi-Res Lossless", 1, kPCMRate44100, 0, 0, 0, 0, 0, 0.0, &drive),
        1);
    QUANTAP_NATIVE_EXPECT_NEAR(drive, kPCMRate48000);

    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_music_loopback_drive_rate(
            "16-bit Apple Lossless audio file", 1, kPCMRate48000, 0, 0, 0, 0, 0, 0.0,
            &drive),
        0);

    quantap_music_inferred_format(
        "WAV audio file", 1, kPCMRate44100, 1, 2116, 0, 0, 1, kPCMRate44100, &fmt);
    QUANTAP_NATIVE_EXPECT_EQ(fmt.bitDepth, 24);
    quantap_music_inferred_format(
        "WAV audio file", 1, kPCMRate44100, 1, 1411, 0, 0, 1, kPCMRate44100, &fmt);
    QUANTAP_NATIVE_EXPECT_EQ(fmt.bitDepth, 16);
}

void testResolvedSampleRate() {
    QUANTAP_NATIVE_EXPECT_NEAR(
        quantap_music_resolved_sample_rate(
            1, kPCMRate88200, 1, kPCMRate44100, 1, kPCMRate48000, 1, 24, "Apple Lossless audio file"),
        88200.0);
    QUANTAP_NATIVE_EXPECT_NEAR(
        quantap_music_resolved_sample_rate(
            0, 0.0, 1, kPCMRate44100, 0, 0.0, 1, 24, "Apple Lossless audio file"),
        kPCMRate48000);
    QUANTAP_NATIVE_EXPECT_NEAR(
        quantap_music_resolved_sample_rate(
            0, 0.0, 0, 0.0, 0, 0.0, 1, 16, "Apple Lossless audio file"),
        kPCMRate44100);
}

void testSeedPolicy() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_music_may_use_store(1), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_music_may_use_store(0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_music_may_seed_from_store(1, 1, 1), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_music_may_seed_from_store(1, 1, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_music_may_seed_from_store(1, 0, 1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_music_may_seed_from_store(0, 1, 1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_music_may_write_store(1, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_music_may_write_store(1, 1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_music_may_write_store(0, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_music_trust_after_drop_rehunt(), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_music_trust_after_notify_bind(), 1);

    double out = 0.0;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_music_trusted_walk_seed_hz(1, kPCMRate44100, &out), 1);
    QUANTAP_NATIVE_EXPECT_NEAR(out, kPCMRate44100);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_music_trusted_walk_seed_hz(1, 12000.0, &out), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_music_trusted_walk_seed_hz(0, kPCMRate44100, &out), 0);

    QUANTAP_NATIVE_EXPECT_EQ(quantap_music_notify_seed_hz(1, kPCMRate96000, 1, kPCMRate48000, 1, 1, kPCMRate88200, &out), 1);
    QUANTAP_NATIVE_EXPECT_NEAR(out, 88200.0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_music_notify_seed_hz(1, kPCMRate96000, 1, kPCMRate48000, 1, 0, 0.0, &out), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_music_notify_seed_hz(1, kPCMRate96000, 1, kPCMRate48000, 0, 0, 0.0, &out), 1);
    QUANTAP_NATIVE_EXPECT_NEAR(out, kPCMRate48000);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_music_notify_seed_hz(1, 96000.0, 0, 0.0, 0, 0, 0.0, &out), 1);
    QUANTAP_NATIVE_EXPECT_NEAR(out, 96000.0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_music_notify_seed_hz(0, 0.0, 1, kPCMRate48000, 0, 0, 0.0, &out), 1);
    QUANTAP_NATIVE_EXPECT_NEAR(out, kPCMRate48000);

    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_music_park_seed_hz(0, 1, kPCMRate96000, 1, 1, 1, kPCMRate48000, &out), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_music_park_seed_hz(1, 1, kPCMRate96000, 1, 1, 1, kPCMRate48000, &out), 1);
    QUANTAP_NATIVE_EXPECT_NEAR(out, 96000.0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_music_park_seed_hz(1, 0, 0.0, 1, 1, 1, kPCMRate48000, &out), 1);
    QUANTAP_NATIVE_EXPECT_NEAR(out, kPCMRate48000);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_music_park_seed_hz(1, 0, 0.0, 1, 0, 1, kPCMRate48000, &out), 0);

    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_music_lock_action(1, 1, 1, 176400.0, 0), quantapMusicLockRemember);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_music_lock_action(1, 0, 0, 176400.0, 0), quantapMusicLockBuffer);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_music_lock_action(0, 1, 1, 176400.0, 0), quantapMusicLockIgnore);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_music_lock_action(1, 1, 1, 12000.0, 0), quantapMusicLockIgnore);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_music_lock_action(1, 1, 1, 176400.0, 1), quantapMusicLockIgnore);

    QUANTAP_NATIVE_EXPECT_EQ(quantap_music_should_write_store_rate(1, 1, 1, 176400.0, 0, 8, 8, 0, 0, 0, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_music_should_write_store_rate(1, 1, 1, 176400.0, 1, 8, 8, 0, 0, 0, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_music_should_write_store_rate(1, 1, 1, 176400.0, 0, 0, 0, 0, 0, 0, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_music_should_write_store_rate(1, 1, 1, 176400.0, 0, 8, 8, 1, 0, 0, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_music_should_write_store_rate(1, 1, 1, 176400.0, 0, 8, 8, 0, 1, 1, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_music_should_write_store_rate(1, 1, 1, 176400.0, 0, 8, 8, 0, 1, 0, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_music_should_write_store_rate(1, 1, 1, 176400.0, 0, 8, 8, 0, 1, 1, 1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_music_should_lookup_store(0, 1, 1), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_music_should_lookup_store(1, 1, 1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_music_should_lookup_store(0, 0, 1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_music_should_lookup_store(0, 1, 0), 0);

    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_music_file_seed_hz(
            "AAC audio file", 1, kPCMRate44100, 0, 0, 0, 0, 1, kPCMRate44100, &out),
        1);
    QUANTAP_NATIVE_EXPECT_NEAR(out, kPCMRate44100);
}

void testSoftRideLeaveAndStash() {
    double out = 0.0;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_music_soft_ride_leave_preferred_hz(1, 96000.0, 1, 192000.0, 1, 0, 0, 0.0, &out), 1);
    QUANTAP_NATIVE_EXPECT_NEAR(out, 96000.0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_music_soft_ride_leave_preferred_hz(0, 0.0, 1, 88200.0, 1, 0, 0, 0.0, &out), 1);
    QUANTAP_NATIVE_EXPECT_NEAR(out, 88200.0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_music_soft_ride_leave_preferred_hz(0, 0.0, 0, 0.0, 1, 1, 1, kPCMRate48000, &out), 1);
    QUANTAP_NATIVE_EXPECT_NEAR(out, kPCMRate48000);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_music_soft_ride_leave_preferred_hz(0, 0.0, 0, 0.0, 0, 1, 1, kPCMRate48000, &out), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_music_soft_ride_leave_preferred_hz(1, 12000.0, 0, 0.0, 1, 0, 0, 0.0, &out), 0);

    QUANTAP_NATIVE_EXPECT_EQ(quantap_music_soft_keep_stash_park_seed_hz(0, 0.0, 192000.0, 1, 96000.0, &out), 1);
    QUANTAP_NATIVE_EXPECT_NEAR(out, 96000.0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_music_soft_keep_stash_park_seed_hz(1, 192000.0, 192000.0, 1, 96000.0, &out), 1);
    QUANTAP_NATIVE_EXPECT_NEAR(out, 96000.0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_music_soft_keep_stash_park_seed_hz(1, kPCMRate48000, kPCMRate96000, 0, 0.0, &out), 1);
    QUANTAP_NATIVE_EXPECT_NEAR(out, kPCMRate48000);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_music_soft_keep_stash_park_seed_hz(1, 96000.0, 96000.0, 0, 0.0, &out), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_music_soft_keep_stash_park_seed_hz(1, kPCMRate48000, 12000.0, 0, 0.0, &out), 0);
}

void testFilePlayReaches768AndStreamStoreDoesNot() {
    double out = 0.0;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_play_rate_keep_hz(384000.0), 384000.0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_play_rate_keep_hz(kPCMRate44100), kPCMRate44100);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_play_rate_keep_hz(800000.0), 0.0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_file_play_rate_hz(768000.0), 768000.0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_file_play_rate_hz(352800.0), 352800.0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_file_play_rate_hz(800000.0), 0.0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_rate_mask_bit(768000.0), -1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_music_file_seed_hz(
            "Apple Lossless audio file", 1, 768000.0, 0, 0, 1, 24, 1, 768000.0, &out),
        1);
    QUANTAP_NATIVE_EXPECT_NEAR(out, 768000.0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_music_file_seed_hz("WAV audio file", 1, 800000.0, 0, 0, 0, 0, 1, 800000.0, &out), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_music_notify_seed_hz(0, 0.0, 1, 384000.0, 0, 0, 0.0, &out), 1);
    QUANTAP_NATIVE_EXPECT_NEAR(out, 384000.0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_music_notify_seed_hz(1, 768000.0, 0, 0.0, 0, 0, 0.0, &out), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_music_notify_seed_hz(1, kPCMRate44100, 0, 0.0, 1, 1, kPCMRate768000, &out), 1);
    QUANTAP_NATIVE_EXPECT_NEAR(out, 768000.0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_music_notify_seed_hz(1, 384000.0, 0, 0.0, 1, 1, 800000.0, &out), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_music_soft_ride_leave_preferred_hz(1, 705600.0, 1, 96000.0, 1, 0, 0, 0.0, &out), 1);
    QUANTAP_NATIVE_EXPECT_NEAR(out, 705600.0);
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(MusicRateSeedBridgePolicyTests) {
    testNormalizeRate();
    testInferredAndLoopback();
    testResolvedSampleRate();
    testSeedPolicy();
    testSoftRideLeaveAndStash();
    testFilePlayReaches768AndStreamStoreDoesNot();
}
