#pragma once

#include <stdint.h>

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

enum {
    quantapTrackRateKeyKindNone = 0,
    quantapTrackRateKeyKindPID = 1,
    quantapTrackRateKeyKindTK = 2
};

typedef struct QuantapTrackNoteTable {
    char trackStory[1024];
    char albumContext[1024];
    char funFact[1024];
    char genre[1024];
    int32_t isWellKnown;
} QuantapTrackNoteTable;

int quantap_track_note_prompt(
    const char* _Nullable artist,
    const char* _Nullable title,
    const char* _Nullable album,
    char* _Nullable out,
    int cap);

int quantap_track_note_clip(
    const char* _Nullable raw,
    int limit,
    char* _Nullable out,
    int cap);

int quantap_track_rate_key_kind(const char* _Nullable storageKey);

/// Paint label for a key-kind code: "none", "pid", or "tk".
int quantap_track_rate_key_kind_label(int kind, char* _Nullable out, int cap);

int quantap_renderer_profile_summary(
    int hasCeiling,
    double maxRate,
    int maxDepth,
    int streamBody,
    int dspEnabled,
    int dspAuto,
    int dspMultiplier,
    char* _Nullable out,
    int cap);

typedef struct QuantapRendererProfile {
    char keyBuf[256];
    char nameBuf[256];
    char adapterBSDNameBuf[128];
    double maxRateHz;
    int32_t hasMaxRate;
    int32_t maxDepthBits;
    int32_t hasMaxDepth;
    int32_t streamBodyCode;
    int32_t wavUnknownLengthFlag;
    int32_t dspEnabledFlag;
    int32_t dspMultiplierModeCode;
    int32_t always24BitPipeFlag;
    int32_t always32BitPipeFlag;
    int32_t dspOutputBitsValue;
    double dspLimitCeilingDbValue;
    int32_t lanMonitorEnabledFlag;
} QuantapRendererProfile;

/// Clamps a profile in place: ceiling, depth, multiplier, pipe, DSP bits, limit.
void quantap_renderer_profile_sanitize(QuantapRendererProfile* _Nullable profile);

/// Field-wise equality as the settings UI sees it (flags as booleans).
int quantap_renderer_profile_equal(
    const QuantapRendererProfile* _Nullable a, const QuantapRendererProfile* _Nullable b);

double quantap_intended_final_egress_hz(
    double mixHz,
    double formatHz,
    double lastMusicHz,
    double dspOffMixHz,
    int32_t isUpsamplingEnabled,
    int32_t upsampleMultiplier,
    int32_t resolvedLiveL,
    int32_t designMultiplier,
    int32_t wantOS);

QUANTAP_C_BRIDGE_END
