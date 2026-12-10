#include "GridHuntTestHelpers.hpp"
#include "NativeTestAssert.hpp"
#include "GridHuntListen.h"
#include "GridHuntListenState.h"
#include "TapGridBins.h"

#include <cmath>
#include <cstdint>

namespace {
using namespace quantap::grid_hunt_test;

struct LeaveLockFixture {
    GridHuntScope hunt;
    uint64_t seq = 0;
    uint64_t now = 0;
    QuantapGridHuntSensors sensors{};
};

bool lockLeaveBeltFixture(LeaveLockFixture* out, double hz, uint64_t startNs) {
    if (out == nullptr || !out->hunt) {
        return false;
    }
    QuantapGridHunt* hunt = out->hunt;
    quantap_grid_hunt_disarm(hunt);
    quantap_grid_hunt_set_proven_rate(hunt, hz);
    quantap_grid_hunt_open_egress(hunt);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_audio_hunt_egress_gated(), 0);
    const uint64_t seq = armHuntSettled(hunt, hz, startNs, 1, hz);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_cadence_ready(hunt), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_ioproc_vote_open(hunt, 1), 1);
    out->seq = seq;
    out->now = startNs;
    out->sensors = QuantapGridHuntSensors{};
    out->sensors.measuredHz = hz;
    out->sensors.musicIO = 1;
    out->sensors.absorb = 1;
    out->sensors.packHz = hz;
    out->sensors.tapHz = hz;
    out->sensors.dspOn = 1;
    out->sensors.packBits = 24;
    out->sensors.candidateBits = 24;
    out->sensors.ioprocBudget = 32;
    out->sensors.ioprocFrames = kPin;
    out->sensors.ioprocFirstOff = -1;
    out->sensors.tapPeak = 1.f;
    return true;
}

void tearLeaveLockFixture(LeaveLockFixture& l) {
    if (l.hunt) {
        quantap_grid_hunt_disarm(l.hunt);
    }
}

QuantapGridHuntDecision leaveLockOffIOProc(LeaveLockFixture& l, double hz) {
    l.seq += 1;
    l.now += (uint64_t)((double)kPin / hz * 1e9);
    l.sensors.cadenceSeq = l.seq;
    l.sensors.nowNs = l.now;
    l.sensors.slidingOn = 0;
    l.sensors.slidingOff = 1;
    l.sensors.modified24 = 1;
    l.sensors.confirm24 = 0;
    l.sensors.depthFoldedBits = 0;
    l.sensors.ioprocBadCount = kPin / 2;
    l.sensors.ioprocFirstOff = 0;
    return quantap_grid_hunt_on_window(l.hunt, l.sensors);
}

void assertHeldAfterWalk(QuantapGridHunt* hunt, double hz, uint64_t startNs, uint64_t& now, uint64_t& seq) {
    const auto d = walkEndToHeld(hunt, hz, startNs, now, seq);
    QUANTAP_NATIVE_EXPECT_EQ(d.action, quantapGridHuntActionStep);
    QUANTAP_NATIVE_EXPECT(d.nextHz < 1.0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_state(hunt), quantapGridHuntStateHeld);
}

QuantapGridHuntDecision leaveLockCleanIOProc(LeaveLockFixture& l, double hz) {
    l.seq += 1;
    l.now += (uint64_t)((double)kPin / hz * 1e9);
    l.sensors.cadenceSeq = l.seq;
    l.sensors.nowNs = l.now;
    l.sensors.slidingOn = 1;
    l.sensors.slidingOff = 0;
    l.sensors.modified24 = 0;
    l.sensors.ioprocBadCount = 0;
    l.sensors.ioprocFirstOff = -1;
    l.sensors.depthFoldedBits = 24;
    return quantap_grid_hunt_on_window(l.hunt, l.sensors);
}

constexpr int kCadenceWindow = quantapGridHuntCadenceWindowSamples;
constexpr double kHeldHz = 192000.0;
constexpr double kWalk176 = 176400.0;
constexpr uint64_t kStartNs = 1000000000000ull;

QuantapGridHuntSensors dirtyGuessSensors(double walkHz, uint64_t now, uint64_t seq, double guessHz) {
    QuantapGridHuntSensors s = parkSensors(walkHz, now, seq, 1);
    stampDirtyParkListen(s);
    s.packHz = guessHz;
    s.tapHz = guessHz;
    s.measuredHz = walkHz;
    return s;
}

void testBeltSameRateJoin55msBeforeNotifyNoGateNoWipe() {
    const double hz = 192000.0;
    LeaveLockFixture l{};
    if (!lockLeaveBeltFixture(&l, hz, 120000000000ull)) {
        QUANTAP_NATIVE_EXPECT(false);
        return;
    }
    const int procs = (int)std::ceil(0.055 * hz / (double)kPin);
    QUANTAP_NATIVE_EXPECT(procs * kPin < kCadenceWindow);
    for (int n = 1; n <= procs; ++n) {
        const auto d = leaveLockOffIOProc(l, hz);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_audio_hunt_egress_gated(), 0);
        QUANTAP_NATIVE_EXPECT_EQ(d.apply, 0);
        QUANTAP_NATIVE_EXPECT(d.action != quantapGridHuntActionStep);
    }
    for (int n = 1; n <= 4; ++n) {
        const auto d = leaveLockCleanIOProc(l, hz);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_audio_hunt_egress_gated(), 0);
        QUANTAP_NATIVE_EXPECT_EQ(d.apply, 0);
    }
    tearLeaveLockFixture(l);
}

