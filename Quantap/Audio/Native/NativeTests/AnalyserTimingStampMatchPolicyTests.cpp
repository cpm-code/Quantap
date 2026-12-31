#include "AnalyserUtilityGatherBridge.h"
#include "AnalyserUtilityGatherBridgeInternal.hpp"
#include "SpectrumPolicyBridge.h"
#include "SpectrumPumpPublishBridge.h"
#include "NativeTestAssert.hpp"
#include <cstdint>
#include <vector>
#include "DSPToneEQ.h"
#include <cmath>
#include "AudioDeadlinePolicy.h"
#include "HuntPackFormat.h"
#include <cstdio>
#include <cstring>

namespace sub_0 {
namespace {

constexpr int kBlock = 512;
constexpr double kRate = kPCMRate44100;
constexpr int kL = 2;
constexpr uint64_t kHoldDelay = 1234;

/// All lanes stamp each block with the same source end; any lane may drop.
struct Lanes {
    QuantapSpectrumRing* tap = quantap_spectrum_ring_create(1 << 17, 4096);
    QuantapSpectrumRing* hold = quantap_spectrum_ring_create(1 << 17, 4096);
    QuantapSpectrumRing* dsp = quantap_spectrum_ring_create(1 << 19, 4096);
    QuantapSpectrumRing* shaped = quantap_spectrum_ring_create(1 << 19, 4096);
    QuantapSpectrumRing* dspB = quantap_spectrum_ring_create(1 << 19, 4096);
    uint64_t runClock = 441000;
    std::vector<float> holdPCM = std::vector<float>(static_cast<size_t>(kBlock) * 2, 0.1f);
    std::vector<double> pipe = std::vector<double>(static_cast<size_t>(kBlock) * kL, 0.1);
    std::vector<float> pipePCM = std::vector<float>(static_cast<size_t>(kBlock) * kL * 2, 0.1f);

    Lanes() {
        for (QuantapSpectrumRing* r : {tap, hold, dsp, shaped, dspB}) quantap_spectrum_ring_set_armed(r, 1);
    }
    ~Lanes() {
        for (QuantapSpectrumRing* r : {tap, hold, dsp, shaped, dspB}) quantap_spectrum_ring_destroy(r);
    }
    Lanes(const Lanes&) = delete;
    Lanes& operator=(const Lanes&) = delete;

    void block(bool writeA, bool writeHold, bool writeB) {
        runClock += kBlock;
        const uint64_t stamp = runClock - kHoldDelay;
        const int n = kBlock * kL;
        quantap_spectrum_ring_write_interleaved(tap, holdPCM.data(), kBlock, kRate, 0, 0);
        if (writeHold) quantap_spectrum_ring_write_interleaved(hold, holdPCM.data(), kBlock, kRate, 1, stamp);
        if (writeA) {
            quantap_spectrum_ring_write_planar_double(dsp, pipe.data(), pipe.data(), n, kRate * kL, 1, stamp);
            quantap_spectrum_ring_write_interleaved(shaped, pipePCM.data(), n, kRate * kL, 1, stamp);
        }
        if (writeB) quantap_spectrum_ring_write_planar_double(dspB, pipe.data(), pipe.data(), n, kRate * kL, 1, stamp);
    }

