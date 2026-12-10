#pragma once

/// Play-path deadline C API umbrella imported by the bridging header; prefer the seam header for the unit you use.

#include "QuantapCBridge.h"

QUANTAP_EXTERN_C_BEGIN

#include "ReclockState.h"
#include "DACDeadline.h"
#include "TapPath.h"
#include "TapPathHandoff.h"
#include "SyntheticTapFeed.h"
#include "LoopbackPull.h"
#include "PCMFanoutRT.h"
#include "TapGrid.h"
#include "AudioDeadlinePolicy.h"

/// SRC converter and grid hunt released together. Null handles are skipped.
typedef struct QuantapCaptureAuxRelease {
    void* _Nullable srcConverter; // cppcheck-suppress uninitMemberVarNoCtor
    void* _Nullable gridHunt;     // cppcheck-suppress uninitMemberVarNoCtor
} QuantapCaptureAuxRelease;

QUANTAP_EXTERN_C_END
