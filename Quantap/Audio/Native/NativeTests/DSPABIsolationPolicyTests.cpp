#include "DSPBlockInternal.hpp"
#include "DSPBlockXInternal.h"
#include "DSPBlockX.h"
#include "DSPNativeBlockHelpers.hpp"
#include "DSPLoudness.h"
#include "DSPToneEQ.h"
#include "PolicyTables.h"
#include "LockFreePCMRingBuffer.hpp"
#include "NativeTestAssert.hpp"

#include <algorithm>
#include <chrono>
#include <climits>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <thread>
#include <vector>

namespace {

constexpr int kABBlock = 256;
constexpr int kABTaps = 31;
constexpr double kABRate = kPCMRate44100;
#ifdef QUANTAP_NATIVE_TSAN_BUILD
constexpr auto kPollTimeout = std::chrono::milliseconds(2000);
#else
constexpr auto kPollTimeout = std::chrono::milliseconds(400);
#endif

struct ABRig {
    dsp_native_test::TestDSPPipeline pipeA;
    dsp_native_test::TestDSPPipeline pipeB;
    QuantapToneEQ* toneA = nullptr;
    QuantapToneEQ* toneB = nullptr;
    LockFreePCMRingBuffer ingress{(size_t)kABBlock * 8u * 128u};
    LockFreePCMRingBuffer egress{(size_t)kABBlock * 8u * 128u};
    QuantapDSPRun* run = nullptr;
    uint64_t sample = 0;
    std::vector<int32_t> words = std::vector<int32_t>(static_cast<size_t>(kABBlock) * 2, 0);
    std::vector<int32_t> egressWords = std::vector<int32_t>(static_cast<size_t>(kABBlock) * 2, 0);
    std::vector<double> sosA;
    std::vector<double> sosB;

    ABRig(double gainDbA, double gainDbB) {
        toneA = quantap_tone_eq_create(kABRate, 0);
        toneB = quantap_tone_eq_create(kABRate, 0);
        if (gainDbA != 0.0) {
            QuantapToneSOSCoeff cA{};
            QUANTAP_NATIVE_EXPECT_EQ(quantap_tone_sos_make(0, 0, 1, 1000.0, gainDbA, 1.0, kABRate, &cA), 1);
            sosA = {cA.b0, cA.b1, cA.b2, cA.a1, cA.a2};
            QuantapToneBlob blobA{};
            blobA.trimGain = 1.0;
            blobA.sos = sosA.data();
            blobA.nSections = 1;
            blobA.bypass = 0;
            blobA.kind = "peq";
            if (toneA != nullptr) quantap_tone_eq_load(toneA, &blobA);
        } else {
            QuantapToneBlob blobA{};
            blobA.trimGain = 1.0;
            blobA.bypass = 1;
            blobA.kind = "bypass";
            if (toneA != nullptr) quantap_tone_eq_load(toneA, &blobA);
        }

        if (gainDbB != 0.0) {
            QuantapToneSOSCoeff cB{};
            QUANTAP_NATIVE_EXPECT_EQ(quantap_tone_sos_make(0, 0, 1, 1000.0, gainDbB, 1.0, kABRate, &cB), 1);
            sosB = {cB.b0, cB.b1, cB.b2, cB.a1, cB.a2};
            QuantapToneBlob blobB{};
            blobB.trimGain = 1.0;
            blobB.sos = sosB.data();
            blobB.nSections = 1;
            blobB.bypass = 0;
            blobB.kind = "peq";
            if (toneB != nullptr) quantap_tone_eq_load(toneB, &blobB);
        } else {
            QuantapToneBlob blobB{};
            blobB.trimGain = 1.0;
            blobB.bypass = 1;
            blobB.kind = "bypass";
            if (toneB != nullptr) quantap_tone_eq_load(toneB, &blobB);
        }

        QUANTAP_NATIVE_EXPECT(pipeA.arm(kABBlock, kABTaps, 1, kABRate, false));
        QUANTAP_NATIVE_EXPECT(pipeB.arm(kABBlock, kABTaps, 1, kABRate, false));
        if (pipeA.block != nullptr) {
            pipeA.block->tone = toneA;
            if (toneA != nullptr) toneA->blockHint = kABBlock;
        }
        if (pipeB.block != nullptr) {
            pipeB.block->tone = toneB;
            if (toneB != nullptr) toneB->blockHint = kABBlock;
        }
        run = quantap_dsp_run_create();
        QUANTAP_NATIVE_EXPECT(run != nullptr);
        if (run != nullptr && pipeA.block != nullptr) {
            quantap_dsp_run_set_bits(run, 32);
            quantap_dsp_run_set_transport(run, 8, 8);
            quantap_dsp_run_set_egress_lead(run, 0);
            quantap_dsp_run_set_chrome_wanted(run, 1);
            quantap_dsp_run_set_ingest(run, 1);
            quantap_dsp_run_start(run, pipeA.block, &ingress, &egress);
        }
    }

