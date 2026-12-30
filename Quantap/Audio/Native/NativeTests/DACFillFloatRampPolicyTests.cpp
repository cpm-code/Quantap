#include "NativeTestAssert.hpp"
#include "DACDeadline.h"
#include "DACDeadlineInternal.hpp"
#include <AudioToolbox/AudioToolbox.h>
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <vector>
#include "DACQuitClose.h"
#include "ControlClock.hpp"
#include "ControlLoop.hpp"
#include "ControlTestHelpers.hpp"
#include "DACAUHALBridgeVolume.h"
#include "DACControl.h"
#include "PolicyTables.h"

namespace sub_0 {
namespace {

using quantap::native_test::bitsOf;

double clampGain(float g) {
    return std::isfinite(g) ? std::max(static_cast<double>(g), 0.0) : 0.0;
}

int32_t magOf(int32_t v) {
    if (v == INT32_MIN) return INT32_MAX;
    return v < 0 ? -v : v;
}

int32_t decode(const uint8_t* p, int bps) {
    if (bps <= 2) {
        const uint16_t u = (uint16_t)p[0] | ((uint16_t)p[1] << 8);
        return (int32_t)(int16_t)u;
    }
    if (bps >= 4) {
        const uint32_t u = (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
        return (int32_t)u;
    }
    const int32_t v = (int32_t)p[0] | ((int32_t)p[1] << 8) | ((int32_t)p[2] << 16);
    return (v << 8) >> 8;
}

void putWord(uint8_t* p, int bps, int32_t w) {
    const uint32_t u = (uint32_t)w;
    p[0] = (uint8_t)u;
    if (bps > 1) p[1] = (uint8_t)(u >> 8);
    if (bps > 2) p[2] = (uint8_t)(u >> 16);
    if (bps > 3) p[3] = (uint8_t)(u >> 24);
}

int32_t pattern(int bps, int i) {
    if (bps == 2) {
        const int32_t w[] = {0, 1, -1, 32767, -32768, 1000, -1000, 42};
        return w[i & 7];
    }
    if (bps == 3) {
        const int32_t w[] = {0, 1, -1, 8388607, -8388608, 0x123456, -2, 42};
        return w[i & 7];
    }
    const int32_t w[] = {0, 1, -1, INT32_MAX, INT32_MIN, 0x12345600, 1000, -42};
    return w[i & 7];
}

float peakOf(int32_t mag, int bps) {
    const int bits = 8 * std::max(std::min(bps, 4), 2);
    const double fs = std::ldexp(1.0, bits - 1);
    return (float)((double)mag / fs);
}

void expectFill(bool planar, int pipeCh, int outCh, int bps, int frames, int gotFrames, float gain, float gainEnd) {
    const int n = std::max(frames, 0);
    const int got = std::min(std::max(gotFrames, 0), n);
    const int ch = std::max(pipeCh, 1);
    const double from = clampGain(gain);
    const double to = clampGain(gainEnd);
    const bool mute = from <= 0.0 && to <= 0.0;
    const double inv = 1.0 / std::ldexp(1.0, 8 * bps - 1);
    std::vector<uint8_t> packed((size_t)std::max(got, 1) * (size_t)std::max(ch, 2) * (size_t)bps, 0);
    for (int i = 0; i < got; i++) {
        for (int c = 0; c < ch; c++) {
            putWord(packed.data() + ((size_t)i * (size_t)ch + (size_t)c) * (size_t)bps, bps, pattern(bps, i + c * 3));
        }
    }
    const int outCount = planar ? n : n * std::max(outCh, 1);
    std::vector<float> left((size_t)n + 1, 0);
    std::vector<float> right((size_t)n + 1, 0);
    std::vector<float> inter((size_t)outCount + 1, 0);
    std::memset(left.data(), 0xA5, left.size() * sizeof(float));
    std::memset(right.data(), 0xA5, right.size() * sizeof(float));
    std::memset(inter.data(), 0xA5, inter.size() * sizeof(float));
    struct {
        AudioBufferList list;
        AudioBuffer second;
    } abl{};
    static_assert(offsetof(decltype(abl), second) == offsetof(AudioBufferList, mBuffers) + sizeof(AudioBuffer));
    if (planar) {
        abl.list.mNumberBuffers = 2;
        abl.list.mBuffers[0] = {1, (UInt32)(n * sizeof(float)), left.data()};
        abl.second = {1, (UInt32)(n * sizeof(float)), right.data()};
    } else {
        abl.list.mNumberBuffers = 1;
        abl.list.mBuffers[0] = {(UInt32)std::max(outCh, 1), (UInt32)(outCount * sizeof(float)), inter.data()};
    }
    const QuantapDACFillPeaks peaks = quantap_dac_fill_float(
        &abl.list, packed.data(), frames, gotFrames, bps, pipeCh, gain, gainEnd);
    int32_t maxL = 0;
    int32_t maxR = 0;
    const int peakCh = mute ? 2 : ch;
    for (int i = 0; i < got; i++) {
        const int32_t l = decode(packed.data() + ((size_t)i * (size_t)peakCh) * (size_t)bps, bps);
        const int32_t r = mute || ch > 1
                              ? decode(packed.data() + ((size_t)i * (size_t)peakCh + 1) * (size_t)bps, bps)
                              : l;
        maxL = std::max(maxL, magOf(l));
        maxR = std::max(maxR, magOf(r));
    }
    QUANTAP_NATIVE_EXPECT_EQ(bitsOf(peaks.peakL), bitsOf(peakOf(maxL, bps)));
    QUANTAP_NATIVE_EXPECT_EQ(bitsOf(peaks.peakR), bitsOf(peakOf(maxR, bps)));
    const uint32_t poison = bitsOf(left[(size_t)n]);
    QUANTAP_NATIVE_EXPECT_EQ(poison, 0xA5A5A5A5u);
    if (!planar) {
        QUANTAP_NATIVE_EXPECT_EQ(bitsOf(inter[(size_t)outCount]), 0xA5A5A5A5u);
    } else {
        QUANTAP_NATIVE_EXPECT_EQ(bitsOf(right[(size_t)n]), 0xA5A5A5A5u);
    }
    for (int i = 0; i < n; i++) {
        float wantL = 0;
        float wantR = 0;
        if (!mute && i < got) {
            const int32_t l = decode(packed.data() + ((size_t)i * (size_t)ch) * (size_t)bps, bps);
            const int32_t r = ch > 1 ? decode(packed.data() + ((size_t)i * (size_t)ch + 1) * (size_t)bps, bps) : l;
            const double s = quantap_dac_gain_at(from, to, n, i) * inv;
            wantL = (float)((double)l * s);
            wantR = (float)((double)r * s);
        }
        if (planar) {
            QUANTAP_NATIVE_EXPECT_EQ(bitsOf(left[(size_t)i]), bitsOf(wantL));
            QUANTAP_NATIVE_EXPECT_EQ(bitsOf(right[(size_t)i]), bitsOf(wantR));
        } else {
            float* frame = inter.data() + (size_t)i * (size_t)std::max(outCh, 1);
            QUANTAP_NATIVE_EXPECT_EQ(bitsOf(frame[0]), bitsOf(wantL));
            if (outCh >= 2) QUANTAP_NATIVE_EXPECT_EQ(bitsOf(frame[1]), bitsOf(wantR));
            for (int c = 2; c < outCh; c++) QUANTAP_NATIVE_EXPECT_EQ(bitsOf(frame[c]), bitsOf(0.f));
        }
    }
}

void testRampLayoutsMatchTheScalarGain() {
    const int counts[] = {1, 3, 5, 6, 8};
    const int depths[] = {2, 3, 4};
    const float ends[][2] = {{1.f, 0.f}, {0.2f, 1.5f}, {0.5f, 0.5f}, {1.f, -1.f}};
    for (int bps : depths) {
        for (int n : counts) {
            for (const auto& g : ends) {
                expectFill(true, 2, 2, bps, n, n, g[0], g[1]);
                expectFill(false, 2, 2, bps, n, n, g[0], g[1]);
                expectFill(true, 1, 1, bps, n, n, g[0], g[1]);
                expectFill(false, 1, 1, bps, n, n, g[0], g[1]);
                expectFill(false, 1, 2, bps, n, n, g[0], g[1]);
            }
        }
    }
    expectFill(true, 2, 2, 4, 5, 2, 1.f, 0.25f);
    expectFill(false, 2, 2, 3, 8, 3, 0.f, 1.f);
    expectFill(false, 3, 2, 4, 4, 4, 1.f, 0.f);
    expectFill(false, 2, 4, 2, 4, 4, 0.75f, 0.25f);
    expectFill(false, 2, 3, 3, 8, 8, 0.5f, 1.f);
    expectFill(false, 2, 5, 4, 6, 5, 1.f, 0.25f);
    expectFill(false, 2, 6, 2, 5, 5, 0.2f, 0.8f);
    expectFill(false, 2, 8, 3, 8, 3, 1.f, 1.f);
    expectFill(false, 1, 6, 2, 8, 8, 0.75f, 0.25f);
    expectFill(true, 2, 2, 2, 4, 4, 0.f, 0.f);
    expectFill(false, 2, 2, 4, 4, 4, NAN, 1.f);
    expectFill(true, 0, 1, 2, 4, 4, 0.25f, 0.75f);
}

void testEmptyFillStaysSilent() {
    const QuantapDACFillPeaks peaks = quantap_dac_fill_float(nullptr, nullptr, 0, 0, 2, 2, 1.f, 0.f);
    QUANTAP_NATIVE_EXPECT_EQ(bitsOf(peaks.peakL), bitsOf(0.f));
    QUANTAP_NATIVE_EXPECT_EQ(bitsOf(peaks.peakR), bitsOf(0.f));
    QUANTAP_NATIVE_EXPECT_EQ(bitsOf(quantap_dac_fill_float(nullptr, nullptr, 4, 4, 4, 2, 1.f, 0.f).peakL), bitsOf(0.f));
}

void testFillIntegerUnderrunTaperAndNEONBitExactParity() {
    // 1. Short-read underrun (got < n) tapers all the way to ~0 at frame got - 1.
    constexpr int kFrames = 16;
    constexpr int kGot = 8;
    std::vector<uint8_t> rampIn(static_cast<size_t>(kFrames) * 4, 0);
    for (int i = 0; i < kFrames; ++i) {
        const int16_t s = 16000;
        std::memcpy(rampIn.data() + i * 4, &s, 2);
        std::memcpy(rampIn.data() + i * 4 + 2, &s, 2);
    }
    std::vector<uint8_t> rampOut(static_cast<size_t>(kFrames) * 4, 0);
    AudioBufferList abl{};
    abl.mNumberBuffers = 1;
    abl.mBuffers[0].mNumberChannels = 2;
    abl.mBuffers[0].mDataByteSize = static_cast<UInt32>(rampOut.size());
    abl.mBuffers[0].mData = rampOut.data();
    Dither taperDither;
    (void)fillInteger(&abl, rampIn.data(), kFrames, kGot, 2, 2, 16, 0, 1.f, 0.f, taperDither);
    int16_t lastL = 0;
    std::memcpy(&lastL, rampOut.data() + (kGot - 1) * 4, 2);
    QUANTAP_NATIVE_EXPECT(std::abs(static_cast<int>(lastL)) <= 2050);

    // 2. Bit-exact NEON parity against scalar softwareVolumeWord across all (pipeBPS, containerBytes, planar/interleaved, const/ramp).
    constexpr int kParityFrames = 19;
    const float kGains[2][2] = {{0.35f, 0.35f}, {0.8f, 0.2f}};
    for (int pipeBPS : {2, 3, 4}) {
        std::vector<uint8_t> src(static_cast<size_t>(kParityFrames) * static_cast<size_t>(pipeBPS) * 2, 0);
        for (int i = 0; i < kParityFrames; ++i) {
            for (int ch = 0; ch < 2; ++ch) {
                const int32_t raw = (i * 131071 + ch * 524287 - 900000);
                int32_t val = raw;
                if (pipeBPS == 2)
                    val = static_cast<int16_t>((i * 1733 + ch * 4111) - 15000);
                else if (pipeBPS == 3)
                    val = (raw & 0x007fffff) - 0x00400000;
                uint8_t* p = src.data() + (i * 2 + ch) * pipeBPS;
                writeWordBytes(val, p, pipeBPS);
            }
        }
        for (int containerBytes : {2, 3, 4}) {
            const int bits = containerBytes * 8;
            const Grid grid = gridOf(containerBytes, bits, 0);
            const double base = softwareVolumeScale(1.0, pipeBPS, grid.bits);
            for (int gIdx = 0; gIdx < 2; ++gIdx) {
                const float g0 = kGains[gIdx][0];
                const float g1 = kGains[gIdx][1];
                const auto [from, to] = fillGainSpan(g0, g1);
                for (int planar = 0; planar <= 1; ++planar) {
                    Dither dRef;
                    Dither dSimd;
                    if (planar != 0) {
                        std::vector<uint8_t> simdL(static_cast<size_t>(kParityFrames * containerBytes), 0);
                        std::vector<uint8_t> simdR(static_cast<size_t>(kParityFrames * containerBytes), 0);
                        std::vector<uint8_t> refL(static_cast<size_t>(kParityFrames * containerBytes), 0);
                        std::vector<uint8_t> refR(static_cast<size_t>(kParityFrames * containerBytes), 0);
                        struct {
                            UInt32 mNumberBuffers;
                            AudioBuffer mBuffers[2];
                        } planarABL{};
                        planarABL.mNumberBuffers = 2;
                        planarABL.mBuffers[0] = {1, static_cast<UInt32>(simdL.size()), simdL.data()};
                        planarABL.mBuffers[1] = {1, static_cast<UInt32>(simdR.size()), simdR.data()};
                        const Peaks simdPeaks = fillInteger(
                            reinterpret_cast<AudioBufferList*>(&planarABL),
                            src.data(),
                            kParityFrames,
                            kParityFrames,
                            pipeBPS,
                            containerBytes,
                            bits,
                            0,
                            g0,
                            g1,
                            dSimd);
                        int32_t peakL = 0, peakR = 0;
                        for (int i = 0; i < kParityFrames; ++i) {
                            const int32_t sl = sampleWord(src.data(), i, 0, pipeBPS);
                            const int32_t sr = sampleWord(src.data(), i, 1, pipeBPS);
                            peakL = std::max(peakL, magnitude(sl));
                            peakR = std::max(peakR, magnitude(sr));
                            const double sc = base * gainAt(from, to, kParityFrames, i);
                            writeWordBytes(softwareVolumeWord(sl, sc, grid.bits, grid.shift, dRef.next(0)), refL.data() + i * containerBytes, containerBytes);
                            writeWordBytes(softwareVolumeWord(sr, sc, grid.bits, grid.shift, dRef.next(1)), refR.data() + i * containerBytes, containerBytes);
                        }
                        QUANTAP_NATIVE_EXPECT_EQ(std::memcmp(simdL.data(), refL.data(), refL.size()), 0);
                        QUANTAP_NATIVE_EXPECT_EQ(std::memcmp(simdR.data(), refR.data(), refR.size()), 0);
                        QUANTAP_NATIVE_EXPECT_EQ(bitsOf(simdPeaks.l), bitsOf(peakScale(peakL, pipeBPS)));
                        QUANTAP_NATIVE_EXPECT_EQ(bitsOf(simdPeaks.r), bitsOf(peakScale(peakR, pipeBPS)));
                    } else {
                        std::vector<uint8_t> simdBuf(static_cast<size_t>(kParityFrames * containerBytes * 2), 0);
                        std::vector<uint8_t> refBuf(static_cast<size_t>(kParityFrames * containerBytes * 2), 0);
                        AudioBufferList interleavedABL{};
                        interleavedABL.mNumberBuffers = 1;
                        interleavedABL.mBuffers[0] = {2, static_cast<UInt32>(simdBuf.size()), simdBuf.data()};
                        const Peaks simdPeaks = fillInteger(
                            &interleavedABL,
                            src.data(),
                            kParityFrames,
                            kParityFrames,
                            pipeBPS,
                            containerBytes,
                            bits,
                            0,
                            g0,
                            g1,
                            dSimd);
                        int32_t peakL = 0, peakR = 0;
                        for (int i = 0; i < kParityFrames; ++i) {
                            const int32_t sl = sampleWord(src.data(), i, 0, pipeBPS);
                            const int32_t sr = sampleWord(src.data(), i, 1, pipeBPS);
                            peakL = std::max(peakL, magnitude(sl));
                            peakR = std::max(peakR, magnitude(sr));
                            const double sc = base * gainAt(from, to, kParityFrames, i);
                            uint8_t* frame = refBuf.data() + i * containerBytes * 2;
                            writeWordBytes(softwareVolumeWord(sl, sc, grid.bits, grid.shift, dRef.next(0)), frame, containerBytes);
                            writeWordBytes(softwareVolumeWord(sr, sc, grid.bits, grid.shift, dRef.next(1)), frame + containerBytes, containerBytes);
                        }
                        QUANTAP_NATIVE_EXPECT_EQ(std::memcmp(simdBuf.data(), refBuf.data(), refBuf.size()), 0);
                        QUANTAP_NATIVE_EXPECT_EQ(bitsOf(simdPeaks.l), bitsOf(peakScale(peakL, pipeBPS)));
                        QUANTAP_NATIVE_EXPECT_EQ(bitsOf(simdPeaks.r), bitsOf(peakScale(peakR, pipeBPS)));
                    }
                }
            }
        }
    }
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(DACFillFloatRampPolicyTests) {
    testRampLayoutsMatchTheScalarGain();
    testEmptyFillStaysSilent();
    testFillIntegerUnderrunTaperAndNEONBitExactParity();
}

} // namespace sub_0

namespace sub_1 {
namespace {

void testRestoreAdmitsOnlyAfterMuteAndStop() {
    QuantapDACQuitCloseState state{};
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_quit_close_apply_step(&state, quantapDACQuitStepRestore), 0);
    QUANTAP_NATIVE_EXPECT_EQ(state.restored, 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_quit_close_apply_step(&state, quantapDACQuitStepStop), 0);
    QUANTAP_NATIVE_EXPECT_EQ(state.stopped, 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_quit_close_apply_step(&state, quantapDACQuitStepMute), 1);
    QUANTAP_NATIVE_EXPECT_EQ(state.muted, 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_quit_close_apply_step(&state, quantapDACQuitStepRestore), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_quit_close_apply_step(&state, quantapDACQuitStepStop), 1);
    QUANTAP_NATIVE_EXPECT_EQ(state.stopped, 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_quit_close_apply_step(&state, quantapDACQuitStepRestore), 1);
    QUANTAP_NATIVE_EXPECT_EQ(state.restored, 1);
}

struct HookTrace {
    int order[4];
    int n;
};

HookTrace gTrace{};

void traceQuitClose() {
    QuantapDACQuitCloseState state{};
    const int steps[] = {
        quantapDACQuitStepMute, quantapDACQuitStepStop, quantapDACQuitStepRestore};
    for (int step : steps) {
        if (quantap_dac_quit_close_apply_step(&state, step) == 0) {
            return;
        }
        if (gTrace.n < 4) {
            gTrace.order[gTrace.n++] = step;
        }
    }
}

void testForcedTerminationHookAttemptsMute() {
    gTrace = {};
    quantap_dac_quit_hooks_install(traceQuitClose);
    quantap_dac_quit_hooks_fire();
    QUANTAP_NATIVE_EXPECT_EQ(gTrace.n, 3);
    QUANTAP_NATIVE_EXPECT_EQ(gTrace.order[0], quantapDACQuitStepMute);
    QUANTAP_NATIVE_EXPECT_EQ(gTrace.order[1], quantapDACQuitStepStop);
    QUANTAP_NATIVE_EXPECT_EQ(gTrace.order[2], quantapDACQuitStepRestore);
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(DACQuitClosePolicyTests) {
    testRestoreAdmitsOnlyAfterMuteAndStop();
    testForcedTerminationHookAttemptsMute();
}

} // namespace sub_1

namespace sub_2 {
namespace {
using quantap::native_test::FakeHALPort;

constexpr float kLo = -60.f;
constexpr float kHi = 0.f;

void testExternalFeatureUnitChangePublishesSliderScalar() {
    const float written = quantap_volume_decibels(0.5, kLo, kHi, 0.5f);
    const float chip = quantap_volume_decibels(0.8, kLo, kHi, 0.5f);
    double scalar = 0;
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_volume_external_change_plan(
            1, 0, 1, chip, written, 1, written, kLo, kHi, 1, &scalar),
        1);
    QUANTAP_NATIVE_EXPECT(scalar > 0.79);
    QUANTAP_NATIVE_EXPECT(scalar < 0.81);
}

void testOwnWriteIsNotReadopted() {
    const float written = quantap_volume_decibels(0.5, kLo, kHi, 0.5f);
    double scalar = 1;
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_volume_external_change_plan(
            1, 0, 1, written, written, 1, written, kLo, kHi, 1, &scalar),
        0);
    QUANTAP_NATIVE_EXPECT_EQ(scalar, 0.0);
    // Half-step / 0.05 dB skip matches needs_write.
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_volume_external_change_plan(
            1, 0, 1, written + 0.04f, written, 1, written, kLo, kHi, 1, &scalar),
        0);
}

void testSoftwareModeParkAtZeroIsNotAdopted() {
    double scalar = 1;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_volume_external_change_plan(0, 0, 1, 0.f, -30.f, 1, -30.f, kLo, kHi, 1, &scalar), 0);
    QUANTAP_NATIVE_EXPECT_EQ(scalar, 0.0);
}

void testStaleSlowChipIsNotAdopted() {
    double scalar = 1;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_volume_external_change_plan(1, 0, 1, 0.f, -30.f, 1, 0.f, kLo, kHi, 1, &scalar), 0);
}

void testHandoffRunningIsNotAdopted() {
    double scalar = 1;
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_volume_external_change_plan(
            1, 1, 1, -12.f, -30.f, 1, -30.f, kLo, kHi, 1, &scalar),
        0);
}

