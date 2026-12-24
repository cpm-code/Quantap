#include "NativeTestAssert.hpp"
#include "TapPath.h"
#include "TapPathInternal.hpp"
#include "TapPathTestSupport.hpp"
#include "TapGridBins.h"
#include "TapSlidingGridTestHelpers.hpp"
#include "LockFreePCMRingBuffer.h"
#include "QuantapTestHooks.h"

#include <AudioToolbox/AudioToolbox.h>
#include <atomic>
#include <cstring>
#include <functional>
#include <thread>
#include <vector>

namespace TapPathEgressHoldPolicyTestsSupport {
using quantap::sliding_grid_test::kOffUnitDyadicShapeBad;

constexpr int kPackedBpf24Stereo = 6;

struct FloatTapFixture {
    QuantapPCMRing* ring = nullptr;
    QuantapTapPath* path = nullptr;
    int frames = 0;
    int bpf = kPackedBpf24Stereo;
    double rate = 0.0;
    std::vector<float> scratch;

    ~FloatTapFixture() {
        if (path != nullptr) {
            quantap_tap_path_destroy(path);
        }
        if (ring != nullptr) {
            quantap_pcm_ring_storage_destroy(ring);
        }
    }

    bool open(double sampleRate, int frameCount) {
        frames = frameCount;
        rate = sampleRate;
        ring = quantap_pcm_ring_storage_create(8 * 1024 * 1024);
        path = quantap_tap_path_create();
        if (ring == nullptr || path == nullptr) {
            return false;
        }
        const int ceiling = frames * bpf * 32;
        quantap_pcm_ring_storage_set_producer_ceiling(ring, ceiling);
        auto plan = quantap::native_test::makeDefaultTapPathPlan(
            nullptr, quantap_pcm_ring_storage_raw(ring), 1, 1, 4, 2, 32, rate);
        plan.outBytesPerSample = 3;
        plan.outChannels = 2;
        plan.packedBytesPerFrame = bpf;
        plan.packedCeiling = ceiling;
        plan.ioStartArmed = 1;
        quantap_tap_path_set_plan(path, &plan);
        scratch.assign((size_t)frames * 2, 0.f);
        return true;
    }

    void push(const std::function<float(int)>& fill) {
        for (int i = 0; i < frames; ++i) {
            const float s = fill(i);
            scratch[(size_t)i * 2] = s;
            scratch[(size_t)i * 2 + 1] = s;
        }
        auto abl = quantap::native_test::makeStereoABL(scratch.data(), (UInt32)(scratch.size() * sizeof(float)));
        quantap_tap_path_on_buffer(path, &abl, 0);
    }

    size_t ringBytes() const { return quantap_pcm_ring_storage_available(ring); }

    std::vector<uint8_t> drainAll() {
        const size_t n = ringBytes();
        std::vector<uint8_t> out(n);
        if (n > 0) {
            const size_t got = quantap_pcm_ring_storage_read(ring, out.data(), (intptr_t)n);
            QUANTAP_NATIVE_EXPECT_EQ((int)got, (int)n);
        }
        return out;
    }

    void pushConsume(const std::function<float(int)>& fill) {
        for (int i = 0; i < frames; ++i) {
            const float s = fill(i);
            scratch[(size_t)i * 2] = s;
            scratch[(size_t)i * 2 + 1] = s;
        }
        auto abl = quantap::native_test::makeStereoABL(scratch.data(), (UInt32)(scratch.size() * sizeof(float)));
        quantapTapPathConsume(path, &abl);
    }
};

} // namespace TapPathEgressHoldPolicyTestsSupport

namespace {
using namespace TapPathEgressHoldPolicyTestsSupport;

using quantap::sliding_grid_test::kOffUnitDyadicShapeBad;

bool frameSilent(const uint8_t* bytes, int len) {
    for (int i = 0; i < len; ++i) {
        if (bytes[i] != 0) {
            return false;
        }
    }
    return true;
}

void testEgressHoldNilSafe() {
    quantap_tap_path_arm_egress_on_first_sample(nullptr);
    quantap_tap_path_arm_egress_for_seek(nullptr);
    quantap_tap_path_note_seek_scrub_issued(nullptr);
    quantap_tap_path_disarm_egress_hold(nullptr);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_path_egress_hold_state(nullptr), 0);
}