    ~ABRig() {
        if (run != nullptr) quantap_dsp_run_destroy(run);
        if (pipeA.block != nullptr) pipeA.block->tone = nullptr;
        if (pipeB.block != nullptr) pipeB.block->tone = nullptr;
        quantap_tone_eq_destroy(toneA);
        quantap_tone_eq_destroy(toneB);
    }

    ABRig(const ABRig&) = delete;
    ABRig& operator=(const ABRig&) = delete;

    double pushBlockAndReadRMS(double amp = 0.25) {
        const double twoPiOverRate = 2.0 * 3.14159265358979323846 * 1000.0 / kABRate;
        for (int i = 0; i < kABBlock; ++i) {
            const double s = amp * std::sin(twoPiOverRate * static_cast<double>(sample + static_cast<uint64_t>(i)));
            const int32_t v = static_cast<int32_t>(std::llround(s * 2147483647.0));
            words[static_cast<size_t>(i) * 2] = v;
            words[static_cast<size_t>(i) * 2 + 1] = v;
        }
        sample += static_cast<uint64_t>(kABBlock);
        const uint32_t bytes = static_cast<uint32_t>(kABBlock * 8);
        QUANTAP_NATIVE_EXPECT_EQ(ingress.write(words.data(), bytes), bytes);
        quantap_dsp_run_kick_ingress(&ingress);

        const auto deadline = std::chrono::steady_clock::now() + kPollTimeout;
        QuantapDSPChrome chrome{};
        std::vector<double> outL(kABBlock, 0.0);
        std::vector<double> outR(kABBlock, 0.0);
        std::vector<float> tonePCM(static_cast<size_t>(kABBlock) * 2, 0.0f);
        std::vector<float> holdPCM(static_cast<size_t>(kABBlock) * 2, 0.0f);
        std::vector<float> dryPCM(static_cast<size_t>(kABBlock) * 2, 0.0f);
        std::vector<uint8_t> packedBytes(bytes, 0);
        int took = 0;
        while (std::chrono::steady_clock::now() < deadline) {
            took = quantap_dsp_run_take_chrome(
                run,
                &chrome,
                outL.data(),
                outR.data(),
                kABBlock,
                tonePCM.data(),
                kABBlock * 2,
                holdPCM.data(),
                kABBlock * 2,
                dryPCM.data(),
                kABBlock * 2,
                packedBytes.data(),
                static_cast<int>(packedBytes.size()));
            if (took != 0) break;
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        QUANTAP_NATIVE_EXPECT(took != 0);
        if (took == 0) {
            return 0.0;
        }
        std::memcpy(egressWords.data(), packedBytes.data(), bytes);
        double sq = 0.0;
        for (int i = 0; i < kABBlock; ++i) {
            const double l = static_cast<double>(egressWords[static_cast<size_t>(i) * 2]) / 2147483648.0;
            sq += l * l;
        }
        return std::sqrt(sq / static_cast<double>(kABBlock));
    }
};

void testCompareAlignedCrossfadeAndGainB() {
    ABRig rig(+6.0, -6.0);
    if (rig.run == nullptr || rig.pipeB.block == nullptr) {
        return;
    }
    quantap_dsp_run_set_compare_aligned(rig.run, rig.pipeB.block, 64, 64, kABBlock, 0);
    quantap_dsp_run_set_compare_gain(rig.run, 2.0);

    // Warm up delay lines on lane A (hearCompare = 0).
    quantap_dsp_run_set_ab(rig.run, 0, 0);
    double rmsA = 0.0;
    for (int b = 0; b < 12; ++b) {
        rmsA = rig.pushBlockAndReadRMS();
    }

    // Switch to lane B (hearCompare = 1) and check compare gain + -6dB filter output settles cleanly.
    quantap_dsp_run_set_ab(rig.run, 0, 1);
    double rmsB = 0.0;
    for (int b = 0; b < 12; ++b) {
        rmsB = rig.pushBlockAndReadRMS();
    }
    QUANTAP_NATIVE_EXPECT(rmsA > 0.25);
    QUANTAP_NATIVE_EXPECT(rmsB > 0.05);
    QUANTAP_NATIVE_EXPECT(rmsA > rmsB);

    // Changing compareGainB dynamically scales B without perturbing A.
    quantap_dsp_run_set_compare_gain(rig.run, 0.25);
    double rmsBAttenuated = 0.0;
    for (int b = 0; b < 6; ++b) {
        rmsBAttenuated = rig.pushBlockAndReadRMS();
    }
    QUANTAP_NATIVE_EXPECT(rmsBAttenuated < rmsB * 0.4);

    // Switching back to A restores A's full level.
    quantap_dsp_run_set_ab(rig.run, 0, 0);
    double rmsABack = 0.0;
    for (int b = 0; b < 6; ++b) {
        rmsABack = rig.pushBlockAndReadRMS();
    }
    QUANTAP_NATIVE_EXPECT(std::abs(rmsABack - rmsA) < 0.05);
}

void testHoldDryBypassesPEQOnHold() {
    ABRig rig(+12.0, 0.0);
    if (rig.run == nullptr) {
        return;
    }
    quantap_dsp_run_set_hold_delay(rig.run, kABBlock);
    for (int b = 0; b < 10; ++b) {
        (void)rig.pushBlockAndReadRMS(0.1);
    }

    quantap_dsp_run_set_hold_dry(rig.run, 0);
    quantap_dsp_run_set_ab(rig.run, 1, 0);
    double rmsHoldWet = 0.0;
    for (int b = 0; b < 8; ++b) {
        rmsHoldWet = rig.pushBlockAndReadRMS(0.1);
    }

    quantap_dsp_run_set_hold_dry(rig.run, 1);
    double rmsHoldDry = 0.0;
    for (int b = 0; b < 8; ++b) {
        rmsHoldDry = rig.pushBlockAndReadRMS(0.1);
    }
    QUANTAP_NATIVE_EXPECT(rmsHoldWet > rmsHoldDry * 2.0);
}

void testProcessWordsInt32MinAndOddFrameSizes() {
    const int blockSizes[] = {1, 3, 7, 17};
    for (int frames : blockSizes) {
        dsp_native_test::TestDSPPipeline pipe;
        QUANTAP_NATIVE_EXPECT(pipe.arm(frames, 15, 1, kPCMRate48000, false));
        if (pipe.block == nullptr) {
            continue;
        }
        std::vector<int32_t> src(static_cast<size_t>(frames) * 2, INT32_MIN);
        std::vector<uint8_t> packed(static_cast<size_t>(frames) * 8, 0);
        float peakL = 0.f;
        float peakR = 0.f;
        quantap_dsp_block_process_words(pipe.block, src.data(), packed.data(), nullptr, 0, nullptr, &peakL, &peakR);
        QUANTAP_NATIVE_EXPECT(std::isfinite(peakL));
        QUANTAP_NATIVE_EXPECT(std::isfinite(peakR));
        for (double v : pipe.block->outL) {
            QUANTAP_NATIVE_EXPECT(std::isfinite(v));
        }
        for (double v : pipe.block->outR) {
            QUANTAP_NATIVE_EXPECT(std::isfinite(v));
        }
    }
}

void testPackHoldWordsPreserves32BitLSBs() {
    const int32_t src[4] = {0x12345678, -0x12345679, 0x00000001, INT32_MIN};
    uint8_t packed[16] = {};
    float pL = 0.0f;
    float pR = 0.0f;
    quantap_dsp_pack_hold_words(src, 2, 1, 32, packed, &pL, &pR);
    int32_t out[4] = {};
    std::memcpy(out, packed, sizeof(out));
    for (int i = 0; i < 4; ++i) {
        QUANTAP_NATIVE_EXPECT_EQ(out[i], src[i]);
    }
    QUANTAP_NATIVE_EXPECT(std::isfinite(pL) && pL > 0.0f);
    QUANTAP_NATIVE_EXPECT(std::isfinite(pR) && pR >= 0.99f);
}

void testReinschGoertzelLongFIRLowFrequencyHighRate() {
    std::vector<double> ir(65536, 0.0);
    ir[32768] = 0.5;
    const double db = quantap_tone_fir_magnitude_db(ir.data(), static_cast<int>(ir.size()), 10.0, 384000.0, 1.0);
    const double expected = 20.0 * std::log10(0.5);
    QUANTAP_NATIVE_EXPECT(std::abs(db - expected) <= 1e-6);
}

void testHoldArmedPrimesWithChromeMaskZeroAndRespectsLoudness() {
    ABRig rig(0.0, 0.0);
    if (rig.run == nullptr) return;
    quantap_dsp_run_set_chrome_wanted(rig.run, 0);
    dspRunSetHoldArmed(rig.run, 1);
    quantap_dsp_run_set_hold_delay(rig.run, 32);

    const uint32_t bytes = static_cast<uint32_t>(kABBlock * 8);
    const double twoPiOverRate = 2.0 * 3.14159265358979323846 * 100.0 / kABRate;
    for (int blk = 0; blk < 4; ++blk) {
        for (int i = 0; i < kABBlock; ++i) {
            const double s = 0.5 * std::sin(twoPiOverRate * static_cast<double>(rig.sample + static_cast<uint64_t>(i)));
            const int32_t v = static_cast<int32_t>(std::llround(s * 2147483647.0));
            rig.words[static_cast<size_t>(i) * 2] = v;
            rig.words[static_cast<size_t>(i) * 2 + 1] = v;
        }
        rig.sample += static_cast<uint64_t>(kABBlock);
        QUANTAP_NATIVE_EXPECT_EQ(rig.ingress.write(rig.words.data(), bytes), bytes);
        quantap_dsp_run_kick_ingress(&rig.ingress);
        const auto deadline = std::chrono::steady_clock::now() + kPollTimeout;
        while (rig.ingress.availableBytes() > 0 && std::chrono::steady_clock::now() < deadline) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        QUANTAP_NATIVE_EXPECT_EQ(rig.ingress.availableBytes(), size_t{0});
    }

    quantap_dsp_run_set_chrome_wanted(rig.run, 1);
    quantap_dsp_run_set_ab(rig.run, 1, 0);
    const double firstHoldRMS = rig.pushBlockAndReadRMS(0.5);
    QUANTAP_NATIVE_EXPECT(firstHoldRMS > 0.15);

    quantap_dsp_run_set_loudness(rig.run, quantap_loudness_code_make(1, 30.0, 100));
    quantap_dsp_run_set_hold_dry(rig.run, 1);
    double settledRMS = 0.0;
    for (int i = 0; i < 8; ++i) {
        settledRMS = rig.pushBlockAndReadRMS(0.5);
    }
    QUANTAP_NATIVE_EXPECT(settledRMS > 0.01);
    QUANTAP_NATIVE_EXPECT(settledRMS < 0.30);
}

void testLiveDitherPolicyUnshapedBelowFourX() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_last_stage_dither(1), quantapDitherModeHPTPDF);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_last_stage_dither(2), quantapDitherModeHPTPDF);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_last_stage_dither(4), quantapDitherModeHPTPDFShaped);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_last_stage_dither(8), quantapDitherModeHPTPDFShaped);
}

