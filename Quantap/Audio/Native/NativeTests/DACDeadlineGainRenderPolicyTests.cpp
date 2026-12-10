#include "TapPathTestSupport.hpp"
#include "NativeTestAssert.hpp"
#include "DACDeadline.h"
#include "GridHuntListen.h"
#include "PolicyTables.h"
#include "LockFreePCMRingBuffer.h"

#include <AudioToolbox/AudioToolbox.h>
#include <cmath>
#include <cstring>
#include <vector>

namespace {

void openHuntEgressForDACRender() {
    static QuantapGridHunt* hunt = quantap_grid_hunt_create();
    if (hunt == nullptr) {
        return;
    }
    quantap_grid_hunt_disarm(hunt);
    quantap_grid_hunt_set_proven_rate(hunt, kPCMRate44100);
    quantap_grid_hunt_open_egress(hunt);
}

/// Queue one unread source block behind the audio under test so the render reads it now.
void writeDACCushion(QuantapPCMRing* ring, int bpf) {
    const std::vector<uint8_t> pad((size_t)quantap_dac_play_block_lead_frames(0, 1) * (size_t)bpf, 0);
    QUANTAP_NATIVE_EXPECT_EQ((int)quantap_pcm_ring_storage_write(ring, pad.data(), pad.size()), (int)pad.size());
}

void testMatchingIntegerRenderReadsTheRingIntoTheDevice() {
    openHuntEgressForDACRender();
    QuantapPCMRing* ring = quantap_pcm_ring_storage_create(65536);
    QuantapDACDeadline* deadline = quantap_dac_deadline_create();
    if (ring == nullptr || deadline == nullptr) {
        quantap_pcm_ring_storage_destroy(ring);
        quantap_dac_deadline_destroy(deadline);
        QUANTAP_NATIVE_EXPECT(false);
        return;
    }
    quantap_dac_deadline_set_transport(deadline, quantap_pcm_ring_storage_raw(ring), kPCMRate48000, 2, 8, 0, 4, 32, 1, 1, 1, 0);
    quantap_dac_deadline_set_egress_accepting(deadline, 1);
    quantap_dac_deadline_set_egress_lead(deadline, 0, 0);
    quantap_dac_deadline_snap_gain(deadline, 1.f);
    constexpr int kFrames = 8;
    constexpr int kBytes = kFrames * 8;
    int32_t words[kFrames * 2];
    for (int i = 0; i < kFrames * 2; ++i) words[i] = (i + 1) << 24;
    QUANTAP_NATIVE_EXPECT_EQ((int)quantap_pcm_ring_storage_write(ring, words, kBytes), kBytes);
    writeDACCushion(ring, 8);
    int scratchBytes = 0;
    uint8_t* scratch = quantap_dac_deadline_test_scratch(deadline, &scratchBytes);
    QUANTAP_NATIVE_EXPECT(scratch != nullptr);
    QUANTAP_NATIVE_EXPECT(scratchBytes >= kBytes);
    std::memset(scratch, 0x5A, (size_t)scratchBytes);
    uint8_t device[kBytes];
    std::memset(device, 0xA5, sizeof(device));
    auto abl = quantap::native_test::makeStereoABL(device, (UInt32)sizeof(device));
    QUANTAP_NATIVE_EXPECT_EQ((int)quantapLocalDACAURender(deadline, nullptr, nullptr, 0, kFrames, &abl), 0);
    QUANTAP_NATIVE_EXPECT(std::memcmp(device, words, sizeof(device)) == 0);
    QUANTAP_NATIVE_EXPECT(std::memcmp(scratch, std::vector<uint8_t>((size_t)scratchBytes, 0x5A).data(), (size_t)scratchBytes) == 0);
    float peakL = 0;
    float peakR = 0;
    quantap_dac_deadline_take_peaks(deadline, &peakL, &peakR);
    QUANTAP_NATIVE_EXPECT(peakL > 0.f);
    QUANTAP_NATIVE_EXPECT(peakR > 0.f);
    QuantapDACStatus status{};
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_deadline_status(deadline, &status), 1);
    QUANTAP_NATIVE_EXPECT_EQ(status.reason, quantapDACStatusPlayed);
    quantap_dac_deadline_destroy(deadline);
    quantap_pcm_ring_storage_destroy(ring);
}

