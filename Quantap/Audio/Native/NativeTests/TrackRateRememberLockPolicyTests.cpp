#include "TrackRateNotify.h"
#include "NativeTestAssert.hpp"
#include "TapGridBins.h"

namespace {

void testRememberLockNeedsWalkRateAndConfirms() {
    const int need = quantap_grid_thresholds().confirmWindows;
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_track_rate_may_remember_lock(96000.0, 0, need, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_track_rate_may_remember_lock(12000.0, 0, need, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_track_rate_may_remember_lock(96000.0, 0, need - 1, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_track_rate_may_remember_lock(96000.0, 0, need, 1), 0);
}

} // namespace

QUANTAP_NATIVE_BELT_VOID(TrackRateRememberLockPolicyTests) {
    testRememberLockNeedsWalkRateAndConfirms();
}
