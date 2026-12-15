#include "TapPathTestSupport.hpp"
#include "NativeTestAssert.hpp"
#include "AudioTiming.h"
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

void testGapFadeRecoveryDoesNotLoopPrerollWithLead() {
    openHuntEgressForDACRender();
    constexpr int kFrames = 4096;
    constexpr int kBpf = 8;
    constexpr int kBlockBytes = kFrames * kBpf;
    constexpr int kLeadFrames = 8192;
    QuantapPCMRing* ring = quantap_pcm_ring_storage_create(524288);
    QuantapDACDeadline* deadline = quantap_dac_deadline_create();
    if (ring == nullptr || deadline == nullptr) {
        quantap_pcm_ring_storage_destroy(ring);
        quantap_dac_deadline_destroy(deadline);
        QUANTAP_NATIVE_EXPECT(false);
        return;
    }
    quantap_dac_deadline_set_transport(
        deadline, quantap_pcm_ring_storage_raw(ring), kPCMRate768000, 2, kBpf, 0, 4, 32, 1, 1, 1, 0);
    quantap_dac_deadline_set_egress_accepting(deadline, 1);
    quantap_dac_deadline_set_egress_lead(deadline, kLeadFrames, kBlockBytes);
    quantap_dac_deadline_snap_gain(deadline, 1.f);

    std::vector<int32_t> audio(static_cast<size_t>(kFrames * 2), 1 << 28);
    std::vector<uint8_t> device(static_cast<size_t>(kBlockBytes), 0);
    auto abl = quantap::native_test::makeStereoABL(device.data(), static_cast<UInt32>(device.size()));

    auto feedBlocks = [&](int blocks) {
        for (int b = 0; b < blocks; ++b) {
            QUANTAP_NATIVE_EXPECT_EQ(
                static_cast<int>(quantap_pcm_ring_storage_write(ring, audio.data(), kBlockBytes)), kBlockBytes);
        }
    };

    // Prime past lead + playable and play 1 block so preRollMet becomes 1.
    feedBlocks(6);
    QUANTAP_NATIVE_EXPECT_EQ(static_cast<int>(quantapLocalDACAURender(deadline, nullptr, nullptr, 0, kFrames, &abl)), 0);

    // Drain ring and run underrun callbacks to engage gapFading -> gain 0.
    (void)quantap_pcm_ring_storage_drop(ring, quantap_pcm_ring_storage_available(ring));
    for (int i = 0; i < 6; ++i) {
        QUANTAP_NATIVE_EXPECT_EQ(
            static_cast<int>(quantapLocalDACAURender(deadline, nullptr, nullptr, 0, kFrames, &abl)), 0);
    }

    // Refill and feed steady blocks; recovery must complete without preroll-drop death spiral.
    feedBlocks(6);
    bool recovered = false;
    for (int cb = 0; cb < 5; ++cb) {
        feedBlocks(1);
        QUANTAP_NATIVE_EXPECT_EQ(
            static_cast<int>(quantapLocalDACAURender(deadline, nullptr, nullptr, 0, kFrames, &abl)), 0);
        QuantapDACStatus status{};
        if (quantap_dac_deadline_status(deadline, &status) != 0 && status.outputGain > 0.5f &&
            status.reason == quantapDACStatusPlayed) {
            recovered = true;
            break;
        }
    }
    QUANTAP_NATIVE_EXPECT(recovered);

    quantap_dac_deadline_destroy(deadline);
    quantap_pcm_ring_storage_destroy(ring);
}

