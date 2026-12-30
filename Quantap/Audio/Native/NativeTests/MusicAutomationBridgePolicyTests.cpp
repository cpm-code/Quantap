#include "MusicAutomationBridge.h"
#include "NativeTestAssert.hpp"
#include <cstring>
#include "MusicAutomationBridgeRunStub.hpp"
#include "MusicFileRateBridge.h"
#include "QuantapWAVHeader.hpp"
#include "CaptureChromePresentationBridge.h"
#include <cstdint>
#include <cstdio>
#include <string>
#include <unistd.h>
#include <vector>
#include "MusicPostLockBridge.h"
#include "TrackRateNotify.h"

namespace sub_0 {
namespace {

void testAccessReturnsKnownCode() {
    const int32_t code = quantap_music_automation_access(0);
    const bool known =
        code == quantapMusicAutomationGranted ||
        code == quantapMusicAutomationDenied ||
        code == quantapMusicAutomationNeedsPrompt ||
        code == quantapMusicAutomationQueryFailed;
    QUANTAP_NATIVE_EXPECT(known);
}

void testProbeUngrantedUnavailable() {
    QuantapMusicAutomationProbe probe{};
    quantap_music_automation_probe(quantapMusicAutomationDenied, &probe);
    QUANTAP_NATIVE_EXPECT_EQ(probe.availableFlag, 0);
    QUANTAP_NATIVE_EXPECT_EQ(probe.isPlayingFlag, 0);
    QUANTAP_NATIVE_EXPECT_EQ(probe.hasPosition, 0);
    QUANTAP_NATIVE_EXPECT(std::strcmp(probe.reasonBuf, "denied") == 0);
}

void testProbeNullOutNoCrash() {
    quantap_music_automation_probe(quantapMusicAutomationGranted, nullptr);
}

void testParseVolumeScript() {
    int32_t outcome = -1;
    int32_t volume = 0;
    int32_t didWrite = -1;
    quantap_music_automation_parse_volume_script(
        "already|100", 100, &outcome, &volume, &didWrite);
    QUANTAP_NATIVE_EXPECT_EQ(outcome, quantapMusicVolumeOutcomeAlreadyMax);
    QUANTAP_NATIVE_EXPECT_EQ(volume, 100);
    QUANTAP_NATIVE_EXPECT_EQ(didWrite, 0);

    quantap_music_automation_parse_volume_script(
        "set|100", 100, &outcome, &volume, &didWrite);
    QUANTAP_NATIVE_EXPECT_EQ(outcome, quantapMusicVolumeOutcomeSetConfirmed);
    QUANTAP_NATIVE_EXPECT_EQ(volume, 100);
    QUANTAP_NATIVE_EXPECT_EQ(didWrite, 1);

    quantap_music_automation_parse_volume_script(
        "set|80", 100, &outcome, &volume, &didWrite);
    QUANTAP_NATIVE_EXPECT_EQ(outcome, quantapMusicVolumeOutcomeSetUnconfirmed);
    QUANTAP_NATIVE_EXPECT_EQ(didWrite, 1);

    quantap_music_automation_parse_volume_script(
        "fail", 100, &outcome, &volume, &didWrite);
    QUANTAP_NATIVE_EXPECT_EQ(outcome, quantapMusicVolumeOutcomeScriptFailed);
    QUANTAP_NATIVE_EXPECT_EQ(volume, -1);

    quantap_music_automation_parse_volume_script(
        nullptr, 100, &outcome, &volume, &didWrite);
    QUANTAP_NATIVE_EXPECT_EQ(outcome, quantapMusicVolumeOutcomeScriptFailed);

    quantap_music_automation_parse_volume_script(
        "bogus|100", 100, &outcome, &volume, &didWrite);
    QUANTAP_NATIVE_EXPECT_EQ(outcome, quantapMusicVolumeOutcomeScriptFailed);
    QUANTAP_NATIVE_EXPECT_EQ(volume, -1);
    QUANTAP_NATIVE_EXPECT_EQ(didWrite, 0);

    quantap_music_automation_parse_volume_script(
        "set|50abc", 100, &outcome, &volume, &didWrite);
    QUANTAP_NATIVE_EXPECT_EQ(outcome, quantapMusicVolumeOutcomeScriptFailed);
    QUANTAP_NATIVE_EXPECT_EQ(volume, -1);
    QUANTAP_NATIVE_EXPECT_EQ(didWrite, 0);

    quantap_music_automation_parse_volume_script(
        "already|100x", 100, &outcome, &volume, &didWrite);
    QUANTAP_NATIVE_EXPECT_EQ(outcome, quantapMusicVolumeOutcomeScriptFailed);

    quantap_music_automation_parse_volume_script(
        "set|100|0|true", 100, &outcome, &volume, &didWrite);
    QUANTAP_NATIVE_EXPECT_EQ(outcome, quantapMusicVolumeOutcomeSetConfirmed);
    QUANTAP_NATIVE_EXPECT_EQ(volume, 100);
    QUANTAP_NATIVE_EXPECT_EQ(didWrite, 1);

    quantap_music_automation_parse_volume_script(
        "set|100|50|false", 100, &outcome, &volume, &didWrite);
    QUANTAP_NATIVE_EXPECT_EQ(outcome, quantapMusicVolumeOutcomeSetConfirmed);
    QUANTAP_NATIVE_EXPECT_EQ(volume, 100);
    QUANTAP_NATIVE_EXPECT_EQ(didWrite, 1);

    quantap_music_automation_parse_volume_script(
        "set|100|bad|true", 100, &outcome, &volume, &didWrite);
    QUANTAP_NATIVE_EXPECT_EQ(outcome, quantapMusicVolumeOutcomeScriptFailed);

    quantap_music_automation_parse_volume_script(
        "already|100|0|false", 100, &outcome, &volume, &didWrite);
    QUANTAP_NATIVE_EXPECT_EQ(outcome, quantapMusicVolumeOutcomeScriptFailed);
}

void testForceVolumeUngranted() {
    int32_t outcome = -1;
    int32_t volume = 0;
    int32_t didWrite = -1;
    int32_t beforeVol = 0;
    int32_t wasMuted = 0;
    quantap_music_automation_force_volume(
        quantapMusicAutomationDenied, 100, &outcome, &volume, &didWrite, &beforeVol, &wasMuted);
    QUANTAP_NATIVE_EXPECT_EQ(outcome, quantapMusicVolumeOutcomeAutomationDenied);
    QUANTAP_NATIVE_EXPECT_EQ(didWrite, 0);
    QUANTAP_NATIVE_EXPECT_EQ(beforeVol, -1);
    QUANTAP_NATIVE_EXPECT_EQ(wasMuted, -1);
}

void testRunNullSource() {
    char buf[8] = {'x', 'x', 'x', 0};
    const QuantapMusicAutomationScriptRun ran =
        quantap_music_automation_run(nullptr, buf, sizeof(buf));
    QUANTAP_NATIVE_EXPECT_EQ(ran.ok, 0);
    QUANTAP_NATIVE_EXPECT_EQ(buf[0], '\0');
}

void testLifecycleAndVolumeGate() {
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_music_automation_lifecycle_action(
            quantapMusicAutomationEventMusicLaunch, 0),
        quantapMusicAutomationActionSkip);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_music_automation_lifecycle_action(
            quantapMusicAutomationEventMusicQuit, 1),
        quantapMusicAutomationActionSkip);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_music_automation_lifecycle_action(
            quantapMusicAutomationEventMusicQuit, 0),
        quantapMusicAutomationActionDropTap);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_music_volume_force_gate(0, quantapMusicAutomationGranted),
        quantapMusicVolumeForceSkipAllowOnce);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_music_volume_force_gate(1, quantapMusicAutomationDenied),
        quantapMusicVolumeForceSkipAutomation);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_music_volume_force_gate(1, quantapMusicAutomationGranted), quantapMusicVolumeForceForce);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_music_automation_restart_if_past(quantapMusicAutomationDenied, 0.25), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_music_automation_restart_if_past(quantapMusicAutomationNeedsPrompt, 0.25), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_music_automation_restart_if_past(quantapMusicAutomationQueryFailed, 0.25), 0);
}

