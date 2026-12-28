#include "NativeTestAssert.hpp"
#include "QuantapDither.hpp"
#include "PCMRateConverter.h"
#include "QuantapPCMWord.hpp"
#include "TapGrid.h"
#include "TapPathTestSupport.hpp"
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>
#include "QuantapTestHooks.h"
#include "TapPathHandoff.h"
#include "LoopbackPull.h"
#include <atomic>
#include <thread>
#include "TapPathInternal.hpp"
#include <algorithm>
#include "TapPackTestHelpers.hpp"
#include "PCMFanoutRT.h"

namespace sub_0 {
namespace {

constexpr uint32_t kSeed = 0x7A9D1616u;

void oracleStrided(
    uint32_t state,
    double prevL,
    double prevR,
    const float* left,
    int leftStride,
    const float* right,
    int rightStride,
    int frames,
    int outBPS,
    uint8_t* out,
    uint32_t* stateOut,
    double* prevLOut,
    double* prevROut) {
    const int block = quantap_grid_classify_stereo(left, leftStride, right, rightStride, frames);
    uint8_t* p = out;
    const int bytes = outBPS < 2 ? 2 : (outBPS > 4 ? 4 : outBPS);
    for (int i = 0; i < frames; ++i) {
        const int32_t wl = quantap_grid_word(
            static_cast<double>(left[i * leftStride]), block, bytes, &state, &prevL, &prevR, 0);
        const int32_t wr = quantap_grid_word(
            static_cast<double>(right[i * rightStride]), block, bytes, &state, &prevL, &prevR, 1);
        quantap::pcm::storeBytes(p, wl, bytes);
        quantap::pcm::storeBytes(p + bytes, wr, bytes);
        p += 2 * bytes;
    }
    const bool blockExact = block == quantapGridInt16 || (block == quantapGridInt24 && bytes >= 3);
    if (!blockExact) {
        p = out;
        for (int i = 0; i < frames; ++i) {
            const float samples[2] = {left[i * leftStride], right[i * rightStride]};
            for (int ch = 0; ch < 2; ++ch) {
                if (!std::isfinite(samples[ch])) continue;
                const double x = (double)samples[ch];
                const int lattice = quantap_grid_of_source_float(samples[ch]);
                if (lattice == quantapGridInt16) {
                    int32_t word = (int32_t)(x * quantap::pcm::kInt16FullScale);
                    if (word > 32767) word = 32767;
                    if (word < -32768) word = -32768;
                    if (bytes == 3)
                        word <<= 8;
                    else if (bytes >= 4)
                        word <<= 16;
                    quantap::pcm::storeBytes(p + ch * bytes, word, bytes);
                } else if (lattice == quantapGridInt24 && bytes >= 3) {
                    int32_t word = (int32_t)(x * quantap::pcm::kInt24FullScale);
                    if (word > 8388607) word = 8388607;
                    if (word < -8388608) word = -8388608;
                    if (bytes >= 4) word <<= 8;
                    quantap::pcm::storeBytes(p + ch * bytes, word, bytes);
                }
            }
            p += 2 * bytes;
        }
    }
    *stateOut = state;
    *prevLOut = prevL;
    *prevROut = prevR;
}

void expectPackFloatMatchesOracle(
    const float* left,
    int leftStride,
    const float* right,
    int rightStride,
    int frames,
    int outBPS) {
    const int bytes = outBPS < 2 ? 2 : (outBPS > 4 ? 4 : outBPS);
    std::vector<uint8_t> got(static_cast<size_t>(frames) * 2 * static_cast<size_t>(bytes) + 16, 0x5A);
    std::vector<uint8_t> want(got.size(), 0x5A);
    std::vector<float> scratch(static_cast<size_t>(frames) + 8, 0);
    std::vector<int16_t> i16L(static_cast<size_t>(frames) + 8, 0);
    std::vector<int16_t> i16R(static_cast<size_t>(frames) + 8, 0);
    std::vector<int32_t> i32L(static_cast<size_t>(frames) + 8, 0);
    std::vector<int32_t> i32R(static_cast<size_t>(frames) + 8, 0);
    uint32_t state = kSeed;
    double prevL = 0;
    double prevR = 0;
    quantap_tap_pack_float(
        left,
        leftStride,
        right,
        rightStride,
        frames,
        outBPS,
        scratch.data(),
        i16L.data(),
        i16R.data(),
        i32L.data(),
        i32R.data(),
        &state,
        &prevL,
        &prevR,
        got.data());
    uint32_t wantState = kSeed;
    double wantPrevL = 0;
    double wantPrevR = 0;
    oracleStrided(
        kSeed,
        0,
        0,
        left,
        leftStride,
        right,
        rightStride,
        frames,
        outBPS,
        want.data(),
        &wantState,
        &wantPrevL,
        &wantPrevR);
    QUANTAP_NATIVE_EXPECT_EQ(std::memcmp(got.data(), want.data(), got.size()), 0);
    QUANTAP_NATIVE_EXPECT_EQ(state, wantState);
    QUANTAP_NATIVE_EXPECT_DBL(prevL, wantPrevL);
    QUANTAP_NATIVE_EXPECT_DBL(prevR, wantPrevR);
}

void testOffGridPlanarAndStrided() {
    const float left[17] = {
        0.1f, -0.3f, 0.7f, -0.9f, 0.05f, 1.2f, -1.5f, 0.0f,
        0.33333334f, -0.1251f, 0.8f, 0.01f, -0.01f, 0.4999f, 0.9f, -0.6f, 0.2f};
    const float right[17] = {
        -0.2f, 0.4f, -0.6f, 0.95f, -0.05f, -1.1f, 1.4f, 0.0f,
        -0.33333334f, 0.1251f, -0.8f, -0.01f, 0.01f, -0.4999f, -0.9f, 0.6f, -0.2f};
    const int lengths[] = {1, 2, 3, 4, 5, 8, 17};
    const int pipes[] = {2, 3, 4};
    for (int pipe : pipes) {
        for (int n : lengths) {
            expectPackFloatMatchesOracle(left, 1, right, 1, n, pipe);
        }
    }
    // Stride 2 from an interleaved buffer.
    float interleaved[34];
    for (int i = 0; i < 17; ++i) {
        interleaved[i * 2] = left[i];
        interleaved[i * 2 + 1] = right[i];
    }
    for (int pipe : pipes) {
        expectPackFloatMatchesOracle(interleaved, 2, interleaved + 1, 2, 17, pipe);
    }
}

void testNonFiniteAndClip() {
    const float left[] = {NAN, INFINITY, -INFINITY, 2.0f, -2.0f, 0.1f};
    const float right[] = {0.2f, NAN, 1.0f, -INFINITY, 0.3f, INFINITY};
    expectPackFloatMatchesOracle(left, 1, right, 1, 6, 3);
    expectPackFloatMatchesOracle(left, 1, right, 1, 6, 4);
}

void testNarrowExact24To16() {
    // 1/2^23 is 24-bit exact in float and not 16-bit exact, so the 16-bit
    // pipe takes the dithered narrow path rather than the exact widen path.
    const float step = 1.0f / 8388608.0f;
    float left[8];
    float right[8];
    for (int i = 0; i < 8; ++i) {
        left[i] = step * static_cast<float>(2 * i + 1);
        right[i] = -step * static_cast<float>(2 * i + 1);
    }
    expectPackFloatMatchesOracle(left, 1, right, 1, 8, 2);
}

void testSrcPackMatchesOracle() {
    const double interleaved[] = {
        0.1, -0.2, 0.7, 0.3, NAN, 0.4, 1.5, -1.5, 0.0, 0.1251, -0.9, 0.05};
    const int frames = 6;
    const int pipes[] = {2, 3, 4};
    for (int pipe : pipes) {
        QuantapSRCHPTPDF gotD{kSeed, 0.0, 0.0};
        QuantapSRCHPTPDF wantD{kSeed, 0.0, 0.0};
        std::vector<uint8_t> got(static_cast<size_t>(frames) * 8, 0x5A);
        std::vector<uint8_t> want(got.size(), 0x5A);
        const QuantapSRCPeaks gotP = quantap_src_pack(interleaved, frames, pipe, &gotD, got.data());
        const QuantapSRCGrid grid = quantap_src_grid_of(pipe);
        uint8_t* p = want.data();
        const double* s = interleaved;
        for (int i = 0; i < frames; ++i) {
            const int32_t wl = quantap_src_pack_word(
                s[0], grid, quantap::ditherHighPass(wantD.state, wantD.prevL));
            const int32_t wr = quantap_src_pack_word(
                s[1], grid, quantap::ditherHighPass(wantD.state, wantD.prevR));
            quantap_src_pack_write(wl, grid.bytes, p);
            quantap_src_pack_write(wr, grid.bytes, p + grid.bytes);
            p += 2 * grid.bytes;
            s += 2;
        }
        QUANTAP_NATIVE_EXPECT_EQ(std::memcmp(got.data(), want.data(), got.size()), 0);
        QUANTAP_NATIVE_EXPECT_EQ(gotD.state, wantD.state);
        QUANTAP_NATIVE_EXPECT_DBL(gotD.prevL, wantD.prevL);
        QUANTAP_NATIVE_EXPECT_DBL(gotD.prevR, wantD.prevR);
        (void)gotP;
    }
}

void testRemoveFadeKeepsExactSamplesAndDitheredFade() {
    constexpr int frames = 48;
    std::vector<float> left(frames);
    std::vector<float> right(frames);
    for (int i = 0; i < frames; ++i) {
        const int v = 1200 + i * 13;
        left[(size_t)i] = (float)v / 32768.0f;
        right[(size_t)i] = (float)(-v) / 32768.0f;
    }
    left[40] = 1500.25f / 32768.0f;
    right[40] = -1500.25f / 32768.0f;
    // A 24-bit exact sample that is not on the 16-bit grid.
    left[41] = (float)((12345 << 8) + 37) / 8388608.0f;
    right[41] = -(float)((12345 << 8) + 37) / 8388608.0f;
    // Non-finite samples must not be overwritten with 0.0.
    left[42] = INFINITY;
    right[42] = -INFINITY;

    auto pack = [&](int remove, std::vector<uint8_t>& got) {
        quantap_pcm_splice_fade_remove_set(remove);
        got.assign((size_t)frames * 6, 0);
        std::vector<float> scratch(frames + 4, 0);
        std::vector<int16_t> i16L(frames + 4, 0), i16R(frames + 4, 0);
        std::vector<int32_t> i32L(frames + 4, 0), i32R(frames + 4, 0);
        uint32_t state = 0x12345678u;
        double prevL = 0, prevR = 0;
        quantap_tap_pack_float(
            left.data(), 1, right.data(), 1, frames, 3,
            scratch.data(), i16L.data(), i16R.data(), i32L.data(), i32R.data(),
            &state, &prevL, &prevR, got.data());
    };

    std::vector<uint8_t> fadeKept, fadeRemoved;
    pack(0, fadeKept);
    pack(1, fadeRemoved);
    for (const auto& got : {fadeKept, fadeRemoved}) {
        for (int i = 0; i < frames; ++i) {
            if (i == 40 || i == 41 || i == 42) continue;
            const int v = 1200 + i * 13;
            QUANTAP_NATIVE_EXPECT_EQ(quantap::pcm::loadNative(got.data() + i * 6, 3), v << 8);
            QUANTAP_NATIVE_EXPECT_EQ(quantap::pcm::loadNative(got.data() + i * 6 + 3, 3), (-v) << 8);
        }
        QUANTAP_NATIVE_EXPECT_EQ(quantap::pcm::loadNative(got.data() + 41 * 6, 3), (12345 << 8) + 37);
        QUANTAP_NATIVE_EXPECT_EQ(quantap::pcm::loadNative(got.data() + 41 * 6 + 3, 3), -((12345 << 8) + 37));
    }
    std::vector<uint8_t> dithered(fadeKept.size(), 0);
    uint32_t state = 0x12345678u;
    double prevL = 0, prevR = 0;
    oracleStrided(
        state, prevL, prevR, left.data(), 1, right.data(), 1, frames, 3,
        dithered.data(), &state, &prevL, &prevR);
    QUANTAP_NATIVE_EXPECT_EQ(std::memcmp(fadeKept.data() + 40 * 6, dithered.data() + 40 * 6, 6), 0);
    QUANTAP_NATIVE_EXPECT_EQ(std::memcmp(fadeRemoved.data() + 40 * 6, dithered.data() + 40 * 6, 6), 0);
    QUANTAP_NATIVE_EXPECT_EQ(std::memcmp(fadeKept.data() + 42 * 6, dithered.data() + 42 * 6, 6), 0);
    QUANTAP_NATIVE_EXPECT_EQ(std::memcmp(fadeRemoved.data() + 42 * 6, dithered.data() + 42 * 6, 6), 0);
    quantap_pcm_splice_fade_remove_set(0);
}

} // namespace

QUANTAP_NATIVE_TEST(TapGridDitherPackPolicyTests) {
    testOffGridPlanarAndStrided();
    testNonFiniteAndClip();
    testNarrowExact24To16();
    testSrcPackMatchesOracle();
    testRemoveFadeKeepsExactSamplesAndDitheredFade();
    return 0;
}

} // namespace sub_0