void testLeadUnderrunRearmsPrerollAndStopsCountingAtLead() {
    openHuntEgressForDACRender();
    constexpr int kFrames = 4096;
    constexpr int kBpf = 8;
    constexpr int kBlockBytes = kFrames * kBpf;
    constexpr int kLeadFrames = 16384;
    constexpr int kLeadBytes = kLeadFrames * kBpf;
    constexpr int kPlayableBytes = kBlockBytes * 4;
    QuantapPCMRing* ring = quantap_pcm_ring_storage_create(524288);
    QuantapDACDeadline* deadline = quantap_dac_deadline_create();
    if (ring == nullptr || deadline == nullptr) {
        quantap_pcm_ring_storage_destroy(ring);
        quantap_dac_deadline_destroy(deadline);
        QUANTAP_NATIVE_EXPECT(false);
        return;
    }
    quantap_dac_deadline_set_transport(
        deadline, quantap_pcm_ring_storage_raw(ring), kPCMRate768000, 2, kBpf, 0, 4, 32, 1, 1, 1, 0);
    quantap_dac_deadline_set_egress_accepting(deadline, 1);
    quantap_dac_deadline_set_egress_lead(deadline, kLeadFrames, kPlayableBytes);
    quantap_dac_deadline_snap_gain(deadline, 1.f);

    std::vector<int32_t> audio(static_cast<size_t>(kFrames * 2), 1 << 28);
    std::vector<uint8_t> device(static_cast<size_t>(kBlockBytes), 0);
    auto abl = quantap::native_test::makeStereoABL(device.data(), static_cast<UInt32>(device.size()));

    auto feedBytes = [&](int bytes) {
        int left = bytes;
        while (left > 0) {
            const int chunk = std::min(left, kBlockBytes);
            QUANTAP_NATIVE_EXPECT_EQ(
                static_cast<int>(quantap_pcm_ring_storage_write(ring, audio.data(), static_cast<size_t>(chunk))),
                chunk);
            left -= chunk;
        }
    };

    feedBytes(kLeadBytes + kPlayableBytes);
    QUANTAP_NATIVE_EXPECT_EQ(static_cast<int>(quantapLocalDACAURender(deadline, nullptr, nullptr, 0, kFrames, &abl)), 0);

    // Drain only playable bytes so avail == kLeadBytes (readable == 0, avail > 0).
    const size_t availNow = quantap_pcm_ring_storage_available(ring);
    if (availNow > static_cast<size_t>(kLeadBytes)) {
        (void)quantap_pcm_ring_storage_drop(ring, availNow - static_cast<size_t>(kLeadBytes));
    }
    QUANTAP_NATIVE_EXPECT_EQ(static_cast<int>(quantap_pcm_ring_storage_available(ring)), kLeadBytes);

    QuantapTimingTable before{};
    quantap_timing_copy_table(&before);
    for (int i = 0; i < 40; ++i) {
        QUANTAP_NATIVE_EXPECT_EQ(
            static_cast<int>(quantapLocalDACAURender(deadline, nullptr, nullptr, 0, kFrames, &abl)), 0);
    }
    QuantapTimingTable afterWait{};
    quantap_timing_copy_table(&afterWait);
    QuantapDACStatus waitStatus{};
    QUANTAP_NATIVE_EXPECT(quantap_dac_deadline_status(deadline, &waitStatus) != 0);
    QUANTAP_NATIVE_EXPECT_EQ(waitStatus.preRollMet, 0);
    // Underrun counter must stop climbing once preroll re-arms (bounded, not 40).
    QUANTAP_NATIVE_EXPECT(afterWait.underruns - before.underruns <= 10ull);

    // Partial refill below kPlayableBytes must keep waiting so cushion rebuilds.
    feedBytes(kBlockBytes);
    QUANTAP_NATIVE_EXPECT_EQ(static_cast<int>(quantapLocalDACAURender(deadline, nullptr, nullptr, 0, kFrames, &abl)), 0);
    QuantapDACStatus partialStatus{};
    QUANTAP_NATIVE_EXPECT(quantap_dac_deadline_status(deadline, &partialStatus) != 0);
    QUANTAP_NATIVE_EXPECT_EQ(partialStatus.preRollMet, 0);

    // Complete playable cushion and verify clean resume to unity gain.
    feedBytes(kPlayableBytes);
    bool resumed = false;
    for (int cb = 0; cb < 8; ++cb) {
        feedBytes(kBlockBytes);
        QUANTAP_NATIVE_EXPECT_EQ(
            static_cast<int>(quantapLocalDACAURender(deadline, nullptr, nullptr, 0, kFrames, &abl)), 0);
        QuantapDACStatus status{};
        if (quantap_dac_deadline_status(deadline, &status) != 0 && status.preRollMet != 0 &&
            status.outputGain >= 0.99f && status.reason == quantapDACStatusPlayed) {
            resumed = true;
            break;
        }
    }
    QUANTAP_NATIVE_EXPECT(resumed);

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
    testGapFadeRecoveryDoesNotLoopPrerollWithLead();
    testLeadUnderrunRearmsPrerollAndStopsCountingAtLead();
    return quantap::native_test::failureCount() - start;
}