    QuantapSpectrumPumpUtilityTickIn tickIn(int dspOn) const {
        QuantapSpectrumPumpUtilityTickIn in{};
        in.runsFFT = 1;
        in.sourceOutBits = 24;
        in.dspOn = dspOn;
        in.sessionMultiplier = dspOn != 0 ? kL : 1;
        in.pipeCompare = dspOn;
        in.compareReady = dspOn;
        in.holdOutputAligned = dspOn != 0 && quantap_spectrum_ring_published_count(hold) > 0 ? 1 : 0;
        in.ringTap = tap;
        in.ringHold = hold;
        in.ringDSP = dsp;
        in.ringDSPB = dspB;
        in.ringShaped = shaped;
        return in;
    }
};

bool hasJob(const QuantapSpectrumPumpUtilityTickOut& out, int job) {
    for (int i = 0; i < out.hopCount; ++i) {
        if (out.hops[i].job == job) return true;
    }
    return false;
}

template <typename Plan, typename Check>
void runTicks(Lanes& lanes, QuantapSpectrumPumpContext* ctx, int ticks, int dspOn, Plan&& plan, Check&& check) {
    double sourceAcc = 0;
    uint64_t blocks = 0;
    for (int tick = 0; tick < ticks; ++tick) {
        sourceAcc += kRate / 120.0;
        while (static_cast<double>((blocks + 1) * kBlock) <= sourceAcc) {
            plan(lanes, blocks);
            blocks += 1;
        }
        QuantapSpectrumPumpUtilityTickIn in = lanes.tickIn(dspOn);
        QuantapSpectrumPumpUtilityTickOut out{};
        quantap_spectrum_pump_context_utility_tick(ctx, &in, &out);
        check(out, tick);
    }
}

void testCompareBEndsOnTheDSPStamp() {
    Lanes lanes;
    QuantapSpectrumPumpContext* ctx = quantap_spectrum_pump_context_create();
    int bHops = 0;
    int aHops = 0;
    int stampFails = 0;
    runTicks(
        lanes, ctx, 360, 1,
        [](Lanes& l, uint64_t b) {
            const bool a = b != 200;
            l.block(a, a, b >= 50 && b != 120 && b != 121);
        },
        [&](const QuantapSpectrumPumpUtilityTickOut& out, int) {
            if (hasJob(out, quantapSpectrumGatherJobDSP)) aHops += 1;
            if (!hasJob(out, quantapSpectrumGatherJobCompare)) return;
            bHops += 1;
            if (quantap_spectrum_ring_source_cursor(lanes.dspB, out.lastDSPBSeq) !=
                quantap_spectrum_ring_source_cursor(lanes.dsp, out.lastDSPSeq)) {
                stampFails += 1;
            }
        });
    QUANTAP_NATIVE_EXPECT(bHops > 200);
    QUANTAP_NATIVE_EXPECT(bHops <= aHops);
    QUANTAP_NATIVE_EXPECT_EQ(stampFails, 0);
    SpectrumPumpGather::FeedEnd behind = SpectrumPumpGather::endOnPipeStamp(
        lanes.dspB, lanes.dsp, quantap_spectrum_ring_published_count(lanes.dsp) + 1, kL);
    QUANTAP_NATIVE_EXPECT_EQ(behind.skip, 1);
    quantap_spectrum_pump_context_destroy(ctx);
}

void testFrameClockUsesTheSourceStamp() {
    Lanes lanes;
    QuantapSpectrumPumpContext* ctx = quantap_spectrum_pump_context_create();
    int checks = 0;
    int fails = 0;
    runTicks(
        lanes, ctx, 240, 1, [](Lanes& l, uint64_t b) { l.block(b != 40, b != 40, false); },
        [&](const QuantapSpectrumPumpUtilityTickOut& out, int) {
            if (!hasJob(out, quantapSpectrumGatherJobTap)) return;
            checks += 1;
            const uint64_t stamp = quantap_spectrum_ring_source_cursor(lanes.hold, out.tapSeq);
            if (out.contentSourceFrames != stamp || out.contentSourceRate != kRate ||
                out.contentSourceFrames == out.tapSeq ||
                stamp != quantap_spectrum_ring_source_cursor(lanes.dsp, out.lastDSPSeq)) {
                fails += 1;
            }
        });
    QUANTAP_NATIVE_EXPECT(checks > 100);
    QUANTAP_NATIVE_EXPECT_EQ(fails, 0);

    SpectrumPumpGatherState state;
    for (auto& s : state.scratch) s.assign(static_cast<size_t>(quantapSpectrumGatherMaxScratchFloats), 0.f);
    QuantapSpectrumPumpUtilityTickIn in = lanes.tickIn(1);
    SpectrumPumpGather::HopGates gates{};
    QuantapSpectrumHopGatesOut decided{};
    QUANTAP_NATIVE_EXPECT(SpectrumPumpGather::hopGatesDecide(&in, &state, &gates, &decided) != 0);
    gates.decide.tapReady = 0;
    SpectrumPumpGather::HopBuild build;
    SpectrumPumpGather::appendShapedHop(gates, &state, &build);
    SpectrumPumpGather::appendDSPHop(gates, &state, &build);
    SpectrumPumpGather::appendTapHop(gates, &state, &build);
    QUANTAP_NATIVE_EXPECT_EQ(build.tapFrames, 0);
    QUANTAP_NATIVE_EXPECT_EQ(build.contentStamp, quantap_spectrum_ring_source_cursor(lanes.dsp, state.lastDSPSeq));
    QUANTAP_NATIVE_EXPECT_EQ(build.contentRate, kRate);
    quantap_spectrum_pump_context_destroy(ctx);

    Lanes off;
    QuantapSpectrumPumpContext* offCtx = quantap_spectrum_pump_context_create();
    int offChecks = 0;
    runTicks(
        off, offCtx, 60, 0, [](Lanes& l, uint64_t) { l.block(false, false, false); },
        [&](const QuantapSpectrumPumpUtilityTickOut& out, int) {
            if (!hasJob(out, quantapSpectrumGatherJobTap)) return;
            offChecks += 1;
            QUANTAP_NATIVE_EXPECT_EQ(out.contentSourceFrames, out.tapSeq);
            QUANTAP_NATIVE_EXPECT_EQ(out.contentSourceRate, kRate);
        });
    QUANTAP_NATIVE_EXPECT(offChecks > 10);
    quantap_spectrum_pump_context_destroy(offCtx);
}

void testColdStartShowsNoSourceUntilHoldIsLive() {
    Lanes lanes;
    QuantapSpectrumPumpContext* ctx = quantap_spectrum_pump_context_create();
    int coldSource = 0;
    int coldShaped = 0;
    int warmSource = 0;
    int warmFails = 0;
    runTicks(
        lanes, ctx, 240, 1, [](Lanes& l, uint64_t b) { l.block(true, b >= 60, false); },
        [&](const QuantapSpectrumPumpUtilityTickOut& out, int) {
            const bool holdLive = quantap_spectrum_ring_published_count(lanes.hold) > 0;
            if (!holdLive) {
                if (hasJob(out, quantapSpectrumGatherJobTap)) coldSource += 1;
                if (hasJob(out, quantapSpectrumGatherJobShaped)) coldShaped += 1;
                return;
            }
            if (!hasJob(out, quantapSpectrumGatherJobTap)) return;
            warmSource += 1;
            if (out.tapSeq != out.lastHoldSeq ||
                quantap_spectrum_ring_source_cursor(lanes.hold, out.tapSeq) !=
                    quantap_spectrum_ring_source_cursor(lanes.dsp, out.lastDSPSeq)) {
                warmFails += 1;
            }
        });
    QUANTAP_NATIVE_EXPECT(coldShaped > 10);
    QUANTAP_NATIVE_EXPECT_EQ(coldSource, 0);
    QUANTAP_NATIVE_EXPECT(warmSource > 50);
    QUANTAP_NATIVE_EXPECT_EQ(warmFails, 0);
    quantap_spectrum_pump_context_destroy(ctx);
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(AnalyserTimingStampMatchPolicyTests) {
    testCompareBEndsOnTheDSPStamp();
    testFrameClockUsesTheSourceStamp();
    testColdStartShowsNoSourceUntilHoldIsLive();
}

} // namespace sub_0

namespace sub_1 {
namespace {

constexpr int kBlock = 512;
constexpr double kRate = kPCMRate44100;
constexpr int kL = 2;
constexpr uint64_t kHoldDelay = 1234;
constexpr double kLowHz = 1000.0;
constexpr double kHighHz = 8000.0;

/// Hold gets delayed pre-PEQ TAP, Tone post-PEQ; both share DSP stamp.
struct ToneLanes {
    QuantapSpectrumRing* tap = quantap_spectrum_ring_create(1 << 17, 4096);
    QuantapSpectrumRing* hold = quantap_spectrum_ring_create(1 << 17, 4096);
    QuantapSpectrumRing* tone = quantap_spectrum_ring_create(1 << 17, 4096);
    QuantapSpectrumRing* dsp = quantap_spectrum_ring_create(1 << 19, 4096);
    QuantapSpectrumRing* shaped = quantap_spectrum_ring_create(1 << 19, 4096);
    uint64_t runClock = 441000;
    uint64_t sample = 0;
    QuantapToneSOSCoeff sos{1, 0, 0, 0, 0};
    double stateL[4] = {};
    double stateR[4] = {};
    std::vector<float> dry = std::vector<float>(static_cast<size_t>(kBlock) * 2, 0.f);
    std::vector<float> wet = std::vector<float>(static_cast<size_t>(kBlock) * 2, 0.f);
    std::vector<double> left = std::vector<double>(static_cast<size_t>(kBlock), 0.0);
    std::vector<double> right = std::vector<double>(static_cast<size_t>(kBlock), 0.0);
    std::vector<double> pipe = std::vector<double>(static_cast<size_t>(kBlock) * kL, 0.1);
    std::vector<float> pipePCM = std::vector<float>(static_cast<size_t>(kBlock) * kL * 2, 0.1f);

