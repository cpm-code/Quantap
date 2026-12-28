#include "AnalyserUtilityGatherBridge.h"
#include "AnalyserUtilityGatherBridgeInternal.hpp"
#include "SpectrumPolicyBridge.h"
#include "SpectrumPumpPublishBridge.h"

#include "NativeTestAssert.hpp"

#include <cmath>
#include <cstdint>
#include <vector>

namespace {

constexpr double kGrid = 1.0 / 8388608.0;
constexpr int kBlock = 512;

/// Time-encoded lockstep rings: Hold at s is s·L, DSP at t is floor((t - phase)/L)·L.
struct LockstepRings {
    QuantapSpectrumRing* tap = nullptr;
    QuantapSpectrumRing* hold = nullptr;
    QuantapSpectrumRing* dsp = nullptr;
    QuantapSpectrumRing* shaped = nullptr;
    double rate = kPCMRate44100;
    int L = 2;
    int phase = 0;
    uint64_t runClock = 0;
    std::vector<float> holdPCM;
    std::vector<double> dspL;
    std::vector<float> shapedPCM;

    LockstepRings(double fs, int mult, int peakPhase, uint64_t clock, int pipeCap, int holdCap)
        : rate(fs), L(mult), phase(peakPhase), runClock(clock) {
        tap = quantap_spectrum_ring_create(holdCap, 4096);
        hold = quantap_spectrum_ring_create(holdCap, 4096);
        dsp = quantap_spectrum_ring_create(pipeCap, 4096);
        shaped = quantap_spectrum_ring_create(pipeCap, 4096);
        for (QuantapSpectrumRing* r : {tap, hold, dsp, shaped}) quantap_spectrum_ring_set_armed(r, 1);
        holdPCM.resize(static_cast<size_t>(kBlock) * 2);
        dspL.resize(static_cast<size_t>(kBlock * L));
        shapedPCM.resize(static_cast<size_t>(kBlock * L) * 2);
    }
    ~LockstepRings() {
        for (QuantapSpectrumRing* r : {tap, hold, dsp, shaped}) quantap_spectrum_ring_destroy(r);
    }

    void block(bool drop, uint64_t holdDelay) {
        runClock += kBlock;
        if (drop) return;
        const uint64_t stamp = runClock - holdDelay;
        const uint64_t first = stamp - kBlock;
        for (int k = 0; k < kBlock; ++k) {
            const float v = static_cast<float>(static_cast<double>((first + k) * L) * kGrid);
            holdPCM[k * 2] = v;
            holdPCM[k * 2 + 1] = v;
        }
        for (int j = 0; j < kBlock * L; ++j) {
            const uint64_t t = first * L + static_cast<uint64_t>(j);
            const uint64_t z = ((t - static_cast<uint64_t>(phase)) / L) * L;
            dspL[j] = static_cast<double>(z) * kGrid;
            shapedPCM[j * 2] = static_cast<float>(dspL[j]);
            shapedPCM[j * 2 + 1] = static_cast<float>(dspL[j]);
        }
        quantap_spectrum_ring_write_interleaved(tap, holdPCM.data(), kBlock, rate, 0, 0);
        quantap_spectrum_ring_write_interleaved(hold, holdPCM.data(), kBlock, rate, 1, stamp);
        quantap_spectrum_ring_write_planar_double(dsp, dspL.data(), dspL.data(), kBlock * L, rate * L, 1, stamp);
        quantap_spectrum_ring_write_interleaved(shaped, shapedPCM.data(), kBlock * L, rate * L, 1, stamp);
    }