namespace sub_1 {
namespace {

AudioBufferList makeSilentABL(int bytesPerBuffer) {
    static uint8_t storage[8192];
    auto list = quantap::native_test::makeStereoABL(storage, static_cast<UInt32>(bytesPerBuffer));
    std::memset(storage, 0, sizeof(storage));
    return list;
}

void testTeardownWaitsForInflightIOProc() {
    QuantapTapHandoff* handoff = quantap_tap_handoff_create(nullptr, nullptr);
    QUANTAP_NATIVE_EXPECT(handoff != nullptr);
    std::atomic<bool> started{false};
    std::atomic<bool> stop{false};
    AudioBufferList abl = makeSilentABL(256);
    std::thread io([&] {
        while (!stop.load(std::memory_order_acquire)) {
            started.store(true, std::memory_order_release);
            (void)quantapTapIOProc(
                0, nullptr, &abl, nullptr, nullptr, nullptr, handoff);
        }
    });
    while (!started.load(std::memory_order_acquire)) {
        std::this_thread::yield();
    }
    // ioInflight is scoped to quantapTapIOProc (HandoffIOScope); teardown
    // retire+quiesce must drain any in-flight call.
    std::thread teardown([&] { quantap_tap_handoff_teardown(handoff); });
    stop.store(true, std::memory_order_release);
    io.join();
    teardown.join();
}

void testRetiredIOProcDoesNotTouchSlots() {
    QuantapTapHandoff* handoff = quantap_tap_handoff_create(nullptr, nullptr);
    QUANTAP_NATIVE_EXPECT(handoff != nullptr);
    quantap_tap_handoff_retire(handoff);
    QUANTAP_NATIVE_EXPECT(quantap_tap_handoff_is_retired(handoff) != 0);
    QUANTAP_NATIVE_EXPECT(quantap_tap_handoff_retire_epoch(handoff) == 1);
    AudioBufferList abl = makeSilentABL(256);
    const OSStatus err = quantapTapIOProc(
        0, nullptr, &abl, nullptr, nullptr, nullptr, handoff);
    QUANTAP_NATIVE_EXPECT(err == noErr);
    QUANTAP_NATIVE_EXPECT(quantap_tap_handoff_io_inflight(handoff) == 0);
    quantap_tap_handoff_finish_destroy(handoff);
}

void testFinishDestroyDrainsPendingBeforeFree() {
    struct GateCtx {
        std::atomic<bool> entered{false};
        std::atomic<bool> release{false};
        std::atomic<int> consumed{0};
    } gate;
    auto consume = [](void* raw, const AudioBufferList*) {
        auto* g = static_cast<GateCtx*>(raw);
        if (!g->entered.exchange(true, std::memory_order_acq_rel)) {
            while (!g->release.load(std::memory_order_acquire)) {
                __asm__ __volatile__("yield");
            }
        }
        g->consumed.fetch_add(1, std::memory_order_release);
    };
    QuantapTapHandoff* handoff = quantap_tap_handoff_create(consume, &gate);
    QUANTAP_NATIVE_EXPECT(handoff != nullptr);
    AudioBufferList abl = makeSilentABL(256);
    (void)quantapTapIOProc(0, nullptr, &abl, nullptr, nullptr, nullptr, handoff);
    while (!gate.entered.load(std::memory_order_acquire)) {
        std::this_thread::yield();
    }
    // Worker is blocked on slot 1, so slot 2 stays pending deterministically.
    (void)quantapTapIOProc(0, nullptr, &abl, nullptr, nullptr, nullptr, handoff);
    QUANTAP_NATIVE_EXPECT(quantap_tap_handoff_pending(handoff) > 0);
    quantap_tap_handoff_retire(handoff);
    gate.release.store(true, std::memory_order_release);
    quantap_tap_handoff_finish_destroy(handoff);
    QUANTAP_NATIVE_EXPECT_EQ(gate.consumed.load(std::memory_order_acquire), 2);
}

void testLoopbackPublishStopsAfterRetire() {
    QuantapLoopbackPull* pull = quantap_loopback_pull_create();
    QuantapTapHandoff* handoff = quantap_tap_handoff_create(nullptr, nullptr);
    QUANTAP_NATIVE_EXPECT(pull != nullptr);
    QUANTAP_NATIVE_EXPECT(handoff != nullptr);
    AudioBufferList abl = makeSilentABL(256);
    quantap_loopback_pull_bind(pull, nullptr, &abl, 1, 2, 1, 8, 256, handoff);
    quantap_tap_handoff_retire(handoff);
    quantap_loopback_pull_publish(pull);
    QUANTAP_NATIVE_EXPECT(quantap_tap_handoff_pending(handoff) == 0);
    quantap_loopback_pull_bind(pull, nullptr, nullptr, 0, 0, 0, 0, 0, nullptr);
    quantap_tap_handoff_finish_destroy(handoff);
    quantap_loopback_pull_destroy(pull);
}

} // namespace

void testTapHandoffBridgePolicy(void) {
    testTeardownWaitsForInflightIOProc();
    testRetiredIOProcDoesNotTouchSlots();
    testFinishDestroyDrainsPendingBeforeFree();
    testLoopbackPublishStopsAfterRetire();
}

QUANTAP_NATIVE_TEST_VOID(TapHandoffBridgePolicyTests) {
    testTapHandoffBridgePolicy();
}

} // namespace sub_1