    explicit ToneLanes(double gainDb) {
        if (gainDb != 0.0) {
            QUANTAP_NATIVE_EXPECT_EQ(quantap_tone_sos_make(0, 0, 1, kLowHz, gainDb, 1.0, kRate, &sos), 1);
        }
        for (QuantapSpectrumRing* r : {tap, hold, tone, dsp, shaped}) quantap_spectrum_ring_set_armed(r, 1);
    }
    ~ToneLanes() {
        for (QuantapSpectrumRing* r : {tap, hold, tone, dsp, shaped}) quantap_spectrum_ring_destroy(r);
    }
    ToneLanes(const ToneLanes&) = delete;
    ToneLanes& operator=(const ToneLanes&) = delete;

    void block(bool peqOn) {
        for (int i = 0; i < kBlock; ++i) {
            const double t = static_cast<double>(sample + static_cast<uint64_t>(i)) / kRate;
            const double x = 0.25 * std::sin(2 * M_PI * kLowHz * t) + 0.25 * std::sin(2 * M_PI * kHighHz * t);
            dry[static_cast<size_t>(i) * 2] = static_cast<float>(x);
            dry[static_cast<size_t>(i) * 2 + 1] = static_cast<float>(x);
            left[static_cast<size_t>(i)] = x;
            right[static_cast<size_t>(i)] = x;
        }
        sample += kBlock;
        const double coeffs[5] = {sos.b0, sos.b1, sos.b2, sos.a1, sos.a2};
        quantap_dsp_tone_eq_process_sos(coeffs, 1, stateL, stateR, left.data(), right.data(), kBlock);
        for (int i = 0; i < kBlock; ++i) {
            wet[static_cast<size_t>(i) * 2] = static_cast<float>(left[static_cast<size_t>(i)]);
            wet[static_cast<size_t>(i) * 2 + 1] = static_cast<float>(right[static_cast<size_t>(i)]);
        }
        runClock += kBlock;
        const uint64_t stamp = runClock - kHoldDelay;
        const int n = kBlock * kL;
        quantap_spectrum_ring_write_interleaved(tap, dry.data(), kBlock, kRate, 0, 0);
        quantap_spectrum_ring_write_interleaved(hold, dry.data(), kBlock, kRate, 1, stamp);
        if (peqOn) quantap_spectrum_ring_write_interleaved(tone, wet.data(), kBlock, kRate, 1, stamp);
        quantap_spectrum_ring_write_planar_double(dsp, pipe.data(), pipe.data(), n, kRate * kL, 1, stamp);
        quantap_spectrum_ring_write_interleaved(shaped, pipePCM.data(), n, kRate * kL, 1, stamp);
    }

