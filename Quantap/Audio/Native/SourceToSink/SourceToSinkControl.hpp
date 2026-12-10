#pragma once

#include "Control.h"
#include "ControlLoop.hpp"

namespace quantap {
namespace sourcesink {

void armStart(QuantapControl* control, const QuantapControlSessionPayload& payload);
void dropArm(QuantapControl* control);
void onSession(quantap::control::ControlLoop* loop, const QuantapControlSessionPayload& payload);
void unbind(QuantapControl* control);

} // namespace sourcesink
} // namespace quantap
