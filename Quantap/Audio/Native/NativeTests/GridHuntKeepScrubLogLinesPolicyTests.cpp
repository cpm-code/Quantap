#include "GridHuntTestHelpers.hpp"
#include "NativeTestAssert.hpp"
#include "GridHuntListen.h"
#include "GridHuntListenState.h"
#include "QuantapRTLog.h"
#include "TapGridBins.h"

#include <cstdio>
#include <cstring>

namespace {

using namespace quantap::grid_hunt_test;

struct LogGeneralScope {
    int previous = quantap_rt_log_get_amount();
    LogGeneralScope() { quantap_rt_log_set_amount(quantapLogAmountGeneral); }
    ~LogGeneralScope() { quantap_rt_log_set_amount(previous); }
};

void expectHuntLogNeedles(const char* const* needles, int count) {
    char joined[8192];
    joined[0] = '\0';
    size_t at = 0;
    QuantapRTLogRecord record = quantap_rt_log_record_zero();
    while (quantap_rt_log_pop(&record)) {
        if (std::strstr(record.text, "grid-hunt") == nullptr) {
            continue;
        }
        const size_t len = std::strlen(record.text);
        if (at + len + 2 < sizeof(joined)) {
            if (at > 0) {
                joined[at++] = '\n';
            }
            std::memcpy(joined + at, record.text, len);
            at += len;
            joined[at] = '\0';
        }
    }
    for (int i = 0; i < count; ++i) {
        if (std::strstr(joined, needles[i]) == nullptr) {
            quantap::native_test::expectFailed(__FILE__, __LINE__, needles[i]);
        }
    }
}

void testHuntLogLinesCoverEachTransition() {
    LogGeneralScope logScope;
    resetHarness();
    quantap_rt_log_reset_for_tests();
    quantap_rt_log_set_amount(quantapLogAmountDebug);
    quantap_rt_log_set_components(quantapLogComponentHunt);
    const double hz = kPCMRate44100;
    GridHuntScope hunt;
    if (!hunt) {
        return;
    }
    const uint64_t startNs = 50000000000ull;
    armHunting(hunt, hz, startNs);
    uint64_t seq = 0;
    uint64_t now = startNs;
    const int need = cleanNeed(hz);
    auto locked = feedWindow(hunt, hz, seq, now, false, (need + 1) * kPin, 16);
    QUANTAP_NATIVE_EXPECT_EQ(locked.action, quantapGridHuntActionPlay);
    quantap_grid_hunt_take_apply(hunt);
    quantap_grid_hunt_set_proven_rate(hunt, hz);
    seq = settleEmptyCadence(hunt, hz, startNs + 1000000000ull, seq + 1);
    now = startNs + 1000000000ull;
    QuantapGridHuntSensors hold = baseSensors(hz, seq + 1, now);
    hold.slidingOn = 0;
    hold.slidingOff = 1;
    hold.ioprocBadCount = 4;
    hold.ioprocOffSame16 = 4;
    hold.ioprocOffMaterial = 0;
    hold.ioprocFirstOff = 0;
    hold.ioprocSeq = 1;
    auto held = quantap_grid_hunt_on_window(hunt, hold);
    QUANTAP_NATIVE_EXPECT_EQ(held.action, quantapGridHuntActionWait);
    QuantapGridHuntSensors scrub = hold;
    scrub.cadenceSeq = hold.cadenceSeq + 1;
    scrub.ioprocSeq = 2;
    scrub.ioprocOffSame16 = 0;
    scrub.ioprocOffMaterial = 4;
    quantap_grid_hunt_on_window(hunt, scrub);
    QuantapGridHuntSensors clean = scrub;
    clean.cadenceSeq += 1;
    clean.ioprocSeq = 3;
    clean.slidingOff = 0;
    clean.slidingOn = 1;
    clean.ioprocBadCount = 0;
    clean.ioprocOffMaterial = 0;
    clean.ioprocFirstOff = -1;
    quantap_grid_hunt_on_window(hunt, clean);
    uint64_t seq2 = clean.cadenceSeq;
    uint64_t now2 = now;
    QuantapGridHuntDecision left{};
    const int allow = quantap_grid_ioproc_count(hz, quantapIOProcDialScrub);
    for (int n = 1; n <= allow; ++n) {
        seq2 += 1;
        now2 += 20000000ull;
        QuantapGridHuntSensors s = baseSensors(hz, seq2, now2);
        s.slidingOn = 0;
        s.slidingOff = 1;
        s.ioprocBadCount = 4;
        s.ioprocOffMaterial = 4;
        s.ioprocOffSame16 = 0;
        s.ioprocFirstOff = 0;
        s.ioprocSeq = (uint64_t)(3 + n);
        left = quantap_grid_hunt_on_window(hunt, s);
    }
    QUANTAP_NATIVE_EXPECT_EQ(left.action, quantapGridHuntActionStep);
    quantap_grid_hunt_take_apply(hunt);

    GridHuntScope stepped;
    if (!stepped) {
        return;
    }
    armHunting(stepped, hz, startNs);
    uint64_t offSeq = settleEmptyCadence(stepped, hz, startNs, 1);
    uint64_t offNow = startNs;
    const auto step = feedOffUntilStep(stepped, hz, offSeq, offNow, 24);
    QUANTAP_NATIVE_EXPECT_EQ(step.action, quantapGridHuntActionStep);

    const char* needles[] = {
        "grid-hunt set hz=44100",
        "grid-hunt cadence hz=44100",
        "grid-hunt look-back hz=44100",
        "grid-hunt ioproc hz=44100",
        "grid-hunt lock hz=44100 bits=16 early=1",
        "grid-hunt hold00 hz=44100 low=00",
        "grid-hunt scrub hz=44100",
        "grid-hunt scrub-clean hz=44100",
        "grid-hunt leave hz=44100 why=allowance",
        "grid-hunt off-grid hz=44100 why=gridOff",
        "grid-hunt wait hz=44100",
    };
    expectHuntLogNeedles(needles, (int)(sizeof(needles) / sizeof(needles[0])));
}

void testKeepOwnsLeaveWhileArmedLockedLeaveAfterClearAt44100() {
    resetHarness();
    const double hz = kPCMRate44100;
    const int allow = quantap_grid_ioproc_count(hz, quantapIOProcDialScrub);
    const int clean = quantap_grid_ioproc_count(hz, quantapIOProcDialClean);
    GridHuntScope hunt;
    if (!hunt) {
        return;
    }
    const uint64_t startNs = 60000000000ull;
    armHunting(hunt, hz, startNs);
    uint64_t seq = 0;
    uint64_t now = startNs;
    const int need = cleanNeed(hz);
    auto locked = feedWindow(hunt, hz, seq, now, false, (need + 1) * kPin, 16);
    QUANTAP_NATIVE_EXPECT_EQ(locked.action, quantapGridHuntActionPlay);
    quantap_grid_hunt_take_apply(hunt);
    quantap_grid_hunt_set_proven_rate(hunt, hz);
    seq = settleEmptyCadence(hunt, hz, startNs + 1000000000ull, seq + 1);
    now = startNs + 1000000000ull;
    quantap_grid_hunt_keep_arm(hunt, hz, 16);
    for (int n = 1; n <= clean; ++n) {
        seq += 1;
        now += 20000000ull;
        QuantapGridHuntSensors s = baseSensors(hz, seq, now);
        stampDepth(s, 16);
        s.softFeed = 1;
        s.slidingOn = 0;
        s.slidingOff = 1;
        s.ioprocBadCount = 4;
        s.ioprocOffMaterial = 4;
        s.ioprocOffSame16 = 0;
        s.ioprocFirstOff = 0;
        s.ioprocSeq = (uint64_t)n;
        s.depthFoldedBits = 16;
        auto held = quantap_grid_hunt_on_window(hunt, s);
        QUANTAP_NATIVE_EXPECT_EQ(held.action, quantapGridHuntActionWait);
        quantap_grid_hunt_keep_note(hunt, kPin, 16, hz, hz, 0, 0, 1, 1, 1);
    }
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_keep_peek(hunt), quantapKeepProveRelease);
    quantap_grid_hunt_keep_clear(hunt);
    QuantapGridHuntDecision left{};
    for (int n = 1; n <= allow; ++n) {
        seq += 1;
        now += 20000000ull;
        QuantapGridHuntSensors s = baseSensors(hz, seq, now);
        stampDepth(s, 16);
        s.slidingOn = 0;
        s.slidingOff = 1;
        s.ioprocBadCount = 4;
        s.ioprocOffMaterial = 4;
        s.ioprocOffSame16 = 0;
        s.ioprocFirstOff = 0;
        s.ioprocSeq = (uint64_t)n;
        left = quantap_grid_hunt_on_window(hunt, s);
    }
    QUANTAP_NATIVE_EXPECT_EQ(left.action, quantapGridHuntActionStep);
}

