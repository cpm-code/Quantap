#include "GridHuntTestHelpers.hpp"
#include "NativeTestAssert.hpp"
#include "GridHuntListen.h"
#include "GridHuntListenState.h"

#include <cstddef>
#include <cstring>
#include <iterator>

namespace {

using namespace quantap::grid_hunt_test;

struct GridHuntLogForTests {
    int previous = quantap_rt_log_get_amount();
    explicit GridHuntLogForTests(int amount = quantapLogAmountGeneral) {
        quantap_rt_log_set_amount(amount);
    }
    ~GridHuntLogForTests() { quantap_rt_log_set_amount(previous); }
};

bool huntNotesContain(const char* needle) {
    QuantapRTLogRecord record = quantap_rt_log_record_zero();
    while (quantap_rt_log_pop(&record)) {
        if (std::strstr(record.text, "grid-hunt") != nullptr && std::strstr(record.text, needle) != nullptr) {
            return true;
        }
    }
    return false;
}

void expectEarlyLookBackLogLines(double hz, int bits) {
    char lockLine[96];
    char setPrefix[64];
    char lookPrefix[64];
    std::snprintf(
        lockLine, sizeof(lockLine), "grid-hunt lock hz=%d bits=%d early=1", quantap_round_hz(hz), bits);
    std::snprintf(setPrefix, sizeof(setPrefix), "grid-hunt set hz=%d", quantap_round_hz(hz));
    std::snprintf(lookPrefix, sizeof(lookPrefix), "grid-hunt look-back hz=%d", quantap_round_hz(hz));
    // One pass: set and look-back lines precede the lock line in the log.
    const char* const needles[] = {lockLine, setPrefix, lookPrefix};
    int got[] = {0, 0, 0};
    QuantapRTLogRecord record = quantap_rt_log_record_zero();
    while (quantap_rt_log_pop(&record)) {
        if (std::strstr(record.text, "grid-hunt") == nullptr) {
            continue;
        }
        for (std::size_t i = 0; i < std::size(needles); ++i) {
            if (std::strstr(record.text, needles[i]) != nullptr) {
                got[i] = 1;
            }
        }
    }
    for (const int seen : got) {
        QUANTAP_NATIVE_EXPECT_EQ(seen, 1);
    }
}

void expectWaitedLockLogLine(double hz, int bits) {
    char lockLine[96];
    std::snprintf(
        lockLine, sizeof(lockLine), "grid-hunt lock hz=%d bits=%d early=0", quantap_round_hz(hz), bits);
    QUANTAP_NATIVE_EXPECT(huntNotesContain(lockLine));
}

void testFamilyDefaultCounts() {
    resetHarness();
    struct Row {
        double hz;
        int dial;
        int want;
    };
    static const Row kRows[] = {
        {kPCMRate44100, quantapIOProcDialHuntWait, 2},
        {kPCMRate48000, quantapIOProcDialHuntWait, 2},
        {96000.0, quantapIOProcDialHuntWait, 4},
        {88200.0, quantapIOProcDialHuntWait, 4},
        {192000.0, quantapIOProcDialHuntWait, 8},
        {192000.0, quantapIOProcDialClean, 4},
        {kPCMRate44100, quantapIOProcDialScrub, 2},
    };
    for (const auto& row : kRows) {
        QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_ioproc_count(row.hz, row.dial), row.want);
    }
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_ioproc_scrub_frames(96000.0), 4 * kPin);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_grid_hunt_src_clear_out_windows(96000.0),
        quantap_grid_ioproc_count(96000.0, quantapIOProcDialHuntWait));
}

