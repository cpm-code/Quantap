#include "TapPathTestSupport.hpp"
#include "AudioTimingAcc.hpp"
#include "NativeTestAssert.hpp"
#include "QuantapNow.h"
#include "TapPath.h"
#include "TapPathHandoff.h"
#include "TapPathInternal.hpp"

#include <vector>

namespace {

struct NowGuard {
    NowGuard() {
        quantap_now_test_enable(1);
        quantap_now_test_set(0);
    }
    ~NowGuard() { quantap_now_test_enable(0); }
};

struct TapFixture {
    NowGuard clock;
    QuantapTimingAcc io;
    QuantapTimingAcc pack;
    TapFixture() {
        io.reset();
        pack.reset();
        quantap_timing_bind(kTThTapIO, &io);
        quantap_timing_bind(kTThTapPack, &pack);
        quantap_timing_reset_composer();
    }
    ~TapFixture() {
        quantap_timing_unbind(kTThTapIO, &io);
        quantap_timing_unbind(kTThTapPack, &pack);
    }
};

uint64_t periodAt(int frames, double hz) { return quantap_timing_period_ns(frames, hz); }

void notePack(
    QuantapTimingAcc* acc,
    uint64_t now,
    uint64_t period,
    int frames,
    const uint64_t* stages,
    int64_t waitNs,
    uint64_t totalNs) {
    quantap_now_test_set(now);
    quantap_timing_note(acc, now, period, frames, stages, waitNs, 1, totalNs);
}

void noteIO(QuantapTimingAcc* acc, uint64_t now, uint64_t period, int frames, uint64_t ioNs) {
    quantap_now_test_set(now);
    uint64_t stages[kTStCount] = {};
    stages[kTStTapIOProc] = ioNs;
    quantap_timing_note(acc, now, period, frames, stages, 0, 0, ioNs);
}

void testHandoffWait() {
    TapFixture f;
    const int frames = 512;
    const uint64_t period = periodAt(frames, kPCMRate44100);
    const int64_t waitNs = 2'500'000;
    uint64_t s[kTStCount] = {};
    s[kTStGrid] = 1000;
    notePack(&f.pack, 0, period, frames, s, waitNs, 1000);
    notePack(&f.pack, quantap_timing_window_ns(), period, frames, s, waitNs, 1000);
    QuantapTimingTable t{};
    quantap_now_test_set(quantap_timing_window_ns());
    quantap_timing_copy_table(&t);
    QUANTAP_NATIVE_EXPECT_EQ(t.rows[kTStHandoff].present, 1);
    QUANTAP_NATIVE_EXPECT_DBL(t.rows[kTStHandoff].latMs, 2.5);
    QUANTAP_NATIVE_EXPECT_DBL(t.rows[kTStHandoff].latMinMs, 2.5);
    QUANTAP_NATIVE_EXPECT_DBL(t.rows[kTStHandoff].latMaxMs, 2.5);
}

void testHandoffWaitFromStamp() {
    NowGuard clock;
    QuantapTapPath* path = quantap_tap_path_create();
    QUANTAP_NATIVE_EXPECT(path != nullptr);
    if (path == nullptr) return;
    QuantapTapHandoff* handoff = quantap_tap_handoff_create(quantapTapPathConsume, path);
    QUANTAP_NATIVE_EXPECT(handoff != nullptr);
    if (handoff == nullptr) {
        quantap_tap_path_destroy(path);
        return;
    }
    tapPathBindPack(handoff, 0);
    handoff->slots[0].stampNs = 1'000'000;
    quantap_now_test_set(1'000'000 + 4'000'000);
    TapIOHealthStages stages;
    stages.totalNs = 2000;
    stages.gridNs = 1000;
    postSideHealth(path, 512, kPCMRate44100, stages, 1, 1'000'000 + 4'000'000);
    QuantapTimingPublished snap{};
    uint64_t s[kTStCount] = {};
    s[kTStGrid] = 1000;
    const uint64_t closeAt = 1'000'000 + 4'000'000 + quantap_timing_window_ns();
    quantap_timing_note(&path->timingPack, closeAt, quantap_timing_period_ns(512, kPCMRate44100), 512, s, 4'000'000, 1, 2000);
    QUANTAP_NATIVE_EXPECT(path->timingPack.tryRead(&snap) != 0);
    QUANTAP_NATIVE_EXPECT_EQ(snap.haveQ, 1);
    QUANTAP_NATIVE_EXPECT_EQ(snap.qMin, 4'000'000);
    QUANTAP_NATIVE_EXPECT_EQ(snap.qMax, 4'000'000);
    const int64_t avg = snap.qSum / (int64_t)snap.calls;
    QUANTAP_NATIVE_EXPECT_EQ(avg, 4'000'000);
    quantap_tap_handoff_destroy(handoff);
    quantap_tap_path_destroy(path);
}

void testPackTotalAtLeastParts() {
    TapFixture f;
    const int frames = 512;
    const uint64_t period = periodAt(frames, kPCMRate44100);
    uint64_t s[kTStCount] = {};
    s[kTStGrid] = 1000;
    s[kTStHunt] = 2000;
    s[kTStConvert] = 3000;
    s[kTStTapRing] = 4000;
    const uint64_t parts = 1000 + 2000 + 3000 + 4000;
    const uint64_t total = parts + 5000;
    notePack(&f.pack, 0, period, frames, s, 0, total);
    notePack(&f.pack, quantap_timing_window_ns(), period, frames, s, 0, total);
    QuantapTimingPublished snap{};
    QUANTAP_NATIVE_EXPECT(f.pack.tryRead(&snap) != 0);
    uint64_t sum = 0;
    for (int i = 0; i < kTStCount; ++i) {
        if (quantap_timing_stage_is_cpu(i) != 0) sum += snap.sumNs[i];
    }
    QUANTAP_NATIVE_EXPECT(snap.threadSumNs >= sum);
    QUANTAP_NATIVE_EXPECT_EQ(snap.threadSumNs, total);
    QUANTAP_NATIVE_EXPECT_EQ(sum, parts);
}

void testIOProcPeriod(double hz) {
    NowGuard clock;
    QuantapTapPath* path = quantap_tap_path_create();
    QUANTAP_NATIVE_EXPECT(path != nullptr);
    if (path == nullptr) return;
    QuantapTapPathPlan plan{};
    plan.tapRate = hz;
    plan.mixRate = hz;
    plan.outRate = hz;
    plan.containerBytes = 4;
    plan.channels = 2;
    plan.isFloat = 1;
    plan.planar = 0;
    plan.ioStartArmed = 1;
    quantap_tap_path_set_plan(path, &plan);
    QuantapTapHandoff* handoff = quantap_tap_handoff_create(quantapTapPathConsume, path);
    QUANTAP_NATIVE_EXPECT(handoff != nullptr);
    if (handoff == nullptr) {
        quantap_tap_path_destroy(path);
        return;
    }
    quantap_tap_path_bind_timing_io(path);
    const int frames = 512;
    std::vector<uint8_t> pcm((size_t)frames * 2 * 4, 0);
    auto abl = quantap::native_test::makeStereoABL(pcm.data(), (UInt32)(frames * 2 * 4));
    quantap_now_test_set(0);
    (void)quantapTapIOProc(0, nullptr, &abl, nullptr, nullptr, nullptr, handoff);
    const uint64_t want = periodAt(frames, hz);
    QUANTAP_NATIVE_EXPECT_EQ(path->timingIO.periodNs, want);
    QUANTAP_NATIVE_EXPECT_EQ(path->timingIO.blockFrames, frames);
    QUANTAP_NATIVE_EXPECT(path->timingIO.calls >= 1u);
    quantap_now_test_set(quantap_timing_window_ns());
    (void)quantapTapIOProc(0, nullptr, &abl, nullptr, nullptr, nullptr, handoff);
    QuantapTimingTable t{};
    quantap_now_test_set(quantap_timing_window_ns());
    quantap_timing_copy_table(&t);
    QUANTAP_NATIVE_EXPECT_EQ(t.rows[kTStTapIOProc].present, 1);
    QUANTAP_NATIVE_EXPECT_EQ(t.threadPresent[kTThTapIO], 1);
    QUANTAP_NATIVE_EXPECT_EQ(t.rows[kTStTapIOProc].thread, kTThTapIO);
    quantap_tap_path_unbind_timing_io(path);
    quantap_tap_handoff_destroy(handoff);
    quantap_tap_path_destroy(path);
}

void testIOProcRowAt44100And48000() {
    testIOProcPeriod(kPCMRate44100);
    testIOProcPeriod(kPCMRate48000);
}

void testTapWindowAndSessionMax() {
    TapFixture f;
    const int frames = 512;
    const uint64_t period = periodAt(frames, kPCMRate44100);
    uint64_t a[kTStCount] = {};
    uint64_t b[kTStCount] = {};
    uint64_t c[kTStCount] = {};
    a[kTStGrid] = 2000;
    b[kTStGrid] = 8000;
    c[kTStGrid] = 1000;
    notePack(&f.pack, 0, period, frames, a, 0, 2000);
    notePack(&f.pack, quantap_timing_window_ns() - 1, period, frames, b, 0, 8000);
    QUANTAP_NATIVE_EXPECT_EQ(f.pack.calls, 2u);
    notePack(&f.pack, quantap_timing_window_ns(), period, frames, c, 0, 1000);
    QUANTAP_NATIVE_EXPECT_EQ(f.pack.calls, 1u);
    QuantapTimingPublished snap{};
    QUANTAP_NATIVE_EXPECT(f.pack.tryRead(&snap) != 0);
    QUANTAP_NATIVE_EXPECT_EQ(snap.calls, 2u);
    QUANTAP_NATIVE_EXPECT_EQ(snap.sumNs[kTStGrid], 10000ull);
    QUANTAP_NATIVE_EXPECT_EQ(snap.maxNs[kTStGrid], 8000ull);
    QUANTAP_NATIVE_EXPECT_EQ(snap.sessMaxNs[kTStGrid], 8000ull);
    notePack(&f.pack, 2 * quantap_timing_window_ns(), period, frames, c, 0, 1000);
    QUANTAP_NATIVE_EXPECT(f.pack.tryRead(&snap) != 0);
    QUANTAP_NATIVE_EXPECT_EQ(snap.calls, 1u);
    QUANTAP_NATIVE_EXPECT_EQ(snap.maxNs[kTStGrid], 1000ull);
    QUANTAP_NATIVE_EXPECT_EQ(snap.sessMaxNs[kTStGrid], 8000ull);
    noteIO(&f.io, 0, period, frames, 3000);
    noteIO(&f.io, quantap_timing_window_ns(), period, frames, 1000);
    QUANTAP_NATIVE_EXPECT(f.io.tryRead(&snap) != 0);
    QUANTAP_NATIVE_EXPECT_EQ(snap.maxNs[kTStTapIOProc], 3000ull);
    QUANTAP_NATIVE_EXPECT_EQ(snap.sessMaxNs[kTStTapIOProc], 3000ull);
    noteIO(&f.io, 2 * quantap_timing_window_ns(), period, frames, 500);
    QUANTAP_NATIVE_EXPECT(f.io.tryRead(&snap) != 0);
    QUANTAP_NATIVE_EXPECT_EQ(snap.maxNs[kTStTapIOProc], 1000ull);
    QUANTAP_NATIVE_EXPECT_EQ(snap.sessMaxNs[kTStTapIOProc], 3000ull);
    f.io.reset();
    QUANTAP_NATIVE_EXPECT(f.io.tryRead(&snap) != 0);
    QUANTAP_NATIVE_EXPECT_EQ(snap.live, 0);
    QUANTAP_NATIVE_EXPECT_EQ(snap.sessMaxNs[kTStTapIOProc], 0ull);
}

} // namespace

QUANTAP_NATIVE_BELT_VOID(AudioTimingTapTests) {
    testHandoffWait();
    testHandoffWaitFromStamp();
    testPackTotalAtLeastParts();
    testIOProcRowAt44100And48000();
    testTapWindowAndSessionMax();
}