void seedMasterVolume(FakeHALPort& hal, float chipDb) {
    hal.mVolumeTargets.volumeCount = 1;
    hal.mVolumeTargets.volume[0] = QuantapVolumeTarget{90, 2, 0, 3, 4};
    hal.setFloat(90, 4, 2, 0, chipDb);
}

void bindDevice(quantap::control::ControlLoop& loop, uint32_t device) {
    QuantapControlCommand bind{};
    bind.kind = quantapControlCommandDACBind;
    bind.device = device;
    QUANTAP_NATIVE_EXPECT(loop.post(bind));
    loop.pump(UINT32_MAX);
}

void postVolume(quantap::control::ControlLoop& loop, int32_t mode, float scalar, uint64_t token) {
    QuantapDACVolumeRequest req{};
    req.mode = mode;
    req.pcmGain = mode == quantapDACVolumeSoftware ? scalar : 1.f;
    req.scalar = scalar;
    req.rangeLoDb = kLo;
    req.rangeHiDb = kHi;
    req.stages = 1;
    QuantapControlCommand set{};
    set.kind = quantapControlCommandDACSetVolume;
    set.token = token;
    std::memcpy(set.payload, &req, sizeof(req));
    QUANTAP_NATIVE_EXPECT(loop.post(set));
    loop.pump(UINT32_MAX);
}