    QuantapSpectrumPumpUtilityTickIn tickIn() const {
        QuantapSpectrumPumpUtilityTickIn in{};
        in.runsFFT = 1;
        in.sourceOutBits = 24;
        in.dspOn = 1;
        in.sessionMultiplier = kL;
        in.holdOutputAligned = quantap_spectrum_ring_published_count(hold) > 0 ? 1 : 0;
        in.ringTap = tap;
        in.ringHold = hold;
        in.ringTone = tone;
        in.ringDSP = dsp;
        in.ringShaped = shaped;
        return in;
    }
};

const QuantapSpectrumGatherHop* findHop(const QuantapSpectrumPumpUtilityTickOut& out, int job) {
    for (int i = 0; i < out.hopCount; ++i) {
        if (out.hops[i].job == job) return &out.hops[i];
    }
    return nullptr;
}

template <typename Plan, typename Check>
void runTicks(ToneLanes& lanes, QuantapSpectrumPumpContext* ctx, int ticks, Plan&& peqOn, Check&& check) {
    double sourceAcc = 0;
    uint64_t blocks = 0;
    for (int tick = 0; tick < ticks; ++tick) {
        sourceAcc += kRate / 120.0;
        while (static_cast<double>((blocks + 1) * kBlock) <= sourceAcc) {
            lanes.block(peqOn(blocks));
            blocks += 1;
        }
        QuantapSpectrumPumpUtilityTickIn in = lanes.tickIn();
        QuantapSpectrumPumpUtilityTickOut out{};
        quantap_spectrum_pump_context_utility_tick(ctx, &in, &out);
        check(out, tick);
    }
}

double toneAmplitude(const float* pcm, int frames, double hz) {
    return quantap::native_test::toneAmplitude(pcm, frames, hz, kRate);
}

void testToneEqualsSourceWhenTheCurveIsFlat() {
    ToneLanes lanes(0.0);
    QuantapSpectrumPumpContext* ctx = quantap_spectrum_pump_context_create();
    int sourceHops = 0;
    int toneHops = 0;
    int fails = 0;
    runTicks(
        lanes, ctx, 240, [](uint64_t) { return true; },
        [&](const QuantapSpectrumPumpUtilityTickOut& out, int) {
            const QuantapSpectrumGatherHop* src = findHop(out, quantapSpectrumGatherJobTap);
            const QuantapSpectrumGatherHop* tone = findHop(out, quantapSpectrumGatherJobTone);
            if (src == nullptr) return;
            sourceHops += 1;
            if (tone == nullptr) return;
            toneHops += 1;
            const float* a = quantap_spectrum_pump_context_utility_scratch(ctx, src->scratchID);
            const float* b = quantap_spectrum_pump_context_utility_scratch(ctx, tone->scratchID);
            bool same = tone->frames == src->frames && tone->sampleRate == src->sampleRate &&
                        tone->fftSize == src->fftSize && a != nullptr && b != nullptr;
            for (int i = 0; same && i < src->frames * 2; ++i) same = a[i] == b[i];
            if (!same) fails += 1;
        });
    QUANTAP_NATIVE_EXPECT(sourceHops > 50);
    QUANTAP_NATIVE_EXPECT_EQ(toneHops, sourceHops);
    QUANTAP_NATIVE_EXPECT_EQ(fails, 0);
    quantap_spectrum_pump_context_destroy(ctx);
}

void testToneStampEqualsSourceStamp() {
    ToneLanes lanes(6.0);
    QuantapSpectrumPumpContext* ctx = quantap_spectrum_pump_context_create();
    int toneHops = 0;
    int stampFails = 0;
    int earlyTone = 0;
    uint64_t lastTone = 1;
    runTicks(
        lanes, ctx, 360, [](uint64_t b) { return b >= 40 && b < 200; },
        [&](const QuantapSpectrumPumpUtilityTickOut& out, int) {
            if (quantap_spectrum_ring_published_count(lanes.tone) == 0 && out.lastToneSeq != 0) earlyTone += 1;
            lastTone = out.lastToneSeq;
            if (findHop(out, quantapSpectrumGatherJobTone) == nullptr) return;
            toneHops += 1;
            if (quantap_spectrum_ring_source_cursor(lanes.tone, out.lastToneSeq) !=
                quantap_spectrum_ring_source_cursor(lanes.hold, out.tapSeq)) {
                stampFails += 1;
            }
        });
    QUANTAP_NATIVE_EXPECT(toneHops > 50);
    QUANTAP_NATIVE_EXPECT_EQ(stampFails, 0);
    QUANTAP_NATIVE_EXPECT_EQ(earlyTone, 0);
    QUANTAP_NATIVE_EXPECT_EQ(lastTone, uint64_t{0});
    quantap_spectrum_pump_context_destroy(ctx);
}

void testToneReflectsAKnownPEQGainAtItsCentre() {
    ToneLanes lanes(6.0);
    QuantapSpectrumPumpContext* ctx = quantap_spectrum_pump_context_create();
    const double wantLow = 20 * std::log10(quantap_tone_sos_coeff_magnitude(&lanes.sos, kLowHz, kRate));
    const double wantHigh = 20 * std::log10(quantap_tone_sos_coeff_magnitude(&lanes.sos, kHighHz, kRate));
    QUANTAP_NATIVE_EXPECT(std::fabs(wantLow - 6.0) < 0.01);
    int checks = 0;
    int fails = 0;
    runTicks(
        lanes, ctx, 240, [](uint64_t) { return true; },
        [&](const QuantapSpectrumPumpUtilityTickOut& out, int tick) {
            const QuantapSpectrumGatherHop* src = findHop(out, quantapSpectrumGatherJobTap);
            const QuantapSpectrumGatherHop* tone = findHop(out, quantapSpectrumGatherJobTone);
            if (tick < 60 || src == nullptr || tone == nullptr) return;
            checks += 1;
            const float* a = quantap_spectrum_pump_context_utility_scratch(ctx, src->scratchID);
            const float* b = quantap_spectrum_pump_context_utility_scratch(ctx, tone->scratchID);
            const double low = 20 * std::log10(toneAmplitude(b, tone->frames, kLowHz) /
                                               toneAmplitude(a, src->frames, kLowHz));
            const double high = 20 * std::log10(toneAmplitude(b, tone->frames, kHighHz) /
                                                toneAmplitude(a, src->frames, kHighHz));
            if (std::fabs(low - wantLow) > 0.1 || std::fabs(high - wantHigh) > 0.1) fails += 1;
        });
    QUANTAP_NATIVE_EXPECT(checks > 50);
    QUANTAP_NATIVE_EXPECT_EQ(fails, 0);
    quantap_spectrum_pump_context_destroy(ctx);
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(AnalyserTonePolicyTests) {
    testToneEqualsSourceWhenTheCurveIsFlat();
    testToneStampEqualsSourceStamp();
    testToneReflectsAKnownPEQGainAtItsCentre();
}

} // namespace sub_1

namespace sub_2 {
namespace {

void testStreamCapRateEveryBranch() {
    const double floorHz = quantap_pcm_min_rate();
    QUANTAP_NATIVE_EXPECT_NEAR_INCL(quantap_stream_cap_rate(kPCMRate44100, nullptr, 0), kPCMRate44100);
    double empty[1] = {};
    QUANTAP_NATIVE_EXPECT_NEAR_INCL(quantap_stream_cap_rate(kPCMRate44100, empty, 0), kPCMRate44100);
    const double subFloorList[] = {7999.0, kPCMRate48000};
    QUANTAP_NATIVE_EXPECT_NEAR_INCL(quantap_stream_cap_rate(kPCMRate44100, subFloorList, 2), kPCMRate48000);
    const double exactList[] = {floorHz, kPCMRate44100};
    QUANTAP_NATIVE_EXPECT_NEAR_INCL(quantap_stream_cap_rate(floorHz, exactList, 2), floorHz);
    const double notAboveList[] = {kPCMRate44100, kPCMRate48000, kPCMRate88200};
    QUANTAP_NATIVE_EXPECT_NEAR_INCL(quantap_stream_cap_rate(96000.0, notAboveList, 3), 88200.0);
    const double allAbove[] = {96000.0, 192000.0};
    QUANTAP_NATIVE_EXPECT_NEAR_INCL(quantap_stream_cap_rate(kPCMRate44100, allAbove, 2), 96000.0);
    const double nearExact[] = {kPCMRate44100, kPCMRate48000};
    QUANTAP_NATIVE_EXPECT_NEAR_INCL(quantap_stream_cap_rate(44100.4, nearExact, 2), kPCMRate44100);
    const double subFloorSource[] = {7999.0, kPCMRate48000};
    QUANTAP_NATIVE_EXPECT_NEAR_INCL(quantap_stream_cap_rate(7999.0, subFloorSource, 2), kPCMRate48000);
}

void testStreamCapDepthEveryBranch() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_stream_cap_depth(24, nullptr, 0), 24);
    int empty[1] = {};
    QUANTAP_NATIVE_EXPECT_EQ(quantap_stream_cap_depth(24, empty, 0), 24);
    const int allThree[] = {16, 24, 32};
    QUANTAP_NATIVE_EXPECT_EQ(quantap_stream_cap_depth(24, allThree, 3), 24);
    const int sixteenThirtyTwo[] = {16, 32};
    QUANTAP_NATIVE_EXPECT_EQ(quantap_stream_cap_depth(24, sixteenThirtyTwo, 2), 16);
    const int aboveSource[] = {24, 32};
    QUANTAP_NATIVE_EXPECT_EQ(quantap_stream_cap_depth(16, aboveSource, 2), 24);
    const int noThirtyTwo[] = {16, 24};
    QUANTAP_NATIVE_EXPECT_EQ(quantap_stream_cap_depth(32, noThirtyTwo, 2), 24);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_stream_cap_depth(33, noThirtyTwo, 2), 24);
    const int sixteenOnly[] = {16};
    QUANTAP_NATIVE_EXPECT_EQ(quantap_stream_cap_depth(16, sixteenOnly, 1), 16);
}

constexpr double kFallback = kPCMRate44100;

void testSanitizedRateEveryBranch() {
    const double floorHz = quantap_pcm_min_rate();
    QUANTAP_NATIVE_EXPECT_NEAR_INCL(quantap_sanitized_rate(0.0, kFallback), kFallback);
    QUANTAP_NATIVE_EXPECT_NEAR_INCL(quantap_sanitized_rate(7999.0, kFallback), kFallback);
    QUANTAP_NATIVE_EXPECT_NEAR_INCL(quantap_sanitized_rate(NAN, kFallback), kFallback);
    QUANTAP_NATIVE_EXPECT_NEAR_INCL(quantap_sanitized_rate(INFINITY, kFallback), kFallback);
    QUANTAP_NATIVE_EXPECT_NEAR_INCL(quantap_sanitized_rate(-INFINITY, kFallback), kFallback);
    QUANTAP_NATIVE_EXPECT_NEAR_INCL(quantap_sanitized_rate(floorHz, kFallback), floorHz);
    QUANTAP_NATIVE_EXPECT_NEAR_INCL(quantap_sanitized_rate(8000.0, kFallback), kFallback);
    QUANTAP_NATIVE_EXPECT_NEAR_INCL(quantap_sanitized_rate(8001.0, kFallback), kFallback);
    QUANTAP_NATIVE_EXPECT_NEAR_INCL(quantap_sanitized_rate(32000.0, kFallback), kFallback);
    const double usb[] = {
        kPCMRate44100,
        kPCMRate48000,
        88200.0,
        96000.0,
        176400.0,
        192000.0,
        352800.0,
        384000.0,
        705600.0,
        768000.0,
    };
    for (double rate : usb) {
        QUANTAP_NATIVE_EXPECT_NEAR_INCL(quantap_sanitized_rate(rate, kFallback), rate);
    }
}

void testDSPOutputPickerPolicy() {
    int out[2];
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_output_allowed(32, out, 2), 2);
    QUANTAP_NATIVE_EXPECT_EQ(out[0], 24);
    QUANTAP_NATIVE_EXPECT_EQ(out[1], 32);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_output_allowed(24, out, 2), 1);
    QUANTAP_NATIVE_EXPECT_EQ(out[0], 24);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_output_allowed(16, out, 2), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_output_following(32), 32);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_output_following(24), 24);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_output_following(16), 16);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_output_clamp(0, 32), 32);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_output_clamp(24, 32), 24);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_output_clamp(32, 32), 32);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_output_clamp(16, 32), 32);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_output_clamp(99, 24), 24);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_is_follow(0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_is_follow(24), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_is_enabled(0, 32), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_is_enabled(24, 32), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_is_enabled(32, 32), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_is_enabled(16, 32), 0);
    int picker[3];
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_picker_choices(32, picker, 3), 3);
    QUANTAP_NATIVE_EXPECT_EQ(picker[0], 0);
    QUANTAP_NATIVE_EXPECT_EQ(picker[1], 24);
    QUANTAP_NATIVE_EXPECT_EQ(picker[2], 32);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_picker_choices(16, picker, 3), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_live_emit_bits(1, 32), 24);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_live_emit_bits(0, 32), 32);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_live_emit_bits(0, 16), 16);
}

