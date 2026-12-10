#pragma once

#include "NativeTestAssert.hpp"
#include "TapGridBins.h"
#include "TapSlidingGrid.h"

#include <cmath>
#include <limits>
#include <vector>

namespace quantap::sliding_grid_test {

constexpr float kOffUnitDyadicShapeBad = 0.001f;

struct SlidingGridScope {
    QuantapSlidingGrid* const grid;

    SlidingGridScope() : grid(quantap_sliding_grid_create()) { QUANTAP_NATIVE_EXPECT(grid != nullptr); }

    explicit operator bool() const { return grid != nullptr; }

    operator QuantapSlidingGrid*() const { return grid; }

    ~SlidingGridScope() {
        if (grid != nullptr) {
            quantap_sliding_grid_destroy(grid);
        }
    }
};

inline float f24(int32_t word) {
    const QuantapGridThresholds t = quantap_grid_thresholds();
    return (float)((double)word / (double)t.scale24);
}

inline float gridMaterialLSB() {
    return f24(0x00123456);
}

inline float scaled16FromInt16(int16_t word) {
    return (float)((double)((int32_t)word << 8) / (double)quantap_grid_thresholds().scale24);
}

inline float scaled16Word() {
    return scaled16FromInt16(1234);
}

inline void feedGood(
    QuantapSlidingGrid* grid,
    int count,
    float sample = 0.0f,
    int cadenceGood = 1) {
    if (count <= 0 || grid == nullptr) {
        return;
    }
    const float s = sample == 0.0f ? gridMaterialLSB() : sample;
    std::vector<float> buf((size_t)count, s);
    quantap_sliding_grid_feed_float(
        grid,
        buf.data(),
        1,
        nullptr,
        1,
        count,
        cadenceGood);
}

inline void feedOne(
    QuantapSlidingGrid* grid,
    float sample,
    int cadenceGood = 1) {
    if (grid == nullptr) {
        return;
    }
    quantap_sliding_grid_feed_float(grid, &sample, 1, nullptr, 1, 1, cadenceGood);
}

inline void feedBlock(
    QuantapSlidingGrid* grid,
    const std::vector<float>& samples,
    int cadenceGood = 1) {
    if (samples.empty() || grid == nullptr) {
        return;
    }
    quantap_sliding_grid_feed_float(
        grid,
        samples.data(),
        1,
        nullptr,
        1,
        (int)samples.size(),
        cadenceGood);
}

inline void feedShapeBad(QuantapSlidingGrid* grid, int count, int cadenceGood = 1) {
    if (count <= 0 || grid == nullptr) {
        return;
    }
    std::vector<float> buf((size_t)count, kOffUnitDyadicShapeBad);
    quantap_sliding_grid_feed_float(
        grid,
        buf.data(),
        1,
        nullptr,
        1,
        count,
        cadenceGood);
}

inline int windowFrames() {
    return quantap_sliding_grid_window_frames();
}

inline float f16Sample(int v) {
    return (float)(int16_t)v / 32768.f;
}

inline void expectFeedParity(QuantapSlidingGrid* simdGrid, QuantapSlidingGrid* scalarGrid, int interleaved) {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_state(simdGrid), quantap_sliding_grid_state(scalarGrid));
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_good_run(simdGrid), quantap_sliding_grid_good_run(scalarGrid));
    if (interleaved == 0) {
        return;
    }
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sliding_grid_is_on(simdGrid), quantap_sliding_grid_is_on(scalarGrid));
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_sliding_grid_ioproc_first_off(simdGrid),
        quantap_sliding_grid_ioproc_first_off(scalarGrid));
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_sliding_grid_depth_pad_zeros(simdGrid),
        quantap_sliding_grid_depth_pad_zeros(scalarGrid));
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_sliding_grid_depth_pad_considered(simdGrid),
        quantap_sliding_grid_depth_pad_considered(scalarGrid));
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_sliding_grid_depth_material_strays(simdGrid),
        quantap_sliding_grid_depth_material_strays(scalarGrid));
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_sliding_grid_depth_bits_folded(simdGrid),
        quantap_sliding_grid_depth_bits_folded(scalarGrid));
}

struct StrictSimdScalarPair {
    QuantapSlidingGrid* simd = nullptr;
    QuantapSlidingGrid* scalar = nullptr;

    StrictSimdScalarPair() {
        simd = quantap_sliding_grid_create();
        scalar = quantap_sliding_grid_create();
        QUANTAP_NATIVE_EXPECT(simd != nullptr);
        QUANTAP_NATIVE_EXPECT(scalar != nullptr);
    }

    explicit operator bool() const { return simd != nullptr && scalar != nullptr; }

    ~StrictSimdScalarPair() {
        if (simd != nullptr) {
            quantap_sliding_grid_destroy(simd);
        }
        if (scalar != nullptr) {
            quantap_sliding_grid_destroy(scalar);
        }
    }
};

inline void feedSimdScalar(
    StrictSimdScalarPair& pair,
    const float* left,
    int strideL,
    const float* right,
    int strideR,
    int frames,
    int cadenceGood) {
    quantap_sliding_grid_feed_float(pair.simd, left, strideL, right, strideR, frames, cadenceGood);
    quantap_sliding_grid_feed_float_scalar(
        pair.scalar, left, strideL, right, strideR, frames, cadenceGood);
}

inline void fillDistortedMaterial(std::vector<float>& samples, int count) {
    samples.assign((size_t)count, gridMaterialLSB());
    for (int i = 64; i < count; i += 97) {
        samples[(size_t)i] = kOffUnitDyadicShapeBad;
    }
    for (int i = 128; i < count; i += 211) {
        samples[(size_t)i] = 0.0f;
    }
}

inline std::vector<float> f16Ramp2048() {
    std::vector<float> samples(2048);
    for (int i = 0; i < 2048; ++i) {
        samples[(size_t)i] = f16Sample(i * 37 - 9000);
    }
    return samples;
}

inline void fillInterleavedF16Ramp(std::vector<float>& interleaved, int frames) {
    interleaved.resize((size_t)frames * 2);
    for (int i = 0; i < frames; ++i) {
        interleaved[(size_t)i * 2] = f16Sample(i * 37 - 9000);
        interleaved[(size_t)i * 2 + 1] = f16Sample(i * 53 - 4000);
    }
    for (int i = 64; i < frames; i += 97) {
        interleaved[(size_t)i * 2] = kOffUnitDyadicShapeBad;
    }
    for (int i = 128; i < frames; i += 211) {
        interleaved[(size_t)i * 2 + 1] = 0.0f;
    }
}

inline void beginIoprocPresented(QuantapSlidingGrid* grid) {
    quantap_sliding_grid_begin_ioproc(grid);
    quantap_sliding_grid_presented_ioproc(grid);
}

inline void feedGoodCommit(QuantapSlidingGrid* grid, int count, float sample = 0.0f) {
    feedGood(grid, count, sample);
    quantap_sliding_grid_commit_depth_window(grid);
}

inline void feedOneCommit(QuantapSlidingGrid* grid, float sample) {
    feedOne(grid, sample);
    quantap_sliding_grid_commit_depth_window(grid);
}

} // namespace quantap::sliding_grid_test
