#pragma once

#include <stdint.h>

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

typedef struct QuantapMusicPlayerInfo {
    char trackKeyBuf[512];
    int32_t hasTrackKey;
    int32_t playingCode;
    char albumBuf[512];
    int32_t hasAlbum;
    char persistentIDBuf[128];
    int32_t hasPersistentID;
    int32_t hasFilePath;
    char filePathBuf[1024];
    int32_t hasKind;
    char kindBuf[128];
    int32_t hasSampleRate;
    double sampleRate;
    int32_t hasBitRate;
    int32_t bitRate;
    int32_t hasProbedRate;
    double probedRate;
    int32_t hasProbedDepth;
    int32_t probedDepth;
    int32_t hasFileSeed;
    double fileSeedHz;
    int32_t hasTotalTimeMs;
    int64_t totalTimeMs;
} QuantapMusicPlayerInfo;

int quantap_music_player_make_track_key(
    const char* _Nullable artist,
    const char* _Nullable name,
    char* _Nullable out,
    int cap);

int quantap_music_player_info_track_key(
    const char* _Nullable packed,
    int bytes,
    char* _Nullable out,
    int cap);

int quantap_music_player_info_album(
    const char* _Nullable packed,
    int bytes,
    char* _Nullable out,
    int cap);

int quantap_music_player_info_persistent_id(
    const char* _Nullable packed,
    int bytes,
    char* _Nullable out,
    int cap);

int quantap_music_player_info_playing(
    const char* _Nullable packed,
    int bytes);

int quantap_music_player_info_playback_position(
    const char* _Nullable packed,
    int bytes,
    double* _Nullable outSeconds);

int quantap_music_player_info_total_time_ms(
    const char* _Nullable packed,
    int bytes,
    int64_t* _Nullable outMs);

void quantap_music_player_info_fill_from_packed(
    const char* _Nullable packed,
    int bytes,
    QuantapMusicPlayerInfo* _Nullable out);

QUANTAP_C_BRIDGE_END