    QuantapSpectrumPumpUtilityTickIn tickIn(int peakIndex) const {
        QuantapSpectrumPumpUtilityTickIn in{};
        in.runsFFT = 1;
        in.sourceOutBits = 24;
        in.dspOn = 1;
        in.sessionMultiplier = L;
        in.peakIndex = peakIndex;
        in.holdOutputAligned = quantap_spectrum_ring_published_count(hold) > 0 ? 1 : 0;
        in.ringTap = tap;
        in.ringHold = hold;
        in.ringDSP = dsp;
        in.ringShaped = shaped;
        return in;
    }
};

bool hasJob(const QuantapSpectrumPumpUtilityTickOut& out, int job, int* frames) {
    for (int i = 0; i < out.hopCount; ++i) {
        if (out.hops[i].job == job) {
            if (frames != nullptr) *frames = out.hops[i].frames;
            return true;
        }
    }
    return false;
}

void testSixtySecondsOfTicksStayOnTheRingHead() {
    const double rates[] = {kPCMRate44100, kPCMRate48000, kPCMRate88200, kPCMRate96000, kPCMRate176400, kPCMRate192000};
    const int mults[] = {1, 2, 4, 8, 16};
    const uint64_t cap = static_cast<uint64_t>(quantap_spectrum_lrebin_feed_frames());
    for (double fs : rates) {
        for (int L : mults) {
            const double perTickSource = fs / 120.0;
            double sourceAcc = 0;
            uint64_t holdHead = 0;
            uint64_t last = 0;
            uint64_t lastTap = 0;
            int misses = 0;
            int lagFails = 0;
            for (int tick = 0; tick < 120 * 60; ++tick) {
                sourceAcc += perTickSource;
                QuantapSpectrumHopGatesIn in{};
                in.sessionMultiplier = L;
                in.tapFeedRate = fs;
                in.holdFeedRate = fs;
                if (L == 1) {
                    holdHead = static_cast<uint64_t>(sourceAcc);
                    in.tapPeek = holdHead;
                    in.lastTapSeq = lastTap;
                    QuantapSpectrumHopGatesOut out{};
                    quantap_spectrum_hop_gates_decide(&in, &out);
                    if (out.tapReady == 0) misses += 1;
                    lastTap = holdHead;
                    continue;
                }
                while (static_cast<double>(holdHead + kBlock) <= sourceAcc) holdHead += kBlock;
                const uint64_t pipeHead = holdHead * static_cast<uint64_t>(L);
                in.dspOn = 1;
                in.tapPeek = holdHead;
                in.holdPeek = holdHead;
                in.dspPeek = pipeHead;
                in.shapedPeek = pipeHead;
                in.dspRate = fs * L;
                in.shapedRate = fs * L;
                in.lastDSPSeq = last;
                in.lastShapedSeq = last;
                QuantapSpectrumHopGatesOut out{};
                quantap_spectrum_hop_gates_decide(&in, &out);
                if (out.hasDSPCursor != 0) {
                    QUANTAP_NATIVE_EXPECT_EQ(out.hasShapedCursor, 1);
                    QUANTAP_NATIVE_EXPECT_EQ(out.shapedCursor, out.dspCursor);
                    last = out.dspCursor;
                    const uint64_t holdEnd = quantap_spectrum_lrebin_hold_end_matching_pipe_lag(
                        holdHead, pipeHead, last, out.multiplier, 0);
                    QUANTAP_NATIVE_EXPECT_EQ(holdEnd * static_cast<uint64_t>(L), last);
                }
                if (last == 0) continue;
                const uint64_t lag = pipeHead - last;
                const uint64_t bound = static_cast<uint64_t>(out.dspHop) +
                                       static_cast<uint64_t>(std::ceil(perTickSource * L));
                if (lag >= bound || lag >= cap) lagFails += 1;
            }
            QUANTAP_NATIVE_EXPECT_EQ(misses, 0);
            QUANTAP_NATIVE_EXPECT_EQ(lagFails, 0);
        }
    }
}

void runSoloAlignCase(int L, int peakIndex) {
    const int phase = peakIndex % L;
    // Content is source·L·2^-23, so keep it under full scale for 3 s at L=16.
    const uint64_t clock = L >= 16 ? 88200 : 441000;
    LockstepRings rings(kPCMRate44100, L, phase, clock, 1 << 20, 1 << 17);
    QuantapSpectrumPumpContext* ctx = quantap_spectrum_pump_context_create();
    double sourceAcc = 0;
    uint64_t blocks = 0;
    int soloChecks = 0;
    int soloFails = 0;
    int stampFails = 0;
    for (int tick = 0; tick < 360; ++tick) {
        sourceAcc += kPCMRate44100 / 120.0;
        while (static_cast<double>((blocks + 1) * kBlock) <= sourceAcc) {
            const bool drop = blocks == 90 || blocks == 91 || blocks == 200;
            rings.block(drop, 1234);
            blocks += 1;
        }
        QuantapSpectrumPumpUtilityTickIn in = rings.tickIn(peakIndex);
        QuantapSpectrumPumpUtilityTickOut out{};
        quantap_spectrum_pump_context_utility_tick(ctx, &in, &out);
        int soloFrames = 0;
        if (!hasJob(out, quantapSpectrumGatherJobSolo, &soloFrames)) continue;
        soloChecks += 1;
        const float* solo = quantap_spectrum_pump_context_utility_scratch(ctx, quantapSpectrumGatherScratchSolo);
        // Dropped chrome block leaves Hold missing `phase` samples that the FIR saw.
        int bad = 0;
        for (int i = 0; solo != nullptr && i < soloFrames * 2; ++i) {
            if (std::fabs(solo[i]) > 1e-12f) bad += 1;
        }
        if (solo == nullptr || bad > 2 * 2 * phase) soloFails += 1;
        const uint64_t dspStamp = quantap_spectrum_ring_source_cursor(rings.dsp, out.lastDSPSeq);
        if (quantap_spectrum_ring_source_cursor(rings.hold, out.lastHoldSeq) != dspStamp ||
            out.tapSeq != out.lastHoldSeq) {
            stampFails += 1;
        }
    }
    QUANTAP_NATIVE_EXPECT(soloChecks > 100);
    QUANTAP_NATIVE_EXPECT_EQ(soloFails, 0);
    QUANTAP_NATIVE_EXPECT_EQ(stampFails, 0);
    const float* dsp = quantap_spectrum_pump_context_utility_scratch(ctx, quantapSpectrumGatherScratchDSPNative);
    const bool dspLive = dsp != nullptr && dsp[0] > 0.0f;
    QUANTAP_NATIVE_EXPECT(dspLive);
    quantap_spectrum_pump_context_destroy(ctx);
}

void testLateArmAndDroppedBlocksKeepSoloOnTheDelta() {
    runSoloAlignCase(2, 4);
    runSoloAlignCase(2, 5);
    runSoloAlignCase(4, 6);
    runSoloAlignCase(8, 11);
    runSoloAlignCase(16, 21);
}

void testRingOverrunResetsAllLanesTogether() {
    LockstepRings rings(kPCMRate44100, 2, 0, 1000, 1 << 18, 1 << 17);
    for (int b = 0; b < 300; ++b) rings.block(false, 100);
    SpectrumPumpGatherState state;
    for (auto& s : state.scratch) s.assign(static_cast<size_t>(quantapSpectrumGatherMaxScratchFloats), 0.f);
    state.lastTapSeq = 7;
    state.lastDSPSeq = 9;
    state.lastShapedSeq = 9;
    state.lastHoldSeq = 4;
    state.lastSoloSeq = 9;
    state.lastZOHFrames = 64;
    state.lastDSPNativeFrames = 64;

    SpectrumPumpGather::HopGates gates;
    gates.dspOn = 1;
    gates.shapedFeed = rings.shaped;
    gates.decide.shapedReady = 1;
    gates.decide.hasShapedCursor = 1;
    gates.decide.shapedCursor = 100;
    gates.decide.shapedPlan = quantap_spectrum_usage_resolve(88200.0);
    gates.decide.multiplier = 1;
    SpectrumPumpGather::HopBuild build;
    SpectrumPumpGather::appendShapedHop(gates, &state, &build);
    QUANTAP_NATIVE_EXPECT_EQ(build.overrun, 1);
    QUANTAP_NATIVE_EXPECT_EQ(build.hopCount, 0);
    QUANTAP_NATIVE_EXPECT_EQ(state.lastTapSeq, 0ull);
    QUANTAP_NATIVE_EXPECT_EQ(state.lastDSPSeq, 0ull);
    QUANTAP_NATIVE_EXPECT_EQ(state.lastShapedSeq, 0ull);
    QUANTAP_NATIVE_EXPECT_EQ(state.lastHoldSeq, 0ull);
    QUANTAP_NATIVE_EXPECT_EQ(state.lastSoloSeq, 0ull);
    QUANTAP_NATIVE_EXPECT_EQ(state.lastZOHFrames, 0);
    QUANTAP_NATIVE_EXPECT_EQ(state.lastDSPNativeFrames, 0);

    QuantapSpectrumPumpUtilityTickIn in = rings.tickIn(0);
    SpectrumPumpGather::HopGates next{};
    QuantapSpectrumHopGatesOut decided{};
    QUANTAP_NATIVE_EXPECT(SpectrumPumpGather::hopGatesDecide(&in, &state, &next, &decided) != 0);
    SpectrumPumpGather::HopBuild again;
    SpectrumPumpGather::appendShapedHop(next, &state, &again);
    SpectrumPumpGather::appendDSPHop(next, &state, &again);
    SpectrumPumpGather::appendTapHop(next, &state, &again);
    SpectrumPumpGather::appendHoldHop(next, &state, &again);
    QUANTAP_NATIVE_EXPECT_EQ(again.overrun, 0);
    QUANTAP_NATIVE_EXPECT_EQ(state.lastDSPSeq, quantap_spectrum_ring_published_count(rings.dsp));
    QUANTAP_NATIVE_EXPECT_EQ(state.lastShapedSeq, state.lastDSPSeq);
    QUANTAP_NATIVE_EXPECT_EQ(state.lastHoldSeq * 2, state.lastDSPSeq);
    QUANTAP_NATIVE_EXPECT_EQ(again.tapSeq, state.lastHoldSeq);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_spectrum_ring_source_cursor(rings.hold, state.lastHoldSeq),
        quantap_spectrum_ring_source_cursor(rings.dsp, state.lastDSPSeq));
}

