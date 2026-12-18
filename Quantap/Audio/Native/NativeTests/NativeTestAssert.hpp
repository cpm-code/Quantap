#pragma once

#include "AudioDeadlineShared.h"

#include <atomic>
#include <cmath>
#include <concepts>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <source_location>
#include <type_traits>
#include <utility>
#include <vector>

namespace quantap::native_test {

inline std::atomic<int>& failureCount() {
    static std::atomic<int> count{0};
    return count;
}

inline void expectFailed(std::source_location where, const char* message) {
    std::fprintf(stderr, "FAIL %s:%d: %s\n", where.file_name(), static_cast<int>(where.line()), message);
    failureCount()++;
}

inline void expectFailed(const char* file, int line, const char* message) {
    std::fprintf(stderr, "FAIL %s:%d: %s\n", file, line, message);
    failureCount()++;
}

template <typename T>
inline long long testPrintScalar(T value) {
    using Decayed = std::decay_t<T>;
    if constexpr (std::is_null_pointer_v<Decayed>) {
        return 0;
    } else if constexpr (std::is_pointer_v<Decayed>) {
        return static_cast<long long>(reinterpret_cast<std::uintptr_t>(value));
    } else {
        return static_cast<long long>(value);
    }
}

inline uint32_t bitsOf(float x) {
    uint32_t u = 0;
    std::memcpy(&u, &x, sizeof(u));
    return u;
}

inline double toneAmplitude(const float* pcm, int frames, double hz, double rate) {
    double re = 0;
    double im = 0;
    for (int i = 0; i < frames; ++i) {
        const double w = 0.5 - 0.5 * std::cos(2 * M_PI * i / (frames - 1));
        const double ph = 2 * M_PI * hz * i / rate;
        re += w * pcm[static_cast<size_t>(i) * 2] * std::cos(ph);
        im -= w * pcm[static_cast<size_t>(i) * 2] * std::sin(ph);
    }
    return std::sqrt(re * re + im * im);
}

// a + w*(b-a) with contraction off, so a test expected value is not an FMA.
#pragma float_control(push)
#pragma clang fp contract(off)
inline double unfusedLerp(double a, double b, double w) { return a + w * (b - a); }
#pragma float_control(pop)

template <std::floating_point T>
inline void expectEqual(std::source_location where, const char* label, T actual, T expected) {
    if (actual != expected) {
        std::fprintf(
            stderr,
            "FAIL %s:%d: %s (got %.17g expected %.17g)\n",
            where.file_name(),
            static_cast<int>(where.line()),
            label,
            static_cast<double>(actual),
            static_cast<double>(expected));
        failureCount()++;
    }
}

template <typename T>
inline constexpr bool kStdCmpInt =
    std::integral<std::remove_cvref_t<T>> &&
    !std::same_as<std::remove_cvref_t<T>, bool> &&
    !std::same_as<std::remove_cvref_t<T>, char> &&
    !std::same_as<std::remove_cvref_t<T>, char8_t> &&
    !std::same_as<std::remove_cvref_t<T>, char16_t> &&
    !std::same_as<std::remove_cvref_t<T>, char32_t> &&
    !std::same_as<std::remove_cvref_t<T>, wchar_t>;

template <typename A, typename B>
inline void expectEqual(
    std::source_location where, const char* label, const A& actual, const B& expected) {
    bool mismatch = false;
    if constexpr (kStdCmpInt<A> && kStdCmpInt<B>) {
        mismatch = std::cmp_not_equal(actual, expected);
    } else {
        mismatch = (actual != expected);
    }
    if (mismatch) {
        std::fprintf(
            stderr,
            "FAIL %s:%d: %s (got %lld expected %lld)\n",
            where.file_name(),
            static_cast<int>(where.line()),
            label,
            testPrintScalar(actual),
            testPrintScalar(expected));
        failureCount()++;
    }
}

template <std::floating_point T>
inline void expectNear(
    std::source_location where,
    const char* label,
    T actual,
    T expected,
    T epsilon,
    bool exclusive) {
    const T diff = std::fabs(actual - expected);
    const bool ok = exclusive ? (diff < epsilon) : (diff <= epsilon);
    if (ok) {
        return;
    }
    std::fprintf(
        stderr,
        "FAIL %s:%d: %s (got %g expected %g)\n",
        where.file_name(),
        static_cast<int>(where.line()),
        label,
        static_cast<double>(actual),
        static_cast<double>(expected));
    failureCount()++;
}

struct BeltEntry {
    const char* name;
    int (*run)();
    bool selfSharded = false;
};

inline std::vector<BeltEntry>& registeredBelts() {
    static std::vector<BeltEntry> belts;
    return belts;
}

inline int registerBelt(const char* name, int (*run)(), bool selfSharded = false) {
    registeredBelts().push_back({name, run, selfSharded});
    return 0;
}

size_t currentShardIndex();
size_t currentShardCount();
bool claimSelfShardCase();

} // namespace quantap::native_test