void testPackedDepthAndHopCode() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_packed_depth(16, 1, 1, 32, 24), 32);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_packed_content_depth(16, 1, 1, 32, 24), 24);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_packed_hop_code(16, 1, 1, 32, 24), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_packed_content_depth(16, 0, 1, 24, 32), 16);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sink_content_depth(16, 0, 1, 24, 32, 0), 24);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_packed_hop_code(16, 0, 1, 24, 32), 4);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sink_content_depth(16, 0, 0, 32, 32, 1), 32);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sink_content_depth(24, 0, 0, 32, 32, 1), 32);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sink_content_depth(16, 0, 1, 24, 32, 1), 24);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sink_content_depth(16, 0, 0, 24, 32, 1), 16);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_packed_content_depth(16, 0, 1, 32, 32), 16);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_pcm_width(33), 32);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_width(32), 24);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_stream_cap_depth(33, nullptr, 0), 32);
}

void testRemoteHTTPIdleChecksWireContentBits() {
    QuantapHuntPackFormatFactsLive saved{};
    const int had = quantap_hunt_pack_format_facts_copy(&saved);
    QuantapHuntPackFormatFactsLive facts{};
    facts.usesRemoteHTTP = 1;
    facts.remote.isUnknown = 0;
    facts.remote.pcmRateOpen = 0;
    facts.remote.rateCount = 4;
    facts.remote.rates[0] = kPCMRate44100;
    facts.remote.rates[1] = kPCMRate48000;
    facts.remote.rates[2] = kPCMRate88200;
    facts.remote.rates[3] = kPCMRate96000;
    facts.remote.depthCount = 2;
    facts.remote.depths[0] = 16;
    facts.remote.depths[1] = 24;
    facts.endpoint = facts.remote;

    QuantapHuntPackFormat music16{kPCMRate44100, 16, 2, 0};
    QuantapHuntPackRemoteHTTPIdleFacts out{};
    quantap_hunt_pack_remote_http_idle(&facts, &music16, &out);
    QUANTAP_NATIVE_EXPECT_EQ(out.acceptsPacked, 1);
    QUANTAP_NATIVE_EXPECT_EQ(out.packed.bitDepth, 16);

    facts.isUpsampling = 1;
    facts.upsampleMultiplier = 1;
    facts.liveDSPOutputBits = 24;
    QuantapHuntPackFormat music24{kPCMRate44100, 24, 2, 0};
    quantap_hunt_pack_remote_http_idle(&facts, &music24, &out);
    QUANTAP_NATIVE_EXPECT_EQ(out.acceptsPacked, 1);
    QUANTAP_NATIVE_EXPECT_EQ(out.packed.bitDepth, 24);

    facts.endpoint.isUnknown = 1;
    QuantapHuntPackFormat music192{kPCMRate192000, 24, 2, 0};
    quantap_hunt_pack_remote_http_idle(&facts, &music192, &out);
    QUANTAP_NATIVE_EXPECT_EQ(out.acceptsPacked, 0);
    QUANTAP_NATIVE_EXPECT_EQ(out.packed.bitDepth, 24);

    quantap_hunt_pack_format_facts_publish(had != 0 ? &saved : nullptr);
}

