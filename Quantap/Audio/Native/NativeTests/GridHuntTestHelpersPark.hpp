#pragma once

#include "GridHuntTestHelpers.hpp"

namespace quantap::grid_hunt_test {

inline QuantapGridHuntDecision cleanParkWindow(
    QuantapGridHunt* hunt,
    double hz,
    uint64_t& now,
    uint64_t& seq) {
    const int procs = depthWindowProcs(hz);
    const int confirm = quantap_grid_thresholds().confirmWindows;
    QuantapGridHuntDecision d{};
    for (int i = 0; i < procs; ++i) {
        seq += 1;
        now += (uint64_t)((double)kPin / hz * 1e9);
        QuantapGridHuntSensors s = parkSensors(hz, now, seq, 1);
        s.slidingOn = 1;
        s.slidingOff = 0;
        s.confirm24 = confirm;
        s.depthConsidered = 100;
        s.depthPadZeros = 100;
        s.depthFoldedBits = 24;
        s.ioprocBadCount = 0;
        s.ioprocFirstOff = -1;
        d = quantap_grid_hunt_on_window(hunt, s);
        if (d.action == quantapGridHuntActionPlay) {
            return d;
        }
    }
    return d;
}

inline QuantapGridHuntDecision walkEndToHeld(
    QuantapGridHunt* hunt,
    double hz,
    uint64_t startNs,
    uint64_t& now,
    uint64_t& seq) {
    uint32_t others = 0;
    const int orderCount = quantap_grid_hunt_order_count();
    for (int i = 0; i < orderCount; ++i) {
        const double r = quantap_grid_hunt_order_hz(i);
        if (std::fabs(r - hz) >= 1.0) {
            others = quantap_grid_hunt_mask_insert(others, r);
        }
    }
    quantap_grid_hunt_arm(
        hunt,
        quantapGridHuntStateHunting,
        hz,
        hz,
        others,
        startNs,
        0,
        24);
    openCadencePark(hunt, hz, now, seq);
    QuantapGridHuntDecision d = feedOffUntilStep(hunt, hz, seq, now, 24);
    quantap_grid_hunt_take_apply(hunt);
    quantap_grid_hunt_set_held(hunt);
    return d;
}

inline void assertHeldAfterWalk(QuantapGridHunt* hunt, double hz, uint64_t startNs, uint64_t& now, uint64_t& seq) {
    const auto d = walkEndToHeld(hunt, hz, startNs, now, seq);
    QUANTAP_NATIVE_EXPECT_EQ(d.action, quantapGridHuntActionStep);
    QUANTAP_NATIVE_EXPECT(d.nextHz < 1.0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_state(hunt), quantapGridHuntStateHeld);
}

} // namespace quantap::grid_hunt_test
