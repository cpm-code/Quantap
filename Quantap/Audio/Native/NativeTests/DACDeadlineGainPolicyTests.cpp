#include "TapPathTestSupport.hpp"
#include "NativeTestAssert.hpp"
#include "Control.h"
#include "DACControl.h"
#include "DACDeadline.h"
#include "DACDeadlineInternal.hpp"
#include "GridHuntListen.h"
#include "PCMFanoutRT.h"
#include "PolicyTables.h"
#include "LockFreePCMRingBuffer.h"

#include <AudioToolbox/AudioToolbox.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

#include "NativeTestAssert.hpp"
#include "DACDeadline.h"
#include "DACDeadlineInternal.hpp"
#include "GridHuntListen.h"
#include "LockFreePCMRingBuffer.h"

#include <vector>

namespace quantap {
namespace native_test {
namespace dac_deadline_gain {

inline void openHuntEgressForDACRender() {
    static QuantapGridHunt* hunt = quantap_grid_hunt_create();
    if (hunt == nullptr) {
        return;
    }
    quantap_grid_hunt_disarm(hunt);
    quantap_grid_hunt_set_proven_rate(hunt, kPCMRate44100);
    quantap_grid_hunt_open_egress(hunt);
}

/// Queue one unread source block behind the audio under test so the render reads it now.
inline void writeDACCushion(QuantapPCMRing* ring, int bpf) {
    const std::vector<uint8_t> pad((size_t)quantap_dac_play_block_lead_frames(0, 1) * (size_t)bpf, 0);
    QUANTAP_NATIVE_EXPECT_EQ((int)quantap_pcm_ring_storage_write(ring, pad.data(), pad.size()), (int)pad.size());
}

} // namespace dac_deadline_gain
} // namespace native_test
} // namespace quantap

namespace {

using quantap::native_test::dac_deadline_gain::openHuntEgressForDACRender;

void testHuntFadeOutIsOneBlockAndATimedFadeUsesTheTransportRate() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_mix_hunt_fade_out_frames(), quantap_dac_play_block_lead_frames(0, 1));
    QUANTAP_NATIVE_EXPECT_EQ(quantap_mix_hunt_fade_in_frames(), quantap_dac_play_block_lead_frames(0, 1));
    QUANTAP_NATIVE_EXPECT_EQ(quantap_mix_hunt_fade_in_after_hold_frames(), quantap_dac_play_block_lead_frames(0, 2));
    QUANTAP_NATIVE_EXPECT_EQ(quantap_mix_hunt_fade_in_for_hold(0), quantap_mix_hunt_fade_in_frames());
    QUANTAP_NATIVE_EXPECT_EQ(quantap_mix_hunt_fade_in_for_hold(1), quantap_mix_hunt_fade_in_after_hold_frames());
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_deadline_transport_rate(nullptr), 0.0);
    QuantapDACDeadline* deadline = quantap_dac_deadline_create();
    QUANTAP_NATIVE_EXPECT(deadline != nullptr);
    quantap_dac_deadline_set_transport(deadline, nullptr, 96000.0, 2, 8, 0, 4, 24, 1, 1, 1, 0);
    QUANTAP_NATIVE_EXPECT(quantap_dac_deadline_transport_rate(deadline) == 96000.0);
    QuantapControl* control = quantap_control_create(quantapControlModeManual, quantapControlClockVirtual);
    QUANTAP_NATIVE_EXPECT(control != nullptr);
    quantap_control_dac_bind(control, deadline, 0);
    quantap_control_pump(control, UINT32_MAX);
    (void)quantap_control_dac_fade(control, 0.5f, 0.06);
    quantap_control_pump(control, UINT32_MAX);
    float samples[2] = {0.f, 0.f};
    auto abl = quantap::native_test::makeStereoABL(samples, (UInt32)(sizeof(float) * 2));
    QUANTAP_NATIVE_EXPECT_EQ((int)quantapLocalDACAURender(deadline, nullptr, nullptr, 0, 1, &abl), 0);
    int left = 0;
    quantap_dac_deadline_gain_snapshot(deadline, nullptr, nullptr, nullptr, nullptr, &left);
    const int at96 = (int)std::llround(0.06 * 96000.0);
    QUANTAP_NATIVE_EXPECT_EQ(left, at96 - 1);
    QUANTAP_NATIVE_EXPECT(left != (int)std::llround(0.06 * kPCMRate48000) - 1);
    quantap_control_destroy(control);
    quantap_dac_deadline_destroy(deadline);
}