void testSetClampAndOffGridFamily() {
    resetHarness();
    quantap_grid_ioproc_set(96000.0, quantapIOProcDialHuntWait, 10);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_ioproc_count(96000.0, quantapIOProcDialHuntWait), 10);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_ioproc_count(88200.0, quantapIOProcDialHuntWait), 10);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_ioproc_count(kPCMRate44100, quantapIOProcDialHuntWait), 2);
    quantap_grid_ioproc_set(96000.0, quantapIOProcDialHuntWait, 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_ioproc_count(96000.0, quantapIOProcDialHuntWait), 4);
    quantap_grid_ioproc_set(96000.0, quantapIOProcDialHuntWait, 99);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_ioproc_count(96000.0, quantapIOProcDialHuntWait), quantap_grid_ioproc_max());
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_ioproc_count(12000.0, quantapIOProcDialHuntWait), 2);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_ioproc_count(384000.0, quantapIOProcDialHuntWait), 16);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_ioproc_count(768000.0, quantapIOProcDialScrub), 32);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_grid_ioproc_count(50000.0, quantapIOProcDialClean),
        quantap_grid_ioproc_count(kPCMRate44100, quantapIOProcDialClean));
    quantap_grid_ioproc_reset_dials();
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_ioproc_count(96000.0, quantapIOProcDialHuntWait), 4);
}

void testDialOpsAndBounds() {
    resetHarness();
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_ioproc_min(), 2);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_ioproc_max(), 64);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_grid_ioproc_dial(quantapIOProcOpDefault, 96000.0, quantapIOProcDialHuntWait, 0), 4);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_ioproc_dial(quantapIOProcOpPin, 0, 0, 0), kPin);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_grid_ioproc_dial(quantapIOProcOpCount, kPCMRate44100, quantapIOProcDialClean, 0), 2);
    quantap_grid_ioproc_dial(quantapIOProcOpSet, 96000.0, quantapIOProcDialHuntWait, 12);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_grid_ioproc_dial(quantapIOProcOpCount, 96000.0, quantapIOProcDialHuntWait, 0), 12);
    quantap_grid_ioproc_dial(quantapIOProcOpReset, 0, 0, 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_ioproc_count(96000.0, quantapIOProcDialHuntWait), 4);
}

void testCustomHuntWaitDialStepsOnTenthOffIOProc() {
    resetHarness();
    const double hz = 96000.0;
    quantap_grid_ioproc_set(hz, quantapIOProcDialHuntWait, 10);
    GridHuntScope hunt;
    if (!hunt) {
        return;
    }
    const uint64_t startNs = 1000000000000ull;
    armHunting(hunt, hz, startNs);
    uint64_t seq = settleEmptyCadence(hunt, hz, startNs, 1);
    uint64_t now = startNs;
    // Custom huntWait still applies; first-arm Off grace must elapse first.
    const auto d = feedOffUntilStep(hunt, hz, seq, now, 24);
    QUANTAP_NATIVE_EXPECT_EQ(d.action, quantapGridHuntActionStep);
    QUANTAP_NATIVE_EXPECT_EQ(d.why, quantapGridHuntWhyGridOff);
    quantap_grid_ioproc_reset_dials();
}

void testMessyLookBackWaitsUntilPostCadenceAllowanceEveryRate() {
    resetHarness();
    for (double hz : kWalkRates) {
        GridHuntScope hunt;
        if (!hunt) {
            return;
        }
        const uint64_t startNs = 20000000000ull;
        armHunting(hunt, hz, startNs);
        uint64_t seq = 0;
        uint64_t now = startNs;
        const int wait = huntWait(hz);
        const auto opening = feedWindow(hunt, hz, seq, now, true, (wait + 3) * kPin, 24);
        QUANTAP_NATIVE_EXPECT_EQ(opening.action, quantapGridHuntActionWait);
        QUANTAP_NATIVE_EXPECT_EQ(opening.apply, 0);
        const auto d = feedOffUntilStep(hunt, hz, seq, now, 24);
        QUANTAP_NATIVE_EXPECT_EQ(d.action, quantapGridHuntActionStep);
        QUANTAP_NATIVE_EXPECT_EQ(d.why, quantapGridHuntWhyGridOff);
        QUANTAP_NATIVE_EXPECT_EQ(d.apply, 1);
    }
}