#define QUANTAP_NATIVE_BELT_REG(name, fn, selfSharded) /* NOLINT(bugprone-macro-parentheses) */ \
    static const int quantap_belt_reg_##fn =                                                    \
        ::quantap::native_test::registerBelt(#name, &(fn), (selfSharded))

#define QUANTAP_NATIVE_BELT(name)                    \
    static int run##name();                          \
    QUANTAP_NATIVE_BELT_REG(name, run##name, false); \
    static int run##name()

#define QUANTAP_NATIVE_BELT_VOID(name)               \
    static void body##name();                        \
    static int run##name() {                         \
        body##name();                                \
        return 0;                                    \
    }                                                \
    QUANTAP_NATIVE_BELT_REG(name, run##name, false); \
    static void body##name()

#define QUANTAP_NATIVE_BELT_SELF_SHARDED(name)      \
    static int run##name();                         \
    QUANTAP_NATIVE_BELT_REG(name, run##name, true); \
    static int run##name()

#define QUANTAP_NATIVE_EXPECT(cond)                                 \
    do {                                                            \
        const bool quantapNativeExpectOk = static_cast<bool>(cond); \
        if (!quantapNativeExpectOk) {                               \
            quantap::native_test::expectFailed(                     \
                std::source_location::current(), #cond);            \
        }                                                           \
    } while (0)

#define QUANTAP_NATIVE_EXPECT_EQ(actual, expected) \
    quantap::native_test::expectEqual(             \
        std::source_location::current(), #actual, (actual), (expected))

/// Sample-rate style checks: |actual − expected| < 0.5 (exclusive).
#define QUANTAP_NATIVE_EXPECT_NEAR(actual, expected)                                       \
    quantap::native_test::expectNear(                                                      \
        std::source_location::current(), #actual " near " #expected, (actual), (expected), \
        0.5, true)

/// Grid / policy doubles: |actual − expected| ≤ 0.5.
#define QUANTAP_NATIVE_EXPECT_NEAR_INCL(actual, expected) \
    quantap::native_test::expectNear(                     \
        std::source_location::current(), #actual, (actual), (expected), 0.5, false)

#define QUANTAP_NATIVE_EXPECT_NEAR_EPS(actual, expected, eps) \
    quantap::native_test::expectNear(                         \
        std::source_location::current(), #actual, (actual), (expected), (eps), false)

#define QUANTAP_NATIVE_EXPECT_NEAR_EXCL_EPS(actual, expected, eps)                         \
    quantap::native_test::expectNear(                                                      \
        std::source_location::current(), #actual " near " #expected, (actual), (expected), \
        (eps), true)

#define QUANTAP_NATIVE_EXPECT_NEAR_FLOAT(actual, expected) \
    quantap::native_test::expectNear(                      \
        std::source_location::current(), #actual, (actual), (expected), 0.0001f, false)

/// Exact double constants and policy scalars: |actual − expected| < 1e-12.
#define QUANTAP_NATIVE_EXPECT_DBL(actual, expected) \
    QUANTAP_NATIVE_EXPECT_NEAR_EXCL_EPS(actual, expected, 1e-12)

#define QUANTAP_NATIVE_EXPECT_DBL9(actual, expected) \
    QUANTAP_NATIVE_EXPECT_NEAR_EXCL_EPS(actual, expected, 1e-9)

#define QUANTAP_NATIVE_EXPECT_FLOAT6(actual, expected) \
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(actual, expected, 1e-6f)

#define QUANTAP_NATIVE_EXPECT_FLOAT5(actual, expected) \
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(actual, expected, 1e-5f)