void testDACWirePickerPolicy() {
    const int advertised[] = {16, 24, 32};
    int allowed[4];
    const int allowedCount = quantap_dac_allowed(advertised, 3, 24, allowed, 4);
    QUANTAP_NATIVE_EXPECT(allowedCount > 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_following(24, advertised, 3), 24);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_following(24, advertised, 3), 24);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_clamp(24, advertised, 3, 24), 24);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_clamp(32, advertised, 3, 24), 32);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_clamp(16, advertised, 3, 24), 32);
    const int adv24_32[] = {24, 32};
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_clamp(16, adv24_32, 2, 24), 32);
    int picker[4];
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_picker_choices(advertised, 3, 24, picker, 4), 4);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_is_enabled(0, advertised, 3, 24), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_is_enabled(24, advertised, 3, 24), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_match_pipe(24, 24), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_drops_dsp32_to_24(24, 32, 1), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_tracks_dsp_output(24), 1);
}

void testStreamFormatMeasures() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_stream_bytes_per_frame(2, 16), 4);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_stream_bytes_per_frame(2, 24), 6);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_stream_bytes_per_frame(0, 7), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_stream_frames_per_second(kPCMRate44100), kPCMRate44100);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_stream_frames_per_second(NAN), kPCMRate44100);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_stream_rate_is_live(kPCMRate44100), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_stream_rate_is_live(quantap_pcm_min_rate()), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_stream_rate_is_live(44099.0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_stream_rate_is_live(NAN), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_stream_rate_is_live(INFINITY), 0);
    char mime[128] = {};
    quantap_stream_dlna_mime(16, kPCMRate44100, 2, mime, 128);
    QUANTAP_NATIVE_EXPECT(std::strcmp(mime, "audio/L16;rate=44100;channels=2") == 0);
}