void testLiveExternalChangePublishesAndIgnoresEchoAndSoftwarePark() {
    FakeHALPort hal;
    quantap::control::VirtualClock clock;
    quantap::control::ControlLoop loop(quantap::control::ControlLoop::Mode::kManual, hal, clock);
    seedMasterVolume(hal, -30.f);
    bindDevice(loop, 7);
    postVolume(loop, quantapDACVolumeHardware, 0.5f, 2);
    QuantapDACControlSnapshot afterWrite = loop.dac().readSnapshot();
    QUANTAP_NATIVE_EXPECT_EQ(afterWrite.analogOwned, 1);
    QUANTAP_NATIVE_EXPECT(afterWrite.analogScalar > 0.49f);
    QUANTAP_NATIVE_EXPECT(afterWrite.analogScalar < 0.51f);
    const uint64_t seqAfterWrite = afterWrite.externalVolumeSeq;

    // Echo of our own Feature Unit write must not be re-adopted.
    hal.fireVolumeWatch();
    loop.pump(UINT32_MAX);
    QuantapDACControlSnapshot echo = loop.dac().readSnapshot();
    QUANTAP_NATIVE_EXPECT_EQ(echo.externalVolumeSeq, seqAfterWrite);
    QUANTAP_NATIVE_EXPECT(echo.analogScalar > 0.49f);
    QUANTAP_NATIVE_EXPECT(echo.analogScalar < 0.51f);

    // An external Feature Unit change publishes a slider scalar.
    hal.setFloat(90, 4, 2, 0, -12.f);
    hal.fireVolumeWatch();
    loop.pump(UINT32_MAX);
    QuantapDACControlSnapshot adopted = loop.dac().readSnapshot();
    QUANTAP_NATIVE_EXPECT(adopted.externalVolumeValid != 0);
    QUANTAP_NATIVE_EXPECT(adopted.externalVolumeSeq > seqAfterWrite);
    QUANTAP_NATIVE_EXPECT(adopted.externalVolumeScalar > 0.79f);
    QUANTAP_NATIVE_EXPECT(adopted.externalVolumeScalar < 0.81f);
    QUANTAP_NATIVE_EXPECT(adopted.analogScalar > 0.79f);
    QUANTAP_NATIVE_EXPECT(adopted.analogScalar < 0.81f);
    QUANTAP_NATIVE_EXPECT(adopted.chipDb > -12.1f);
    QUANTAP_NATIVE_EXPECT(adopted.chipDb < -11.9f);
    const uint64_t seqAdopted = adopted.externalVolumeSeq;

    // Software-mode park at 0 dB is not adopted.
    postVolume(loop, quantapDACVolumeSoftware, 0.5f, 3);
    hal.setFloat(90, 4, 2, 0, 0.f);
    hal.fireVolumeWatch();
    loop.pump(UINT32_MAX);
    QuantapDACControlSnapshot parked = loop.dac().readSnapshot();
    QUANTAP_NATIVE_EXPECT_EQ(parked.analogOwned, 0);
    QUANTAP_NATIVE_EXPECT_EQ(parked.analogParkedAtUnity, 1);
    QUANTAP_NATIVE_EXPECT_EQ(parked.externalVolumeSeq, seqAdopted);
    QUANTAP_NATIVE_EXPECT(parked.analogScalar > 0.49f);
    QUANTAP_NATIVE_EXPECT(parked.analogScalar < 0.51f);
}