void testParseAndReadControls() {
    int32_t vol = 0;
    int32_t eq = 0;

    quantap_music_automation_parse_controls_script("100|false", &vol, &eq);
    QUANTAP_NATIVE_EXPECT_EQ(vol, 100);
    QUANTAP_NATIVE_EXPECT_EQ(eq, 0);

    quantap_music_automation_parse_controls_script("  50|TRUE \n", &vol, &eq);
    QUANTAP_NATIVE_EXPECT_EQ(vol, 50);
    QUANTAP_NATIVE_EXPECT_EQ(eq, 1);

    quantap_music_automation_parse_controls_script("0|0", &vol, &eq);
    QUANTAP_NATIVE_EXPECT_EQ(vol, 0);
    QUANTAP_NATIVE_EXPECT_EQ(eq, 0);

    quantap_music_automation_parse_controls_script("fail", &vol, &eq);
    QUANTAP_NATIVE_EXPECT_EQ(vol, -1);
    QUANTAP_NATIVE_EXPECT_EQ(eq, -1);

    quantap_music_automation_parse_controls_script(nullptr, &vol, &eq);
    QUANTAP_NATIVE_EXPECT_EQ(vol, -1);
    QUANTAP_NATIVE_EXPECT_EQ(eq, -1);

    quantap_music_automation_parse_controls_script("101|false", &vol, &eq);
    QUANTAP_NATIVE_EXPECT_EQ(vol, -1);
    QUANTAP_NATIVE_EXPECT_EQ(eq, 0);

    quantap_music_automation_parse_controls_script("50x|true", &vol, &eq);
    QUANTAP_NATIVE_EXPECT_EQ(vol, -1);
    QUANTAP_NATIVE_EXPECT_EQ(eq, 1);

    quantap_music_automation_parse_controls_script("-1|false", &vol, &eq);
    QUANTAP_NATIVE_EXPECT_EQ(vol, -1);
    QUANTAP_NATIVE_EXPECT_EQ(eq, 0);

    quantap_music_automation_parse_controls_script("100", &vol, &eq);
    QUANTAP_NATIVE_EXPECT_EQ(vol, -1);
    QUANTAP_NATIVE_EXPECT_EQ(eq, -1);

    quantap_music_automation_parse_controls_script("100|", &vol, &eq);
    QUANTAP_NATIVE_EXPECT_EQ(vol, 100);
    QUANTAP_NATIVE_EXPECT_EQ(eq, -1);

    quantap_music_automation_parse_controls_script("100|maybe", &vol, &eq);
    QUANTAP_NATIVE_EXPECT_EQ(vol, 100);
    QUANTAP_NATIVE_EXPECT_EQ(eq, -1);

    quantap_music_automation_parse_controls_script("75|true", nullptr, &eq);
    quantap_music_automation_parse_controls_script("75|true", &vol, nullptr);

    vol = 99;
    eq = 1;
    quantap_music_automation_read_controls(quantapMusicAutomationDenied, &vol, &eq);
    QUANTAP_NATIVE_EXPECT_EQ(vol, -1);
    QUANTAP_NATIVE_EXPECT_EQ(eq, -1);

    int32_t outcome = -1;
    int32_t didWrite = -1;
    quantap_music_automation_parse_volume_script("airplay", 100, &outcome, &vol, &didWrite);
    QUANTAP_NATIVE_EXPECT_EQ(outcome, quantapMusicVolumeOutcomeScriptFailed);
    QUANTAP_NATIVE_EXPECT_EQ(vol, -1);
    QUANTAP_NATIVE_EXPECT_EQ(didWrite, 0);

    QUANTAP_NATIVE_EXPECT_EQ(quantap_music_volume_force_route_safe(1, 1, 1, 1, 1), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_music_volume_force_route_safe(0, 1, 1, 1, 1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_music_volume_force_route_safe(1, 0, 1, 1, 1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_music_volume_force_route_safe(1, 1, 0, 1, 1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_music_volume_force_route_safe(1, 1, 1, 0, 1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_music_volume_force_route_safe(1, 1, 1, 1, 0), 0);
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(MusicAutomationBridgePolicyTests) {
    testAccessReturnsKnownCode();
    testProbeUngrantedUnavailable();
    testProbeNullOutNoCrash();
    testParseVolumeScript();
    testForceVolumeUngranted();
    testRunNullSource();
    testLifecycleAndVolumeGate();
    testParseAndReadControls();
}

} // namespace sub_0

namespace {

int gZeroSeekRuns = 0;
const char* gStubReply = nullptr;

} // namespace

int quantap_music_automation_test_zero_seek_runs() { return gZeroSeekRuns; }

void quantap_music_automation_test_zero_seek_reset() { gZeroSeekRuns = 0; }

void quantap_music_automation_test_set_reply(const char* reply) { gStubReply = reply; }

QuantapMusicAutomationScriptRun quantap_music_automation_run(
    const char* source,
    char* value_out,
    size_t value_cap) {
    QuantapMusicAutomationScriptRun ran{};
    ran.ok = 0;
    ran.errorNumber = -1;
    if (value_out != nullptr && value_cap > 0) {
        value_out[0] = '\0';
    }
    if (source != nullptr && std::strstr(source, "set player position to 0") != nullptr) {
        gZeroSeekRuns += 1;
    }
    if (gStubReply != nullptr && value_out != nullptr && value_cap > 0) {
        std::snprintf(value_out, value_cap, "%s", gStubReply);
        ran.ok = 1;
        ran.errorNumber = 0;
    }
    return ran;
}

namespace sub_2 {
namespace {

int writeWAV(const char* path, int framesPerSecond) {
    const int channels = 1;
    const int bits = 16;
    const int frames = 32;
    const int bytesPerFrame = channels * (bits / 8);
    const uint32_t dataBytes = static_cast<uint32_t>(frames * bytesPerFrame);
    uint8_t header[quantap::wav::kHeaderBytes];
    if (quantap::wav::storePCMHeader(
            header,
            quantap::wav::kHeaderBytes,
            channels,
            framesPerSecond,
            bytesPerFrame,
            bits,
            dataBytes) != quantap::wav::kHeaderBytes) {
        return 0;
    }
    FILE* file = std::fopen(path, "wb");
    if (file == nullptr) return 0;
    std::vector<char> zeros(static_cast<size_t>(dataBytes), 0);
    const int ok = std::fwrite(header, 1, sizeof(header), file) == sizeof(header) && std::fwrite(zeros.data(), zeros.size(), 1, file) == 1;
    std::fclose(file);
    return ok ? 1 : 0;
}

void testParseScriptAndFileFlag() {
    QuantapMusicFileRate rate{};
    const char raw[] = "/tmp/album/track.wav\x1e"
                       "96000\x1e"
                       "Apple Lossless audio file\x1e"
                       "2304";
    QUANTAP_NATIVE_EXPECT_EQ(quantap_music_file_rate_parse_script(raw, &rate), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_music_file_rate_is_file(&rate), 1);
    QUANTAP_NATIVE_EXPECT(std::strcmp(rate.locationBuf, "/tmp/album/track.wav") == 0);
    QUANTAP_NATIVE_EXPECT_EQ(rate.hasScriptRate, 1);
    QUANTAP_NATIVE_EXPECT(rate.scriptHz == kPCMRate96000);
    QUANTAP_NATIVE_EXPECT_EQ(rate.hasKind, 1);
    QUANTAP_NATIVE_EXPECT(std::strcmp(rate.kindBuf, "Apple Lossless audio file") == 0);
    QUANTAP_NATIVE_EXPECT_EQ(rate.hasBitRate, 1);
    QUANTAP_NATIVE_EXPECT_EQ(rate.bitRate, 2304);

    QuantapMusicFileRate stream{};
    const char streamRaw[] = "\x1e"
                             "44100\x1e"
                             "AAC audio file\x1e"
                             "256";
    QUANTAP_NATIVE_EXPECT_EQ(quantap_music_file_rate_parse_script(streamRaw, &stream), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_music_file_rate_is_file(&stream), 0);
    QUANTAP_NATIVE_EXPECT_EQ(stream.hasScriptRate, 1);
    QUANTAP_NATIVE_EXPECT(stream.scriptHz == kPCMRate44100);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_music_file_rate_parse_script("", &rate), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_music_file_rate_query_current(&rate), 0);
}

void testProbeAndResolveSeed() {
    char path[] = "/tmp/q-music-file-rate-XXXXXX.wav";
    const int fd = mkstemps(path, 4);
    QUANTAP_NATIVE_EXPECT(fd >= 0);
    if (fd >= 0) close(fd);
    QUANTAP_NATIVE_EXPECT_EQ(writeWAV(path, kPCMIntRate48000), 1);
    double hz = 0;
    int32_t depth = 0;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_music_file_rate_probe_path(path, &hz, &depth), 1);
    QUANTAP_NATIVE_EXPECT(hz == kPCMRate48000);
    QUANTAP_NATIVE_EXPECT_EQ(depth, 16);

    QuantapMusicFileRate rate{};
    rate.hasLocation = 1;
    std::snprintf(rate.locationBuf, sizeof(rate.locationBuf), "%s", path);
    rate.hasKind = 1;
    std::snprintf(rate.kindBuf, sizeof(rate.kindBuf), "%s", "WAV audio file");
    rate.hasScriptRate = 1;
    rate.scriptHz = kPCMRate44100;
    rate.hasProbedRate = 1;
    rate.probedHz = hz;
    rate.hasProbedDepth = 1;
    rate.probedDepth = depth;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_music_file_rate_resolve_seed(&rate), 1);
    QUANTAP_NATIVE_EXPECT_EQ(rate.hasSeed, 1);
    QUANTAP_NATIVE_EXPECT(rate.seedHz == kPCMRate48000);

    QuantapMusicPlayerInfo info{};
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_music_player_info_attach_file_rate_from_location(&info, path), 1);
    QUANTAP_NATIVE_EXPECT_EQ(info.hasFilePath, 1);
    QUANTAP_NATIVE_EXPECT_EQ(info.hasProbedRate, 1);
    QUANTAP_NATIVE_EXPECT(info.probedRate == kPCMRate48000);
    QUANTAP_NATIVE_EXPECT_EQ(info.hasFileSeed, 1);
    QUANTAP_NATIVE_EXPECT(info.fileSeedHz == kPCMRate48000);
    QUANTAP_NATIVE_EXPECT_EQ(info.hasKind, 1);
    QUANTAP_NATIVE_EXPECT(std::strcmp(info.kindBuf, "PCM audio file") == 0);
    QUANTAP_NATIVE_EXPECT_EQ(info.hasProbedDepth, 1);
    QUANTAP_NATIVE_EXPECT_EQ(info.probedDepth, 16);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_music_player_info_attach_file_rate_from_location(&info, "/nonexistent/quantap.wav"), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_music_player_info_attach_file_rate_from_location(&info, nullptr), 0);

    char lowPath[64] = "/tmp/quantap_low_rate_XXXXXX.wav";
    const int lowFd = mkstemps(lowPath, 4);
    if (lowFd >= 0) {
        ::close(lowFd);
        FILE* f = std::fopen(lowPath, "wb");
        if (f != nullptr) {
            std::fwrite("not-audio", 1, 9, f);
            std::fclose(f);
            QUANTAP_NATIVE_EXPECT_EQ(
                quantap_music_player_info_attach_file_rate_from_location(&info, lowPath), 0);
            QUANTAP_NATIVE_EXPECT_EQ(info.hasFileSeed, 1);
            QUANTAP_NATIVE_EXPECT(info.fileSeedHz == kPCMRate48000);
        }
        std::remove(lowPath);
    }
    std::remove(path);
}

void testLockRateOriginStamp() {
    quantap_music_note_park_seed_origin(quantapCaptureRateOriginFile, kPCMRate96000);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_music_lock_rate_origin(kPCMRate96000), quantapCaptureRateOriginFile);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_music_lock_rate_origin(kPCMRate44100), quantapCaptureRateOriginDiscovered);
    quantap_music_note_park_seed_origin(quantapCaptureRateOriginDB, kPCMRate48000);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_music_lock_rate_origin(kPCMRate48000), quantapCaptureRateOriginDB);
    quantap_music_note_park_seed_origin(quantapCaptureRateOriginDiscovered, 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_music_lock_rate_origin(kPCMRate48000), quantapCaptureRateOriginDiscovered);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_music_locked_source_origin(12000, 0, 0), -1);
    quantap_music_note_park_seed_origin(quantapCaptureRateOriginFile, kPCMRate96000);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_music_locked_source_origin(kPCMRate96000, 0, 0), quantapCaptureRateOriginFile);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_music_locked_source_origin(
            kPCMRate96000, 1, quantapCaptureRateOriginDiscovered),
        quantapCaptureRateOriginFile);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_music_locked_source_origin(
            kPCMRate44100, 1, quantapCaptureRateOriginFile),
        quantapCaptureRateOriginFile);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_music_origin_after_history_enabled(
            quantapCaptureRateOriginDB, 1, 0),
        quantapCaptureRateOriginDiscovered);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_music_origin_after_history_enabled(
            quantapCaptureRateOriginFile, 1, 0),
        quantapCaptureRateOriginFile);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_music_origin_after_history_enabled(
            quantapCaptureRateOriginDB, 1, 1),
        quantapCaptureRateOriginDB);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_music_origin_after_history_enabled(0, 0, 0), -1);
}

} // namespace