void testLookBackLocks16And24AtEveryRate() {
    struct Row {
        int early;
        uint64_t startNs;
    };
    static const Row kRows[] = {
        {1, 10000000000ull},
        {0, 30000000000ull},
    };

    GridHuntLogForTests logGuard;
    for (const auto& row : kRows) {
        resetHarness();
        for (double hz : kWalkRates) {
            const int wait = huntWait(hz);
            const int need = cleanNeed(hz);
            if (row.early != 0) {
                expectCleanDialMatchesDepthWindow(hz);
            }
            for (int bits : {16, 24}) {
                quantap_rt_log_reset_for_tests();
                quantap_rt_log_set_amount(quantapLogAmountDebug);
                quantap_rt_log_set_components(quantapLogComponentHunt);
                GridHuntScope hunt;
                if (!hunt) {
                    return;
                }
                armHunting(hunt, hz, row.startNs);
                uint64_t seq = row.early != 0 ? 0 : settleEmptyCadence(hunt, hz, row.startNs, 1);
                if (row.early == 0) {
                    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_cadence_ready(hunt), 1);
                }
                uint64_t now = row.startNs;
                if (row.early == 0) {
                    for (int n = 1; n < wait; ++n) {
                        const auto offD = feedWindow(hunt, hz, seq, now, true, kPin, bits);
                        QUANTAP_NATIVE_EXPECT(offD.action != quantapGridHuntActionStep);
                    }
                }
                QuantapGridHuntDecision d{};
                if (row.early == 0) {
                    for (int n = 1; n < need; ++n) {
                        d = feedWindow(hunt, hz, seq, now, false, kPin, bits);
                        QUANTAP_NATIVE_EXPECT_EQ(d.action, quantapGridHuntActionWait);
                        QUANTAP_NATIVE_EXPECT(d.action != quantapGridHuntActionPlay);
                    }
                    d = feedWindow(hunt, hz, seq, now, false, kPin, bits);
                } else {
                    d = feedWindow(hunt, hz, seq, now, false, (need + 1) * kPin, bits);
                }
                QUANTAP_NATIVE_EXPECT_EQ(d.action, quantapGridHuntActionPlay);
                QUANTAP_NATIVE_EXPECT_EQ(d.bits, bits);
                QUANTAP_NATIVE_EXPECT_EQ(d.apply, 1);
                if (row.early != 0) {
                    expectEarlyLookBackLogLines(hz, bits);
                } else {
                    expectWaitedLockLogLine(hz, bits);
                }
            }
        }
    }
}

void testCleanWithoutDepthThenOffStepsAtAllowanceEveryRate() {
    resetHarness();
    for (double hz : kWalkRates) {
        const int wait = huntWait(hz);
        const int need = cleanNeed(hz);
        GridHuntScope hunt;
        if (!hunt) {
            return;
        }
        const uint64_t startNs = 50000000000ull;
        armHunting(hunt, hz, startNs);
        uint64_t seq = settleEmptyCadence(hunt, hz, startNs, 1);
        uint64_t now = startNs;
        QuantapGridHuntDecision d{};
        for (int i = 0; i < need + 2; ++i) {
            d = feedWindow(hunt, hz, seq, now, false, kPin, 0);
            QUANTAP_NATIVE_EXPECT_EQ(d.action, quantapGridHuntActionWait);
        }
        d = feedOffUntilStep(hunt, hz, seq, now, 0);
        QUANTAP_NATIVE_EXPECT_EQ(d.action, quantapGridHuntActionStep);
        QUANTAP_NATIVE_EXPECT_EQ(d.why, quantapGridHuntWhyGridOff);
    }
}