void testScrubSettleClearsWatchLockedLeaveOwnsGraceAt44100() {
    resetHarness();
    const double hz = kPCMRate44100;
    const int allow = quantap_grid_ioproc_count(hz, quantapIOProcDialScrub);
    GridHuntScope hunt;
    if (!hunt) {
        return;
    }
    const uint64_t startNs = 60000000000ull;
    armHunting(hunt, hz, startNs);
    uint64_t seq = 0;
    uint64_t now = startNs;
    const int need = cleanNeed(hz);
    auto locked = feedWindow(hunt, hz, seq, now, false, (need + 1) * kPin, 16);
    QUANTAP_NATIVE_EXPECT_EQ(locked.action, quantapGridHuntActionPlay);
    quantap_grid_hunt_take_apply(hunt);
    quantap_grid_hunt_set_proven_rate(hunt, hz);
    seq = settleEmptyCadence(hunt, hz, startNs + 1000000000ull, seq + 1);
    now = startNs + 1000000000ull;
    quantap_grid_hunt_scrub_arm(hunt, hz, 16);
    for (int n = 1; n <= allow; ++n) {
        seq += 1;
        now += 20000000ull;
        QuantapGridHuntSensors s = baseSensors(hz, seq, now);
        stampDepth(s, 16);
        s.prove = 1;
        s.slidingOn = 0;
        s.slidingOff = 1;
        s.ioprocBadCount = 4;
        s.ioprocOffMaterial = 4;
        s.ioprocOffSame16 = 0;
        s.ioprocFirstOff = 0;
        s.ioprocSeq = (uint64_t)n;
        auto held = quantap_grid_hunt_on_window(hunt, s);
        QUANTAP_NATIVE_EXPECT_EQ(held.action, quantapGridHuntActionWait);
    }
    quantap_grid_hunt_scrub_settle(hunt);
    QuantapGridHuntDecision left{};
    for (int n = 1; n <= allow; ++n) {
        seq += 1;
        now += 20000000ull;
        QuantapGridHuntSensors s = baseSensors(hz, seq, now);
        stampDepth(s, 16);
        s.prove = 1;
        s.slidingOn = 0;
        s.slidingOff = 1;
        s.ioprocBadCount = 4;
        s.ioprocOffMaterial = 4;
        s.ioprocOffSame16 = 0;
        s.ioprocFirstOff = 0;
        s.ioprocSeq = (uint64_t)n;
        left = quantap_grid_hunt_on_window(hunt, s);
    }
    QUANTAP_NATIVE_EXPECT_EQ(left.action, quantapGridHuntActionStep);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_scrub_peek(hunt), quantapKeepProveHold);
}