void testPCMLiveRateOr() {
    QUANTAP_NATIVE_EXPECT(quantap_pcm_live_rate_or(kPCMRate48000, kPCMRate44100) == kPCMRate48000);
    QUANTAP_NATIVE_EXPECT(quantap_pcm_live_rate_or(0.0, kPCMRate44100) == kPCMRate44100);
    QUANTAP_NATIVE_EXPECT(quantap_pcm_live_rate_or(44099.0, kPCMRate48000) == kPCMRate48000);
    QUANTAP_NATIVE_EXPECT(quantap_pcm_live_rate_or(kPCMRate44100, kPCMRate48000) == kPCMRate44100);
    QUANTAP_NATIVE_EXPECT(quantap_dac_max_slice_frames() == 4096);
}

void testHeldSameRateKeepLiveBranches() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_held_same_rate_keep_live(kPCMRate44100, kPCMRate44100, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_held_same_rate_keep_live(7999.0, kPCMRate44100, 1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_held_same_rate_keep_live(kPCMRate44100, kPCMRate48000, 1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_held_same_rate_keep_live(kPCMRate44100, 44100.4, 1), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_held_same_rate_keep_live(96000.0, 96000.0, 1), 1);
}

void testMultiplierResolvedAutoAndManual() {
    const int legal[] = {1, 2, 4};
    QUANTAP_NATIVE_EXPECT_EQ(quantap_multiplier_resolved(0, legal, 3, 2), 4);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_multiplier_resolved(1, legal, 3, 2), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_multiplier_resolved(2, legal, 3, 2), 2);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_multiplier_resolved(8, legal, 3, 2), 4);
}