void testFileRateQuerySkipsWhilePlaying() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_music_file_rate_query_on_player_info(0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_music_file_rate_query_on_player_info(1), 0);
}

QUANTAP_NATIVE_TEST_VOID(MusicFileRateBridgePolicyTests) {
    testParseScriptAndFileFlag();
    testProbeAndResolveSeed();
    testLockRateOriginStamp();
    testFileRateQuerySkipsWhilePlaying();
}

} // namespace sub_2

namespace sub_4 {
namespace {

void testShouldScrub() {
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_music_post_lock_should_scrub_to_zero(
            quantapTrackRatePhaseHunting, quantapMusicPostLockHoldMixHuntWait),
        1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_music_post_lock_should_scrub_to_zero(
            quantapTrackRatePhaseHeld, quantapMusicPostLockHoldWaitExpired),
        1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_music_post_lock_should_scrub_to_zero(
            quantapTrackRatePhasePlaying, quantapMusicPostLockHoldNone),
        0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_music_post_lock_should_scrub_to_zero(
            quantapTrackRatePhasePlaying, quantapMusicPostLockHoldKeepProve),
        0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_music_post_lock_should_scrub_to_zero(
            quantapTrackRatePhaseIdle, quantapMusicPostLockHoldMixHuntWait),
        1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_music_post_lock_should_scrub_to_zero(
            quantapTrackRatePhaseHandingOff, quantapMusicPostLockHoldStartHog),
        1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_music_post_lock_should_scrub_to_zero(
            quantapTrackRatePhaseIdle, quantapMusicPostLockHoldNone),
        0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_music_post_lock_should_scrub_to_zero(
            quantapTrackRatePhaseHandingOff, quantapMusicPostLockHoldKeepProve),
        0);
}

void testDACReady() {
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_music_post_lock_is_dac_ready(1, 1, 1, 1, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_music_post_lock_is_dac_ready(1, 1, 1, 1, 1), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_music_post_lock_is_dac_ready(1, 0, 1, 1, 1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_music_post_lock_is_dac_ready(1, 1, 0, 1, 1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_music_post_lock_is_dac_ready(1, 1, 1, 0, 1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_music_post_lock_is_dac_ready(0, 0, 0, 0, 1), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_music_post_lock_is_dac_ready(0, 0, 0, 0, 0), 0);
}

void testPostLockTimingConstants() {
    QUANTAP_NATIVE_EXPECT(quantap_music_post_lock_already_at_zero_seconds() == 0.25);
    QUANTAP_NATIVE_EXPECT(quantap_music_post_lock_dac_ready_timeout_seconds() == 3.0);
    QUANTAP_NATIVE_EXPECT(quantap_music_post_lock_post_scrub_timeout_seconds() == 1.5);
    QUANTAP_NATIVE_EXPECT(quantap_music_post_lock_post_scrub_splice_wait_seconds() == 0.3);
    QUANTAP_NATIVE_EXPECT(quantap_music_post_lock_poll_seconds() == 0.05);
}

void testPostScrubReady() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_music_post_lock_is_post_scrub_stream_ready(1, 1, 0.0, 1, 0, 1, 1, 0.0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_music_post_lock_is_post_scrub_stream_ready(1, 1, 12.0, 1, 0, 1, 1, 1.0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_music_post_lock_is_post_scrub_stream_ready(1, 0, 0.0, 1, 0, 1, 1, 0.0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_music_post_lock_is_post_scrub_stream_ready(1, 0, 0.0, 1, 0, 1, 0, 0.3), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_music_post_lock_is_post_scrub_stream_ready(1, 0, 0.0, 1, 0, 1, 0, 0.299), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_music_post_lock_is_post_scrub_stream_ready(1, 1, 0.0, 1, 1, 1, 1, 1.0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_music_post_lock_is_post_scrub_stream_ready(1, 1, 0.0, 1, 0, 0, 1, 1.0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_music_post_lock_is_post_scrub_stream_ready(0, 1, 0.0, 1, 0, 1, 1, 1.0), 0);
}

void testMayPlay() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_music_post_lock_may_play(0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_music_post_lock_may_play(1), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_music_post_lock_is_player_at_zero(0, 0.0, 0.25), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_music_post_lock_is_player_at_zero(1, 0.0, 0.25), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_music_post_lock_is_player_at_zero(1, 0.25, 0.25), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_music_post_lock_is_player_at_zero(1, 0.26, 0.25), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_music_post_lock_is_player_at_zero(1, -1.0, 0.25), 0);
}

void testHandoffGate() {
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_music_post_lock_handoff_unmute_gate(
            quantapTrackRatePhaseHandingOff, 0),
        quantapMusicPostLockHandoffApplyTransition);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_music_post_lock_handoff_unmute_gate(
            quantapTrackRatePhasePlaying, 0),
        quantapMusicPostLockHandoffSideEffectsOnly);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_music_post_lock_handoff_unmute_gate(
            quantapTrackRatePhaseHunting, 0),
        quantapMusicPostLockHandoffAbort);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_music_post_lock_handoff_unmute_gate(
            quantapTrackRatePhaseHandingOff, 1),
        quantapMusicPostLockHandoffAbort);
}

void testRestartActionOutcome() {
    constexpr double kZero = 0.25;
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_music_post_lock_restart_action(
            quantapMusicPostLockTriggerRateChange, 1, 1, 1, 12.0, kZero),
        quantapMusicPostLockActionSkipNotLock);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_music_post_lock_restart_action(
            quantapMusicPostLockTriggerGridLock, 1, 1, 1, 12.0, kZero),
        quantapMusicPostLockActionRestart);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_music_post_lock_restart_action(
            quantapMusicPostLockTriggerGridLock, 1, 1, 1, 0.0, kZero),
        quantapMusicPostLockActionSkipAlreadyAtZero);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_music_post_lock_restart_action(
            quantapMusicPostLockTriggerGridLock, 1, 1, 0, 0.0, kZero),
        quantapMusicPostLockActionRestart);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_music_post_lock_restart_action(
            quantapMusicPostLockTriggerGridLock, 0, 1, 1, 12.0, kZero),
        quantapMusicPostLockActionSkipUnavailable);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_music_post_lock_restart_outcome(
            quantapMusicPostLockActionSkipNotLock, 1, 1, 1, 1),
        quantapMusicPostLockOutcomeSkippedNotLock);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_music_post_lock_restart_outcome(
            quantapMusicPostLockActionRestart, 0, 1, 1, 1),
        quantapMusicPostLockOutcomeDACReadyTimeout);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_music_post_lock_restart_outcome(
            quantapMusicPostLockActionRestart, 1, 0, 1, 1),
        quantapMusicPostLockOutcomeClearFailed);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_music_post_lock_restart_outcome(
            quantapMusicPostLockActionRestart, 1, 1, 0, 1),
        quantapMusicPostLockOutcomePlayFailed);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_music_post_lock_restart_outcome(
            quantapMusicPostLockActionRestart, 1, 1, 1, 0),
        quantapMusicPostLockOutcomePostScrubTimeout);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_music_post_lock_restart_outcome(
            quantapMusicPostLockActionRestart, 1, 1, 1, 1),
        quantapMusicPostLockOutcomeRestarted);
}