void testEgressPauseThenFirstSoundingIOProc() {
    constexpr int frames = 2048;
    FloatTapFixture fx;
    if (!fx.open(192000.0, frames)) {
        QUANTAP_NATIVE_EXPECT(false);
        return;
    }
    fx.push([](int) { return 0.25f; });
    QUANTAP_NATIVE_EXPECT_EQ((int)fx.ringBytes(), frames * fx.bpf);

    quantap_tap_path_arm_egress_on_first_sample(fx.path);
    fx.push([](int) { return 0.25f; });
    QUANTAP_NATIVE_EXPECT_EQ((int)fx.ringBytes(), frames * fx.bpf);

    fx.push([](int) { return 0.f; });
    QUANTAP_NATIVE_EXPECT_EQ((int)fx.ringBytes(), frames * fx.bpf);

    const int lead = 100;
    fx.push([](int i) { return i < lead ? 0.f : 0.25f; });
    QUANTAP_NATIVE_EXPECT_EQ((int)fx.ringBytes(), frames * 2 * fx.bpf);

    auto packed = fx.drainAll();
    QUANTAP_NATIVE_EXPECT_EQ((int)packed.size(), frames * 2 * fx.bpf);
    const int soundingOff = frames * fx.bpf;
    QUANTAP_NATIVE_EXPECT(frameSilent(packed.data() + soundingOff, lead * fx.bpf));
    QUANTAP_NATIVE_EXPECT(!frameSilent(packed.data() + soundingOff + lead * fx.bpf, fx.bpf));

    fx.push([](int i) { return i < lead ? 0.25f : kOffUnitDyadicShapeBad; });
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_path_ioproc_first_off(fx.path), lead);
}

