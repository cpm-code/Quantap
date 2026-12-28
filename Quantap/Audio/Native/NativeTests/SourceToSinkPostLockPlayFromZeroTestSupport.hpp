#pragma once

#include "NativeTestAssert.hpp"
#include "SourceToSinkSessionPathTestSupport.hpp"
#include "QuantapNow.h"
#include "SourceToSinkClockTest.h"

namespace quantap {
namespace sourcesink {
namespace post_lock_play_from_zero_test {

using namespace quantap::sourcesink;
using namespace quantap::sourcesink::session_path_test;

inline void prepareSeekSlot(Slot& slot, int cadence) {
    enableHarness();
    initLockedSlot(slot, 0, kLock44, kL);
    QUANTAP_NATIVE_EXPECT_EQ(startLocked(slot), 0);
    quantap::sourcesink::slotLoopState(&slot).playing = 1;
    slot.facts.cadenceMatches = cadence;
    slot.facts.cadenceLost = cadence != 0 ? 0 : 1;
    quantap::sourcesink::musicState(&slot).playFromZeroCause = quantapPlayFromZeroCauseHuntFoundRate;
    quantap::sourcesink::musicState(&slot).postLockClockArmed = 0;
    quantap::sourcesink::musicState(&slot).postLockSeekTries = 0;
    quantap::sourcesink::musicState(&slot).postLockSpliceStep = 0;
    quantap::sourcesink::musicState(&slot).postLockRestartNs = 0;
    quantap::sourcesink::musicState(&slot).postLockSeekNs = 0;
    slot.hal.pid = 4242;
    slot.hal.tap = 99;
    slot.hal.ioArmed = 1;
}

inline void finishSlot(Slot& slot) {
    slot.hal.tap = 0;
    slot.hal.ioArmed = 0;
    slot.hal.pid = 0;
    shutdownSlot(slot);
    disableHarness();
    quantap_now_test_enable(0);
    quantap_sourcesink_test_music_restart_enable(0, 0, 0, 0, 0);
}

} // namespace post_lock_play_from_zero_test
} // namespace sourcesink
} // namespace quantap