void testDeadlineSnapIsAppliedOnRenderNotByPublisher() {
    QuantapDACDeadline* deadline = quantap_dac_deadline_create();
    if (deadline == nullptr) {
        QUANTAP_NATIVE_EXPECT(false);
        return;
    }
    quantap_dac_deadline_snap_gain(deadline, 0.5f);
    float gain = 99.f;
    float fade = 99.f;
    int32_t egress = 0;
    int32_t silent = 0;
    quantap_dac_deadline_gain_snapshot(deadline, &gain, &fade, &egress, &silent, nullptr);
    QUANTAP_NATIVE_EXPECT_EQ(gain, 0.f);
    float samples[2] = {1.f, 1.f};
    auto abl = quantap::native_test::makeStereoABL(samples, (UInt32)(sizeof(float) * 2));
    const OSStatus st = quantapLocalDACAURender(deadline, nullptr, nullptr, 0, 1, &abl);
    QUANTAP_NATIVE_EXPECT_EQ((int)st, 0);
    quantap_dac_deadline_gain_snapshot(deadline, &gain, &fade, &egress, &silent, nullptr);
    QUANTAP_NATIVE_EXPECT_NEAR_FLOAT(gain, 0.5f);
    QUANTAP_NATIVE_EXPECT_NEAR_FLOAT(fade, 0.5f);
    quantap_dac_deadline_destroy(deadline);
}

void testIdleRenderZerosTheHostBuffer() {
    QuantapDACDeadline* deadline = quantap_dac_deadline_create();
    if (deadline == nullptr) {
        QUANTAP_NATIVE_EXPECT(false);
        return;
    }
    float samples[4] = {1.f, 1.f, 1.f, 1.f};
    auto abl = quantap::native_test::makeStereoABL(samples, (UInt32)(sizeof(float) * 4));
    const OSStatus st = quantapLocalDACAURender(deadline, nullptr, nullptr, 0, 2, &abl);
    QUANTAP_NATIVE_EXPECT_EQ((int)st, 0);
    for (int i = 0; i < 4; ++i) {
        QUANTAP_NATIVE_EXPECT_EQ(samples[i], 0.f);
    }
    quantap_dac_deadline_destroy(deadline);
}

void testDeadlineFadeAndPrerollResetNilSafe() {
    quantap_dac_deadline_snap_gain(nullptr, 1.f);
    quantap_dac_deadline_fade(nullptr, 0.f, 64);
    quantap_dac_deadline_reset_preroll(nullptr);
    quantap_dac_deadline_gain_snapshot(nullptr, nullptr, nullptr, nullptr, nullptr, nullptr);
    QuantapDACDeadline* deadline = quantap_dac_deadline_create();
    if (deadline == nullptr) {
        QUANTAP_NATIVE_EXPECT(false);
        return;
    }
    quantap_dac_deadline_fade(deadline, 0.25f, 64);
    quantap_dac_deadline_reset_preroll(deadline);
    quantap_dac_deadline_destroy(deadline);
}

void testDeadlineWithStubRingTransportStatus() {
    QuantapPCMRing* ring = quantap_pcm_ring_storage_create(65536);
    if (ring == nullptr) {
        QUANTAP_NATIVE_EXPECT(false);
        return;
    }
    QuantapDACDeadline* deadline = quantap_dac_deadline_create();
    if (deadline == nullptr) {
        quantap_pcm_ring_storage_destroy(ring);
        QUANTAP_NATIVE_EXPECT(false);
        return;
    }
    const double rate = kPCMRate48000;
    quantap_dac_deadline_set_transport(deadline, quantap_pcm_ring_storage_raw(ring), rate, 2, 8, 1, 4, 32, 0, 1, 1, 0);
    quantap_dac_deadline_snap_gain(deadline, 1.f);
    QuantapDACStatus status{};
    const int ok = quantap_dac_deadline_status(deadline, &status);
    QUANTAP_NATIVE_EXPECT_EQ(ok, 0);
    float samples[8] = {};
    auto abl = quantap::native_test::makeStereoABL(samples, (UInt32)(sizeof(float) * 8));
    quantapLocalDACAURender(deadline, nullptr, nullptr, 0, 4, &abl);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_deadline_status(deadline, &status), 1);
    QUANTAP_NATIVE_EXPECT(status.callbacks >= 1);
    QUANTAP_NATIVE_EXPECT_EQ(status.reason, quantapDACStatusPreroll);
    QUANTAP_NATIVE_EXPECT_EQ(status.preRollMet, 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_render_busy(status.reason, status.preRollMet, 0), 1);
    quantap_dac_deadline_destroy(deadline);
    quantap_pcm_ring_storage_destroy(ring);
}