void testEgressSeekHoldMarkersAndDisarm() {
    constexpr int frames = 2048;
    const double rate = 176400.0;
    FloatTapFixture fx;
    if (!fx.open(rate, frames)) {
        QUANTAP_NATIVE_EXPECT(false);
        return;
    }
    const QuantapGridThresholds grid = quantap_grid_thresholds();
    const float good = (float)((double)0x123456 / grid.scale24);
    const float splice = kOffUnitDyadicShapeBad;

    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_path_egress_hold_state(fx.path), 0);
    fx.push([good](int) { return good; });
    QUANTAP_NATIVE_EXPECT_EQ((int)fx.ringBytes(), frames * fx.bpf);
    fx.drainAll();

    quantap_tap_path_arm_egress_for_seek(fx.path);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_path_egress_hold_state(fx.path), 3);
    fx.push([good](int) { return good; });
    fx.push([splice](int) { return splice; });
    fx.push([](int) { return 0.f; });
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_path_egress_hold_state(fx.path), 3);
    QUANTAP_NATIVE_EXPECT_EQ((int)fx.ringBytes(), 0);
    quantap_tap_path_note_seek_scrub_issued(fx.path);
    fx.push([good](int) { return good; });
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_path_egress_hold_state(fx.path), 3);
    quantap_tap_path_disarm_egress_hold(fx.path);
    quantap_tap_path_note_seek_scrub_issued(fx.path);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_path_egress_hold_state(fx.path), 0);
    fx.drainAll();

    quantap_tap_path_arm_egress_for_seek(fx.path);
    quantap_tap_path_note_seek_scrub_issued(fx.path);
    fx.push([good](int) { return good; });
    fx.push([good](int) { return good; });
    QUANTAP_NATIVE_EXPECT_EQ((int)fx.ringBytes(), 0);
    fx.push([good, splice](int i) { return i < 900 ? good : splice; });
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_path_egress_hold_state(fx.path), 4);
    fx.push([splice](int) { return splice; });
    fx.push([good, splice](int i) { return i < 4 ? splice : good; });
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_path_egress_hold_state(fx.path), 4);
    fx.push([](int) { return 0.f; });
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_path_egress_hold_state(fx.path), 0);
    QUANTAP_NATIVE_EXPECT_EQ((int)fx.ringBytes(), frames * fx.bpf);
    fx.push([good](int) { return good; });
    QUANTAP_NATIVE_EXPECT_EQ((int)fx.ringBytes(), frames * 2 * fx.bpf);
    auto written = fx.drainAll();
    QUANTAP_NATIVE_EXPECT(frameSilent(written.data(), frames * fx.bpf));
    QUANTAP_NATIVE_EXPECT(!frameSilent(written.data() + frames * fx.bpf, fx.bpf));

    quantap_tap_path_arm_egress_for_seek(fx.path);
    quantap_tap_path_note_seek_scrub_issued(fx.path);
    fx.push([good](int) { return good; });
    fx.push([splice](int) { return splice; });
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_path_egress_hold_state(fx.path), 4);
    fx.push([good](int) { return good; });
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_path_egress_hold_state(fx.path), 0);
    QUANTAP_NATIVE_EXPECT_EQ((int)fx.ringBytes(), frames * fx.bpf);
    fx.drainAll();

    quantap_tap_path_arm_egress_for_seek(fx.path);
    quantap_tap_path_note_seek_scrub_issued(fx.path);
    fx.push([good](int) { return good; });
    fx.push([](int) { return 0.f; });
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_path_egress_hold_state(fx.path), 2);
    const int lead = 100;
    fx.push([good](int i) { return i < lead ? 0.f : good; });
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_path_egress_hold_state(fx.path), 0);
    QUANTAP_NATIVE_EXPECT_EQ((int)fx.ringBytes(), frames * fx.bpf);
    fx.drainAll();

    quantap_tap_path_arm_egress_for_seek(fx.path);
    quantap_tap_path_note_seek_scrub_issued(fx.path);
    for (int n = 0; n < 6; ++n) {
        fx.push([good](int) { return good; });
    }
    QUANTAP_NATIVE_EXPECT_EQ((int)fx.ringBytes(), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_path_egress_hold_state(fx.path), 3);
    quantap_tap_path_disarm_egress_hold(fx.path);
    fx.push([good](int) { return good; });
    QUANTAP_NATIVE_EXPECT_EQ((int)fx.ringBytes(), frames * fx.bpf);
    fx.drainAll();
}

} // namespace

int runTapPathEgressHoldPolicyTestsMore();

QUANTAP_NATIVE_BELT(TapPathEgressHoldPolicyTests) {
    const int start = quantap::native_test::failureCount();
    testEgressHoldNilSafe();
    testEgressPauseThenFirstSoundingIOProc();
    testEgressSeekHoldMarkersAndDisarm();
    if (runTapPathEgressHoldPolicyTestsMore() != 0) return 1;
    return quantap::native_test::failureCount() - start;
}

namespace more_section {

namespace {
using namespace TapPathEgressHoldPolicyTestsSupport;
using quantap::sliding_grid_test::kOffUnitDyadicShapeBad;

void testEgressSeekWaitsForIngestOn() {
    constexpr int frames = 2048;
    FloatTapFixture fx;
    if (!fx.open(176400.0, frames)) {
        QUANTAP_NATIVE_EXPECT(false);
        return;
    }
    const QuantapGridThresholds grid = quantap_grid_thresholds();
    const float good = (float)((double)0x123456 / grid.scale24);
    const float splice = kOffUnitDyadicShapeBad;

    quantap_tap_path_arm_egress_for_seek(fx.path);
    quantap_tap_path_note_seek_scrub_issued(fx.path);
    QuantapTapPathPlan off{};
    off.egressRing = quantap_pcm_ring_storage_raw(fx.ring);
    off.ingestOn = 0;
    off.isFloat = 1;
    off.containerBytes = 4;
    off.channels = 2;
    off.bits = 32;
    off.outBytesPerSample = 3;
    off.outChannels = 2;
    off.packedBytesPerFrame = fx.bpf;
    off.packedCeiling = frames * fx.bpf * 32;
    off.outRate = fx.rate;
    off.mixRate = fx.rate;
    off.tapRate = fx.rate;
    off.ioStartArmed = 1;
    quantap_tap_path_set_plan(fx.path, &off);
    fx.push([splice](int) { return splice; });
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_path_egress_hold_state(fx.path), 4);
    fx.push([good](int) { return good; });
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_path_egress_hold_state(fx.path), 4);
    QUANTAP_NATIVE_EXPECT_EQ((int)fx.ringBytes(), 0);
    off.ingestOn = 1;
    quantap_tap_path_set_plan(fx.path, &off);
    fx.push([good](int) { return good; });
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_path_egress_hold_state(fx.path), 0);
    QUANTAP_NATIVE_EXPECT_EQ((int)fx.ringBytes(), frames * fx.bpf);
}

