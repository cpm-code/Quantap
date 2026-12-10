#pragma once

#include "GridHuntListen.h"
#include "GridHuntListenState.h"
#include "NativeTestAssert.hpp"
#include "NativeTestGridHuntScope.hpp"
#include "QuantapRTLog.h"
#include "TapGridBins.h"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <utility>

namespace quantap::grid_hunt_test {

constexpr int kPin = quantapTapIOProcFrames;

inline constexpr double kWalkRates[] = {
    kPCMRate44100, kPCMRate48000, kPCMRate88200, kPCMRate96000, kPCMRate176400, kPCMRate192000};

inline void resetHarness() {
    quantap_grid_hunt_reset_order();
    quantap_grid_ioproc_reset_dials();
}

inline int huntWait(double hz) {
    const int n = quantap_grid_ioproc_count(hz, quantapIOProcDialHuntWait);
    return n < 1 ? 1 : n;
}

inline int noGapWait(double hz) {
    const int n = quantap_grid_ioproc_count(hz, quantapIOProcDialNoGapWait);
    return n < 1 ? 1 : n;
}

inline int cleanNeed(double hz) {
    const int n = quantap_grid_ioproc_count(hz, quantapIOProcDialClean);
    return n < 1 ? 1 : n;
}

/// 0 = 44.1/48, 1 = 88.2/96, 2 = 176.4/192 (matches GridHuntIOProc dial rows).
inline int ioProcDialFamily(double hz) {
    const int bit = quantap_grid_hunt_rate_mask_bit(hz);
    if (bit < 0) {
        return -1;
    }
    return bit / 2;
}

inline void expectCleanDialMatchesDepthWindow(double hz) {
    const int clean = quantap_grid_ioproc_count(hz, quantapIOProcDialClean);
    const int windowFrames = quantap_grid_depth_window_frames(hz);
    const int depthProcs = windowFrames / kPin;
    const int fam = ioProcDialFamily(hz);
    if (fam == 0) {
        QUANTAP_NATIVE_EXPECT_EQ(clean, depthProcs);
        QUANTAP_NATIVE_EXPECT_EQ(clean * kPin, windowFrames);
        return;
    }
    QUANTAP_NATIVE_EXPECT_EQ(clean * 2, depthProcs);
    QUANTAP_NATIVE_EXPECT_EQ(clean * 2 * kPin, windowFrames);
}

inline uint64_t armHuntSettled(
    QuantapGridHunt* hunt,
    double candidateHz,
    uint64_t startNs,
    uint64_t startSeq,
    double measuredHz) {
    uint64_t seq = startSeq;
    for (int i = 0; i < 8; ++i) {
        if (quantap_grid_hunt_cadence_ready(hunt) == 1) {
            break;
        }
        QuantapGridHuntSensors sensors{};
        sensors.measuredHz = measuredHz;
        sensors.lost = 0;
        sensors.silent = 0;
        sensors.slidingOff = 0;
        sensors.slidingOn = 0;
        sensors.musicIO = 1;
        sensors.absorb = 1;
        sensors.packHz = candidateHz;
        sensors.nowNs = startNs;
        sensors.cadenceSeq = seq;
        quantap_grid_hunt_on_window(hunt, sensors);
        seq += 1;
    }
    return seq;
}

inline uint64_t settleEmptyCadence(
    QuantapGridHunt* hunt,
    double candidateHz,
    uint64_t startNs,
    uint64_t startSeq) {
    uint64_t seq = startSeq;
    for (int i = 0; i < 8; ++i) {
        if (quantap_grid_hunt_cadence_ready(hunt) == 1) {
            break;
        }
        QuantapGridHuntSensors sensors{};
        sensors.measuredHz = candidateHz;
        sensors.lost = 0;
        sensors.silent = 0;
        sensors.slidingOff = 0;
        sensors.slidingOn = 0;
        sensors.musicIO = 1;
        sensors.absorb = 1;
        sensors.packHz = candidateHz;
        sensors.nowNs = startNs;
        sensors.cadenceSeq = seq;
        sensors.ioprocFrames = 0;
        quantap_grid_hunt_on_window(hunt, sensors);
        seq += 1;
    }
    return seq;
}

inline void armHunting(QuantapGridHunt* hunt, double hz, uint64_t startNs) {
    quantap_grid_hunt_arm(
        hunt,
        quantapGridHuntStateHunting,
        hz,
        hz,
        0,
        startNs,
        0,
        0);
}

inline QuantapGridHuntSensors baseSensors(double hz, uint64_t seq, uint64_t now) {
    QuantapGridHuntSensors s{};
    s.measuredHz = hz;
    s.musicIO = 1;
    s.absorb = 1;
    s.packHz = hz;
    s.tapHz = hz;
    s.slidingOn = 1;
    s.slidingOff = 0;
    s.ioprocBudget = 32;
    s.ioprocBadCount = 0;
    s.ioprocFrames = kPin;
    s.ioprocFirstOff = -1;
    s.cadenceSeq = seq;
    s.nowNs = now;
    s.tapPeak = 1.f;
    return s;
}

inline uint64_t armLockedCadence(QuantapGridHunt* hunt, double hz, uint64_t startNs) {
    quantap_grid_hunt_disarm(hunt);
    quantap_grid_hunt_set_proven_rate(hunt, hz);
    quantap_grid_hunt_open_egress(hunt);
    return armHuntSettled(hunt, hz, startNs, 1, hz);
}

inline QuantapGridHuntSensors lockedCadenceSensors(double hz, uint64_t seq, uint64_t now) {
    QuantapGridHuntSensors s = baseSensors(hz, seq, now);
    s.prove = 0;
    return s;
}

inline void stampDepth(QuantapGridHuntSensors& s, int bits) {
    s.depthFoldedBits = bits;
    s.confirm16 = bits == 16 ? 1 : 0;
    s.confirm24 = bits == 24 ? 1 : 0;
    s.packBits = bits;
    s.candidateBits = bits;
}

inline QuantapGridHuntDecision feedWindow(
    QuantapGridHunt* hunt,
    double hz,
    uint64_t& seq,
    uint64_t& now,
    bool off,
    int frames,
    int bits) {
    seq += 1;
    const int span = frames > kPin ? frames : kPin;
    now += (uint64_t)((double)span / hz * 1e9);
    QuantapGridHuntSensors s = baseSensors(hz, seq, now);
    stampDepth(s, bits);
    s.ioprocFrames = frames;
    if (off) {
        s.slidingOn = 0;
        s.slidingOff = 1;
        s.ioprocBadCount = 1;
        s.ioprocFirstOff = 0;
        s.depthFoldedBits = 0;
        s.confirm16 = 0;
        s.confirm24 = 0;
    }
    return quantap_grid_hunt_on_window(hunt, s);
}

inline int depthWindowProcs(double hz) {
    const int window = quantap_grid_depth_window_frames(hz);
    return (window + kPin - 1) / kPin;
}

inline QuantapGridHuntDecision feedOffUntilStep(
    QuantapGridHunt* hunt, double hz, uint64_t& seq, uint64_t& now, int bits) {
    const int cap = huntWait(hz) + noGapWait(hz) + 8;
    QuantapGridHuntDecision d{};
    for (int n = 0; n < cap; ++n) {
        d = feedWindow(hunt, hz, seq, now, true, kPin, bits);
        if (d.action == quantapGridHuntActionStep) return d;
    }
    return d;
}

inline QuantapGridHuntSensors parkSensors(double hz, uint64_t nowNs, uint64_t seq, int musicIO) {
    QuantapGridHuntSensors s{};
    s.measuredHz = hz;
    s.lost = 0;
    s.silent = 0;
    s.slidingOff = 0;
    s.slidingOn = 0;
    s.musicIO = musicIO;
    s.absorb = 1;
    s.packHz = hz;
    s.packBits = 24;
    s.candidateBits = 24;
    s.tapHz = hz;
    s.ioprocBudget = 32;
    s.ioprocBadCount = 0;
    s.ioprocFrames = kPin;
    s.ioprocFirstOff = -1;
    s.nowNs = nowNs;
    s.cadenceSeq = seq;
    s.tapPeak = 1.f;
    return s;
}

inline void openCadencePark(QuantapGridHunt* hunt, double hz, uint64_t& now, uint64_t& seq) {
    for (int i = 0; i < 12; ++i) {
        if (quantap_grid_hunt_cadence_ready(hunt) == 1) {
            return;
        }
        seq += 1;
        now += 30000000ull;
        QuantapGridHuntSensors s = parkSensors(hz, now, seq, 1);
        s.ioprocBudget = 0;
        s.ioprocFrames = 0;
        quantap_grid_hunt_on_window(hunt, s);
        if (quantap_grid_hunt_cadence_ready(hunt) == 1) {
            return;
        }
    }
}

inline void stampDirtyParkListen(QuantapGridHuntSensors& s) {
    s.slidingOff = 1;
    s.slidingOn = 0;
    s.modified24 = 1;
    s.ioprocBadCount = kPin;
    s.ioprocFirstOff = 0;
}

inline QuantapGridHuntDecision dirtyParkListen(
    QuantapGridHunt* hunt,
    double hz,
    uint64_t& now,
    uint64_t& seq,
    int musicIO) {
    seq += 1;
    now += (uint64_t)((double)kPin / hz * 1e9);
    QuantapGridHuntSensors s = parkSensors(hz, now, seq, musicIO);
    stampDirtyParkListen(s);
    return quantap_grid_hunt_on_window(hunt, s);
}

inline QuantapGridHuntDecision dirtyParkWindow(
    QuantapGridHunt* hunt,
    double hz,
    uint64_t& now,
    uint64_t& seq) {
    const int procs = depthWindowProcs(hz);
    QuantapGridHuntDecision d{};
    for (int i = 0; i < procs; ++i) {
        d = dirtyParkListen(hunt, hz, now, seq, 1);
    }
    return d;
}

} // namespace quantap::grid_hunt_test

#include "GridHuntTestHelpersPark.hpp"