void testRenderBoundFrames() {
    uint8_t bytes[64] = {};
    AudioBufferList abl{};
    abl.mNumberBuffers = 1;
    abl.mBuffers[0].mNumberChannels = 2;
    abl.mBuffers[0].mDataByteSize = 64; // 8 frames @ 4 bytes × 2 ch
    abl.mBuffers[0].mData = bytes;

    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_render_bound_frames(8, &abl, 4), 8);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_render_bound_frames(4, &abl, 4), 4);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_render_bound_frames(4096, &abl, 4), 8);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_render_bound_frames(4096, &abl, 2), 16);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_render_bound_frames(0, &abl, 4), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_render_bound_frames(-3, &abl, 4), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_render_bound_frames(8, &abl, 0), 8);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_render_bound_frames(8, nullptr, 4), 0);

    // Match Swift withPlanarABL(frames: 6, containerBytes: 3) — equal buffers.
    uint8_t a[18] = {};
    uint8_t b[18] = {};
    alignas(AudioBufferList) uint8_t planarStorage[sizeof(AudioBufferList) + sizeof(AudioBuffer)]{};
    auto* planar = reinterpret_cast<AudioBufferList*>(planarStorage);
    planar->mNumberBuffers = 2;
    planar->mBuffers[0].mNumberChannels = 1;
    planar->mBuffers[0].mDataByteSize = 18; // 6 frames × 3
    planar->mBuffers[0].mData = a;
    planar->mBuffers[1].mNumberChannels = 1;
    planar->mBuffers[1].mDataByteSize = 18;
    planar->mBuffers[1].mData = b;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_render_bound_frames(6, planar, 3), 6);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_render_bound_frames(512, planar, 3), 6);
    // bps=4 → 18/4 = 4 (integer) on each buffer.
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_render_bound_frames(512, planar, 4), 4);
}

