#pragma once

#include <cstdint>

#include "DACControl.h"
#include "ControlHALPort.hpp"

namespace quantap {
namespace control {

int32_t halPortVolumeTargets(uint32_t device, QuantapVolumeTargets* out);

/// No short reads: returns kAudioHardwareBadPropertySizeError if count > cap.
int32_t quantap_hal_port_id_list_copy_status(uint32_t count, uint32_t cap);

int32_t quantap_hal_port_target_list_status(uint32_t count, uint32_t cap);

uint32_t quantap_hal_port_control_element(int32_t readStatus, uint32_t readElement);

} // namespace control
} // namespace quantap