void testDSPOffSourceStaysOnNewestTap() {
    QuantapSpectrumRing* tap = quantap_spectrum_ring_create(1 << 17, 4096);
    quantap_spectrum_ring_set_armed(tap, 1);
    std::vector<float> pcm(static_cast<size_t>(4096) * 2, 0.25f);
    QuantapSpectrumPumpContext* ctx = quantap_spectrum_pump_context_create();
    for (int tick = 0; tick < 24; ++tick) {
        quantap_spectrum_ring_write_interleaved(tap, pcm.data(), tick == 0 ? 4096 : 367, kPCMRate44100, 0, 0);
        for (int k = 0; tick == 0 && k < 9; ++k) {
            quantap_spectrum_ring_write_interleaved(tap, pcm.data(), 4096, kPCMRate44100, 0, 0);
        }
        QuantapSpectrumPumpUtilityTickIn in{};
        in.runsFFT = 1;
        in.sourceOutBits = 24;
        in.sessionMultiplier = 1;
        in.ringTap = tap;
        QuantapSpectrumPumpUtilityTickOut out{};
        quantap_spectrum_pump_context_utility_tick(ctx, &in, &out);
        int frames = 0;
        QUANTAP_NATIVE_EXPECT(hasJob(out, quantapSpectrumGatherJobTap, &frames));
        QUANTAP_NATIVE_EXPECT_EQ(frames, 32768);
        QUANTAP_NATIVE_EXPECT_EQ(out.tapSeq, quantap_spectrum_ring_published_count(tap));
    }
    quantap_spectrum_pump_context_destroy(ctx);
    quantap_spectrum_ring_destroy(tap);
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(AnalyserTimingAlignPolicyTests) {
    testSixtySecondsOfTicksStayOnTheRingHead();
    testLateArmAndDroppedBlocksKeepSoloOnTheDelta();
    testRingOverrunResetsAllLanesTogether();
    testDSPOffSourceStaysOnNewestTap();
}