void testBeltSustainedOffOneWindowCommitsLeaveLock() {
    static constexpr double kRates[] = {kPCMRate192000, kPCMRate44100};
    for (double hz : kRates) {
        LeaveLockFixture l{};
        if (!lockLeaveBeltFixture(&l, hz, 130000000000ull)) {
            QUANTAP_NATIVE_EXPECT(false);
            return;
        }
        const int need = quantap_grid_depth_window_frames(hz) / kPin;
        QuantapGridHuntDecision d{};
        for (int n = 1; n <= need; ++n) {
            d = leaveLockOffIOProc(l, hz);
            if (n < need) {
                QUANTAP_NATIVE_EXPECT_EQ(d.apply, 0);
                QUANTAP_NATIVE_EXPECT_EQ(quantap_audio_hunt_egress_gated(), 0);
            }
        }
        QUANTAP_NATIVE_EXPECT_EQ(d.action, quantapGridHuntActionStep);
        QUANTAP_NATIVE_EXPECT_EQ(d.apply, 1);
        QUANTAP_NATIVE_EXPECT_EQ(d.cutFrames, quantap_grid_depth_window_frames(hz));
        QUANTAP_NATIVE_EXPECT_EQ(quantap_audio_hunt_egress_gated(), 1);
        tearLeaveLockFixture(l);
    }
}

void testBeltRateChangeReHuntsImmediately() {
    const double hz = 192000.0;
    LeaveLockFixture l{};
    if (!lockLeaveBeltFixture(&l, hz, 140000000000ull)) {
        QUANTAP_NATIVE_EXPECT(false);
        return;
    }
    for (int n = 1; n <= 2; ++n) {
        const auto d = leaveLockOffIOProc(l, hz);
        QUANTAP_NATIVE_EXPECT_EQ(d.apply, 0);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_audio_hunt_egress_gated(), 0);
    }
    l.seq += 1;
    l.now += 10000000ull;
    l.sensors.cadenceSeq = l.seq;
    l.sensors.nowNs = l.now;
    l.sensors.measuredHz = 96000.0;
    const auto d = quantap_grid_hunt_on_window(l.hunt, l.sensors);
    QUANTAP_NATIVE_EXPECT_EQ(d.action, quantapGridHuntActionStep);
    QUANTAP_NATIVE_EXPECT_EQ(d.apply, 1);
    if (std::fabs(d.nextHz - 96000.0) > 0.5) {
        quantap::native_test::expectFailed(__FILE__, __LINE__, "nextHz ~96000");
    }
    QUANTAP_NATIVE_EXPECT_EQ(quantap_audio_hunt_egress_gated(), 0);
    tearLeaveLockFixture(l);
}

void testBeltWalkDirtyPackTapRateGuessNeverApplies() {
    quantap_grid_hunt_reset_src_clear_out_windows();
    GridHuntScope hunt;
    if (!hunt) {
        return;
    }
    uint64_t now = kStartNs;
    uint64_t seq = 0;
    quantap_grid_hunt_arm(hunt, quantapGridHuntStateHunting, kWalk176, kWalk176, 0, now, 0, 24);
    openCadencePark(hunt, kWalk176, now, seq);
    seq += 1;
    now += (uint64_t)((double)kPin / kWalk176 * 1e9);
    auto d = quantap_grid_hunt_on_window(hunt, dirtyGuessSensors(kWalk176, now, seq, kPCMRate44100));
    QUANTAP_NATIVE_EXPECT_EQ(d.apply, 0);
    if (std::fabs(d.nextHz - kPCMRate44100) < 0.5 || std::fabs(d.candidateHz - kPCMRate44100) < 0.5) {
        quantap::native_test::expectFailed(__FILE__, __LINE__, "pack guess applied");
    }
    for (int i = 0; i < quantapGridHuntParkLiveWindows + 1; ++i) {
        seq += 1;
        now += (uint64_t)((double)kPin / kWalk176 * 1e9);
        d = quantap_grid_hunt_on_window(hunt, dirtyGuessSensors(kWalk176, now, seq, kPCMRate44100));
        if (d.apply != 0) {
            if (std::fabs(d.nextHz - kPCMRate44100) < 0.5 || std::fabs(d.candidateHz - kPCMRate44100) < 0.5) {
                quantap::native_test::expectFailed(__FILE__, __LINE__, "Step applied pack guess");
            }
            break;
        }
    }
}

