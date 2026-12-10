#pragma once

#include "SourceToSinkInternal.hpp"

namespace quantap {
namespace sourcesink {

Yield startRenderer(Slot* slot);
Yield waitTap(Slot* slot);
Yield runOp(Slot* slot);
int preparePlan(Slot* slot);

} // namespace sourcesink
} // namespace quantap