void testInputSourceGateBlocksMusicConsume() {
    FloatTapFixture fx;
    if (!fx.open(kPCMRate48000, 256)) {
        QUANTAP_NATIVE_EXPECT(false);
        return;
    }
    const size_t before = fx.ringBytes();
    fx.pushConsume([](int i) { return (float)i * 0.001f; });
    QUANTAP_NATIVE_EXPECT((int)fx.ringBytes() > (int)before);
    const size_t afterMusic = fx.ringBytes();
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_path_set_input_source(fx.path, 1), 0);
    fx.pushConsume([](int i) { return (float)i * 0.002f; });
    QUANTAP_NATIVE_EXPECT_EQ((int)fx.ringBytes(), (int)afterMusic);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_path_set_input_source(fx.path, 0), 0);
    fx.pushConsume([](int i) { return (float)i * 0.003f; });
    QUANTAP_NATIVE_EXPECT((int)fx.ringBytes() > (int)afterMusic);
}

void testInputSourceSyntheticWaitsForMusicInFlight() {
    FloatTapFixture fx;
    if (!fx.open(kPCMRate48000, 256)) {
        QUANTAP_NATIVE_EXPECT(false);
        return;
    }
    quantap_tap_path_test_set_music_in_flight(fx.path, 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_path_set_input_source(fx.path, 1), -1);
    quantap_tap_path_test_set_music_in_flight(fx.path, 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_path_set_input_source(fx.path, 1), 0);
    quantap_tap_path_set_input_source(fx.path, 0);
}

void testWaitPackIdle() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_path_wait_pack_idle(nullptr, 0), 0);
    FloatTapFixture fx;
    if (!fx.open(kPCMRate48000, 256)) {
        QUANTAP_NATIVE_EXPECT(false);
        return;
    }
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_path_wait_pack_idle(fx.path, 0), 0);
    quantap_tap_path_test_set_music_in_flight(fx.path, 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_path_wait_pack_idle(fx.path, 1'000'000), -1);
    quantap_tap_path_test_set_music_in_flight(fx.path, 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_path_wait_pack_idle(fx.path, 1'000'000), 0);
}

void testHuntPackHzPrefersMixOverMixLDSPRate() {
    QuantapTapPathPlan plan{};
    plan.mixRate = kPCMRate44100;
    plan.dspRate = 176400.0; // Mix×L mis-publish
    plan.outRate = 176400.0;
    plan.dspOn = 1;
    plan.processHop = 2;
    QUANTAP_NATIVE_EXPECT_EQ(huntPackHz(plan), kPCMRate44100);
    plan.mixRate = 0;
    QUANTAP_NATIVE_EXPECT_EQ(huntPackHz(plan), 176400.0); // fallback dspRate
    plan.processHop = 0;
    plan.dspOn = 0;
    plan.outRate = kPCMRate48000;
    QUANTAP_NATIVE_EXPECT_EQ(huntPackHz(plan), kPCMRate48000);
}

