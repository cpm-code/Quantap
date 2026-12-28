#pragma once

#include "SourceToSink.h"
#include "SilenceKindBridge.h"
#include "TapPath.h"

#include <cstdint>

namespace quantap {
namespace sourcesink {

struct Slot;
struct SourceChromeSnapshot;

void fillSourceDisplay(
    Slot* slot,
    QuantapSourceToSinkSourceChrome* out,
    const SourceChromeSnapshot* preSnap = nullptr);
/// Gathers this tick's chain facts and steps the slot's silence bridge.
QuantapSilenceVerdict fillSilence(
    Slot* slot,
    uint64_t nowNs,
    const QuantapTapPathIOHealth* preReadIO = nullptr,
    const SourceChromeSnapshot* preSnap = nullptr);

bool copyTestDSPChrome(QuantapSourceToSinkDSPChrome* out);
bool copyTestSourceChrome(QuantapSourceToSinkSourceChrome* out);

} // namespace sourcesink
} // namespace quantap