void testFloatAndFallbackIntegerBalanceAndPsycho16Clamp() {
    // 1. Float32 interleaved and planar balance scaling.
    const int16_t srcStereo[4] = {16384, 16384, -16384, -16384};
    float outInterleaved[4] = {};
    AudioBufferList abl{};
    abl.mNumberBuffers = 1;
    abl.mBuffers[0].mNumberChannels = 2;
    abl.mBuffers[0].mDataByteSize = sizeof(outInterleaved);
    abl.mBuffers[0].mData = outInterleaved;
    (void)fillFloat(
        &abl, reinterpret_cast<const uint8_t*>(srcStereo), 2, 2, 2, 2, 1.0f, 1.0f, 0.5, 0.5, 1.0, 1.0);
    QUANTAP_NATIVE_EXPECT_NEAR_FLOAT(outInterleaved[0], 0.25f);
    QUANTAP_NATIVE_EXPECT_NEAR_FLOAT(outInterleaved[1], 0.5f);
    QUANTAP_NATIVE_EXPECT_NEAR_FLOAT(outInterleaved[2], -0.25f);
    QUANTAP_NATIVE_EXPECT_NEAR_FLOAT(outInterleaved[3], -0.5f);

    float outL[2] = {};
    float outR[2] = {};
    struct {
        UInt32 mNumberBuffers;
        AudioBuffer mBuffers[2];
    } planar{};
    planar.mNumberBuffers = 2;
    planar.mBuffers[0] = {1, sizeof(outL), outL};
    planar.mBuffers[1] = {1, sizeof(outR), outR};
    (void)fillFloat(
        reinterpret_cast<AudioBufferList*>(&planar),
        reinterpret_cast<const uint8_t*>(srcStereo),
        2, 2, 2, 2, 1.0f, 1.0f, 1.0, 1.0, 0.25, 0.25);
    QUANTAP_NATIVE_EXPECT_NEAR_FLOAT(outL[0], 0.5f);
    QUANTAP_NATIVE_EXPECT_NEAR_FLOAT(outR[0], 0.125f);

    // 2. Mono integer input into stereo 16-bit output honors per-channel pan in scalar fallback.
    const int16_t srcMono[4] = {16384, 16384, 16384, 16384};
    int16_t intOut[8] = {};
    AudioBufferList intABL{};
    intABL.mNumberBuffers = 1;
    intABL.mBuffers[0].mNumberChannels = 2;
    intABL.mBuffers[0].mDataByteSize = sizeof(intOut);
    intABL.mBuffers[0].mData = intOut;
    Dither dither;
    dither.sampleRate = kPCMRate44100;
    dither.panL = 0.0;
    dither.panR = 1.0;
    (void)fillInteger(
        &intABL, reinterpret_cast<const uint8_t*>(srcMono), 4, 4, 2, 1, 2, 16, 0, 1.0f, 1.0f, dither);
    QUANTAP_NATIVE_EXPECT(std::abs(intOut[0]) <= 16);
    QUANTAP_NATIVE_EXPECT(intOut[1] > 16000);

    // 3. 16-bit Wannamaker noise shaper must not clip valid TPDF error at +-1.0 (verify quiet 3 kHz notch).
    Dither psycho;
    psycho.sampleRate = kPCMRate44100;
    constexpr int kN = 4096;
    std::vector<double> samples(kN, 0.0);
    for (int i = 0; i < kN; ++i) {
        const int32_t w = psycho.stepPsycho16(0.0, 0, -32768.0, 32767.0, 0);
        samples[(size_t)i] = static_cast<double>(w) / 32768.0;
    }
    // Goertzel energy at 3 kHz (mid-ear sensitivity peak where Wannamaker notches noise).
    const double omega = 2.0 * M_PI * 3000.0 / kPCMRate44100;
    const double coeff = 2.0 * std::cos(omega);
    double s1 = 0.0, s2 = 0.0;
    for (int i = 0; i < kN; ++i) {
        const double s0 = samples[(size_t)i] + coeff * s1 - s2;
        s2 = s1;
        s1 = s0;
    }
    const double power = (s1 * s1 + s2 * s2 - coeff * s1 * s2) / (static_cast<double>(kN) * static_cast<double>(kN));
    const double db = 10.0 * std::log10(std::max(power, 1e-20));
    QUANTAP_NATIVE_EXPECT(db < -105.0);
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(DACVolumeExternalReadbackPolicyTests) {
    testExternalFeatureUnitChangePublishesSliderScalar();
    testOwnWriteIsNotReadopted();
    testSoftwareModeParkAtZeroIsNotAdopted();
    testStaleSlowChipIsNotAdopted();
    testHandoffRunningIsNotAdopted();
    testLiveExternalChangePublishesAndIgnoresEchoAndSoftwarePark();
    testFloatAndFallbackIntegerBalanceAndPsycho16Clamp();
}

} // namespace sub_2