void testSourcePeaksFromAnyTapLayout() {
    QuantapTapPathPlan plan{};
    plan.channels = 2;
    plan.isFloat = 1;
    plan.containerBytes = 4;
    float inter[4] = {0.25f, -0.5f, -0.75f, 0.125f};
    AudioBufferList abl{};
    abl.mNumberBuffers = 1;
    abl.mBuffers[0] = {2, sizeof(inter), inter};
    float l = 0, r = 0;
    ablPeaks(&abl, plan, 2, &l, &r);
    QUANTAP_NATIVE_EXPECT_DBL(static_cast<double>(l), 0.75);
    QUANTAP_NATIVE_EXPECT_DBL(static_cast<double>(r), 0.5);
    plan.isFloat = 0;
    plan.containerBytes = 2;
    plan.bits = 16;
    int16_t words[4] = {16384, -8192, 0, 4096};
    abl.mBuffers[0] = {2, sizeof(words), words};
    ablPeaks(&abl, plan, 2, &l, &r);
    QUANTAP_NATIVE_EXPECT_DBL(static_cast<double>(l), 0.5);
    QUANTAP_NATIVE_EXPECT_DBL(static_cast<double>(r), 0.25);

    // 8+ frame NEON batch with INT16_MIN (-32768) must report 1.0 without signed-shift wrap.
    int16_t minWords[16] = {};
    minWords[4] = INT16_MIN;
    minWords[11] = -16384;
    abl.mBuffers[0] = {2, sizeof(minWords), minWords};
    ablPeaks(&abl, plan, 8, &l, &r);
    QUANTAP_NATIVE_EXPECT_FLOAT6(l, 1.0f);
    QUANTAP_NATIVE_EXPECT_FLOAT6(r, 0.5f);
}

void testConcurrentSetSpectrumAndGridHuntWithOnBuffer() {
    FloatTapFixture fx;
    if (!fx.open(kPCMRate48000, 64)) {
        QUANTAP_NATIVE_EXPECT(false);
        return;
    }
    uint32_t armedA = 1;
    uint32_t armedB = 0;
    uint64_t seqA = 0;
    uint64_t seqB = 0;
    QuantapGridHunt* hunt = quantap_grid_hunt_create();
    QUANTAP_NATIVE_EXPECT(hunt != nullptr);

    std::atomic<bool> stop{false};
    std::thread writer([&] {
        for (int i = 0; !stop.load(std::memory_order_acquire) && i < 2000; ++i) {
            quantap_tap_path_set_spectrum(fx.path, nullptr, nullptr, (i & 1) ? &armedA : &armedB);
            quantap_tap_path_set_grid_hunt(fx.path, (i & 1) ? hunt : nullptr, (i & 1) ? &seqA : &seqB, nullptr, nullptr);
        }
    });

    float pcm[128]{};
    for (int i = 0; i < 128; ++i) pcm[i] = 0.25f;
    AudioBufferList abl{};
    abl.mNumberBuffers = 1;
    abl.mBuffers[0] = {2, sizeof(pcm), pcm};
    for (int i = 0; i < 500; ++i) {
        quantap_tap_path_on_buffer(fx.path, &abl, 1);
    }

    stop.store(true, std::memory_order_release);
    writer.join();
    quantap_tap_path_set_spectrum(fx.path, nullptr, nullptr, nullptr);
    quantap_tap_path_set_grid_hunt(fx.path, nullptr, nullptr, nullptr, nullptr);
    quantap_grid_hunt_destroy(hunt);
}

} // namespace

int runTapPathEgressHoldPolicyTestsMore() {
    const int start = quantap::native_test::failureCount();
    testEgressSeekWaitsForIngestOn();
    testInputSourceGateBlocksMusicConsume();
    testInputSourceSyntheticWaitsForMusicInFlight();
    testWaitPackIdle();
    testHuntPackHzPrefersMixOverMixLDSPRate();
    testSourcePeaksFromAnyTapLayout();
    testConcurrentSetSpectrumAndGridHuntWithOnBuffer();
    return quantap::native_test::failureCount() - start;
}

} // namespace more_section

int runTapPathEgressHoldPolicyTestsMore() { return more_section::runTapPathEgressHoldPolicyTestsMore(); }
