#pragma once

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#ifdef __clang__
#pragma clang assume_nonnull begin
#endif

/// `MusicAutomationAccess` CaseIterable order.
typedef enum QuantapMusicAutomationAccess : int32_t {
    quantapMusicAutomationGranted __attribute__((swift_name("granted"))) = 0,
    quantapMusicAutomationDenied __attribute__((swift_name("denied"))) = 1,
    quantapMusicAutomationNeedsPrompt __attribute__((swift_name("needsPrompt"))) = 2,
    quantapMusicAutomationQueryFailed __attribute__((swift_name("queryFailed"))) = 3
} __attribute__((enum_extensibility(open))) QuantapMusicAutomationAccess;

/// `MusicAutomationEvent` CaseIterable order.
enum {
    quantapMusicAutomationEventSessionStart = 0,
    quantapMusicAutomationEventMixRateSwitch = 1,
    quantapMusicAutomationEventBecomeActive = 2,
    quantapMusicAutomationEventMusicLaunch = 3,
    quantapMusicAutomationEventMusicQuit = 4
};

/// `MusicAutomationAction` CaseIterable order.
enum {
    quantapMusicAutomationActionSkip = 0,
    quantapMusicAutomationActionDropTap = 1
};

/// `MusicVolumeForce.Action` CaseIterable order.
enum {
    quantapMusicVolumeForceSkipAllowOnce = 0,
    quantapMusicVolumeForceSkipAutomation = 1,
    quantapMusicVolumeForceAlreadyMax = 2,
    quantapMusicVolumeForceForce = 3
};

/// `MusicVolumeForce.Outcome` CaseIterable order.
enum {
    quantapMusicVolumeOutcomeAllowOnceDenied = 0,
    quantapMusicVolumeOutcomeAutomationDenied = 1,
    quantapMusicVolumeOutcomeAlreadyMax = 2,
    quantapMusicVolumeOutcomeSetConfirmed = 3,
    quantapMusicVolumeOutcomeSetUnconfirmed = 4,
    quantapMusicVolumeOutcomeScriptFailed = 5
};

typedef struct QuantapMusicAutomationScriptRun {
    int32_t ok;
    int32_t errorNumber;
} QuantapMusicAutomationScriptRun;

typedef struct QuantapMusicAutomationProbe {
    int32_t availableFlag;
    int32_t isPlayingFlag;
    int32_t hasPosition;
    double positionSecondsValue;
    char reasonBuf[64];
} QuantapMusicAutomationProbe;

/// Call off main thread when `ask_user_if_needed` != 0.
int32_t quantap_music_automation_access(int32_t ask_user_if_needed);

QuantapMusicAutomationScriptRun quantap_music_automation_run(
    const char* _Nonnull source,
    char* _Nullable value_out,
    size_t value_cap);

#if defined(__cplusplus) || !defined(__OBJC__)
/// Seek to 0 if past `already_at_zero_seconds`. Returns 0=failed/denied, 1=already at zero, 2=paused+scrubbed, 3=live-scrubbed.
int32_t quantap_music_automation_restart_if_past(
    int32_t automation,
    double already_at_zero_seconds);

/// Play after paused restart; returns 1 if playing.
int32_t quantap_music_automation_play_after_restart(int32_t automation);
#endif

void quantap_music_automation_probe(
    int32_t automation,
    QuantapMusicAutomationProbe* _Nonnull out);

/// Set+confirm Music volume when `automation` is granted (`volume_out` / `before_volume_out` / `was_muted_out` -1 if unknown).
void quantap_music_automation_force_volume(
    int32_t automation,
    int32_t target_volume,
    int32_t* _Nonnull outcome_out,
    int32_t* _Nonnull volume_out,
    int32_t* _Nonnull did_write_out,
    int32_t* _Nullable before_volume_out,
    int32_t* _Nullable was_muted_out);

void quantap_music_automation_parse_volume_script(
    const char* _Nullable raw,
    int32_t target_volume,
    int32_t* _Nonnull outcome_out,
    int32_t* _Nonnull volume_out,
    int32_t* _Nonnull did_write_out);

#if defined(__cplusplus) || !defined(__OBJC__)
void quantap_music_automation_parse_controls_script(
    const char* _Nullable raw,
    int32_t* _Nonnull volume_out,
    int32_t* _Nonnull eq_enabled_out);
#endif

/// Read Music `sound volume` (0..100) and `EQ enabled` (0/1) when `automation` is granted; -1 if unknown.
void quantap_music_automation_read_controls(
    int32_t automation,
    int32_t* _Nonnull volume_out,
    int32_t* _Nonnull eq_enabled_out);

int quantap_music_automation_lifecycle_action(int event, int musicAlreadyLive);

int quantap_music_volume_force_gate(int permitsTell, int automation);

#if defined(__cplusplus) || !defined(__OBJC__)
int quantap_music_volume_force_route_safe(
    int tapInstalled,
    int ioArmed,
    int musicPIDLive,
    int mixDumpIsLoopback,
    int defaultOnMixDump);
#endif

#ifdef __clang__
#pragma clang assume_nonnull end
#endif

#ifdef __cplusplus
}
#endif