void testBeltHeldCadenceRateChangeParksWrongHz() {
    quantap_grid_hunt_reset_src_clear_out_windows();
    GridHuntScope hunt;
    if (!hunt) {
        return;
    }
    uint64_t now = kStartNs;
    uint64_t seq = 0;
    assertHeldAfterWalk(hunt, kWalk176, kStartNs, now, seq);
    seq += 1;
    now += (uint64_t)((double)kPin / kPCMRate44100 * 1e9);
    QuantapGridHuntSensors moved = parkSensors(kWalk176, now, seq, 1);
    moved.measuredHz = kPCMRate44100;
    moved.packHz = kPCMRate44100;
    moved.tapHz = kPCMRate44100;
    auto d = quantap_grid_hunt_on_window(hunt, moved);
    QUANTAP_NATIVE_EXPECT_EQ(d.action, quantapGridHuntActionPark);
    QUANTAP_NATIVE_EXPECT_EQ(d.why, quantapGridHuntWhyWrongHz);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_take_apply(hunt).action, quantapGridHuntActionPark);
}

void testBeltWalkEndHeldSilenceKeepsCleanCount() {
    quantap_grid_hunt_reset_src_clear_out_windows();
    GridHuntScope hunt;
    if (!hunt) {
        return;
    }
    uint64_t now = kStartNs;
    uint64_t seq = 0;
    assertHeldAfterWalk(hunt, kHeldHz, kStartNs, now, seq);
    const int procs = depthWindowProcs(kHeldHz);
    const int confirm = quantap_grid_thresholds().confirmWindows;
    auto cleanProc = [&]() {
        seq += 1;
        now += (uint64_t)((double)kPin / kHeldHz * 1e9);
        QuantapGridHuntSensors s = parkSensors(kHeldHz, now, seq, 1);
        s.slidingOn = 1;
        s.confirm24 = confirm;
        s.depthConsidered = 100;
        s.depthPadZeros = 100;
        s.depthFoldedBits = 24;
        s.ioprocFirstOff = -1;
        return quantap_grid_hunt_on_window(hunt, s);
    };
    for (int i = 0; i < procs - 1; ++i) {
        QUANTAP_NATIVE_EXPECT_EQ(cleanProc().apply, 0);
    }
    for (int i = 0; i < 4 * procs; ++i) {
        seq += 1;
        now += (uint64_t)((double)kPin / kHeldHz * 1e9);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_on_window(hunt, parkSensors(kHeldHz, now, seq, 0)).apply, 0);
    }
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_take_apply(hunt).apply, 0);
    auto d = cleanProc();
    QUANTAP_NATIVE_EXPECT_EQ(d.action, quantapGridHuntActionPlay);
    if (std::fabs(d.candidateHz - kHeldHz) > 0.5) {
        quantap::native_test::expectFailed(__FILE__, __LINE__, "parked rate");
    }
}

void testBeltParkMusicIdleThenOffGridStartPlaysParkedRate() {
    quantap_grid_hunt_reset_src_clear_out_windows();
    GridHuntScope hunt;
    if (!hunt) {
        return;
    }
    quantap_grid_hunt_arm(hunt, quantapGridHuntStateHunting, kHeldHz, kHeldHz, 0, kStartNs, 0, 24);
    uint64_t now = kStartNs;
    uint64_t seq = 0;
    QuantapGridHuntDecision d{};
    for (int i = 0; i < 667; ++i) {
        seq += 1;
        now += 30000000ull;
        d = quantap_grid_hunt_on_window(hunt, parkSensors(kHeldHz, now, seq, 0));
        QUANTAP_NATIVE_EXPECT_EQ(d.why, 6);
        QUANTAP_NATIVE_EXPECT(d.action != quantapGridHuntActionStep);
    }
    openCadencePark(hunt, kHeldHz, now, seq);
    const int offProcs = quantap_grid_ioproc_count(kHeldHz, quantapIOProcDialHuntWait) - 1;
    for (int i = 0; i < offProcs; ++i) {
        seq += 1;
        now += (uint64_t)((double)kPin / kHeldHz * 1e9);
        QuantapGridHuntSensors s = parkSensors(kHeldHz, now, seq, 1);
        s.slidingOff = 1;
        s.modified24 = 1;
        s.ioprocBadCount = kPin / 2;
        s.ioprocFirstOff = 0;
        d = quantap_grid_hunt_on_window(hunt, s);
        QUANTAP_NATIVE_EXPECT(d.action != quantapGridHuntActionStep);
    }
    d = cleanParkWindow(hunt, kHeldHz, now, seq);
    QUANTAP_NATIVE_EXPECT_EQ(d.action, quantapGridHuntActionPlay);
    if (std::fabs(d.candidateHz - kHeldHz) > 0.5) {
        quantap::native_test::expectFailed(__FILE__, __LINE__, "candidateHz");
    }
}

} // namespace

QUANTAP_NATIVE_BELT_VOID(GridHuntLeaveLockBeltPolicyTests) {
    testBeltSameRateJoin55msBeforeNotifyNoGateNoWipe();
    testBeltSustainedOffOneWindowCommitsLeaveLock();
    testBeltRateChangeReHuntsImmediately();
    testBeltWalkDirtyPackTapRateGuessNeverApplies();
    testBeltHeldCadenceRateChangeParksWrongHz();
    testBeltWalkEndHeldSilenceKeepsCleanCount();
    testBeltParkMusicIdleThenOffGridStartPlaysParkedRate();
}
