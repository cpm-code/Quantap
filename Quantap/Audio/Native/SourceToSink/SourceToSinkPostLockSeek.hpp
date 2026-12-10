#pragma once

#include "SourceToSinkInternal.hpp"

namespace quantap {
namespace sourcesink {

double handoffClockHz(const Slot* slot);
void handoffRefreshPhysical(Slot* slot);
void handoffStopUninitAU(Slot* slot);
int handoffNeedsClockHop(const Slot* slot);

void handoffProgramClockIfNeeded(Slot* slot);

void handoffClearPostLockClockArmed(Slot* slot);

} // namespace sourcesink
} // namespace quantap
