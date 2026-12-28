#pragma once

#include "MusicPlayerInfoBridge.h"
#include <dispatch/dispatch.h>

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

typedef struct QuantapFormatCoordinator QuantapFormatCoordinator;

typedef void (*QuantapFormatCoordinatorPlayerInfoFn)(
    void* _Nullable ctx,
    const QuantapMusicPlayerInfo* info);

typedef void (*QuantapFormatCoordinatorPlaybackFn)(void* _Nullable ctx, int playing);

typedef void (*QuantapFormatCoordinatorReleaseCtxFn)(void* _Nullable ctx);

QuantapFormatCoordinator* quantap_format_coordinator_create(void);

void quantap_format_coordinator_destroy(QuantapFormatCoordinator* _Nullable coordinator);

void quantap_format_coordinator_start(
    QuantapFormatCoordinator* coordinator,
    dispatch_queue_t _Nullable applyQueue);

void quantap_format_coordinator_stop(QuantapFormatCoordinator* coordinator);

int quantap_format_coordinator_is_playing(QuantapFormatCoordinator* coordinator);

int quantap_format_coordinator_notified_playing(QuantapFormatCoordinator* coordinator);

int quantap_format_coordinator_chrome_playing(
    QuantapFormatCoordinator* coordinator,
    int tapMusicIO);

int quantap_format_coordinator_apply_playback(
    QuantapFormatCoordinator* coordinator,
    int playing);

void quantap_format_coordinator_set_on_player_info(
    QuantapFormatCoordinator* coordinator,
    QuantapFormatCoordinatorPlayerInfoFn _Nullable fn,
    void* _Nullable ctx,
    QuantapFormatCoordinatorReleaseCtxFn _Nullable releaseCtx);

void quantap_format_coordinator_set_on_playback_change(
    QuantapFormatCoordinator* coordinator,
    QuantapFormatCoordinatorPlaybackFn _Nullable fn,
    void* _Nullable ctx,
    QuantapFormatCoordinatorReleaseCtxFn _Nullable releaseCtx);

QUANTAP_C_BRIDGE_END