namespace sub_2 {
namespace {

struct BufferList3 {
    UInt32 mNumberBuffers;
    AudioBuffer mBuffers[3];
};

using quantap::native_test::bitsOf;

void store24(uint8_t* p, int32_t native) {
    const uint32_t u = (uint32_t)native;
    p[0] = (uint8_t)u;
    p[1] = (uint8_t)(u >> 8);
    p[2] = (uint8_t)(u >> 16);
}

int32_t pattern24(int i) {
    const int32_t words[] = {0, 1, -1, 0x7FFFFF, -0x800000, 2, 512, 0x123456};
    return words[i % 8];
}

void scalarPeaks(const AudioBufferList* abl, const QuantapTapPathPlan& plan, int frames, float* pl, float* pr) {
    *pl = 0;
    *pr = 0;
    const int channels = std::max(plan.channels, 1);
    const bool split = plan.planar && channels > 1 && abl->mNumberBuffers > 1 && abl->mBuffers[1].mData != nullptr;
    const auto* base = (const uint8_t*)abl->mBuffers[0].mData;
    const auto* right = split ? (const uint8_t*)abl->mBuffers[1].mData : base;
    const int step = plan.planar ? 1 : channels;
    const int rOff = !plan.planar && channels > 1 ? 1 : 0;
    const int c = std::max(plan.containerBytes, 1);
    if (base == nullptr || frames <= 0) return;
    for (int i = 0; i < frames; ++i) {
        considerWord(loadPCMWord(base + i * step * c, c, plan.bits, plan.alignedHigh), pl);
        considerWord(loadPCMWord(right + (i * step + rOff) * c, c, plan.bits, plan.alignedHigh), pr);
    }
}

void expectPeaks(BufferList3& list, const QuantapTapPathPlan& plan, int frames) {
    float wantL = 0;
    float wantR = 0;
    float gotL = 0;
    float gotR = 0;
    auto* abl = reinterpret_cast<AudioBufferList*>(&list);
    scalarPeaks(abl, plan, frames, &wantL, &wantR);
    ablPeaks(abl, plan, frames, &gotL, &gotR);
    QUANTAP_NATIVE_EXPECT_EQ(bitsOf(gotL), bitsOf(wantL));
    QUANTAP_NATIVE_EXPECT_EQ(bitsOf(gotR), bitsOf(wantR));
}

void testInt24PeaksMatchTheOneSampleWalk() {
    const int frames[] = {1, 3, 4, 5, 8, 9};
    const int channels[] = {1, 2, 3};
    for (int planar = 0; planar <= 1; ++planar) {
        for (int ch : channels) {
            for (int n : frames) {
                std::vector<uint8_t> plane[3];
                BufferList3 list{};
                list.mNumberBuffers = planar ? (UInt32)ch : 1;
                const int samples = planar ? n : n * ch;
                for (int b = 0; b < (planar ? ch : 1); ++b) {
                    plane[b].assign((size_t)samples * 3, 0);
                    for (int i = 0; i < samples; ++i) store24(plane[b].data() + i * 3, pattern24(i + b * 5));
                    list.mBuffers[b] = {1, (UInt32)plane[b].size(), plane[b].data()};
                }
                QuantapTapPathPlan plan{};
                plan.planar = planar;
                plan.channels = ch;
                plan.containerBytes = 3;
                plan.bits = 24;
                plan.isFloat = 0;
                expectPeaks(list, plan, n);
            }
        }
    }
}

int scalarHas(const AudioBufferList* abl, const QuantapTapPathPlan* plan, int frames) {
    if (abl == nullptr || plan == nullptr || frames <= 0) return 0;
    const int channels = std::max((int)plan->channels, 1);
    const int container = std::max((int)plan->containerBytes, 1);
    if (plan->planar) {
        const int buffers = std::min((int)abl->mNumberBuffers, channels);
        for (int b = 0; b < buffers; ++b) {
            const auto* s = (const uint8_t*)abl->mBuffers[b].mData;
            if (s == nullptr) continue;
            for (int i = 0; i < frames; ++i) {
                if (loadPCMWord(s + i * container, container, plan->bits, plan->alignedHigh) != 0) return 1;
            }
        }
        return 0;
    }
    const auto* src = (const uint8_t*)abl->mBuffers[0].mData;
    if (src == nullptr) return 0;
    const int stride = container * channels;
    for (int i = 0; i < frames; ++i) {
        const uint8_t* frame = src + i * stride;
        for (int c = 0; c < channels; ++c) {
            if (loadPCMWord(frame + c * container, container, plan->bits, plan->alignedHigh) != 0) return 1;
        }
    }
    return 0;
}

void expectHas(BufferList3& list, const QuantapTapPathPlan& plan, int frames) {
    auto* abl = reinterpret_cast<AudioBufferList*>(&list);
    QUANTAP_NATIVE_EXPECT_EQ(bufferHasSample(abl, &plan, frames), scalarHas(abl, &plan, frames));
}

void fillWords(std::vector<uint8_t>& bytes, int container, int count, int32_t word) {
    bytes.assign((size_t)count * (size_t)container, 0);
    for (int i = 0; i < count; ++i) {
        uint8_t* p = bytes.data() + (size_t)i * (size_t)container;
        const uint32_t u = (uint32_t)word;
        p[0] = (uint8_t)u;
        if (container > 1) p[1] = (uint8_t)(u >> 8);
        if (container > 2) p[2] = (uint8_t)(u >> 16);
        if (container > 3) p[3] = (uint8_t)(u >> 24);
    }
}

void testSilenceMatchesTheWordWalk() {
    const int frames[] = {1, 5, 6, 8, 17};
    for (int planar = 0; planar <= 1; ++planar) {
        for (int ch : {1, 2, 6}) {
            for (int n : frames) {
                const int count = planar ? n : n * ch;
                std::vector<uint8_t> plane[3];
                BufferList3 list{};
                list.mNumberBuffers = planar ? (UInt32)std::min(ch, 3) : 1;
                const int buffers = (int)list.mNumberBuffers;
                for (int b = 0; b < buffers; ++b) {
                    fillWords(plane[b], 3, count, 0);
                    list.mBuffers[b] = {1, (UInt32)plane[b].size(), plane[b].data()};
                }
                const auto plan = quantap::native_test::makeIntegerTapPlan(ch, 3, 24, 0, planar);
                expectHas(list, plan, n);
                if (!plane[0].empty()) {
                    plane[0][0] = 1;
                    expectHas(list, plan, n);
                    plane[0][0] = 0;
                }
                if (plane[0].size() > 16) {
                    plane[0][16] = 0x80;
                    expectHas(list, plan, n);
                    plane[0][16] = 0;
                }
                if (buffers > 1) {
                    plane[1][plane[1].size() / 2] = 2;
                    expectHas(list, plan, n);
                }
            }
        }
    }

    std::vector<uint8_t> words;
    BufferList3 list{};
    list.mNumberBuffers = 1;
    auto plan = quantap::native_test::makeIntegerTapPlan(2, 4, 24, 0, 0);
    fillWords(words, 4, 16, 0);
    list.mBuffers[0] = {2, (UInt32)words.size(), words.data()};
    expectHas(list, plan, 8);
    reinterpret_cast<int32_t*>(words.data())[0] = (int32_t)0xFF000000;
    expectHas(list, plan, 8);
    reinterpret_cast<int32_t*>(words.data())[0] = 0;
    reinterpret_cast<int32_t*>(words.data())[3] = 1;
    expectHas(list, plan, 8);
    reinterpret_cast<int32_t*>(words.data())[3] = 0;
    reinterpret_cast<int32_t*>(words.data())[4] = (int32_t)0x00800000;
    expectHas(list, plan, 8);

    plan.alignedHigh = 1;
    reinterpret_cast<int32_t*>(words.data())[4] = 0;
    reinterpret_cast<int32_t*>(words.data())[1] = (int32_t)0xFF000000;
    expectHas(list, plan, 8);

    plan.alignedHigh = 0;
    plan.bits = 32;
    plan.containerBytes = 4;
    expectHas(list, plan, 8);

    plan.alignedHigh = 0;
    plan.bits = 24;
    plan.containerBytes = 4;
    plan.channels = 1;
    fillWords(words, 4, 5, 0);
    list.mBuffers[0] = {1, (UInt32)words.size(), words.data()};
    reinterpret_cast<int32_t*>(words.data())[4] = 1;
    expectHas(list, plan, 5);

    plan.bits = 16;
    plan.containerBytes = 2;
    plan.channels = 2;
    fillWords(words, 2, 20, 0);
    list.mBuffers[0] = {2, (UInt32)words.size(), words.data()};
    expectHas(list, plan, 10);
    words[9] = 1;
    expectHas(list, plan, 10);

    plan.containerBytes = 5;
    plan.bits = 24;
    plan.channels = 1;
    plan.planar = 0;
    fillWords(words, 5, 6, 0);
    list.mBuffers[0] = {1, (UInt32)words.size(), words.data()};
    expectHas(list, plan, 6);
    words[5 * 5] = 1;
    expectHas(list, plan, 6);

    QUANTAP_NATIVE_EXPECT_EQ(bufferHasSample(nullptr, &plan, 6), 0);
    QUANTAP_NATIVE_EXPECT_EQ(bufferHasSample(reinterpret_cast<AudioBufferList*>(&list), nullptr, 6), 0);
    QUANTAP_NATIVE_EXPECT_EQ(bufferHasSample(reinterpret_cast<AudioBufferList*>(&list), &plan, 0), 0);
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(TapInt24PeakSilencePolicyTests) {
    testInt24PeaksMatchTheOneSampleWalk();
    testSilenceMatchesTheWordWalk();
}

} // namespace sub_2

namespace sub_3 {
namespace {

using quantap::native_test::tap_pack::scalarWordIngress;
inline auto scalarWord(auto... a) { return scalarWordIngress(a...); }
using quantap::native_test::tap_pack::scalarPeakIngress;
inline auto scalarPeak(auto... a) { return scalarPeakIngress(a...); }
using quantap::native_test::tap_pack::expectFloatBits;
inline void expectBits(float g, float w) { expectFloatBits(g, w); }

struct OneList {
    UInt32 mNumberBuffers;
    AudioBuffer mBuffers[1];
};

void expectPack(int container, int bits, int alignedHigh, int channels, int frames, int seed) {
    const int ch = channels < 1 ? 1 : channels;
    const int srcBytes = frames * container * ch;
    std::vector<uint8_t> src((size_t)srcBytes + 16, 0xA5);
    for (int i = 0; i < srcBytes; ++i) src[(size_t)i] = (uint8_t)(seed + i * 13);
    std::vector<int32_t> want((size_t)frames * 2, 0);
    float wantL = 0;
    float wantR = 0;
    for (int i = 0; i < frames; ++i) {
        const uint8_t* frame = src.data() + i * container * ch;
        const int32_t wl = scalarWord(frame, container, bits, alignedHigh);
        const int32_t wr = ch > 1 ? scalarWord(frame + container, container, bits, alignedHigh) : wl;
        want[(size_t)i * 2] = wl;
        want[(size_t)i * 2 + 1] = wr;
        const float aL = scalarPeak(wl);
        const float aR = scalarPeak(wr);
        if (aL > wantL) wantL = aL;
        if (aR > wantR) wantR = aR;
    }
    std::vector<uint8_t> out((size_t)frames * 8 + 8, 0xA5);
    OneList list{};
    list.mNumberBuffers = 1;
    list.mBuffers[0] = {2, (UInt32)srcBytes, src.data()};
    const auto plan = quantap::native_test::makeIntegerTapPlan(channels, container, bits, alignedHigh, 0);
    float gotL = -1;
    float gotR = -1;
    const bool ok = packIntegerIngress(
        reinterpret_cast<AudioBufferList*>(&list), &plan, frames, out.data(), &gotL, &gotR);
    QUANTAP_NATIVE_EXPECT(ok);
    QUANTAP_NATIVE_EXPECT(std::memcmp(out.data(), want.data(), (size_t)frames * 8) == 0);
    for (int i = 0; i < 8; ++i) QUANTAP_NATIVE_EXPECT_EQ((int)out[(size_t)frames * 8 + i], 0xA5);
    expectBits(gotL, wantL);
    expectBits(gotR, wantR);
}

void testInterleavedMatrix() {
    const int containers[] = {1, 2, 3, 4, 5};
    const int frames[] = {1, 3, 4, 5, 7, 8, 9, 11};
    const int channels[] = {0, 1, 2, 3, 6};
    for (int container : containers) {
        for (int n : frames) {
            for (int ch : channels) {
                const int bits = container >= 4 ? 24 : 16;
                expectPack(container, bits, 0, ch, n, 5 + container * 8 + n + ch);
                if (container == 4) {
                    expectPack(container, 24, 1, ch, n, 21 + n + ch);
                    expectPack(container, 32, 0, ch, n, 33 + n);
                    expectPack(container, 32, 1, ch, n, 44 + n);
                }
            }
        }
    }
}

void testInterleavedKnownInt16() {
    alignas(16) int16_t src[16] = {1, 2, -1, 0, -32768, 4, 0, 0, 5, 6, 7, 8, 9, 10, 11, 12};
    OneList list{};
    list.mNumberBuffers = 1;
    list.mBuffers[0] = {2, sizeof(src), src};
    const auto plan = quantap::native_test::makeIntegerTapPlan(2, 2, 16);
    int32_t out[16] = {};
    float peakL = 0;
    float peakR = 0;
    QUANTAP_NATIVE_EXPECT(packIntegerIngress(
        reinterpret_cast<AudioBufferList*>(&list), &plan, 8, reinterpret_cast<uint8_t*>(out), &peakL, &peakR));
    QUANTAP_NATIVE_EXPECT_EQ(out[0], 65536);
    QUANTAP_NATIVE_EXPECT_EQ(out[1], 131072);
    QUANTAP_NATIVE_EXPECT_EQ(out[2], (int32_t)0xFFFF0000);
    QUANTAP_NATIVE_EXPECT_EQ(out[4], (int32_t)0x80000000);
    expectBits(peakL, 1.0f);
}

void testInterleavedInt24Min() {
    const uint8_t src[24] = {
        0x00, 0x00, 0x80, 0xFF, 0xFF, 0xFF,
        0x01, 0x00, 0x00, 0x02, 0x00, 0x00,
        0, 0, 0, 0, 0, 0,
        0, 0, 0, 0, 0, 0};
    OneList list{};
    list.mNumberBuffers = 1;
    list.mBuffers[0] = {2, 24, const_cast<uint8_t*>(src)};
    const auto plan = quantap::native_test::makeIntegerTapPlan(2, 3, 24);
    int32_t out[8] = {};
    float peakL = 0;
    float peakR = 0;
    QUANTAP_NATIVE_EXPECT(packIntegerIngress(
        reinterpret_cast<AudioBufferList*>(&list), &plan, 4, reinterpret_cast<uint8_t*>(out), &peakL, &peakR));
    QUANTAP_NATIVE_EXPECT_EQ(out[0], (int32_t)0x80000000);
    QUANTAP_NATIVE_EXPECT_EQ(out[1], (int32_t)0xFFFFFF00);
    QUANTAP_NATIVE_EXPECT_EQ(out[2], 256);
    QUANTAP_NATIVE_EXPECT_EQ(out[3], 512);
    float wantL = 0;
    float wantR = 0;
    for (int i = 0; i < 4; ++i) {
        const float aL = scalarPeak(scalarWord(src + i * 6, 3, 24, 0));
        const float aR = scalarPeak(scalarWord(src + i * 6 + 3, 3, 24, 0));
        if (aL > wantL) wantL = aL;
        if (aR > wantR) wantR = aR;
    }
    expectBits(peakL, wantL);
    expectBits(peakR, wantR);
}

void testInterleavedRejectsNullData() {
    const auto plan = quantap::native_test::makeIntegerTapPlan(2, 2);
    uint8_t out[8] = {};
    OneList list{};
    list.mNumberBuffers = 1;
    QUANTAP_NATIVE_EXPECT(!packIntegerIngress(
        reinterpret_cast<AudioBufferList*>(&list), &plan, 1, out, nullptr, nullptr));
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(TapIntegerIngressInterleavedPolicyTests) {
    testInterleavedKnownInt16();
    testInterleavedInt24Min();
    testInterleavedMatrix();
    testInterleavedRejectsNullData();
}

} // namespace sub_3
