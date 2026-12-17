#include "DSPTruePeakLimiter.h"
#include "NativeTestAssert.hpp"
#include "TruePeakLimiter.hpp"

#include <Accelerate/Accelerate.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

namespace {

uint64_t bitPattern(double x) {
    uint64_t u = 0;
    static_assert(sizeof(double) == sizeof(uint64_t));
    std::memcpy(&u, &x, sizeof(u));
    return u;
}

uint64_t hashPlanar(const std::vector<double>& left, const std::vector<double>& right) {
    uint64_t h = 1469598103934665603ull;
    const size_t n = left.size();
    for (size_t i = 0; i < n; ++i) {
        h ^= bitPattern(left[i]);
        h *= 1099511628211ull;
        h ^= bitPattern(right[i]);
        h *= 1099511628211ull;
    }
    return h;
}

struct Golden {
    const char* name;
    double rate;
    int hot;
    uint64_t hash;
    uint64_t l0;
    uint64_t rMid;
    uint64_t lEnd;
};

// Second 2048-frame block after a matching first block (look-ahead filled), tapered 255/47/23/19 cascade.
constexpr Golden kGoldens[] = {
    {"quiet-48k", kPCMRate48000, 0, 0x25dc573131ac8435ull, 0xbfd2ee6042963604ull, 0x3fc3e9ef4aa81760ull, 0x3fcec27978495a28ull},
    {"hot-48k", kPCMRate48000, 1, 0x7ce93e0e32d6c96aull, 0xbfe2bf9f618ede98ull, 0x3fd3b8def0b41170ull, 0x3fde75eb6d2d74deull},
    {"quiet-96k", 96000.0, 0, 0xd670adbcabb0e641ull, 0xbfdb7de939b01eafull, 0x3f999f97f68c3ce1ull, 0xbf910dd79642232aull},
    {"hot-96k", 96000.0, 1, 0xe165724a639cfdb4ull, 0xbfeb398d1ded5a5eull, 0x3fa960144e66a820ull, 0xbfa0e3aef3387e7cull},
    {"quiet-192k", 192000.0, 0, 0x165c76ad41d4a6bdull, 0xbf8ac9213366c661ull, 0xbfbc9e2ce04af3d0ull, 0x3fb159d22d65a74aull},
    {"hot-192k", 192000.0, 1, 0x38eb92f215a68ccdull, 0xbf9a865315e970d8ull, 0xbfcc56dd5b52ae1eull, 0x3fc12eb1172ac9e6ull},
    {"quiet-705k", 705600.0, 0, 0x2af4a24ef25921c4ull, 0x0000000000000000ull, 0xbfce4f60837fe355ull, 0xbfd29537043b768cull},
    {"hot-705k", 705600.0, 1, 0xcb6dc69a7ab63426ull, 0x0000000000000000ull, 0xbfde1b3d40aa0288ull, 0xbfe26977dbd79962ull},
    {"quiet-768k", 768000.0, 0, 0x8e29ec04aaefda84ull, 0x0000000000000000ull, 0x0000000000000000ull, 0x3fd6e36bbae36896ull},
    {"hot-768k", 768000.0, 1, 0x8d5e25a3e8fe9fe1ull, 0x0000000000000000ull, 0x0000000000000000ull, 0x3fe6ae35ec720981ull},
};

constexpr int kFrames = 2048;

void fillBlock(std::vector<double>& left, std::vector<double>& right, double rate, int start, int hot) {
    const double amp = hot ? 1.2 : 0.3;
    for (int i = 0; i < kFrames; ++i) {
        const double t = (double)(start + i) / rate;
        const double x =
            amp * (std::sin(2.0 * M_PI * 997.0 * t) + 0.5 * std::sin(2.0 * M_PI * 6101.0 * t));
        left[(size_t)i] = x;
        right[(size_t)i] = -x * 0.75;
    }
}

void testStride1ConvStaysWithinAFewUlpsOfStride2() {
    constexpr int polyN = 128;
    const int lengths[] = {1, 7, 64, 1024, 2048, 8192};
    std::vector<double> poly((size_t)polyN);
    for (int i = 0; i < polyN; ++i) {
        poly[(size_t)i] = 0.001 * (double)(i - 64) + 1.0 / 128.0;
    }
    for (int n : lengths) {
        std::vector<double> work((size_t)(n + polyN));
        for (int i = 0; i < n + polyN; ++i) {
            work[(size_t)i] = std::sin(0.015 * (double)i);
        }
        std::vector<double> stride2((size_t)n * 2, 0.0);
        std::vector<double> dense((size_t)n, 0.0);
        vDSP_convD(work.data(), 1, poly.data() + (polyN - 1), -1, stride2.data(), 2, (vDSP_Length)n, (vDSP_Length)polyN);
        vDSP_convD(work.data(), 1, poly.data() + (polyN - 1), -1, dense.data(), 1, (vDSP_Length)n, (vDSP_Length)polyN);
        double maxAbs = 0.0;
        for (int i = 0; i < n; ++i) {
            maxAbs = std::max(maxAbs, std::abs(stride2[(size_t)i * 2] - dense[(size_t)i]));
        }
        // A few dozen ULPs; far below a 24-bit LSB (~6e-8 at full scale).
        QUANTAP_NATIVE_EXPECT(maxAbs < 1e-14);
    }
}

void testLimiterOutputMatchesCapturedGoldens() {
    for (const Golden& g : kGoldens) {
        QuantapDSPTruePeakLimiterState* state = quantap_dsp_true_peak_limiter_create();
        QUANTAP_NATIVE_EXPECT(state != nullptr);
        if (state == nullptr) continue;
        quantap_dsp_true_peak_limiter_state_prepare(state, g.rate, kFrames, 1);
        quantap_dsp_true_peak_limiter_state_set_ceiling_db(state, -1.0);
        quantap_dsp_true_peak_limiter_state_set_enabled(state, 1);
        quantap_dsp_true_peak_limiter_state_reset(state);
        std::vector<double> left((size_t)kFrames), right((size_t)kFrames);
        fillBlock(left, right, g.rate, 0, g.hot);
        quantap_dsp_true_peak_limiter_state_process_planar(state, left.data(), right.data(), kFrames);
        fillBlock(left, right, g.rate, kFrames, g.hot);
        quantap_dsp_true_peak_limiter_state_process_planar(state, left.data(), right.data(), kFrames);
        QUANTAP_NATIVE_EXPECT_EQ(hashPlanar(left, right), g.hash);
        QUANTAP_NATIVE_EXPECT_EQ(bitPattern(left[0]), g.l0);
        QUANTAP_NATIVE_EXPECT_EQ(bitPattern(right[(size_t)kFrames / 2]), g.rMid);
        QUANTAP_NATIVE_EXPECT_EQ(bitPattern(left[(size_t)kFrames - 1]), g.lEnd);
        quantap_dsp_true_peak_limiter_state_destroy(state);
    }
}

QuantapDSPTruePeakLimiterState* makeLimiter(double rate, int block, int multiplier, double ceilingDb) {
    QuantapDSPTruePeakLimiterState* state = quantap_dsp_true_peak_limiter_create();
    quantap_dsp_true_peak_limiter_state_prepare(state, rate, block, multiplier);
    quantap_dsp_true_peak_limiter_state_set_ceiling_db(state, ceilingDb);
    quantap_dsp_true_peak_limiter_state_set_enabled(state, 1);
    quantap_dsp_true_peak_limiter_state_reset(state);
    return state;
}

void testOversamplingDropsToTwoOnlyAtTheTopRates() {
    struct Row {
        double rate;
        int os;
    };
    const Row rows[] = {
        {44'100.0, 16},
        {48'000.0, 16},
        {88'200.0, 16},
        {96'000.0, 16},
        {176'400.0, 8},
        {192'000.0, 8},
        {352'800.0, 4},
        {384'000.0, 4},
        {705'600.0, 2},
        {768'000.0, 2},
    };
    for (const Row& row : rows) {
        QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_true_peak_limiter_oversampling_for_rate(row.rate), row.os);
        if (row.os < 16) QUANTAP_NATIVE_EXPECT(row.rate * row.os >= 1.4e6);
        QuantapDSPTruePeakLimiterState* state = makeLimiter(row.rate, 512, 2, -1.0);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_true_peak_limiter_state_oversampling(state), row.os);
        QUANTAP_NATIVE_EXPECT_EQ(1 << quantap_dsp_true_peak_limiter_state_stage_count(state), row.os);
        quantap_dsp_true_peak_limiter_state_destroy(state);
    }
}

void testSingleStageLatencyIsTheReportedLookAhead() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_true_peak_limiter_cascade_delay_for_oversampling(2), 127);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_true_peak_limiter_cascade_delay_for_oversampling(1), 0);
    constexpr int kBlock = 8'192;
    constexpr int kAt = 100;
    for (const double rate : {705'600.0, 768'000.0}) {
        for (const int multiplier : {1, 16}) {
            QuantapDSPTruePeakLimiterState* state = makeLimiter(rate, kBlock, multiplier, -1.0);
            const int cascade = quantap_dsp_true_peak_limiter_state_cascade_delay_samples(state);
            const int delay = quantap_dsp_true_peak_limiter_state_look_ahead_samples(state);
            QUANTAP_NATIVE_EXPECT_EQ(cascade, 127);
            QUANTAP_NATIVE_EXPECT_EQ(delay % multiplier, 0);
            QUANTAP_NATIVE_EXPECT(delay - cascade >= (int)std::ceil(0.004 * rate - 1e-9));
            QUANTAP_NATIVE_EXPECT(delay - cascade < (int)std::ceil(0.004 * rate - 1e-9) + multiplier);
            QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_true_peak_limiter_state_look_ahead_tap_frames(state), delay / multiplier);
            // A below-brick impulse comes out exactly `delay` samples later.
            std::vector<double> left((size_t)kBlock, 0.0), right((size_t)kBlock, 0.0);
            left[(size_t)kAt] = 0.2;
            right[(size_t)kAt] = 0.2;
            quantap_dsp_true_peak_limiter_state_process_planar(state, left.data(), right.data(), kBlock);
            size_t peakAt = 0;
            for (size_t i = 0; i < left.size(); ++i) {
                if (std::abs(left[i]) > std::abs(left[peakAt])) peakAt = i;
            }
            QUANTAP_NATIVE_EXPECT_EQ((int)peakAt, kAt + delay);
            QUANTAP_NATIVE_EXPECT(left[peakAt] > 0.19);
            QUANTAP_NATIVE_EXPECT(left[peakAt] <= 0.2);
            quantap_dsp_true_peak_limiter_state_destroy(state);
        }
    }
}

void testTopRatesHoldTheTruePeakCeiling() {
    constexpr int kBlock = 4'096;
    constexpr double kCeilingDb = -1.0;
    const double ceiling = std::pow(10.0, kCeilingDb / 20.0);
    for (const double rate : {705'600.0, 768'000.0}) {
        QuantapDSPTruePeakLimiterState* state = makeLimiter(rate, kBlock, 16, kCeilingDb);
        // Reads the limited output on a 16× grid (the rate only picks the factor).
        QuantapDSPTruePeakLimiterState* meter = makeLimiter(96'000.0, kBlock, 1, 0.0);
        std::vector<double> left((size_t)kBlock), right((size_t)kBlock);
        double samplePeak = 0.0;
        double truePeak = 0.0;
        float minGain = 1.0f;
        for (int b = 0; b < 12; ++b) {
            for (int i = 0; i < kBlock; ++i) {
                const double t = (double)(b * kBlock + i) / rate;
                const double x = 1.4 * std::sin(2.0 * M_PI * 997.0 * t) + 0.6 * std::sin(2.0 * M_PI * 19'997.0 * t);
                left[(size_t)i] = (b == 3 && i == 7) ? 1.8 : x;
                right[(size_t)i] = -0.8 * x;
            }
            quantap_dsp_true_peak_limiter_state_process_planar(state, left.data(), right.data(), kBlock);
            minGain = std::min(minGain, quantap_dsp_true_peak_limiter_state_last_gain(state));
            for (int i = 0; i < kBlock; ++i) {
                samplePeak = std::max({samplePeak, std::abs(left[(size_t)i]), std::abs(right[(size_t)i])});
            }
            quantap_dsp_true_peak_limiter_state_process_planar(meter, left.data(), right.data(), kBlock);
            if (b > 0) truePeak = std::max(truePeak, (double)quantap_dsp_true_peak_limiter_state_true_peak_in(meter));
        }
        QUANTAP_NATIVE_EXPECT(minGain < 0.6f);
        QUANTAP_NATIVE_EXPECT(samplePeak <= ceiling + 1e-4);
        QUANTAP_NATIVE_EXPECT(truePeak <= ceiling + 1e-4);
        quantap_dsp_true_peak_limiter_state_destroy(meter);
        quantap_dsp_true_peak_limiter_state_destroy(state);
    }
}

#if QUANTAP_TEST_HOOKS
void expectGoldenHash(TruePeakLimiter& limiter, const Golden& g) {
    limiter.prepare(g.rate, kFrames, 1);
    limiter.setCeilingDb(-1.0);
    limiter.setEnabled(true);
    limiter.reset();
    std::vector<double> left(static_cast<size_t>(kFrames));
    std::vector<double> right(static_cast<size_t>(kFrames));
    fillBlock(left, right, g.rate, 0, g.hot);
    limiter.processPlanar(left.data(), right.data(), kFrames);
    fillBlock(left, right, g.rate, kFrames, g.hot);
    limiter.processPlanar(left.data(), right.data(), kFrames);
    QUANTAP_NATIVE_EXPECT_EQ(hashPlanar(left, right), g.hash);
    QUANTAP_NATIVE_EXPECT_EQ(bitPattern(left[0]), g.l0);
    QUANTAP_NATIVE_EXPECT_EQ(bitPattern(right[static_cast<size_t>(kFrames) / 2]), g.rMid);
    QUANTAP_NATIVE_EXPECT_EQ(bitPattern(left[static_cast<size_t>(kFrames) - 1]), g.lEnd);
}
#endif

void testSerialAndOverlappedCascadesMatchCapturedGoldens() {
#if QUANTAP_TEST_HOOKS
    for (const Golden& g : kGoldens) {
        TruePeakLimiter overlapped;
        TruePeakLimiter serial;
        serial.setTestSerialCascade(true);
        expectGoldenHash(overlapped, g);
        expectGoldenHash(serial, g);
    }
#endif
}

void testOverlappedCascadeMatchesTheSerialCascade() {
#if QUANTAP_TEST_HOOKS
    TruePeakLimiter probe;
    probe.prepare(kPCMRate48000, 64, 1);
    QUANTAP_NATIVE_EXPECT_EQ(TruePeakLimiter::cascadeWorkerLiveForTest(), 1);
    const double rates[] = {kPCMRate48000, kPCMRate192000, kPCMRate768000};
    const int framesList[] = {100, 8192 + 100};
    for (double rate : rates) {
        for (int frames : framesList) {
            for (int hot = 0; hot < 2; ++hot) {
                TruePeakLimiter overlapped;
                TruePeakLimiter serial;
                serial.setTestSerialCascade(true);
                overlapped.prepare(rate, frames, 1);
                serial.prepare(rate, frames, 1);
                overlapped.setCeilingDb(-1.0);
                serial.setCeilingDb(-1.0);
                std::vector<double> left(static_cast<size_t>(frames));
                std::vector<double> right(static_cast<size_t>(frames));
                std::vector<double> leftSerial(static_cast<size_t>(frames));
                std::vector<double> rightSerial(static_cast<size_t>(frames));
                const double amp = hot != 0 ? 1.2 : 0.3;
                for (int block = 0; block < 2; ++block) {
                    for (int i = 0; i < frames; ++i) {
                        const double t = static_cast<double>(block * frames + i) / rate;
                        const double x = amp * (std::sin(2.0 * M_PI * 997.0 * t) + 0.25 * std::sin(2.0 * M_PI * 6101.0 * t));
                        left[static_cast<size_t>(i)] = x;
                        right[static_cast<size_t>(i)] = i == 3 ? 1.7 : -0.4 * x;
                    }
                    leftSerial = left;
                    rightSerial = right;
                    overlapped.processPlanar(left.data(), right.data(), frames);
                    serial.processPlanar(leftSerial.data(), rightSerial.data(), frames);
                    const size_t bytes = sizeof(double) * static_cast<size_t>(frames);
                    QUANTAP_NATIVE_EXPECT(std::memcmp(left.data(), leftSerial.data(), bytes) == 0);
                    QUANTAP_NATIVE_EXPECT(std::memcmp(right.data(), rightSerial.data(), bytes) == 0);
                    QUANTAP_NATIVE_EXPECT(overlapped.lastGain() == serial.lastGain());
                    QUANTAP_NATIVE_EXPECT(overlapped.truePeakIn() == serial.truePeakIn());
                }
            }
        }
    }
#endif
}

} // namespace

QUANTAP_NATIVE_BELT_VOID(DSPTruePeakLimiterGoldenTests) {
    testStride1ConvStaysWithinAFewUlpsOfStride2();
    testLimiterOutputMatchesCapturedGoldens();
    testOversamplingDropsToTwoOnlyAtTheTopRates();
    testSingleStageLatencyIsTheReportedLookAhead();
    testTopRatesHoldTheTruePeakCeiling();
    testOverlappedCascadeMatchesTheSerialCascade();
    testSerialAndOverlappedCascadesMatchCapturedGoldens();
    // AQ-4: Rate change clears stale delay samples so silence produces 0.0.
    {
        TruePeakLimiter lim;
        lim.prepare(44100.0, 64, 1);
        lim.setCeilingDb(-1.0);
        lim.setEnabled(true);
        std::vector<double> l(64, 0.8), r(64, -0.8);
        lim.processPlanar(l.data(), r.data(), 64);
        lim.setRate(96000.0, 1);
        std::fill(l.begin(), l.end(), 0.0);
        std::fill(r.begin(), r.end(), 0.0);
        lim.processPlanar(l.data(), r.data(), 64);
        for (int i = 0; i < 64; ++i) {
            QUANTAP_NATIVE_EXPECT_DBL(l[static_cast<size_t>(i)], 0.0);
            QUANTAP_NATIVE_EXPECT_DBL(r[static_cast<size_t>(i)], 0.0);
        }
    }
    // R1-DSP-4b: Re-enabling limiter at same rate clears stale delay lines.
    {
        TruePeakLimiter lim;
        lim.prepare(44100.0, 64, 1);
        lim.setCeilingDb(-1.0);
        lim.setEnabled(true);
        std::vector<double> l(64, 0.7), r(64, -0.7);
        lim.processPlanar(l.data(), r.data(), 64);
        lim.setEnabled(false);
        lim.setEnabled(true);
        std::fill(l.begin(), l.end(), 0.0);
        std::fill(r.begin(), r.end(), 0.0);
        lim.processPlanar(l.data(), r.data(), 64);
        for (int i = 0; i < 64; ++i) {
            QUANTAP_NATIVE_EXPECT_DBL(l[static_cast<size_t>(i)], 0.0);
            QUANTAP_NATIVE_EXPECT_DBL(r[static_cast<size_t>(i)], 0.0);
        }
    }
}