void testScaledAndFloatRendersUseZeroCopyWhenContiguous() {
    openHuntEgressForDACRender();
    QuantapPCMRing* ring = quantap_pcm_ring_storage_create(65536);
    QuantapDACDeadline* deadline = quantap_dac_deadline_create();
    if (ring == nullptr || deadline == nullptr) {
        quantap_pcm_ring_storage_destroy(ring);
        quantap_dac_deadline_destroy(deadline);
        QUANTAP_NATIVE_EXPECT(false);
        return;
    }
    quantap_dac_deadline_set_transport(deadline, quantap_pcm_ring_storage_raw(ring), kPCMRate48000, 2, 8, 0, 4, 32, 1, 1, 1, 0);
    quantap_dac_deadline_set_egress_accepting(deadline, 1);
    quantap_dac_deadline_set_egress_lead(deadline, 0, 0);
    quantap_dac_deadline_snap_gain(deadline, 0.5f);
    constexpr int kFrames = 8;
    constexpr int kBytes = kFrames * 8;
    int32_t words[kFrames * 2];
    for (int i = 0; i < kFrames * 2; ++i) words[i] = (i + 1) << 24;
    QUANTAP_NATIVE_EXPECT_EQ((int)quantap_pcm_ring_storage_write(ring, words, kBytes), kBytes);
    writeDACCushion(ring, 8);
    int scratchBytes = 0;
    uint8_t* scratch = quantap_dac_deadline_test_scratch(deadline, &scratchBytes);
    std::memset(scratch, 0x5A, (size_t)scratchBytes);
    uint8_t device[kBytes];
    std::memset(device, 0xA5, sizeof(device));
    auto abl = quantap::native_test::makeStereoABL(device, (UInt32)sizeof(device));
    QUANTAP_NATIVE_EXPECT_EQ((int)quantapLocalDACAURender(deadline, nullptr, nullptr, 0, kFrames, &abl), 0);
    QUANTAP_NATIVE_EXPECT(std::memcmp(scratch, std::vector<uint8_t>((size_t)scratchBytes, 0x5A).data(), (size_t)scratchBytes) == 0);
    QUANTAP_NATIVE_EXPECT(std::memcmp(device, words, sizeof(device)) != 0);

    quantap_dac_deadline_destroy(deadline);
    quantap_pcm_ring_storage_destroy(ring);
    ring = quantap_pcm_ring_storage_create(65536);
    deadline = quantap_dac_deadline_create();
    if (ring == nullptr || deadline == nullptr) {
        quantap_pcm_ring_storage_destroy(ring);
        quantap_dac_deadline_destroy(deadline);
        QUANTAP_NATIVE_EXPECT(false);
        return;
    }
    quantap_dac_deadline_set_transport(deadline, quantap_pcm_ring_storage_raw(ring), kPCMRate48000, 2, 8, 1, 4, 32, 1, 1, 1, 0);
    quantap_dac_deadline_set_egress_accepting(deadline, 1);
    quantap_dac_deadline_set_egress_lead(deadline, 0, 0);
    quantap_dac_deadline_snap_gain(deadline, 1.f);
    QUANTAP_NATIVE_EXPECT_EQ((int)quantap_pcm_ring_storage_write(ring, words, kBytes), kBytes);
    writeDACCushion(ring, 8);
    scratch = quantap_dac_deadline_test_scratch(deadline, &scratchBytes);
    std::memset(scratch, 0x5A, (size_t)scratchBytes);
    float samples[kFrames * 2];
    std::memset(samples, 0xA5, sizeof(samples));
    abl.mBuffers[0].mDataByteSize = (UInt32)sizeof(samples);
    abl.mBuffers[0].mData = samples;
    QUANTAP_NATIVE_EXPECT_EQ((int)quantapLocalDACAURender(deadline, nullptr, nullptr, 0, kFrames, &abl), 0);
    QUANTAP_NATIVE_EXPECT(std::memcmp(scratch, std::vector<uint8_t>((size_t)scratchBytes, 0x5A).data(), (size_t)scratchBytes) == 0);
    QUANTAP_NATIVE_EXPECT(samples[0] > 0.f);
    quantap_dac_deadline_destroy(deadline);
    quantap_pcm_ring_storage_destroy(ring);
}

