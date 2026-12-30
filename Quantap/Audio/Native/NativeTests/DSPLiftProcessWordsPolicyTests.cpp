#include "DSPBlock.h"
#include "DSPBlockInternal.hpp"
#include "DSPBlockXInternal.h"
#include "DSPNativeBlockHelpers.hpp"
#include "DSPToneEQ.h"
#include "InterpolatorDSP.h"
#include "MusicPlayerInfoBridge.h"
#include "NativeTestAssert.hpp"
#include "TapPathInternal.hpp"
#include "TruePeakLimiter.hpp"

#include <atomic>
#include <cmath>
#include <string>
#include <thread>

namespace {

void testLiftI32MatchesDoubleOverTwo31() {
    const int32_t src[] = {
        1 << 16,
        (int32_t)((uint32_t)(uint16_t)(-2) << 16),
        3 << 8,
        (int32_t)((uint32_t)(int32_t)(-4) << 8),
    };
    double left[2] = {};
    double right[2] = {};
    quantap_dsp_lift_i32(src, left, right, 2);
    QUANTAP_NATIVE_EXPECT_DBL(left[0], 1.0 / 32768.0);
    QUANTAP_NATIVE_EXPECT_DBL(right[0], -(2.0 / 32768.0));
    QUANTAP_NATIVE_EXPECT_DBL(left[1], 3.0 / 8388608.0);
    QUANTAP_NATIVE_EXPECT_DBL(right[1], -(4.0 / 8388608.0));
}

void testProcessWordsMatchesInt24WidenOnSnappedFixture() {
    constexpr int kFrames = 256;
    constexpr int kTaps = 16384;
    constexpr int kMult = 2;
    dsp_native_test::TestDSPPipeline wordsPipe;
    dsp_native_test::TestDSPPipeline floatPipe;
    if (!wordsPipe.arm(kFrames, kTaps, kMult, kPCMRate44100, false) || !floatPipe.arm(kFrames, kTaps, kMult, kPCMRate44100, false)) {
        QUANTAP_NATIVE_EXPECT(false);
        return;
    }
    std::vector<float> src;
    std::vector<int32_t> words;
    dsp_native_test::wordsFromSineGrid(kFrames, src, words);
    std::vector<float> snapped;
    dsp_native_test::snappedFloatFromWords(words, kFrames, snapped);
    std::vector<uint8_t> packedWords((size_t)wordsPipe.packedBytes());
    std::vector<uint8_t> packedFloat((size_t)floatPipe.packedBytes());
    std::vector<float> toneWords((size_t)kFrames * 2);
    std::vector<float> toneFloat((size_t)kFrames * 2);
    float peakWL = 0;
    float peakWR = 0;
    float peakFL = 0;
    float peakFR = 0;
    quantap_dsp_block_process_words(
        wordsPipe.block,
        words.data(),
        packedWords.data(),
        toneWords.data(),
        0,
        nullptr,
        &peakWL,
        &peakWR);
    quantap_dsp_block_process(
        floatPipe.block,
        snapped.data(),
        packedFloat.data(),
        toneFloat.data(),
        2,
        0,
        nullptr,
        &peakFL,
        &peakFR);
    QUANTAP_NATIVE_EXPECT(packedWords == packedFloat);
    for (int i = 0; i < kFrames * 2; ++i) {
        QUANTAP_NATIVE_EXPECT_FLOAT5(toneWords[(size_t)i], toneFloat[(size_t)i]);
    }
}

void testProcessWordsToneTapAndNanosOnLiftPath() {
    constexpr int kFrames = 128;
    constexpr int kTaps = 16384;
    dsp_native_test::TestDSPPipeline pipe;
    if (!pipe.arm(kFrames, kTaps, 2, kPCMRate44100, false)) {
        QUANTAP_NATIVE_EXPECT(false);
        return;
    }
    std::vector<int32_t> words((size_t)kFrames * 2, (int32_t)std::llround(0.25 * dsp_native_test::kScale32));
    std::vector<uint8_t> packed((size_t)pipe.packedBytes());
    std::vector<float> toneTap((size_t)kFrames * 2);
    QuantapDSPNanos nanos{};
    quantap_dsp_block_process_words(pipe.block, words.data(), packed.data(), toneTap.data(), 1, &nanos, nullptr, nullptr);
    std::vector<float> snapped;
    dsp_native_test::snappedFloatFromWords(words, kFrames, snapped);
    QUANTAP_NATIVE_EXPECT_FLOAT5(toneTap[0], snapped[0]);
    QUANTAP_NATIVE_EXPECT(nanos.widen > 0);
    QUANTAP_NATIVE_EXPECT(nanos.pack > 0);
}

void testPartitionedInterpolatorMatchesSingleOLSEveryMultiplierBranch() {
    constexpr int kTaps = 4096;
    constexpr int kPartBlock = 64;
    constexpr int kFullBlock = 4096;
    std::vector<double> xin(kFullBlock);
    for (int i = 0; i < kFullBlock; ++i) {
        xin[(size_t)i] = 0.4 * std::sin(0.07 * (double)i) + 0.15 * std::cos(0.23 * (double)i);
    }
    for (int L : {1, 2, 3, 4, 8, 16}) {
        std::vector<double> kernel(kTaps, 0.0);
        for (int k = 0; k < kTaps; ++k) {
            const double x = (double)k - 0.5 * (double)(kTaps - 1);
            const double w = 0.5 * (1.0 - std::cos(2.0 * M_PI * (double)k / (double)(kTaps - 1)));
            const double s = std::fabs(x) < 1e-12 ? 1.0 : std::sin(M_PI * x / (double)L) / (M_PI * x / (double)L);
            kernel[(size_t)k] = s * w;
        }
        QuantapInterpolator* part = quantap_interpolator_create(kTaps, kPartBlock, L);
        QuantapInterpolator* ols = quantap_interpolator_create(kTaps, kFullBlock, L);
        QUANTAP_NATIVE_EXPECT(part != nullptr);
        QUANTAP_NATIVE_EXPECT(ols != nullptr);
        if (part != nullptr && ols != nullptr) {
            QUANTAP_NATIVE_EXPECT_EQ(quantap_interpolator_load_kernel(part, kernel.data(), kTaps), 1);
            QUANTAP_NATIVE_EXPECT_EQ(quantap_interpolator_load_kernel(ols, kernel.data(), kTaps), 1);
            std::vector<double> outPart((size_t)(kFullBlock * L), 0.0);
            std::vector<double> outOLS((size_t)(kFullBlock * L), 0.0);
            for (int b = 0; b < kFullBlock / kPartBlock; ++b) {
                quantap_interpolator_process(
                    part,
                    xin.data() + b * kPartBlock,
                    outPart.data() + (size_t)(b * kPartBlock * L));
            }
            quantap_interpolator_process(ols, xin.data(), outOLS.data());
            double maxErr = 0.0;
            for (size_t i = 0; i < outPart.size(); ++i) {
                maxErr = std::max(maxErr, std::fabs(outPart[i] - outOLS[i]));
            }
            QUANTAP_NATIVE_EXPECT(maxErr < 1e-12);
        }
        quantap_interpolator_destroy(part);
        quantap_interpolator_destroy(ols);
    }
}

void testWidenTapIntegerABLNeonAndPlayerInfoPairOverflow() {
    constexpr int frames = 11; // hits 8-wide, 4-wide, and scalar tail
    float dstL[frames]{};
    float dstR[frames]{};
    QuantapTapPathPlan plan{};
    plan.channels = 2;
    QUANTAP_NATIVE_EXPECT(!widenTapIntegerABLToPlanarFloatNeon(nullptr, plan, frames, dstL, dstR));

    // Interleaved int16 and 24-in-32 (low and high aligned); planar is in WidenTapIntegerABLPolicyTests
    std::vector<int16_t> i16((size_t)frames * 2);
    std::vector<int32_t> i32((size_t)frames * 2);
    for (int i = 0; i < frames; ++i) {
        i16[(size_t)i * 2] = (int16_t)(i * 1000 - 5000);
        i16[(size_t)i * 2 + 1] = (int16_t)(5000 - i * 1000);
        i32[(size_t)i * 2] = (i - 5) * 100000;
        i32[(size_t)i * 2 + 1] = (5 - i) * 100000;
    }
    AudioBufferList abl{};
    abl.mNumberBuffers = 1;
    abl.mBuffers[0].mNumberChannels = 2;
    abl.mBuffers[0].mData = i16.data();
    abl.mBuffers[0].mDataByteSize = (UInt32)(i16.size() * sizeof(int16_t));
    plan.planar = 0;
    plan.containerBytes = 2;
    plan.bits = 16;
    QUANTAP_NATIVE_EXPECT(widenTapIntegerABLToPlanarFloatNeon(&abl, plan, frames, dstL, dstR));
    QUANTAP_NATIVE_EXPECT_FLOAT6(dstL[0], -5000.f / 32768.f);
    QUANTAP_NATIVE_EXPECT_FLOAT6(dstR[frames - 1], -5000.f / 32768.f);

    abl.mBuffers[0].mData = i32.data();
    abl.mBuffers[0].mDataByteSize = (UInt32)(i32.size() * sizeof(int32_t));
    plan.containerBytes = 4;
    plan.bits = 24;
    plan.alignedHigh = 0;
    QUANTAP_NATIVE_EXPECT(widenTapIntegerABLToPlanarFloatNeon(&abl, plan, frames, dstL, dstR));
    QUANTAP_NATIVE_EXPECT_FLOAT6(dstL[0], -500000.f / 8388608.f);
    plan.alignedHigh = 1;
    QUANTAP_NATIVE_EXPECT(widenTapIntegerABLToPlanarFloatNeon(&abl, plan, frames, dstL, dstR));
    QUANTAP_NATIVE_EXPECT_FLOAT6(dstL[0], -500000.f / 2147483648.f);

    // MusicPlayerInfoBridge >64 pairs overflow + tight track-key cap
    std::string packed;
    for (int i = 0; i < 70; ++i) {
        std::string k = "Extra" + std::to_string(i);
        packed.append(k.c_str(), k.size() + 1);
        packed.append("v", 2);
    }
    constexpr char kTail[] =
        "Artist\0Pink Floyd\0Name\0Time\0Album\0DSOTM\0PersistentID\0ABC123\0Player State\0Playing\0Total Time\0"
        "293000\0";
    packed.append(kTail, sizeof(kTail) - 1);
    QuantapMusicPlayerInfo info{};
    quantap_music_player_info_fill_from_packed(packed.data(), (int)packed.size(), &info);
    QUANTAP_NATIVE_EXPECT_EQ(info.hasTrackKey, 1);
    QUANTAP_NATIVE_EXPECT_EQ(info.hasAlbum, 1);
    QUANTAP_NATIVE_EXPECT_EQ(info.hasPersistentID, 1);
    QUANTAP_NATIVE_EXPECT_EQ(info.playingCode, 1);
    QUANTAP_NATIVE_EXPECT_EQ(info.hasTotalTimeMs, 1);
    QUANTAP_NATIVE_EXPECT_EQ(info.totalTimeMs, (int64_t)293000);
    // Reject missing, negative, and >= 24h Total Time values
    {
        constexpr char kMissing[] = "Artist\0A\0Name\0B\0";
        QuantapMusicPlayerInfo bad{};
        quantap_music_player_info_fill_from_packed(kMissing, (int)(sizeof(kMissing) - 1), &bad);
        QUANTAP_NATIVE_EXPECT_EQ(bad.hasTotalTimeMs, 0);
        QUANTAP_NATIVE_EXPECT_EQ(bad.totalTimeMs, (int64_t)0);

        constexpr char kNeg[] = "Total Time\0-1000\0";
        quantap_music_player_info_fill_from_packed(kNeg, (int)(sizeof(kNeg) - 1), &bad);
        QUANTAP_NATIVE_EXPECT_EQ(bad.hasTotalTimeMs, 0);

        constexpr char kHuge[] = "Total Time\086400000\0";
        quantap_music_player_info_fill_from_packed(kHuge, (int)(sizeof(kHuge) - 1), &bad);
        QUANTAP_NATIVE_EXPECT_EQ(bad.hasTotalTimeMs, 0);
    }
    char tiny[4]{};
    QUANTAP_NATIVE_EXPECT_EQ(quantap_music_player_make_track_key("LongArtist", "LongTrack", tiny, 4), 0);
}

void testTruePeakLimiterUnityFastPathIsZeroULPBitIdenticalAtChunkSize() {
    TruePeakLimiter fast;
    TruePeakLimiter slow;
#if QUANTAP_TEST_HOOKS
    slow.setTestDisableUnityFastPath(true);
#endif
    constexpr double kRate = 96000.0;
    constexpr int kChunk = 1024;
    constexpr int kBlocks = 24;
    constexpr int kTotal = kChunk * kBlocks;
    fast.prepare(kRate, kChunk, 2);
    slow.prepare(kRate, kChunk, 2);
    fast.setCeilingDb(-0.1);
    slow.setCeilingDb(-0.1);
    std::vector<double> lA(kTotal);
    std::vector<double> rA(kTotal);
    for (int i = 0; i < kTotal; ++i) {
        // Quiet -> enters unity fast path -> hot transient at block 8 -> release -> re-enters unity fast path.
        const bool hot = (i >= 8 * kChunk && i < 8 * kChunk + 256);
        lA[(size_t)i] = hot ? 1.75 : 0.25 * std::sin(0.03 * (double)i);
        rA[(size_t)i] = hot ? -1.55 : 0.20 * std::cos(0.05 * (double)i);
    }
    std::vector<double> lB = lA;
    std::vector<double> rB = rA;
    fast.processPlanar(lA.data(), rA.data(), kTotal);
    slow.processPlanar(lB.data(), rB.data(), kTotal);
    QUANTAP_NATIVE_EXPECT(std::memcmp(lA.data(), lB.data(), (size_t)kTotal * sizeof(double)) == 0);
    QUANTAP_NATIVE_EXPECT(std::memcmp(rA.data(), rB.data(), (size_t)kTotal * sizeof(double)) == 0);
    QUANTAP_NATIVE_EXPECT_FLOAT6(fast.lastGain(), slow.lastGain());
    QUANTAP_NATIVE_EXPECT_FLOAT6(fast.truePeakIn(), slow.truePeakIn());
}

void testDestroyWaitsForChromeReader() {
    QuantapDSPRun* run = quantap_dsp_run_create();
    QUANTAP_NATIVE_EXPECT(run != nullptr);
    if (run == nullptr) return;
    quantap_dsp_run_retain(nullptr);
    quantap_dsp_run_release(nullptr);
    quantap_dsp_run_retain(run);
    std::atomic<int> phase{0};
    std::thread worker([&] {
        phase.store(1, std::memory_order_release);
        quantap_dsp_run_destroy(run);
        phase.store(2, std::memory_order_release);
    });
    while (phase.load(std::memory_order_acquire) == 0) {
        std::this_thread::yield();
    }
    for (int i = 0; i < 2000 && phase.load(std::memory_order_acquire) == 1; ++i) {
        std::this_thread::yield();
    }
    QUANTAP_NATIVE_EXPECT_EQ(phase.load(std::memory_order_acquire), 1);
    if (phase.load(std::memory_order_acquire) == 1) quantap_dsp_run_release(run);
    worker.join();
    QUANTAP_NATIVE_EXPECT_EQ(phase.load(std::memory_order_acquire), 2);
}

void testMeterTapAndCompareChromeFollowTheSpectrum() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_run_meter_tap_wanted(0, 0, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_run_meter_tap_wanted(1, 0, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_run_meter_tap_wanted(0, 1, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_run_meter_tap_wanted(0, 0, 1), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_run_meter_tap_wanted(0, 0, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_run_compare_chrome_due(0, 1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_run_compare_chrome_due(1, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_run_compare_chrome_due(1, 1), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_run_dry_lift_due(0, 0, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_run_dry_lift_due(1, 0, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_run_dry_lift_due(0, 1, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_run_dry_lift_due(1, 1, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_run_dry_lift_due(0, 0, 1), 1);
}

void testIngressKickWakesOnlyTheAsleepRun() {
    QuantapDSPRun* run = quantap_dsp_run_create();
    int ring = 0;
    int other = 0;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_run_test_asleep(nullptr), 0);
    quantap_dsp_run_test_bind_ingress_kick(run, &ring);
    quantap_dsp_run_test_set_asleep(run, 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_run_test_asleep(run), 1);
    quantap_dsp_run_test_set_asleep(run, 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_run_test_asleep(run), 0);
    quantap_dsp_run_test_set_asleep(run, 1);
    quantap_dsp_run_kick_ingress(&ring);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_run_test_wait_kick(run, 1000000), 1);
    quantap_dsp_run_test_set_asleep(run, 0);
    quantap_dsp_run_kick_ingress(&ring);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_run_test_wait_kick(run, 1000000), 0);
    quantap_dsp_run_test_set_asleep(run, 1);
    quantap_dsp_run_kick_ingress(&other);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_run_test_wait_kick(run, 1000000), 0);
    quantap_dsp_run_kick_ingress(nullptr);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_run_test_wait_kick(run, 1000000), 0);
    quantap_dsp_run_destroy(run);
}

void testIngressKickConcurrentDestroyIsSafe() {
    int ring = 0;
    std::atomic<bool> stop{false};
    std::thread kicker([&]() {
        while (!stop.load(std::memory_order_acquire)) {
            quantap_dsp_run_kick_ingress(&ring);
        }
    });
    for (int i = 0; i < 200; ++i) {
        QuantapDSPRun* run = quantap_dsp_run_create();
        quantap_dsp_run_test_set_asleep(run, 1);
        quantap_dsp_run_test_bind_ingress_kick(run, &ring);
        std::this_thread::yield();
        quantap_dsp_run_destroy(run);
    }
    stop.store(true, std::memory_order_release);
    kicker.join();
}

void testLinearPhaseWindowSidelobeDCBlockerNaNAndProcessDualNullOutA() {
    // 1. Linear-phase Kaiser beta=8.0 window sidelobe regression (stopband < -90 dB).
    const int taps = quantap_tone_graphic_tap_count_for_rate(-kPCMRate44100);
    std::vector<double> ir(static_cast<size_t>(taps), 0.0);
    const double hz[4] = {20.0, 10000.0, 10001.0, 22000.0};
    const double db[4] = {0.0, 0.0, -120.0, -120.0};
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tone_graphic_make(hz, db, 4, -kPCMRate44100, ir.data()), 1);
    // Measure stopband response at 16 kHz via DFT; Kaiser beta=8.0 achieves < -90 dB.
    const double omega = 2.0 * M_PI * 16000.0 / kPCMRate44100;
    double re = 0.0, im = 0.0;
    for (int i = 0; i < taps; ++i) {
        re += ir[static_cast<size_t>(i)] * std::cos(omega * static_cast<double>(i));
        im -= ir[static_cast<size_t>(i)] * std::sin(omega * static_cast<double>(i));
    }
    const double stopDb = 20.0 * std::log10(std::max(std::hypot(re, im), 1e-12));
    QUANTAP_NATIVE_EXPECT(stopDb < -90.0);

    // 2. DC blocker must recover cleanly after a transient NaN/Inf sample.
    QuantapDSPBlock b;
    b.sampleRate = kPCMRate44100;
    b.dcRate = kPCMRate44100;
    b.dcR = std::exp(-2.0 * M_PI * 3.0 / kPCMRate44100);
    b.dcNorm = 0.5 * (1.0 + b.dcR);
    double badL[4] = {NAN, 0.1, 0.2, 0.1};
    double badR[4] = {INFINITY, -0.1, -0.2, -0.1};
    dspBlockApplyDCBlockerRT(&b, badL, badR, 4);
    QUANTAP_NATIVE_EXPECT(std::isfinite(b.dcPrevInL) && std::isfinite(b.dcPrevOutL));
    QUANTAP_NATIVE_EXPECT(std::isfinite(b.dcPrevInR) && std::isfinite(b.dcPrevOutR));
    double goodL[8] = {0.2, 0.4, 0.2, 0.0, -0.2, -0.4, -0.2, 0.0};
    double goodR[8] = {-0.2, -0.4, -0.2, 0.0, 0.2, 0.4, 0.2, 0.0};
    dspBlockApplyDCBlockerRT(&b, goodL, goodR, 8);
    for (int i = 0; i < 8; ++i) {
        QUANTAP_NATIVE_EXPECT(std::isfinite(goodL[i]) && std::isfinite(goodR[i]));
    }
    QUANTAP_NATIVE_EXPECT(std::abs(goodL[1]) > 0.1);

    // 3. InterpolatorDSP::processDual(in, nullptr, outB) must not dereference null outA in partitioned mode.
    InterpolatorDSP interp(32768, 256, 2);
    std::vector<double> kernel(32768, 0.0);
    kernel[16384] = 2.0;
    QUANTAP_NATIVE_EXPECT(interp.loadKernel(kernel.data(), 32768));
    QUANTAP_NATIVE_EXPECT(interp.loadSecondKernel(kernel.data(), 32768));
    std::vector<double> inAudio(256, 0.25);
    std::vector<double> outB(512, 0.0);
    interp.processDual(inAudio.data(), nullptr, outB.data());
    QUANTAP_NATIVE_EXPECT(std::isfinite(outB[0]));
}

void testHoldGainMultiBlockRampAt768kHzAndNotWantHoldSeeding() {
    QuantapDSPRun* run = quantap_dsp_run_create();
    QUANTAP_NATIVE_EXPECT(run != nullptr);
    if (run == nullptr) return;
    QuantapDSPBlock b;
    b.blockFrames = 4096;
    b.multiplier = 1;
    b.outFrames = 4096;
    b.sampleRate = 768000.0;
    // Simulate mid-ramp live lane gain (outGain = 0.5, outGainTarget = 0.1).
    b.outGainL = 0.5;
    b.outGainR = 0.5;
    b.outGainTargetL = 0.1;
    b.outGainTargetR = 0.1;
    RunScratch scratch{};
    QUANTAP_NATIVE_EXPECT(scratch.carve(b.blockFrames, b.outFrames));

    const float* holdSrc = nullptr;
    const uint8_t* holdPtr = nullptr;
    int wantHold = 0;
    float pL = 0.0f, pR = 0.0f;

    // 1. When !wantHold, holdGainL/R must seed from current b->outGainL/R (0.5), NOT outGainTargetL/R (0.1).
    dspRunPrepareHold(run, &b, scratch, 0, 24, 1, false, false, 0, &holdSrc, &holdPtr, &wantHold, &pL, &pR);
    QUANTAP_NATIVE_EXPECT_EQ(wantHold, 0);
    QUANTAP_NATIVE_EXPECT_DBL(b.holdGainL, 0.5);
    QUANTAP_NATIVE_EXPECT_DBL(b.holdGainR, 0.5);

    // 2. When wantHold engages at 768 kHz (20 ms = 15360 frames across 4x 4096-frame blocks),
    // holdGain must advance linearly across blocks rather than snapping in block 1.
    auto runHoldBlock = [&]() {
        for (int i = 0; i < b.blockFrames * 2; ++i) {
            scratch.dryWords[i] = 0x20000000;
            scratch.dryHold[i] = 0.25f;
        }
        dspRunPrepareHold(run, &b, scratch, 0, 24, 1, true, false, 1, &holdSrc, &holdPtr, &wantHold, &pL, &pR);
    };
    runHoldBlock();
    QUANTAP_NATIVE_EXPECT_EQ(wantHold, 1);
    QUANTAP_NATIVE_EXPECT_EQ(b.holdGainRampLeft, 15360 - 4096);
    QUANTAP_NATIVE_EXPECT(b.holdGainL > 0.35 && b.holdGainL < 0.42);
    runHoldBlock();
    QUANTAP_NATIVE_EXPECT_EQ(b.holdGainRampLeft, 15360 - 8192);
    QUANTAP_NATIVE_EXPECT(b.holdGainL > 0.25 && b.holdGainL < 0.32);
    runHoldBlock();
    QUANTAP_NATIVE_EXPECT_EQ(b.holdGainRampLeft, 15360 - 12288);
    runHoldBlock();
    QUANTAP_NATIVE_EXPECT_EQ(b.holdGainRampLeft, 0);
    QUANTAP_NATIVE_EXPECT_DBL(b.holdGainL, 0.1);
    QUANTAP_NATIVE_EXPECT_DBL(b.holdGainR, 0.1);

    quantap_dsp_run_destroy(run);
}

void testHoldPreOutGainPeaksNeonDryAndFloat() {
    QuantapDSPRun* run = quantap_dsp_run_create();
    QUANTAP_NATIVE_EXPECT(run != nullptr);
    if (run == nullptr) return;
    QuantapDSPBlock b;
    // Non-multiple of 4 exercises both 4-wide NEON loop and scalar tail.
    b.blockFrames = 13;
    b.multiplier = 1;
    b.outFrames = 13;
    b.sampleRate = 48000.0;
    b.outGainL = 0.1;
    b.outGainR = 0.1;
    b.outGainTargetL = 0.1;
    b.outGainTargetR = 0.1;
    b.holdGainL = 0.1;
    b.holdGainR = 0.1;
    b.holdGainTargetL = 0.1;
    b.holdGainTargetR = 0.1;
    b.holdGainPrimed = 1;
    RunScratch scratch{};
    QUANTAP_NATIVE_EXPECT(scratch.carve(b.blockFrames, b.outFrames));

    const float* holdSrc = nullptr;
    const uint8_t* holdPtr = nullptr;
    int wantHold = 0;
    float pL = 0.0f, pR = 0.0f;

    // 1. Dry words path with INT32_MIN on L (in NEON body) and +0.5 FS on R (in scalar tail).
    std::fill(scratch.dryWords, scratch.dryWords + b.blockFrames * 2, 0);
    std::fill(scratch.dryHold, scratch.dryHold + b.blockFrames * 2, 0.0f);
    scratch.dryWords[2 * 2] = INT32_MIN;
    scratch.dryHold[2 * 2] = -1.0f;
    scratch.dryWords[12 * 2 + 1] = 0x40000000;
    scratch.dryHold[12 * 2 + 1] = 0.5f;
    dspRunPrepareHold(run, &b, scratch, 0, 32, 1, true, false, 1, &holdSrc, &holdPtr, &wantHold, &pL, &pR);
    QUANTAP_NATIVE_EXPECT_EQ(wantHold, 1);
    QUANTAP_NATIVE_EXPECT_FLOAT6(pL, 1.0f);
    QUANTAP_NATIVE_EXPECT_FLOAT6(pR, 0.5f);

    // 2. Float hold path (dryDue == 0) with negative peak on L (in tail) and positive peak on R (in NEON body).
    std::fill(scratch.holdFloat, scratch.holdFloat + b.blockFrames * 2, 0.0f);
    scratch.holdFloat[12 * 2] = -0.75f;
    scratch.holdFloat[3 * 2 + 1] = 0.25f;
    dspRunPrepareHold(run, &b, scratch, 0, 32, 0, true, false, 1, &holdSrc, &holdPtr, &wantHold, &pL, &pR);
    QUANTAP_NATIVE_EXPECT_EQ(wantHold, 1);
    QUANTAP_NATIVE_EXPECT_FLOAT6(pL, 0.75f);
    QUANTAP_NATIVE_EXPECT_FLOAT6(pR, 0.25f);

    // 3. Float hold path with NaN in NEON body must ignore NaN (vmaxnm) instead of pegging VU or skipping gain clamp.
    std::fill(scratch.holdFloat, scratch.holdFloat + b.blockFrames * 2, 0.0f);
    scratch.holdFloat[1 * 2] = std::numeric_limits<float>::quiet_NaN();
    scratch.holdFloat[2 * 2] = -0.4f;
    scratch.holdFloat[0 * 2 + 1] = 0.6f;
    dspRunPrepareHold(run, &b, scratch, 0, 32, 0, true, false, 1, &holdSrc, &holdPtr, &wantHold, &pL, &pR);
    QUANTAP_NATIVE_EXPECT_EQ(wantHold, 1);
    QUANTAP_NATIVE_EXPECT_FLOAT6(pL, 0.4f);
    QUANTAP_NATIVE_EXPECT_FLOAT6(pR, 0.6f);

    quantap_dsp_run_destroy(run);
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(DSPLiftProcessWordsPolicyTests) {
    testDestroyWaitsForChromeReader();
    testLiftI32MatchesDoubleOverTwo31();
    testProcessWordsMatchesInt24WidenOnSnappedFixture();
    testProcessWordsToneTapAndNanosOnLiftPath();
    testPartitionedInterpolatorMatchesSingleOLSEveryMultiplierBranch();
    testWidenTapIntegerABLNeonAndPlayerInfoPairOverflow();
    testTruePeakLimiterUnityFastPathIsZeroULPBitIdenticalAtChunkSize();
    testMeterTapAndCompareChromeFollowTheSpectrum();
    testIngressKickWakesOnlyTheAsleepRun();
    testIngressKickConcurrentDestroyIsSafe();
    testLinearPhaseWindowSidelobeDCBlockerNaNAndProcessDualNullOutA();
    testHoldGainMultiBlockRampAt768kHzAndNotWantHoldSeeding();
    testHoldPreOutGainPeaksNeonDryAndFloat();
}
