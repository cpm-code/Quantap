#include "NativeTestAssert.hpp"
#include "SerialQueueSources.hpp"
#include <atomic>
#include <dispatch/dispatch.h>
#include <memory>
#include "LockFreePCMRingBuffer.hpp"
#include "PCMRingBridge.h"
#include "TapPath.h"
#include <cstdint>
#include <thread>
#include <vector>
#include "PCMRingMeterBridge.h"
#include <chrono>
#include <cmath>
#include <cstring>
#include "PCMFanoutRT.h"
#include "QuantapPCMWord.hpp"
#include <algorithm>
#include <cstdlib>

namespace sub_0 {
namespace {

struct Shot {
    quantap::support::SerialOneShotTimer* timer = nullptr;
    std::atomic<int>* hits = nullptr;
    std::atomic<int>* dead = nullptr;
    dispatch_semaphore_t sem = nullptr;

    ~Shot() {
        if (dead != nullptr) {
            dead->store(1, std::memory_order_release);
        }
    }
};

void shotFired(Shot* shot) {
    if (shot == nullptr || shot->hits == nullptr) {
        return;
    }
    shot->hits->fetch_add(1, std::memory_order_relaxed);
    if (shot->timer != nullptr) {
        shot->timer->cancel();
    }
    if (shot->dead != nullptr) {
        QUANTAP_NATIVE_EXPECT_EQ(shot->dead->load(std::memory_order_acquire), 0);
    }
    if (shot->sem != nullptr) {
        dispatch_semaphore_signal(shot->sem);
    }
}

bool waitSem(dispatch_semaphore_t sem) {
    return dispatch_semaphore_wait(sem, dispatch_time(DISPATCH_TIME_NOW, 2 * NSEC_PER_SEC)) == 0;
}

void testCreateRejectsANullLabel() {
    quantap::support::OwnedSerialQueue queue;
    QUANTAP_NATIVE_EXPECT(!queue.create(nullptr));
    QUANTAP_NATIVE_EXPECT(queue.get() == nullptr);
    int ran = 0;
    queue.runSync([&]() { ran = 1; });
    QUANTAP_NATIVE_EXPECT_EQ(ran, 1);
}

void testRunSyncSeesTheTaggedQueueAndReenters() {
    quantap::support::OwnedSerialQueue queue("com.quantap.owned-serial-queue.reenter");
    int nested = 0;
    queue.runSync([&]() {
        QUANTAP_NATIVE_EXPECT(quantap::support::isOnSerialQueue(queue.get()));
        queue.runSync([&]() { nested = 1; });
    });
    QUANTAP_NATIVE_EXPECT_EQ(nested, 1);
}

void testOffQueueResetDrainsThenDropsTheQueue() {
    quantap::support::OwnedSerialQueue queue("com.quantap.owned-serial-queue.drain");
    std::atomic<int> ran{0};
    dispatch_async_f(queue.get(), &ran, [](void* raw) {
        static_cast<std::atomic<int>*>(raw)->store(1, std::memory_order_release);
    });
    queue.reset();
    QUANTAP_NATIVE_EXPECT(queue.get() == nullptr);
    QUANTAP_NATIVE_EXPECT_EQ(ran.load(std::memory_order_acquire), 1);
}

void testResetOnQueueDoesNotDeadlock() {
    quantap::support::OwnedSerialQueue queue("com.quantap.owned-serial-queue.on-queue");
    dispatch_semaphore_t sem = dispatch_semaphore_create(0);
    queue.runSync([&]() {
        dispatch_async_f(queue.get(), sem, [](void* raw) {
            dispatch_semaphore_signal(static_cast<dispatch_semaphore_t>(raw));
        });
        queue.reset();
    });
    QUANTAP_NATIVE_EXPECT(queue.get() == nullptr);
    QUANTAP_NATIVE_EXPECT(waitSem(sem));
    quantap::support::detail::releaseDispatchObject(sem);
}

void testOneShotFiresOnceAndCancelKeepsThePayloadAlive() {
    quantap::support::OwnedSerialQueue queue("com.quantap.owned-serial-queue.oneshot");
    quantap::support::SerialOneShotTimer timer;
    std::atomic<int> hits{0};
    std::atomic<int> dead{0};
    dispatch_semaphore_t sem = dispatch_semaphore_create(0);
    auto shot = std::make_unique<Shot>();
    shot->timer = &timer;
    shot->hits = &hits;
    shot->dead = &dead;
    shot->sem = sem;
    const bool armed =
        timer.arm<Shot, shotFired>(queue.get(), 20 * NSEC_PER_MSEC, 0, std::move(shot));
    QUANTAP_NATIVE_EXPECT(armed);
    QUANTAP_NATIVE_EXPECT(waitSem(sem));
    QUANTAP_NATIVE_EXPECT_EQ(hits.load(std::memory_order_acquire), 1);
    queue.drain();
    QUANTAP_NATIVE_EXPECT_EQ(dead.load(std::memory_order_acquire), 1);
    QUANTAP_NATIVE_EXPECT_EQ(hits.load(std::memory_order_acquire), 1);
    quantap::support::detail::releaseDispatchObject(sem);
}

void testCancelBeforeFireDestroysThePayload() {
    quantap::support::OwnedSerialQueue queue("com.quantap.owned-serial-queue.cancel");
    quantap::support::SerialOneShotTimer timer;
    std::atomic<int> hits{0};
    std::atomic<int> dead{0};
    auto shot = std::make_unique<Shot>();
    shot->hits = &hits;
    shot->dead = &dead;
    const bool armed =
        timer.arm<Shot, shotFired>(queue.get(), 5 * NSEC_PER_SEC, 0, std::move(shot));
    QUANTAP_NATIVE_EXPECT(armed);
    timer.cancel();
    queue.drain();
    QUANTAP_NATIVE_EXPECT_EQ(hits.load(std::memory_order_acquire), 0);
    QUANTAP_NATIVE_EXPECT_EQ(dead.load(std::memory_order_acquire), 1);
}

void testArmRejectsANullQueueAndDestroysThePayload() {
    quantap::support::SerialOneShotTimer timer;
    std::atomic<int> dead{0};
    auto shot = std::make_unique<Shot>();
    shot->dead = &dead;
    const bool nullQueue = timer.arm<Shot, shotFired>(nullptr, 0, 0, std::move(shot));
    QUANTAP_NATIVE_EXPECT(!nullQueue);
    QUANTAP_NATIVE_EXPECT_EQ(dead.load(std::memory_order_acquire), 1);
    std::unique_ptr<Shot> empty;
    quantap::support::OwnedSerialQueue queue("com.quantap.owned-serial-queue.empty");
    const bool emptyCtx = timer.arm<Shot, shotFired>(queue.get(), 0, 0, std::move(empty));
    QUANTAP_NATIVE_EXPECT(!emptyCtx);
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(OwnedSerialQueueLifetimeTests) {
    testCreateRejectsANullLabel();
    testRunSyncSeesTheTaggedQueueAndReenters();
    testOffQueueResetDrainsThenDropsTheQueue();
    testResetOnQueueDoesNotDeadlock();
    testOneShotFiresOnceAndCancelKeepsThePayloadAlive();
    testCancelBeforeFireDestroysThePayload();
    testArmRejectsANullQueueAndDestroysThePayload();
}

} // namespace sub_0

namespace sub_1 {
namespace {

std::vector<uint32_t> words(uint32_t value, size_t n) { return std::vector<uint32_t>(n, value); }

size_t writeGen(LockFreePCMRingBuffer& ring, uint32_t gen, size_t n, bool* refused = nullptr) {
    const auto w = words(gen, n);
    bool r = false;
    const size_t wrote = ring.writeDropOldestGen(w.data(), n * 4, 8, 0, gen, true, nullptr, &r);
    if (refused != nullptr) *refused = r;
    return wrote;
}

void testUntaggedRingAdmitsAll() {
    LockFreePCMRingBuffer ring(4096);
    QUANTAP_NATIVE_EXPECT_EQ(writeGen(ring, 5, 16), (size_t)64);
    QUANTAP_NATIVE_EXPECT_EQ(ring.staleRefused(), (uint64_t)0);
    QUANTAP_NATIVE_EXPECT_EQ(ring.admitGeneration(3), 0);
    const auto w = words(9, 16);
    QUANTAP_NATIVE_EXPECT_EQ(ring.writeDropOldest(w.data(), 64, 8, 0), (size_t)64);
    QUANTAP_NATIVE_EXPECT_EQ(ring.availableBytes(), (size_t)64);
    QuantapPCMRing* storage = quantap_pcm_ring_storage_create(4096);
    QUANTAP_NATIVE_EXPECT(storage != nullptr);
    auto* raw = static_cast<LockFreePCMRingBuffer*>(quantap_pcm_ring_storage_raw(storage));
    QUANTAP_NATIVE_EXPECT_EQ(raw->admitGeneration(48), 0);
    bool refused = false;
    QUANTAP_NATIVE_EXPECT_EQ(writeGen(*raw, 1, 16, &refused), (size_t)0);
    QUANTAP_NATIVE_EXPECT(refused);
    quantap_pcm_ring_storage_reset_generation(storage);
    QUANTAP_NATIVE_EXPECT_EQ(raw->admittedGeneration(), (uint32_t)0);
    QUANTAP_NATIVE_EXPECT_EQ(writeGen(*raw, 1, 16), (size_t)64);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_pcm_ring_storage_available(storage), (size_t)64);
    quantap_pcm_ring_storage_destroy(storage);
}

void testRefusedWriteHasNoEffect() {
    LockFreePCMRingBuffer ring(256);
    (void)ring.admitGeneration(1);
    QUANTAP_NATIVE_EXPECT_EQ(writeGen(ring, 1, 16), (size_t)64);
    bool refused = false;
    QUANTAP_NATIVE_EXPECT_EQ(writeGen(ring, 7, 60, &refused), (size_t)0);
    QUANTAP_NATIVE_EXPECT(refused);
    QUANTAP_NATIVE_EXPECT_EQ(ring.availableBytes(), (size_t)64);
    QUANTAP_NATIVE_EXPECT_EQ(ring.staleRefused(), (uint64_t)1);
    uint32_t got[16] = {};
    QUANTAP_NATIVE_EXPECT_EQ(ring.read(got, 64), (size_t)64);
    for (uint32_t v : got) QUANTAP_NATIVE_EXPECT_EQ(v, (uint32_t)1);
}

void testAdmitWipesAndMixedSequenceKeepsOnlyNew() {
    LockFreePCMRingBuffer ring(4096);
    (void)ring.admitGeneration(1);
    (void)writeGen(ring, 1, 32);
    const uint64_t w0 = ring.totalWritten();
    QUANTAP_NATIVE_EXPECT_EQ(ring.admitGeneration(2), 0);
    QUANTAP_NATIVE_EXPECT_EQ(ring.availableBytes(), (size_t)0);
    QUANTAP_NATIVE_EXPECT_EQ(ring.totalConsumed(), w0);
    (void)writeGen(ring, 1, 32);
    (void)writeGen(ring, 2, 8);
    (void)writeGen(ring, 1, 32);
    (void)writeGen(ring, 2, 8);
    QUANTAP_NATIVE_EXPECT_EQ(ring.availableBytes(), (size_t)64);
    QUANTAP_NATIVE_EXPECT_EQ(ring.staleRefused(), (uint64_t)2);
    QUANTAP_NATIVE_EXPECT_EQ(ring.totalWritten(), w0 + 64);
    QUANTAP_NATIVE_EXPECT_EQ(ring.totalConsumed(), w0);
    uint32_t got[16] = {};
    (void)ring.read(got, 64);
    QUANTAP_NATIVE_EXPECT_EQ(ring.totalConsumed(), ring.totalWritten());
    for (uint32_t v : got) QUANTAP_NATIVE_EXPECT_EQ(v, (uint32_t)2);
}

LockFreePCMRingBuffer* gRaceRing = nullptr;
int gRaceAdmitRc = 0;
void bumpMidWrite(LockFreePCMRingBuffer* ring) {
    if (ring != gRaceRing) return;
    gRaceRing = nullptr;
    gRaceAdmitRc = ring->admitGeneration(2); // same thread: the open write outlives the 10 ms wait
}

void testCommitRecheckRefusesRacedWrite() {
    static LockFreePCMRingBuffer ring(4096); // static: the hook keeps its address
    (void)ring.admitGeneration(1);
    gRaceRing = &ring;
    quantapPCMRingTestBeforeCommit = bumpMidWrite;
    bool refused = false;
    QUANTAP_NATIVE_EXPECT_EQ(writeGen(ring, 1, 16, &refused), (size_t)0);
    quantapPCMRingTestBeforeCommit = nullptr;
    QUANTAP_NATIVE_EXPECT(refused);
    QUANTAP_NATIVE_EXPECT_EQ(gRaceAdmitRc, -1);
    QUANTAP_NATIVE_EXPECT_EQ(ring.availableBytes(), (size_t)0);
    QUANTAP_NATIVE_EXPECT_EQ(ring.staleRefused(), (uint64_t)1);
}

void testTwoThreadOnlyAdmittedGenerationReadable() {
    LockFreePCMRingBuffer ring(1 << 14);
    std::atomic<uint32_t> seen{1};
    std::atomic<bool> started{false};
    std::atomic<bool> stop{false};
    (void)ring.admitGeneration(1);
    std::thread producer([&] {
        (void)writeGen(ring, seen.load(std::memory_order_relaxed), 16);
        started.store(true, std::memory_order_release);
        while (!stop.load(std::memory_order_relaxed)) {
            (void)writeGen(ring, seen.load(std::memory_order_relaxed), 16);
        }
    });
    while (!started.load(std::memory_order_acquire)) {
        std::this_thread::yield();
    }
    int bad = 0;
    std::vector<uint32_t> buf(1 << 12);
    for (uint32_t gen = 2; gen < 400; ++gen) {
        QUANTAP_NATIVE_EXPECT_EQ(ring.admitGeneration(gen), 0);
        if (gen == 2) {
            while (ring.staleRefused() == 0) {
                std::this_thread::yield();
            }
        }
        for (int spin = 0; spin < 50; ++spin) {
            const size_t got = ring.read(buf.data(), buf.size() * 4);
            for (size_t i = 0; i < got / 4; ++i) bad += buf[i] != gen ? 1 : 0;
            if (spin == 25) seen.store(gen, std::memory_order_relaxed);
        }
    }
    stop.store(true);
    producer.join();
    QUANTAP_NATIVE_EXPECT_EQ(bad, 0);
    QUANTAP_NATIVE_EXPECT(ring.staleRefused() > 0);
}

// A plan publish that changes the ring format bumps once; republishing the same plan keeps it.
void testPlanPublishBumpsOnFormatChangeOnly() {
    QuantapTapPath* path = quantap_tap_path_create();
    QuantapPCMRing* egress = quantap_pcm_ring_storage_create(4096);
    auto* ring = static_cast<LockFreePCMRingBuffer*>(quantap_pcm_ring_storage_raw(egress));
    QuantapTapPathPlan plan{};
    plan.egressRing = ring;
    plan.ingressRing = ring;
    plan.mixRate = 96000;
    plan.outRate = 96000;
    plan.outBytesPerSample = 4;
    plan.outChannels = 2;
    plan.packedBytesPerFrame = 8;
    quantap_tap_path_set_plan(path, &plan);
    const uint32_t first = quantap_tap_path_generation(path);
    QUANTAP_NATIVE_EXPECT(first != 0);
    QUANTAP_NATIVE_EXPECT_EQ(ring->admittedGeneration(), first);
    (void)writeGen(*ring, first, 16);
    plan.ingestOn = 1; // not a ring-format field
    quantap_tap_path_set_plan(path, &plan);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_path_generation(path), first);
    QUANTAP_NATIVE_EXPECT_EQ(ring->availableBytes(), (size_t)64);
    plan.outRate = 192000;
    plan.mixRate = 192000;
    quantap_tap_path_set_plan(path, &plan);
    const uint32_t second = quantap_tap_path_generation(path);
    QUANTAP_NATIVE_EXPECT(second != first);
    QUANTAP_NATIVE_EXPECT(second != 0);
    QUANTAP_NATIVE_EXPECT_EQ(ring->availableBytes(), (size_t)0);
    bool refused = false;
    (void)writeGen(*ring, first, 16, &refused);
    QUANTAP_NATIVE_EXPECT(refused);
    int32_t wiped = -1;
    (void)writeGen(*ring, second, 8);
    const uint32_t third = quantap_tap_path_new_generation(path, "test", &wiped);
    QUANTAP_NATIVE_EXPECT(third != second);
    QUANTAP_NATIVE_EXPECT(third != 0);
    QUANTAP_NATIVE_EXPECT_EQ(wiped, 32);
    QUANTAP_NATIVE_EXPECT_EQ(ring->admittedGeneration(), third);
    quantap_tap_path_destroy(path);
    quantap_pcm_ring_storage_destroy(egress);
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(PCMRingGenerationTests) {
    testUntaggedRingAdmitsAll();
    testRefusedWriteHasNoEffect();
    testAdmitWipesAndMixedSequenceKeepsOnlyNew();
    testCommitRecheckRefusesRacedWrite();
    testTwoThreadOnlyAdmittedGenerationReadable();
    testPlanPublishBumpsOnFormatChangeOnly();
}

} // namespace sub_1

namespace sub_2 {
namespace {

float floatFromU32(uint32_t bits) {
    float f = 0;
    std::memcpy(&f, &bits, sizeof(f));
    return f;
}

uint32_t u32FromFloat(float f) {
    uint32_t bits = 0;
    std::memcpy(&bits, &f, sizeof(bits));
    return bits;
}

void testLatchTake120HzSemantics() {
    QuantapPCMRingMeter* meter = quantap_pcm_ring_meter_create();
    quantap_pcm_ring_meter_note_ingest(meter, 0.5f, 0.25f);
    float l = 0;
    float r = 0;
    quantap_pcm_ring_meter_take_ingest(meter, &l, &r);
    QUANTAP_NATIVE_EXPECT(l == 0.5f);
    QUANTAP_NATIVE_EXPECT(r == 0.25f);
    quantap_pcm_ring_meter_note_ingest(meter, 0.1f, 0.9f);
    quantap_pcm_ring_meter_take_ingest(meter, &l, &r);
    QUANTAP_NATIVE_EXPECT(l == 0.5f);
    QUANTAP_NATIVE_EXPECT(r == 0.9f);
    quantap_pcm_ring_meter_destroy(meter);
}

void testDisplayLatchTakeMatchesIngest() {
    QuantapPCMRingMeter* meter = quantap_pcm_ring_meter_create();
    quantap_pcm_ring_meter_note_output(meter, 0.75f, 0.125f);
    float l = 0;
    float r = 0;
    quantap_pcm_ring_meter_take_display(meter, &l, &r);
    QUANTAP_NATIVE_EXPECT(l == 0.75f);
    QUANTAP_NATIVE_EXPECT(r == 0.125f);
    quantap_pcm_ring_meter_note_output(meter, 0.2f, 0.95f);
    quantap_pcm_ring_meter_take_display(meter, &l, &r);
    QUANTAP_NATIVE_EXPECT(l == 0.75f);
    QUANTAP_NATIVE_EXPECT(r == 0.95f);
    quantap_pcm_ring_meter_destroy(meter);
}

bool isWriterPattern(uint32_t bits) {
    return (bits & 0xff000000u) == 0x3f000000u;
}

void testConcurrentNoteTakeNoTornPatterns() {
    QuantapPCMRingMeter* meter = quantap_pcm_ring_meter_create();
    std::atomic<bool> stop{false};
    std::atomic<int> takeViolations{0};
    std::vector<uint32_t> seeds;
    seeds.reserve(128);
    for (uint32_t i = 0; i < 128; i++) {
        seeds.push_back(0x3f000000u | (i << 8) | i);
    }

    std::thread feeder([&] {
        uint32_t i = 0;
        while (!stop.load(std::memory_order_acquire)) {
            const float l = floatFromU32(seeds[i % seeds.size()]);
            const float r = floatFromU32(seeds[(i + 17) % seeds.size()]);
            quantap_pcm_ring_meter_note_ingest(meter, l, r);
            quantap_pcm_ring_meter_note_output(meter, r, l);
            i++;
        }
    });

    std::thread utility([&] {
        while (!stop.load(std::memory_order_acquire)) {
            float l = 0;
            float r = 0;
            quantap_pcm_ring_meter_take_ingest(meter, &l, &r);
            const uint32_t lb = u32FromFloat(l);
            const uint32_t rb = u32FromFloat(r);
            if (l != 0.f && !isWriterPattern(lb)) {
                takeViolations.fetch_add(1, std::memory_order_relaxed);
            }
            if (r != 0.f && !isWriterPattern(rb)) {
                takeViolations.fetch_add(1, std::memory_order_relaxed);
            }
            if (!std::isfinite(l) || !std::isfinite(r)) {
                takeViolations.fetch_add(1, std::memory_order_relaxed);
            }
            quantap_pcm_ring_meter_take_display(meter, &l, &r);
            quantap_pcm_ring_meter_peek_ingest_slices(meter, &l, &r);
            const uint32_t sb = u32FromFloat(l);
            const uint32_t srb = u32FromFloat(r);
            if (l != 0.f && !isWriterPattern(sb)) {
                takeViolations.fetch_add(1, std::memory_order_relaxed);
            }
            if (r != 0.f && !isWriterPattern(srb)) {
                takeViolations.fetch_add(1, std::memory_order_relaxed);
            }
        }
    });

    std::this_thread::sleep_for(std::chrono::milliseconds(250));
    stop.store(true, std::memory_order_release);
    feeder.join();
    utility.join();
    QUANTAP_NATIVE_EXPECT(takeViolations.load(std::memory_order_relaxed) == 0);
    quantap_pcm_ring_meter_destroy(meter);
}

void testResetClearsAtomics() {
    QuantapPCMRingMeter* meter = quantap_pcm_ring_meter_create();
    quantap_pcm_ring_meter_note_ingest(meter, 1.f, 1.f);
    quantap_pcm_ring_meter_reset(meter);
    float l = 1.f;
    float r = 1.f;
    quantap_pcm_ring_meter_peek_ingest_slices(meter, &l, &r);
    QUANTAP_NATIVE_EXPECT(l == 0.f);
    QUANTAP_NATIVE_EXPECT(r == 0.f);
    quantap_pcm_ring_meter_take_ingest(meter, &l, &r);
    QUANTAP_NATIVE_EXPECT(l == 0.f);
    QUANTAP_NATIVE_EXPECT(r == 0.f);
    quantap_pcm_ring_meter_destroy(meter);
}

} // namespace

QUANTAP_NATIVE_TEST(PCMRingMeterBridgePolicyTests) {
    testLatchTake120HzSemantics();
    testDisplayLatchTakeMatchesIngest();
    testConcurrentNoteTakeNoTornPatterns();
    testResetClearsAtomics();
    return 0;
}

} // namespace sub_2

namespace sub_3 {
namespace {

namespace pcm = quantap::pcm;

int32_t nativeSample(int i, int bps) {
    const int bits = 8 * bps;
    const int64_t minV = -(int64_t{1} << (bits - 1));
    const int64_t maxV = (int64_t{1} << (bits - 1)) - 1;
    int64_t v = 0;
    switch (i % 8) {
    case 0:
        v = 0;
        break;
    case 1:
        v = minV;
        break;
    case 2:
        v = maxV;
        break;
    case 3:
        v = -1;
        break;
    case 4:
        v = 1;
        break;
    case 5:
        v = minV / 2;
        break;
    case 6:
        v = 0x123456;
        break;
    default:
        v = (int64_t)i * 997 - 400;
        break;
    }
    if (v > maxV) v = maxV;
    if (v < minV) v = minV;
    return (int32_t)v;
}

using quantap::native_test::bitsOf;

void checkRepack(int channels, int inBps, int outBps, int outBits, int frames, int stridePad, int isFloat, int wantPeaks) {
    const int ch = std::max(channels, 1);
    const int inStride = ch * inBps + stridePad;
    const int outStride = ch * outBps;
    std::vector<uint8_t> in((size_t)frames * (size_t)inStride, 0);
    for (int f = 0; f < frames; ++f) {
        for (int c = 0; c < ch; ++c) {
            pcm::storeBytes(in.data() + (size_t)f * (size_t)inStride + (size_t)c * (size_t)inBps, nativeSample(f * 4 + c * 3, inBps), inBps);
        }
    }
    const int step = inStride / ch;
    const int ringBps = std::min(step, 4);
    const pcm::WordGrid grid = pcm::sinkGrid(outBps, outBits);
    std::vector<uint8_t> expect((size_t)frames * (size_t)outStride, 0);
    int32_t magL = 0;
    int32_t magR = 0;
    for (int f = 0; f < frames; ++f) {
        for (int c = 0; c < ch; ++c) {
            const int32_t lj = pcm::loadLJ(in.data() + (size_t)f * (size_t)inStride + (size_t)c * (size_t)step, ringBps);
            pcm::storeFromLJ(expect.data() + (size_t)f * (size_t)outStride + (size_t)c * (size_t)outBps, lj, grid, nullptr, 0);
            const int32_t mag = lj == INT32_MIN ? INT32_MAX : std::abs(lj);
            if (c == 0)
                magL = std::max(magL, mag);
            else if (c == 1)
                magR = std::max(magR, mag);
        }
    }
    const float wantL = (float)((double)magL * pcm::kLJUnit);
    const float wantR = ch > 1 ? (float)((double)magR * pcm::kLJUnit) : wantL;
    quantap_pcm_ring_sink_scratch_reserve((int)in.size() + 64);
    LockFreePCMRingBuffer ring(8192);
    QUANTAP_NATIVE_EXPECT_EQ((int)ring.write(in.data(), in.size()), (int)in.size());
    std::vector<uint8_t> got(expect.size() + 8, 0xA5);
    float peakL = 42.f;
    float peakR = 42.f;
    float* outL = wantPeaks ? &peakL : nullptr;
    float* outR = wantPeaks ? &peakR : nullptr;
    const int n = quantap_pcm_ring_read_sink(
        &ring, got.data(), (int)expect.size(), inStride, outStride, channels, outBits, isFloat, outL, outR);
    QUANTAP_NATIVE_EXPECT_EQ(n, (int)expect.size());
    QUANTAP_NATIVE_EXPECT(std::memcmp(got.data(), expect.data(), expect.size()) == 0);
    for (size_t i = expect.size(); i < got.size(); ++i) QUANTAP_NATIVE_EXPECT_EQ((int)got[i], 0xA5);
    if (wantPeaks) {
        QUANTAP_NATIVE_EXPECT_EQ(bitsOf(peakL), bitsOf(wantL));
        QUANTAP_NATIVE_EXPECT_EQ(bitsOf(peakR), bitsOf(wantR));
    }
}

void testTightMonoAndStereoMatchTheOneSampleWalk() {
    const int frames[] = {1, 3, 4, 5, 7, 8};
    const int bits[] = {16, 24, 32};
    for (int ch = 1; ch <= 2; ++ch) {
        for (int inBps = 2; inBps <= 4; ++inBps) {
            for (int outBps = 2; outBps <= 4; ++outBps) {
                for (int outBits : bits) {
                    for (int n : frames) checkRepack(ch, inBps, outBps, outBits, n, 0, 0, 1);
                }
            }
        }
    }
}

void testWiderChannelCountPadAndFloatStayOnTheScalarWalk() {
    checkRepack(3, 4, 2, 16, 5, 0, 0, 1);
    checkRepack(2, 2, 2, 16, 8, 1, 0, 1);
    checkRepack(2, 3, 4, 24, 8, 0, 1, 1);
    checkRepack(1, 4, 3, 24, 8, 0, 0, 0);
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(PCMRingSinkRepackPolicyTests) {
    testTightMonoAndStereoMatchTheOneSampleWalk();
    testWiderChannelCountPadAndFloatStayOnTheScalarWalk();
}

} // namespace sub_3