void testCompareBlockFollowsPublishedRate() {
    for (double from : kPCMRates) {
        for (double to : kPCMRates) {
            if (from == to) {
                continue;
            }
            dsp_native_test::TestDSPPipeline pipeA;
            dsp_native_test::TestDSPPipeline pipeB;
            QUANTAP_NATIVE_EXPECT(pipeA.arm(kABBlock, kABTaps, 1, from, false));
            QUANTAP_NATIVE_EXPECT(pipeB.arm(kABBlock, kABTaps, 1, from, false));
            if (pipeA.block == nullptr || pipeB.block == nullptr) {
                return;
            }
            LockFreePCMRingBuffer ingress{(size_t)kABBlock * 8u * 8u};
            LockFreePCMRingBuffer egress{(size_t)kABBlock * 8u * 8u};
            QuantapDSPRun* run = quantap_dsp_run_create();
            QUANTAP_NATIVE_EXPECT(run != nullptr);
            if (run == nullptr) return;
            quantap_dsp_run_set_bits(run, 32);
            quantap_dsp_run_set_transport(run, 8, 8);
            quantap_dsp_run_set_egress_lead(run, 0);
            quantap_dsp_run_set_chrome_wanted(run, 1);
            quantap_dsp_run_set_ingest(run, 1);
            quantap_dsp_run_start(run, pipeA.block, &ingress, &egress);
            quantap_dsp_run_set_compare_aligned(run, pipeB.block, 64, 64, kABBlock, 0);
            quantap_dsp_run_publish_rate(run, to, nullptr, 0, nullptr);
            int32_t words[kABBlock * 2] = {};
            QUANTAP_NATIVE_EXPECT_EQ(ingress.write(words, sizeof(words)), sizeof(words));
            quantap_dsp_run_kick_ingress(&ingress);
            const auto deadline = std::chrono::steady_clock::now() + kPollTimeout;
            int moved = 0;
            while (std::chrono::steady_clock::now() < deadline) {
                if (pipeA.block->publishedSampleRate.load(std::memory_order_acquire) == to &&
                    pipeB.block->publishedSampleRate.load(std::memory_order_acquire) == to) {
                    moved = 1;
                    break;
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            QUANTAP_NATIVE_EXPECT_EQ(moved, 1);
            QUANTAP_NATIVE_EXPECT_NEAR(pipeA.block->publishedSampleRate.load(std::memory_order_acquire), to);
            QUANTAP_NATIVE_EXPECT_NEAR(pipeB.block->publishedSampleRate.load(std::memory_order_acquire), to);
            quantap_dsp_run_destroy(run);
        }
    }
}

void testCompareChromeWaitsUntilPadAIsPrimed() {
    for (double rate : kPCMRates) {
        dsp_native_test::TestDSPPipeline pipeA;
        dsp_native_test::TestDSPPipeline pipeB;
        QUANTAP_NATIVE_EXPECT(pipeA.arm(kABBlock, kABTaps, 1, rate, false));
        QUANTAP_NATIVE_EXPECT(pipeB.arm(kABBlock, kABTaps, 1, rate, false));
        if (pipeA.block == nullptr || pipeB.block == nullptr) {
            return;
        }
        LockFreePCMRingBuffer ingress{(size_t)kABBlock * 8u * 8u};
        LockFreePCMRingBuffer egress{(size_t)kABBlock * 8u * 8u};
        QuantapDSPRun* run = quantap_dsp_run_create();
        QUANTAP_NATIVE_EXPECT(run != nullptr);
        if (run == nullptr) return;
        quantap_dsp_run_set_bits(run, 32);
        quantap_dsp_run_set_transport(run, 8, 8);
        quantap_dsp_run_set_egress_lead(run, 0);
        quantap_dsp_run_set_chrome_wanted(run, 1);
        quantap_dsp_run_set_chrome_mask(run, quantapDSPChromeMaskCompare);
        quantap_dsp_run_set_ingest(run, 1);
        quantap_dsp_run_start(run, pipeA.block, &ingress, &egress);
        const int padA = kABBlock + 32;
        quantap_dsp_run_set_compare_aligned(run, pipeB.block, padA, 0, kABBlock, 0);
        quantap_dsp_run_set_compare_chrome(run, 1);
        int32_t words[kABBlock * 2] = {};
        QUANTAP_NATIVE_EXPECT_EQ(ingress.write(words, sizeof(words)), sizeof(words));
        quantap_dsp_run_kick_ingress(&ingress);
        const auto firstDeadline = std::chrono::steady_clock::now() + kPollTimeout;
        int sawFirst = 0;
        while (std::chrono::steady_clock::now() < firstDeadline) {
            if (run->lastCompareFrames.load(std::memory_order_acquire) >= static_cast<uint64_t>(kABBlock)) {
                sawFirst = 1;
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        QUANTAP_NATIVE_EXPECT_EQ(sawFirst, 1);
        QuantapDSPChrome chrome{};
        QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_run_peek_compare_chrome(run, &chrome), 0);
        QUANTAP_NATIVE_EXPECT_EQ(ingress.write(words, sizeof(words)), sizeof(words));
        quantap_dsp_run_kick_ingress(&ingress);
        const auto primedDeadline = std::chrono::steady_clock::now() + kPollTimeout;
        int primed = 0;
        while (std::chrono::steady_clock::now() < primedDeadline) {
            if (quantap_dsp_run_peek_compare_chrome(run, &chrome) != 0) {
                primed = 1;
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        QUANTAP_NATIVE_EXPECT_EQ(primed, 1);
        quantap_dsp_run_destroy(run);
    }
}

void testComparePositiveGainBAppliedOncePreLimiter() {
    ABRig rig(0.0, 0.0);
    if (rig.run == nullptr || rig.pipeB.block == nullptr) return;
    quantap_dsp_run_set_compare_aligned(rig.run, rig.pipeB.block, 64, 64, kABBlock, 0);
    quantap_dsp_run_set_compare_gain(rig.run, 2.0);
    quantap_dsp_run_set_ab(rig.run, 0, 1);
    double rms = 0.0;
    for (int i = 0; i < 6; ++i) {
        rms = rig.pushBlockAndReadRMS(0.4);
    }
    // 0.4 * 2.0 = 0.8 peak -> 0.566 RMS; double-applied 4.0x would clip near 0.9+ RMS.
    QUANTAP_NATIVE_EXPECT(rms > 0.45 && rms < 0.65);
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(DSPABIsolationPolicyTests) {
    testCompareAlignedCrossfadeAndGainB();
    testHoldDryBypassesPEQOnHold();
    testProcessWordsInt32MinAndOddFrameSizes();
    testPackHoldWordsPreserves32BitLSBs();
    testReinschGoertzelLongFIRLowFrequencyHighRate();
    testHoldArmedPrimesWithChromeMaskZeroAndRespectsLoudness();
    testLiveDitherPolicyUnshapedBelowFourX();
    testComparePositiveGainBAppliedOncePreLimiter();
    testCompareBlockFollowsPublishedRate();
    testCompareChromeWaitsUntilPadAIsPrimed();
}