void testSoftKeepStuckMailboxDoesNotReleaseAt44100() {
    resetHarness();
    const double hz = kPCMRate44100;
    const int clean = quantap_grid_ioproc_count(hz, quantapIOProcDialClean);
    GridHuntScope hunt;
    if (!hunt) {
        return;
    }
    quantap_grid_hunt_keep_arm(hunt, hz, 16);
    for (int n = 1; n <= clean + 2; ++n) {
        const int code = quantap_grid_hunt_keep_note(
            hunt, kPin, 16, hz, hz, 0, 0, 1, 0, 0);
        QUANTAP_NATIVE_EXPECT_EQ(code, quantapKeepProveHold);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_keep_peek(hunt), quantapKeepProveHold);
    }
    for (int n = 1; n <= clean; ++n) {
        quantap_grid_hunt_keep_note(hunt, kPin, 16, hz, hz, 0, 0, 1, 1, 1);
    }
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_keep_peek(hunt), quantapKeepProveRelease);
}

void testSoftKeepStartHogCadenceOutGraceHoldAt44100() {
    resetHarness();
    const double hz = kPCMRate44100;
    const double outside = hz * 0.72;
    const int scrub = quantap_grid_ioproc_count(hz, quantapIOProcDialScrub);
    GridHuntScope hunt;
    if (!hunt) {
        return;
    }
    quantap_grid_hunt_keep_arm(hunt, hz, 16);
    for (int n = 1; n <= scrub + 2; ++n) {
        const int code = quantap_grid_hunt_keep_note(
            hunt, kPin, 16, hz, outside, 0, 0, 1, 0, 0);
        QUANTAP_NATIVE_EXPECT_EQ(code, quantapKeepProveHold);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_keep_peek(hunt), quantapKeepProveHold);
    }
}

void testSoftKeepPackNotReadyStillLeavesWhenHogParkAt44100() {
    resetHarness();
    const double hz = kPCMRate44100;
    const int scrub = quantap_grid_ioproc_count(hz, quantapIOProcDialScrub);
    GridHuntScope hunt;
    if (!hunt) {
        return;
    }
    quantap_grid_hunt_keep_arm(hunt, hz, 24);
    for (int n = 1; n < scrub; ++n) {
        QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_keep_note(hunt, kPin, 16, hz, hz, 0, 0, 1, 0, 0), quantapKeepProveHold);
    }
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_keep_note(hunt, kPin, 16, hz, hz, 0, 0, 1, 0, 0), quantapKeepProveLeave);
}

} // namespace

QUANTAP_NATIVE_BELT_VOID(GridHuntKeepScrubLogLinesPolicyTests) {
    testHuntLogLinesCoverEachTransition();
    testKeepOwnsLeaveWhileArmedLockedLeaveAfterClearAt44100();
    testScrubSettleClearsWatchLockedLeaveOwnsGraceAt44100();
    testSoftKeepStuckMailboxDoesNotReleaseAt44100();
    testSoftKeepStartHogCadenceOutGraceHoldAt44100();
    testSoftKeepPackNotReadyStillLeavesWhenHogParkAt44100();
}