void testPCMRateGrid() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_pcm_rate_count(), 10);
    QUANTAP_NATIVE_EXPECT_NEAR_INCL(quantap_pcm_min_rate(), kPCMRate44100);
    QUANTAP_NATIVE_EXPECT_NEAR_INCL(quantap_pcm_max_rate(), 768000.0);
    QUANTAP_NATIVE_EXPECT_NEAR_INCL(quantap_pcm_rate_at(0), quantap_pcm_min_rate());
    QUANTAP_NATIVE_EXPECT_NEAR_INCL(quantap_pcm_rate_at(9), quantap_pcm_max_rate());
    QUANTAP_NATIVE_EXPECT_NEAR_INCL(quantap_pcm_rate_at(-1), 0.0);
    QUANTAP_NATIVE_EXPECT_NEAR_INCL(quantap_pcm_rate_at(10), 0.0);
    const double expect[] = {
        kPCMRate44100, kPCMRate48000, kPCMRate88200, kPCMRate96000, kPCMRate176400, kPCMRate192000,
        352800.0, 384000.0, 705600.0, 768000.0};
    for (int i = 0; i < 10; ++i) {
        QUANTAP_NATIVE_EXPECT_NEAR_INCL(quantap_pcm_rate_at(i), expect[i]);
    }
    QUANTAP_NATIVE_EXPECT_NEAR_INCL(quantap_sanitized_rate(768001.0, kPCMRate44100), kPCMRate44100);
    QUANTAP_NATIVE_EXPECT_NEAR_INCL(quantap_sanitized_rate(767999.0, kPCMRate44100), kPCMRate768000);
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(AudioDeadlineMicroPolicyTests) {
    testStreamCapRateEveryBranch();
    testStreamCapDepthEveryBranch();
    testSanitizedRateEveryBranch();
    testPCMRateGrid();
    testDSPOutputPickerPolicy();
    testPackedDepthAndHopCode();
    testRemoteHTTPIdleChecksWireContentBits();
    testDACWirePickerPolicy();
    testStreamFormatMeasures();
    testPCMLiveRateOr();
    testHeldSameRateKeepLiveBranches();
    testMultiplierResolvedAutoAndManual();
}

} // namespace sub_2