void testRenderBusyIsPrerollOrARunningFade() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_render_busy(-1, 0, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_render_busy(quantapDACStatusPreroll, 0, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_render_busy(quantapDACStatusPreroll, 1, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_render_busy(quantapDACStatusPlayed, 1, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_render_busy(quantapDACStatusPlayed, 1, 4), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_render_busy(quantapDACStatusShort, 1, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_render_busy(quantapDACStatusHuntGated, 0, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_render_busy(quantapDACStatusNotLive, 0, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_render_busy(quantapDACStatusEgressClosed, 0, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_render_busy(quantapDACStatusPreroll, 0, 3), 1);
}

void testFadeFramesLeftClearsWhenIdle() {
    QuantapDACDeadline* deadline = quantap_dac_deadline_create();
    if (deadline == nullptr) {
        QUANTAP_NATIVE_EXPECT(false);
        return;
    }
    quantap_dac_deadline_snap_gain(deadline, 1.f);
    const int fadeFrames = 8;
    float samples[fadeFrames * 2] = {};
    auto abl = quantap::native_test::makeStereoABL(samples, (UInt32)(sizeof(float) * fadeFrames * 2));
    QUANTAP_NATIVE_EXPECT_EQ((int)quantapLocalDACAURender(deadline, nullptr, nullptr, 0, 1, &abl), 0);

    quantap_dac_deadline_fade(deadline, 0.f, fadeFrames);
    float gain = 99.f;
    float fade = 99.f;
    int32_t egress = 0;
    int32_t silent = 0;
    int32_t left = -1;
    // Command is pending until render applies it.
    QUANTAP_NATIVE_EXPECT_EQ((int)quantapLocalDACAURender(deadline, nullptr, nullptr, 0, fadeFrames, &abl), 0);
    quantap_dac_deadline_gain_snapshot(deadline, &gain, &fade, &egress, &silent, &left);
    QUANTAP_NATIVE_EXPECT(std::fabs(gain) < 0.0005f);
    QUANTAP_NATIVE_EXPECT_EQ(left, 0);

    quantap_dac_deadline_fade(deadline, 1.f, fadeFrames);
    QUANTAP_NATIVE_EXPECT_EQ((int)quantapLocalDACAURender(deadline, nullptr, nullptr, 0, fadeFrames / 2, &abl), 0);
    left = -1;
    quantap_dac_deadline_gain_snapshot(deadline, &gain, &fade, &egress, &silent, &left);
    QUANTAP_NATIVE_EXPECT(left > 0);
    QUANTAP_NATIVE_EXPECT(left < fadeFrames);
    QuantapDACStatus status{};
    const int have = quantap_dac_deadline_status(deadline, &status);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_render_busy(have != 0 ? status.reason : -1, have != 0 ? status.preRollMet : 1, left), 1);

    QUANTAP_NATIVE_EXPECT_EQ((int)quantapLocalDACAURender(deadline, nullptr, nullptr, 0, fadeFrames, &abl), 0);
    left = -1;
    quantap_dac_deadline_gain_snapshot(deadline, &gain, &fade, &egress, &silent, &left);
    QUANTAP_NATIVE_EXPECT(std::fabs(gain - 1.f) < 0.0005f);
    QUANTAP_NATIVE_EXPECT_EQ(left, 0);
    status = {};
    const int done = quantap_dac_deadline_status(deadline, &status);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_render_busy(done != 0 ? status.reason : -1, done != 0 ? status.preRollMet : 1, left), 0);
    quantap_dac_deadline_destroy(deadline);
}

} // namespace

namespace sub_DACDeadlineGainPolicyTestsMore {
int runDACDeadlineGainPolicyTestsMore();
}

QUANTAP_NATIVE_TEST(DACDeadlineGainPolicyTests) {
    openHuntEgressForDACRender();
    const int start = quantap::native_test::failureCount();
    testHuntFadeOutIsOneBlockAndATimedFadeUsesTheTransportRate();
    testDeadlineSnapIsAppliedOnRenderNotByPublisher();
    testIdleRenderZerosTheHostBuffer();
    testDeadlineFadeAndPrerollResetNilSafe();
    testDeadlineWithStubRingTransportStatus();
    testRenderBoundFrames();
    testRenderBusyIsPrerollOrARunningFade();
    testFadeFramesLeftClearsWhenIdle();
    if (sub_DACDeadlineGainPolicyTestsMore::runDACDeadlineGainPolicyTestsMore() != 0) return 1;
    return quantap::native_test::failureCount() - start;
}

namespace sub_DACDeadlineGainPolicyTestsMore {
namespace {

using quantap::native_test::dac_deadline_gain::openHuntEgressForDACRender;
using quantap::native_test::dac_deadline_gain::writeDACCushion;

void testPrerollResetRestoresGainAfterAGapFade() {
    openHuntEgressForDACRender();
    QuantapPCMRing* ring = quantap_pcm_ring_storage_create(1 << 20);
    QuantapDACDeadline* deadline = quantap_dac_deadline_create();
    if (ring == nullptr || deadline == nullptr) {
        quantap_pcm_ring_storage_destroy(ring);
        quantap_dac_deadline_destroy(deadline);
        QUANTAP_NATIVE_EXPECT(false);
        return;
    }
    const double hz = kPCMRate48000;
    quantap_dac_deadline_set_transport(
        deadline, quantap_pcm_ring_storage_raw(ring), hz, 2, 8, 1, 4, 32, 1, 1, 1, 0);
    quantap_dac_deadline_set_egress_accepting(deadline, 1);
    quantap_dac_deadline_set_egress_lead(deadline, 0, 0);
    quantap_dac_deadline_snap_gain(deadline, 1.f);
    constexpr int kOpen = 64;
    constexpr int kStarve = 4096;
    std::vector<float> openBuf((size_t)kOpen * 2, 0.f);
    std::vector<float> starveBuf((size_t)kStarve * 2, 0.f);
    AudioBufferList abl{};
    abl.mNumberBuffers = 1;
    abl.mBuffers[0].mNumberChannels = 2;
    const std::vector<uint8_t> audio((size_t)kOpen * 8, 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        (int)quantap_pcm_ring_storage_write(ring, audio.data(), audio.size()), (int)audio.size());
    writeDACCushion(ring, 8);
    abl.mBuffers[0].mDataByteSize = (UInt32)(openBuf.size() * sizeof(float));
    abl.mBuffers[0].mData = openBuf.data();
    QUANTAP_NATIVE_EXPECT_EQ((int)quantapLocalDACAURender(deadline, nullptr, nullptr, 0, kOpen, &abl), 0);
    abl.mBuffers[0].mDataByteSize = (UInt32)(starveBuf.size() * sizeof(float));
    abl.mBuffers[0].mData = starveBuf.data();
    float gain = 99.f;
    for (int i = 0; i < 12 && !(gain < 0.05f); ++i) {
        QUANTAP_NATIVE_EXPECT_EQ(
            (int)quantapLocalDACAURender(deadline, nullptr, nullptr, 0, kStarve, &abl), 0);
        quantap_dac_deadline_gain_snapshot(deadline, &gain, nullptr, nullptr, nullptr, nullptr);
    }
    QUANTAP_NATIVE_EXPECT(gain < 0.05f);
    quantap_dac_deadline_reset_preroll(deadline);
    QUANTAP_NATIVE_EXPECT_EQ((int)quantapLocalDACAURender(deadline, nullptr, nullptr, 0, kOpen, &abl), 0);
    quantap_dac_deadline_gain_snapshot(deadline, &gain, nullptr, nullptr, nullptr, nullptr);
    QUANTAP_NATIVE_EXPECT_NEAR_FLOAT(gain, 1.f);
    quantap_dac_deadline_destroy(deadline);
    quantap_pcm_ring_storage_destroy(ring);
}

void testRingPlacesInDeviceOnlyWhenTheIntegerFrameMatches() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_ring_places_in_device(0, 2, 8, 4, 1.f, 1.f, 1, 2), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_ring_places_in_device(0, 2, 6, 3, 1.f, 1.f, 1, 2), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_ring_places_in_device(0, 2, 4, 2, 1.f, 1.f, 1, 2), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_ring_places_in_device(1, 2, 8, 4, 1.f, 1.f, 1, 2), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_ring_places_in_device(0, 1, 4, 4, 1.f, 1.f, 1, 1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_ring_places_in_device(0, 2, 8, 4, 1.f, 1.f, 2, 1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_ring_places_in_device(0, 2, 8, 3, 1.f, 1.f, 1, 2), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_ring_places_in_device(0, 2, 4, 4, 1.f, 1.f, 1, 2), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_ring_places_in_device(0, 2, 8, 4, 0.5f, 0.5f, 1, 2), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_ring_places_in_device(0, 2, 8, 4, 1.f, 0.5f, 1, 2), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_ring_places_in_device(0, 2, 8, 4, NAN, 1.f, 1, 2), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_ring_places_in_device(0, 2, 8, 1, 1.f, 1.f, 1, 2), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_ring_places_in_device(0, 2, 0, 4, 1.f, 1.f, 1, 2), 0);
}

void testSafetyCeilingClampsGainAndLeavesUnityUntouchedAtOne() {
    QuantapPCMRing* ring = quantap_pcm_ring_storage_create(32768);
    QuantapDACDeadline* deadline = quantap_dac_deadline_create();
    QUANTAP_NATIVE_EXPECT(ring != nullptr && deadline != nullptr);
    QUANTAP_NATIVE_EXPECT_NEAR_FLOAT(quantap_dac_deadline_safety_ceiling(deadline), 1.f);

    quantap_dac_deadline_set_transport(
        deadline, quantap_pcm_ring_storage_raw(ring), kPCMRate48000, 2, 8, 1, 4, 32, 1, 1, 1, 0);
    quantap_dac_deadline_set_egress_accepting(deadline, 1);
    quantap_dac_deadline_set_egress_lead(deadline, 0, 0);

    constexpr int kFrames = 64;
    std::vector<float> buf((size_t)kFrames * 2, 0.f);
    AudioBufferList abl{};
    abl.mNumberBuffers = 1;
    abl.mBuffers[0].mNumberChannels = 2;
    abl.mBuffers[0].mDataByteSize = (UInt32)(buf.size() * sizeof(float));
    abl.mBuffers[0].mData = buf.data();

    quantap_dac_deadline_set_safety_ceiling(deadline, 0.4f);
    QUANTAP_NATIVE_EXPECT_NEAR_FLOAT(quantap_dac_deadline_safety_ceiling(deadline), 0.4f);
    quantap_dac_deadline_snap_gain(deadline, 1.f);
    QUANTAP_NATIVE_EXPECT_EQ((int)quantapLocalDACAURender(deadline, nullptr, nullptr, 0, kFrames, &abl), 0);
    float gain = 0.f;
    quantap_dac_deadline_gain_snapshot(deadline, &gain, nullptr, nullptr, nullptr, nullptr);
    QUANTAP_NATIVE_EXPECT_NEAR_FLOAT(gain, 0.4f);

    quantap_dac_deadline_set_safety_ceiling(deadline, 1.f);
    quantap_dac_deadline_snap_gain(deadline, 1.f);
    QUANTAP_NATIVE_EXPECT_EQ((int)quantapLocalDACAURender(deadline, nullptr, nullptr, 0, kFrames, &abl), 0);
    quantap_dac_deadline_gain_snapshot(deadline, &gain, nullptr, nullptr, nullptr, nullptr);
    QUANTAP_NATIVE_EXPECT_NEAR_FLOAT(gain, 1.f);
    quantap_dac_deadline_destroy(deadline);
    quantap_pcm_ring_storage_destroy(ring);
}

void testUnderrunRecoveryRequiresCushionBeforeReopeningPreroll() {
    QuantapPCMRing* ring = quantap_pcm_ring_storage_create(4096);
    QuantapDACDeadline* deadline = quantap_dac_deadline_create();
    QUANTAP_NATIVE_EXPECT(ring != nullptr && deadline != nullptr);
    const int leadFrames = 16;
    const int kFrames = 4;
    const int bpf = 8;
    quantap_dac_deadline_set_transport(
        deadline, quantap_pcm_ring_storage_raw(ring), kPCMRate48000, 2, bpf, 1, 4, 32, 1, 1, 1, 0);
    quantap_dac_deadline_set_egress_accepting(deadline, 1);
    quantap_dac_deadline_set_egress_lead(deadline, leadFrames, 0);
    quantap_dac_deadline_snap_gain(deadline, 1.f);

    std::vector<float> zeroBuf((size_t)kFrames * 2, 0.f);
    AudioBufferList abl{};
    abl.mNumberBuffers = 1;
    abl.mBuffers[0].mNumberChannels = 2;
    abl.mBuffers[0].mDataByteSize = (UInt32)(zeroBuf.size() * sizeof(float));
    abl.mBuffers[0].mData = zeroBuf.data();

    // Initial start opens preroll with lead + 1 slice (kFrames).
    std::vector<uint8_t> initData((size_t)(leadFrames + kFrames) * bpf, 0x11);
    QUANTAP_NATIVE_EXPECT(quantap_pcm_ring_storage_write(ring, initData.data(), initData.size()) == initData.size());
    QUANTAP_NATIVE_EXPECT_EQ((int)quantapLocalDACAURender(deadline, nullptr, nullptr, 0, kFrames, &abl), 0);
    QuantapDACStatus status{};
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_deadline_status(deadline, &status), 1);
    QUANTAP_NATIVE_EXPECT_EQ(status.preRollMet, 1);

    // Trigger a live underrun streak (kUnderrunStreak = 3 short reads while avail == leadFrames),
    // then drain completely -> preroll closes and underrunRecovering engages.
    for (int i = 0; i < 3; ++i) {
        QUANTAP_NATIVE_EXPECT_EQ((int)quantapLocalDACAURender(deadline, nullptr, nullptr, 0, kFrames, &abl), 0);
    }
    quantap_pcm_ring_storage_wipe(ring);
    QUANTAP_NATIVE_EXPECT_EQ((int)quantapLocalDACAURender(deadline, nullptr, nullptr, 0, kFrames, &abl), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_deadline_status(deadline, &status), 1);
    QUANTAP_NATIVE_EXPECT_EQ(status.preRollMet, 0);

    // Writing only lead + 1 slice must NOT reopen preroll while recovering from underrun.
    QUANTAP_NATIVE_EXPECT(quantap_pcm_ring_storage_write(ring, initData.data(), initData.size()) == initData.size());
    QUANTAP_NATIVE_EXPECT_EQ((int)quantapLocalDACAURender(deadline, nullptr, nullptr, 0, kFrames, &abl), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_deadline_status(deadline, &status), 1);
    QUANTAP_NATIVE_EXPECT_EQ(status.preRollMet, 0);

    // Writing 3 more slices (lead + 4*kFrames total) reopens preroll cleanly.
    std::vector<uint8_t> cushion((size_t)(3 * kFrames) * bpf, 0x22);
    QUANTAP_NATIVE_EXPECT(quantap_pcm_ring_storage_write(ring, cushion.data(), cushion.size()) == cushion.size());
    QUANTAP_NATIVE_EXPECT_EQ((int)quantapLocalDACAURender(deadline, nullptr, nullptr, 0, kFrames, &abl), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_deadline_status(deadline, &status), 1);
    QUANTAP_NATIVE_EXPECT_EQ(status.preRollMet, 1);

    quantap_dac_deadline_destroy(deadline);
    quantap_pcm_ring_storage_destroy(ring);
}

void testGapFadeZeroMsSnapsWithoutBufferRamp() {
    openHuntEgressForDACRender();
    const int prevRemove = quantap_pcm_splice_fade_remove_get();
    const int prevIn = quantap_pcm_output_fade_in_ms_get();
    const int prevOut = quantap_pcm_output_fade_out_ms_get();
    quantap_pcm_splice_fade_remove_set(0);
    quantap_pcm_output_fade_in_ms_set(0);
    quantap_pcm_output_fade_out_ms_set(0);

    QuantapPCMRing* ring = quantap_pcm_ring_storage_create(65536);
    QuantapDACDeadline* deadline = quantap_dac_deadline_create();
    QUANTAP_NATIVE_EXPECT(ring != nullptr && deadline != nullptr);
    constexpr int kFrames = 16;
    constexpr int kBpf = 8;
    quantap_dac_deadline_set_transport(
        deadline, quantap_pcm_ring_storage_raw(ring), kPCMRate48000, 2, kBpf, 1, 4, 32, 1, 1, 1, 0);
    quantap_dac_deadline_set_egress_accepting(deadline, 1);
    quantap_dac_deadline_set_egress_lead(deadline, 0, 0);
    quantap_dac_deadline_snap_gain(deadline, 1.f);

    std::vector<int32_t> unitFrame(static_cast<size_t>(kFrames) * 2, 0x40000000);
    std::vector<float> outBuf(static_cast<size_t>(kFrames) * 2, 0.f);
    AudioBufferList abl{};
    abl.mNumberBuffers = 1;
    abl.mBuffers[0].mNumberChannels = 2;
    abl.mBuffers[0].mDataByteSize = static_cast<UInt32>(outBuf.size() * sizeof(float));
    abl.mBuffers[0].mData = outBuf.data();

    // Open preroll with 1 slice + cushion, then starve 3 callbacks to trigger 0 ms gap fade-out.
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_pcm_ring_storage_write(ring, unitFrame.data(), unitFrame.size() * sizeof(int32_t)),
        unitFrame.size() * sizeof(int32_t));
    writeDACCushion(ring, kBpf);
    QUANTAP_NATIVE_EXPECT_EQ(static_cast<int>(quantapLocalDACAURender(deadline, nullptr, nullptr, 0, kFrames, &abl)), 0);
    for (int i = 0; i < 3; ++i) {
        QUANTAP_NATIVE_EXPECT_EQ(static_cast<int>(quantapLocalDACAURender(deadline, nullptr, nullptr, 0, kFrames, &abl)), 0);
    }
    float gain = -1.f;
    int32_t left = -1;
    quantap_dac_deadline_gain_snapshot(deadline, &gain, nullptr, nullptr, nullptr, &left);
    QUANTAP_NATIVE_EXPECT_NEAR_FLOAT(gain, 0.f);
    QUANTAP_NATIVE_EXPECT_EQ(left, 0);

    // Feed non-silent audio to recover: 0 ms gap fade-in must snap gainStart to 1.0 (sample 0 > 0, not 0 from a 1-buffer ramp).
    std::fill(outBuf.begin(), outBuf.end(), 0.f);
    quantap_pcm_ring_storage_wipe(ring);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_pcm_ring_storage_write(ring, unitFrame.data(), unitFrame.size() * sizeof(int32_t)),
        unitFrame.size() * sizeof(int32_t));
    writeDACCushion(ring, kBpf);
    QUANTAP_NATIVE_EXPECT_EQ(static_cast<int>(quantapLocalDACAURender(deadline, nullptr, nullptr, 0, kFrames, &abl)), 0);
    quantap_dac_deadline_gain_snapshot(deadline, &gain, nullptr, nullptr, nullptr, &left);
    QUANTAP_NATIVE_EXPECT_NEAR_FLOAT(gain, 1.f);
    QUANTAP_NATIVE_EXPECT_EQ(left, 0);
    QUANTAP_NATIVE_EXPECT(outBuf[0] > 0.01f);
    QUANTAP_NATIVE_EXPECT(outBuf[1] > 0.01f);

    quantap_dac_deadline_destroy(deadline);
    quantap_pcm_ring_storage_destroy(ring);
    quantap_pcm_splice_fade_remove_set(prevRemove);
    quantap_pcm_output_fade_in_ms_set(prevIn);
    quantap_pcm_output_fade_out_ms_set(prevOut);
}

void testHALSoftVolumeBalanceAndPsycho16Wannamaker() {
    constexpr int kFrames = 64;
    std::vector<int16_t> src((size_t)kFrames * 2, 10000);
    std::vector<int16_t> dst((size_t)kFrames * 2, 0);
    AudioBufferList abl{};
    abl.mNumberBuffers = 1;
    abl.mBuffers[0].mNumberChannels = 2;
    abl.mBuffers[0].mDataByteSize = static_cast<UInt32>(dst.size() * sizeof(int16_t));
    abl.mBuffers[0].mData = dst.data();

    // 1. Centered unity (1.0, 1.0) stays bit-exact (unityByteCopy, zero dither).
    Dither dUnity;
    dUnity.sampleRate = 48000.0;
    dUnity.panL = 1.0;
    dUnity.panR = 1.0;
    fillInteger(&abl, reinterpret_cast<const uint8_t*>(src.data()), kFrames, kFrames, 2, 2, 2, 16, 0, 1.0f, 1.0f, dUnity);
    QUANTAP_NATIVE_EXPECT_EQ(dst[0], 10000);
    QUANTAP_NATIVE_EXPECT_EQ(dst[1], 10000);

    // 2. Full-left balance (1.0, 0.0) keeps L ~10000 and silences R (0).
    Dither dLeft;
    dLeft.sampleRate = 48000.0;
    dLeft.panL = 1.0;
    dLeft.panR = 0.0;
    fillInteger(&abl, reinterpret_cast<const uint8_t*>(src.data()), kFrames, kFrames, 2, 2, 2, 16, 0, 1.0f, 1.0f, dLeft);
    QUANTAP_NATIVE_EXPECT(std::abs(static_cast<int>(dst[kFrames]) - 10000) <= 4);
    QUANTAP_NATIVE_EXPECT(std::abs(static_cast<int>(dst[kFrames + 1])) <= 3);

    // 3. Full-right balance (0.0, 1.0) silences L (0) and keeps R ~10000.
    Dither dRight;
    dRight.sampleRate = 48000.0;
    dRight.panL = 0.0;
    dRight.panR = 1.0;
    fillInteger(&abl, reinterpret_cast<const uint8_t*>(src.data()), kFrames, kFrames, 2, 2, 2, 16, 0, 1.0f, 1.0f, dRight);
    QUANTAP_NATIVE_EXPECT(std::abs(static_cast<int>(dst[kFrames])) <= 3);
    QUANTAP_NATIVE_EXPECT(std::abs(static_cast<int>(dst[kFrames + 1]) - 10000) <= 4);

    // 4. 16-bit Wannamaker stability under extreme clipping + regime reset across 46 kHz.
    Dither dPsycho;
    dPsycho.sampleRate = 44100.0;
    for (int i = 0; i < 64; ++i) {
        const int32_t out = dPsycho.stepPsycho16(100000.0, 0, -32768.0, 32767.0, 0);
        QUANTAP_NATIVE_EXPECT_EQ(out, 32767);
    }
    QUANTAP_NATIVE_EXPECT_EQ(dPsycho.psychoRegime, 1);
    dPsycho.sampleRate = 48000.0;
    (void)dPsycho.stepPsycho16(0.0, 0, -32768.0, 32767.0, 0);
    QUANTAP_NATIVE_EXPECT_EQ(dPsycho.psychoRegime, 2);
    QUANTAP_NATIVE_EXPECT_EQ(dPsycho.psychoErrR[0], 0.0);
}
} // namespace

int runDACDeadlineGainPolicyTestsMore() {
    const int start = quantap::native_test::failureCount();
    testPrerollResetRestoresGainAfterAGapFade();
    testRingPlacesInDeviceOnlyWhenTheIntegerFrameMatches();
    testSafetyCeilingClampsGainAndLeavesUnityUntouchedAtOne();
    testUnderrunRecoveryRequiresCushionBeforeReopeningPreroll();
    testGapFadeZeroMsSnapsWithoutBufferRamp();
    testHALSoftVolumeBalanceAndPsycho16Wannamaker();
    return quantap::native_test::failureCount() - start;
}
} // namespace sub_DACDeadlineGainPolicyTestsMore
