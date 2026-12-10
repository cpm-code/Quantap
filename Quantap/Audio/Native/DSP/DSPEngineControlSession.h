#pragma once

#include <stdint.h>

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

/// Remembered-chain apply shows the waiting-for-music tap line when capture is not running.
int32_t quantap_dsp_remembered_chain_shows_waiting(int32_t isStreaming, int32_t tapIOStartArmed);

/// "Chain armed Music … → HAL … (DAC …)" with the music / core labels capped at 48 bytes
/// and the DAC summary at 64. Returns 0 when nothing was written.
int32_t quantap_dsp_remembered_chain_log_format(
    const char* _Nullable musicLabel,
    const char* _Nullable coreLabel,
    const char* _Nullable dacSummary,
    char* buf,
    int32_t cap);

typedef struct QuantapDSPLimitCeilingPlanOut {
    int32_t unchanged;
    int32_t nextCeilingCode;
    double nextCeilingDb;
    int32_t writePrefs;
    char logLine[128];
} QuantapDSPLimitCeilingPlanOut;

void quantap_dsp_limit_ceiling_decide(
    double pendingDb,
    double liveDb,
    int32_t isPreview,
    QuantapDSPLimitCeilingPlanOut* _Nullable out);

typedef struct QuantapDSPRemoteMenuPlanOut {
    int32_t noop;
    int32_t menuOff;
    int32_t clampedMode;
    int32_t applyPipeOn;
} QuantapDSPRemoteMenuPlanOut;

void quantap_dsp_remote_menu_decide(
    int32_t isRemote,
    int32_t menuOff,
    int32_t selectionModeCode,
    int32_t isDSPAllowed,
    QuantapDSPRemoteMenuPlanOut* _Nullable out);

typedef struct QuantapDSPClampPlanOut {
    int32_t didClamp;
    char logLine[160];
} QuantapDSPClampPlanOut;

/// DSP-on clamp when the enable gate is blocked: `didClamp` turns the pipe to mix,
/// and `logLine` carries the "DSP off — <help>" line (empty when help is empty).
void quantap_dsp_clamp_decide(
    int32_t sessionOn,
    int32_t blocked,
    const char* _Nullable toggleHelp,
    QuantapDSPClampPlanOut* _Nullable out);

QUANTAP_C_BRIDGE_END
