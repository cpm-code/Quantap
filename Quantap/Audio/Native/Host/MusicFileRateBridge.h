#pragma once

#include "MusicPlayerInfoBridge.h"

#include <stddef.h>
#include <stdint.h>

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

typedef struct QuantapMusicFileRate {
    int hasLocation;
    char locationBuf[1024];
    int hasKind;
    char kindBuf[128];
    int hasScriptRate;
    double scriptHz;
    int hasBitRate;
    int32_t bitRate;
    int hasProbedRate;
    double probedHz;
    int hasProbedDepth;
    int32_t probedDepth;
    int hasSeed;
    double seedHz;
} QuantapMusicFileRate;

#if defined(__cplusplus) || !defined(__OBJC__)
int quantap_music_file_rate_parse_script(const char* _Nullable raw, QuantapMusicFileRate* _Nullable out);

int quantap_music_file_rate_probe_path(
    const char* _Nullable path, double* _Nullable outHz, int32_t* _Nullable outDepth);

/// 1 when query has a local file location (store must not be used).
int quantap_music_file_rate_is_file(const QuantapMusicFileRate* _Nullable in);

int quantap_music_file_rate_resolve_seed(QuantapMusicFileRate* _Nullable io);

/// AppleScript + probe for current Music track; call off main thread.
int quantap_music_file_rate_query_current(QuantapMusicFileRate* _Nullable out);

/// 1 before playback; playing sessions skip re-querying Music on playerInfo.
int quantap_music_file_rate_query_on_player_info(int playing);

void quantap_music_player_info_attach_file_rate(QuantapMusicPlayerInfo* _Nullable info);
int quantap_music_player_info_attach_file_rate_from_location(
    QuantapMusicPlayerInfo* _Nullable info, const char* _Nullable path);

void quantap_music_note_park_seed_origin(int32_t origin, double hz);

int quantap_music_park_origin_is_file(void);

int32_t quantap_music_lock_rate_origin(double lockedHz);
#endif

/// Badge once locked (keeps File/DB, upgrades Discovered/empty from park seed); -1 if off-grid.
int32_t quantap_music_locked_source_origin(
    double lockedHz, int hasCurrent, int32_t current);

/// History off clears DB badge (File/Discovered stay); -1 when none.
int32_t quantap_music_origin_after_history_enabled(
    int32_t current, int hasCurrent, int historyEnabled);

/// Kick hunt from Music file rate or stream store lookup (files never read store).
void quantap_music_apply_play_kick(
    int hasFile, double fileHz, int historyEnabled, double storedHz);

QUANTAP_C_BRIDGE_END
