#pragma once

#include <stdint.h>

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

/// `CaptureChrome.GridVoteHop` CaseIterable order.
enum {
    quantapCaptureGridVoteSourceOut = 0,
    quantapCaptureGridVoteTapOutAlias = 1
};

/// `LocalDACHoldCause` / `quantapMusicPostLockHold*` order.
enum {
    quantapCaptureHoldNone = 0,
    quantapCaptureHoldMixHuntWait = 1,
    quantapCaptureHoldStartHog = 2,
    quantapCaptureHoldWaitExpired = 3,
    quantapCaptureHoldKeepProve = 4
};

enum {
    quantapCaptureRateOriginDB = 0,
    quantapCaptureRateOriginDiscovered = 1,
    quantapCaptureRateOriginFile = 2
};

/// `MenuBarStatus.Grid` CaseIterable order.
enum {
    quantapCaptureMenuGridIdle = 0,
    quantapCaptureMenuGridConfirming = 1,
    quantapCaptureMenuGridSilent = 2,
    quantapCaptureMenuGridHolding = 3,
    quantapCaptureMenuGridHeld = 4,
    quantapCaptureMenuGridOffUnitDyadic = 5,
    quantapCaptureMenuGridBitPerfect = 6
};

enum {
    quantapCaptureTapCardHolding = 0,
    quantapCaptureTapCardReclocking = 1,
    quantapCaptureTapCardMatching = 2
};

/// `TapPCMTraceWaiting` CaseIterable order.
enum {
    quantapCaptureTracePaused = 0,
    quantapCaptureTraceTapZeros = 1,
    quantapCaptureTraceWaitingPCM = 2,
    quantapCaptureTraceSourceFailed = 3,
    quantapCaptureTraceSourceNotInstalled = 4
};

enum {
    quantapCaptureMusicHoverTrack = 0,
    quantapCaptureMusicHoverAlbum = 1,
    quantapCaptureMusicHoverKind = 2
};

void quantap_capture_grid_vote_hop_title(int32_t code, char* buf, int32_t cap);
void quantap_capture_grid_vote_hop_alias_rule(char* buf, int32_t cap);
void quantap_capture_grid_vote_spectrum_source_short_help(char* buf, int32_t cap);
void quantap_capture_grid_vote_spectrum_source_hop_help(char* buf, int32_t cap);
int32_t quantap_capture_grid_vote_hop_hover_help(
    const char* qualityDetail, char* buf, int32_t cap);

void quantap_capture_hold_tap_card_label(int32_t code, char* buf, int32_t cap);
void quantap_capture_hold_quality_help(int32_t code, char* buf, int32_t cap);
void quantap_capture_hold_menu_bar_label(int32_t code, char* buf, int32_t cap);
void quantap_capture_hold_play_reason(int32_t code, char* buf, int32_t cap);

void quantap_capture_rate_origin_badge(int32_t code, char* buf, int32_t cap);
void quantap_capture_rate_origin_help(int32_t code, char* buf, int32_t cap);

void quantap_capture_menu_grid_label(int32_t code, char* buf, int32_t cap);
void quantap_capture_tap_card_hunt_label(int32_t code, char* buf, int32_t cap);

void quantap_capture_tap_trace_line(int32_t code, char* buf, int32_t cap);
int32_t quantap_capture_tap_trace_line_failed(
    int32_t code, const char* failedMessage, char* buf, int32_t cap);

#if defined(__cplusplus) || !defined(__OBJC__)
void quantap_capture_quality_silent_help(char* buf, int32_t cap);
void quantap_capture_quality_music_paused(char* buf, int32_t cap);
void quantap_capture_quality_sliding_off_help(char* buf, int32_t cap);
#endif

QUANTAP_C_BRIDGE_END
