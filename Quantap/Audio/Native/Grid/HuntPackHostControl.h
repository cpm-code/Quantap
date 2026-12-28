#pragma once

#include "HostHuntPackCallbacks.h"
#include "HuntPackParkState.h"

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

#if defined(__cplusplus) || !defined(__OBJC__)
/// Install the Control hunt-pack host; it overrides a previous table only when called explicitly, and a null register still clears it.
void quantap_hunt_pack_host_install_control(void);
#endif

/// Leaf sensor publish used by play-path bindings (no HuntPackBox).
void quantap_hunt_pack_publish_engine_sensors(void* _Nullable ctx);

QUANTAP_C_BRIDGE_END
