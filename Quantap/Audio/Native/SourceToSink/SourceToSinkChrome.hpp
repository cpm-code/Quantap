#pragma once

#include "SourceToSink.h"
#include "SilenceKindDoor.h"
#include "TapPath.h"

#include <cstdint>

namespace quantap {
namespace sourcesink {

struct Slot;

void fillSourceDisplay(Slot* slot, QuantapSourceToSinkSourceChrome* out);
/// Gathers this tick's chain facts and steps the slot's silence door.
QuantapSilenceVerdict fillSilence(
    Slot* slot,
    uint64_t nowNs,
    const QuantapTapPathIOHealth* preReadIO = nullptr);

bool copyTestDSPChrome(QuantapSourceToSinkDSPChrome* out);
bool copyTestSourceChrome(QuantapSourceToSinkSourceChrome* out);

} // namespace sourcesink
} // namespace quantap
