#pragma once

#include "PolicyTables.h"
#include "SourceToSinkInternal.hpp"

namespace quantap {
namespace sourcesink {

inline bool halPostLockSpliceNeedsBringUp(const Slot* slot, double egress) {
    return slot != nullptr && slot->hal.unit != nullptr && egress >= quantap_pcm_min_rate() &&
           (slot->hal.unitRunning == 0 || quantap_hal_rate_matches(slot->hal.clientHz, egress) == 0);
}

double handoffClockHz(const Slot* slot);
void handoffRefreshPhysical(Slot* slot);
void handoffStopUninitAU(Slot* slot);
int handoffNeedsClockHop(const Slot* slot);

void handoffProgramClockIfNeeded(Slot* slot);

void handoffClearPostLockClockArmed(Slot* slot);

} // namespace sourcesink
} // namespace quantap
