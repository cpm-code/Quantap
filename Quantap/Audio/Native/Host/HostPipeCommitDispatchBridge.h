#pragma once

#include <stdint.h>

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

/// Variant within a host-pipe sample family.
enum {
    quantapHostPipeSampleVariantUnknown = -1,
    quantapHostPipeSampleVariantPrepareMay = 0,
    quantapHostPipeSampleVariantPrepareAfter = 1,
    quantapHostPipeSampleVariantPrepareTail = 2,
    quantapHostPipeSampleVariantPackedRebuild = 0,
    quantapHostPipeSampleVariantPackedRebuildMixLive = 1,
    quantapHostPipeSampleVariantPipeModeExec = 0,
    quantapHostPipeSampleVariantPipeModeExecPrepare = 1,
    quantapHostPipeSampleVariantAuxPipelineHTTP = 0,
    quantapHostPipeSampleVariantAuxDownstreamPipe = 1,
    quantapHostPipeSampleVariantAuxRestore = 2,
};

#if defined(__cplusplus) || !defined(__OBJC__)
int32_t quantap_host_pipe_sample_variant_in_family(int32_t kind);

/// 0 = pipe-mode exec duty (900–917), 1 = pipe-mode exec step (918–922), -1 = other perform.
int32_t quantap_host_pipe_perform_pipe_mode_exec_lane(int32_t action);

/// Sole `quantapHostSample*` kind for this family, or 0 when the family has multiple kinds.
int32_t quantap_host_pipe_sample_expected_kind_for_family(int32_t family);
#endif

/// Dense session `hostPipeCommit` sample handler index, or -1.
enum {
    quantapHostPipeSampleDispatchPrepareMay = 0,
    quantapHostPipeSampleDispatchPrepareAfter,
    quantapHostPipeSampleDispatchMuteSwitch,
    quantapHostPipeSampleDispatchPackedRebuild,
    quantapHostPipeSampleDispatchPackedRebuildMixLive,
    quantapHostPipeSampleDispatchDSPTapClockAdopt,
    quantapHostPipeSampleDispatchDSPMultiplier,
    quantapHostPipeSampleDispatchPipeCommit,
    quantapHostPipeSampleDispatchPipeReadyHandoff,
    quantapHostPipeSampleDispatchEgress,
    quantapHostPipeSampleDispatchPipeModeHop,
    quantapHostPipeSampleDispatchPipelineHTTP,
    quantapHostPipeSampleDispatchDownstreamPipe,
    quantapHostPipeSampleDispatchRestore,
    quantapHostPipeSampleDispatchCount,
};

int32_t quantap_host_pipe_sample_swift_dispatch_index(int32_t kind);

enum {
    quantapHostPipePerformDispatchDSPPrepareCommit = 0,
    quantapHostPipePerformDispatchPackedPipeRebuild,
    quantapHostPipePerformDispatchDSPMultiplier,
    quantapHostPipePerformDispatchPipeCommit,
    quantapHostPipePerformDispatchPipeModeHop,
    quantapHostPipePerformDispatchPipeModeExec,
    quantapHostPipePerformDispatchCount,
};

int32_t quantap_host_pipe_perform_swift_dispatch_index(int32_t action);

QUANTAP_C_BRIDGE_END