void testLocalDACHoldCause() {
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_local_dac_hold_is_holding(quantapMusicPostLockHoldNone), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_local_dac_hold_is_holding(quantapMusicPostLockHoldMixHuntWait), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_local_dac_hold_is_holding(quantapMusicPostLockHoldWaitExpired), 1);

    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_mix_hunt_hold_cause(quantapTrackRatePhaseIdle), quantapMusicPostLockHoldNone);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_mix_hunt_hold_cause(quantapTrackRatePhasePlaying), quantapMusicPostLockHoldNone);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_grid_mix_hunt_hold_cause(quantapTrackRatePhaseHunting),
        quantapMusicPostLockHoldMixHuntWait);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_grid_mix_hunt_hold_cause(quantapTrackRatePhaseHandingOff),
        quantapMusicPostLockHoldMixHuntWait);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_grid_mix_hunt_hold_cause(quantapTrackRatePhaseHeld),
        quantapMusicPostLockHoldWaitExpired);
}

} // namespace

void testBitExactGates() {
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_bit_exact_play_block_for_hold(0), -1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_bit_exact_play_block_for_hold(1), quantapBitExactPlayBlockLocalDACHoldWait);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_bit_exact_play_block(1, 1, 0, 1, 1, 1, 1, 0), quantapBitExactPlayBlockMusicPlaying);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_bit_exact_play_block(0, 0, 0, 1, 1, 1, 1, 0), quantapBitExactPlayBlockIngestOff);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_bit_exact_play_block(1, 0, 0, 1, 1, 1, 1, 0), -1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_bit_exact_music_may_begin(1, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_bit_exact_music_may_begin(1, 1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_bit_exact_music_banner(0, 1, 1), quantapBitExactMusicBannerPauseBeforePlay);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_bit_exact_music_banner(1, 1, 0), quantapBitExactMusicBannerDoNotStart);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_bit_exact_music_banner(0, 1, 0), -1);
}

QUANTAP_NATIVE_TEST_VOID(MusicPostLockBridgePolicyTests) {
    testShouldScrub();
    testDACReady();
    testPostLockTimingConstants();
    testPostScrubReady();
    testMayPlay();
    testHandoffGate();
    testRestartActionOutcome();
    testLocalDACHoldCause();
    testBitExactGates();
}

} // namespace sub_4

namespace sub_5 {

} // namespace sub_5