void testShortCleanAndUnresolvedDepthWaitAt44100() {
    resetHarness();
    const double hz = kPCMRate44100;
    const int need = cleanNeed(hz);
    GridHuntScope hunt;
    if (!hunt) {
        return;
    }
    const uint64_t startNs = 40000000000ull;
    armHunting(hunt, hz, startNs);
    uint64_t seq = settleEmptyCadence(hunt, hz, startNs, 1);
    uint64_t now = startNs;
    for (int i = 1; i < need; ++i) {
        const auto d = feedWindow(hunt, hz, seq, now, false, kPin, 16);
        QUANTAP_NATIVE_EXPECT_EQ(d.action, quantapGridHuntActionWait);
    }
    QuantapGridHuntSensors plain = baseSensors(hz, seq + 1, now + 20000000ull);
    plain.depthFoldedBits = 0;
    plain.confirm16 = 0;
    plain.confirm24 = 0;
    plain.ioprocFrames = need * kPin;
    const auto d = quantap_grid_hunt_on_window(hunt, plain);
    QUANTAP_NATIVE_EXPECT_EQ(d.action, quantapGridHuntActionWait);
    QUANTAP_NATIVE_EXPECT(d.action != quantapGridHuntActionStep);
}

} // namespace

int runGridHuntIOProcPolicyTestsMore();
int runGridHuntIOProcStepGraceEnergyPolicyTests();

QUANTAP_NATIVE_BELT(GridHuntIOProcPolicyTests) {
    const int start = quantap::native_test::failureCount();
    testFamilyDefaultCounts();
    testSetClampAndOffGridFamily();
    testDialOpsAndBounds();
    testCustomHuntWaitDialStepsOnTenthOffIOProc();
    testMessyLookBackWaitsUntilPostCadenceAllowanceEveryRate();
    testLookBackLocks16And24AtEveryRate();
    testCleanWithoutDepthThenOffStepsAtAllowanceEveryRate();
    testShortCleanAndUnresolvedDepthWaitAt44100();
    if (runGridHuntIOProcPolicyTestsMore() != 0) return 1;
    if (runGridHuntIOProcStepGraceEnergyPolicyTests() != 0) return 1;
    return quantap::native_test::failureCount() - start;
}

namespace more_section {

namespace {
using namespace quantap::grid_hunt_test;

void testCadenceMissRestartsHuntWaitAt44100() {
    resetHarness();
    const double hz = kPCMRate44100;
    const int wait = huntWait(hz);
    GridHuntScope hunt;
    if (!hunt) {
        return;
    }
    const uint64_t startNs = 60000000000ull;
    armHunting(hunt, hz, startNs);
    uint64_t seq = settleEmptyCadence(hunt, hz, startNs, 1);
    uint64_t now = startNs;
    QuantapGridHuntDecision d{};
    for (int n = 1; n < wait; ++n) {
        d = feedWindow(hunt, hz, seq, now, true, kPin, 24);
        QUANTAP_NATIVE_EXPECT_EQ(d.action, quantapGridHuntActionWait);
    }
    seq += 1;
    now += 20000000ull;
    QuantapGridHuntSensors miss = baseSensors(hz, seq, now);
    miss.lost = 1;
    miss.measuredHz = 0;
    miss.ioprocFrames = 0;
    d = quantap_grid_hunt_on_window(hunt, miss);
    QUANTAP_NATIVE_EXPECT_EQ(d.action, quantapGridHuntActionWait);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_cadence_ready(hunt), 0);
    seq = settleEmptyCadence(hunt, hz, now, seq + 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_cadence_ready(hunt), 1);
    d = feedOffUntilStep(hunt, hz, seq, now, 24);
    QUANTAP_NATIVE_EXPECT_EQ(d.action, quantapGridHuntActionStep);
    QUANTAP_NATIVE_EXPECT_EQ(d.why, quantapGridHuntWhyGridOff);
}

} // namespace

int runGridHuntIOProcPolicyTestsMore() {
    const int start = quantap::native_test::failureCount();
    testCadenceMissRestartsHuntWaitAt44100();
    return quantap::native_test::failureCount() - start;
}

} // namespace more_section

int runGridHuntIOProcPolicyTestsMore() { return more_section::runGridHuntIOProcPolicyTestsMore(); }