void testWraparoundRingRenderCopiesThroughScratch() {
    openHuntEgressForDACRender();
    // Size ring to hold the lead cushion + 128 bytes so our 8-frame (64-byte) write wraps across the end.
    const int cushionBytes = quantap_dac_play_block_lead_frames(0, 1) * 8;
    const int kCap = cushionBytes + 128;
    QuantapPCMRing* ring = quantap_pcm_ring_storage_create(kCap);
    QuantapDACDeadline* deadline = quantap_dac_deadline_create();
    if (ring == nullptr || deadline == nullptr) {
        quantap_pcm_ring_storage_destroy(ring);
        quantap_dac_deadline_destroy(deadline);
        QUANTAP_NATIVE_EXPECT(false);
        return;
    }
    quantap_dac_deadline_set_transport(deadline, quantap_pcm_ring_storage_raw(ring), kPCMRate48000, 2, 8, 1, 4, 32, 1, 1, 1, 0);
    quantap_dac_deadline_set_egress_accepting(deadline, 1);
    quantap_dac_deadline_set_egress_lead(deadline, 0, 0);
    quantap_dac_deadline_snap_gain(deadline, 1.f);
    // Advance ring write/claim position to 32 bytes before the end of the physical buffer.
    const std::vector<uint8_t> pad(static_cast<size_t>(kCap - 32), 0);
    QUANTAP_NATIVE_EXPECT_EQ((int)quantap_pcm_ring_storage_write(ring, pad.data(), pad.size()), (int)pad.size());
    QUANTAP_NATIVE_EXPECT_EQ((int)quantap_pcm_ring_storage_drop(ring, pad.size()), (int)pad.size());

    constexpr int kFrames = 8;
    constexpr int kBytes = kFrames * 8;
    int32_t words[kFrames * 2];
    for (int i = 0; i < kFrames * 2; ++i) words[i] = (i + 1) << 24;
    QUANTAP_NATIVE_EXPECT_EQ((int)quantap_pcm_ring_storage_write(ring, words, kBytes), kBytes);
    writeDACCushion(ring, 8);

    float samples[kFrames * 2] = {};
    auto abl = quantap::native_test::makeStereoABL(samples, (UInt32)sizeof(samples));
    QUANTAP_NATIVE_EXPECT_EQ((int)quantapLocalDACAURender(deadline, nullptr, nullptr, 0, kFrames, &abl), 0);
    for (int i = 0; i < kFrames * 2; ++i) {
        const float expected = static_cast<float>(static_cast<double>(words[i]) / 2147483648.0);
        QUANTAP_NATIVE_EXPECT_NEAR_EPS(static_cast<double>(samples[i]), static_cast<double>(expected), 1e-6);
    }
    quantap_dac_deadline_destroy(deadline);
    quantap_pcm_ring_storage_destroy(ring);
}

} // namespace

QUANTAP_NATIVE_BELT(DACDeadlineGainRenderPolicyTests) {
    openHuntEgressForDACRender();
    const int start = quantap::native_test::failureCount();
    testMatchingIntegerRenderReadsTheRingIntoTheDevice();
    testScaledAndFloatRendersUseZeroCopyWhenContiguous();
    testWraparoundRingRenderCopiesThroughScratch();
    return quantap::native_test::failureCount() - start;
}
