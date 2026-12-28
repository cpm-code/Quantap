#pragma once

#include <stdint.h>

#include "MusicPostLockBridge.h"

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

typedef struct QuantapTrackRateIdentity {
    char storageKeyBuf[256];
    int32_t valid;
} QuantapTrackRateIdentity;

int32_t quantap_track_rate_identity_make(
    const char* _Nullable persistentID,
    const char* _Nullable trackKey,
    QuantapTrackRateIdentity* _Nullable out);

typedef struct QuantapRemoteRendererPCMRateMenu {
    int32_t isChoose;
    int32_t hertz;
} QuantapRemoteRendererPCMRateMenu;

typedef struct QuantapRemoteRendererPCMDepthMenu {
    int32_t isChoose;
    int32_t bits;
} QuantapRemoteRendererPCMDepthMenu;

int32_t quantap_remote_renderer_pcm_rate_menu_parse(
    const char* _Nullable tag, QuantapRemoteRendererPCMRateMenu* _Nullable out);
void quantap_remote_renderer_pcm_rate_menu_tag(
    int32_t isChoose, int32_t hertz, char* _Nullable out, int cap);
int32_t quantap_remote_renderer_pcm_depth_menu_parse(
    const char* _Nullable tag, QuantapRemoteRendererPCMDepthMenu* _Nullable out);
void quantap_remote_renderer_pcm_depth_menu_tag(
    int32_t isChoose, int32_t bits, char* _Nullable out, int cap);

int32_t quantap_bit_exact_music_banner_urgent(int32_t code);

typedef struct QuantapMusicPlayerState {
    int32_t kind;
    char otherBuf[96];
} QuantapMusicPlayerState;

enum {
    quantapMusicPlayerStatePlaying = 0,
    quantapMusicPlayerStatePaused = 1,
    quantapMusicPlayerStateStopped = 2,
    quantapMusicPlayerStateFastForwarding = 3,
    quantapMusicPlayerStateRewinding = 4,
    quantapMusicPlayerStateBoolTrue = 5,
    quantapMusicPlayerStateBoolFalse = 6,
    quantapMusicPlayerStateOther = 7
};

void quantap_music_player_state_parse(const char* _Nullable raw, QuantapMusicPlayerState* _Nullable out);
int32_t quantap_music_player_state_is_playing(int32_t kind);
int32_t quantap_music_player_state_is_recognized(int32_t kind);

typedef enum QuantapCaptureKind : int32_t {
    quantapCaptureKindProcessTap __attribute__((swift_name("processTap"))) = 0,
    quantapCaptureKindLoopback __attribute__((swift_name("loopback"))) = 1
} __attribute__((enum_extensibility(open))) QuantapCaptureKind;

void quantap_capture_kind_presentation(int32_t code, char* _Nullable persist, int persistCap,
                                       char* _Nullable menu, int menuCap);
#if defined(__cplusplus) || !defined(__OBJC__)
int32_t quantap_capture_kind_parse(const char* _Nullable raw);

int32_t quantap_apple_music_bundle_parse(const char* _Nullable bundleID);
#endif
int32_t quantap_apple_music_bundle_matches(const char* _Nullable bundleID);
int32_t quantap_apple_music_bundle_matches_running(
    const char* _Nullable bundleID, const char* _Nullable localizedName);
void quantap_apple_music_bundle_id(int32_t index, char* _Nullable out, int cap);

QUANTAP_C_BRIDGE_END
