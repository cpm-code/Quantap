#pragma once

#include <stdint.h>

#include "PolicyTablesSourceToSink.h"
#include "PolicyTablesAudio.h"

#ifdef __cplusplus
extern "C" {
#endif

#if defined(__cplusplus) || !defined(__OBJC__)
double quantap_tap_music_settings_debounce_seconds(void);
double quantap_tap_device_arm_debounce_seconds(void);
#endif
int quantap_tap_music_settings_may_refresh(int force, int hasLastRead, double secondsSinceLast);
int quantap_tap_device_arm_may_attempt(int force, int hasLastArm, double secondsSinceLast);
#if defined(__cplusplus) || !defined(__OBJC__)
int quantap_tap_start_ingest_blocks_for_wait_sheet(int action);
#endif
void quantap_volume_chrome_defaults(
    int* _Nullable percentMin,
    int* _Nullable percentMax,
    int* _Nullable safetyPercent,
    int* _Nullable unknownDACFirstSwitchPercent,
    float* _Nullable defaultDecibelResolution,
    float* _Nullable softwareDecibelLo,
    float* _Nullable softwareDecibelHi,
    float* _Nullable releasePCMToleranceDb,
    double* _Nullable chipMuteThreshold);
int quantap_volume_default_percent(void);
int quantap_volume_clamp_safety_percent(int percent);
#if defined(__cplusplus) || !defined(__OBJC__)
int quantap_volume_clamp_percent(int value, int allowAboveSafety);
#endif
int quantap_volume_clamp_percent_at(int value, int allowAboveSafety, int safetyPercent);
double quantap_volume_clamp_scalar_at(double value, int allowAboveSafety, int safetyPercent);
int quantap_volume_percent_from_scalar(double value);
float quantap_volume_scalar_from_percent(int percent);
float quantap_volume_snap_decibels(float value, float rangeLo, float rangeHi, float resolution);
float quantap_volume_decibels(double scalar, float rangeLo, float rangeHi, float resolution);
double quantap_volume_scalar_from_decibels(float decibels, float rangeLo, float rangeHi);
float quantap_volume_linear_gain_db(float decibels, int muted, int stages);
float quantap_volume_linear_gain(double scalar, int muted, float rangeLo, float rangeHi, int stages);
#if defined(__cplusplus) || !defined(__OBJC__)
/// Slider in the chip-mute detent (scalar under the chrome threshold, or the mute flag) is silence.
int quantap_volume_slider_is_silent(double scalar, int muted);
#endif
int quantap_volume_serial_attenuator_stages(void);
double quantap_volume_nudged_scalar(double scalar, int steps, int hasRange, float rangeLo, float rangeHi, float resolution);
double quantap_volume_at_cap_slop(void);
int quantap_volume_louder_blocked(double scalar, int safetyPercent);
double quantap_volume_nudge_capped_scalar(
    double current, int steps, int hasRange, float rangeLo, float rangeHi, int safetyPercent, float resolution);
double quantap_volume_clamped_output_scalar(double value, int safetyPercent);
int quantap_volume_set_clears_mute(double scalar);
int quantap_volume_above_safety_slop(double scalar, int safetyPercent);
float quantap_volume_analog_decibels(double scalar, float rangeLo, float rangeHi, int stages);
double quantap_volume_scalar_preserving_analog(float analogDb, float rangeLo, float rangeHi, int stages);
double quantap_unit_volume_bump_scalar(double slider, double bumpDb, float rangeLo, float rangeHi, float ceilingDb);
int quantap_volume_peq_cap_pins_db(double slider, double lowersDb, float rangeLo, float rangeHi, float ceilingDb);
int quantap_volume_peq_cap_mark_percent(double lowersDb, float rangeLo, float rangeHi, float ceilingDb, int safetyPercent);
float quantap_volume_clamp_unit_gain(float gain);
float quantap_volume_clamp_unit_scalar_or_unity(float scalar);
int quantap_volume_scalar_moved(double current, double queued);

#ifdef __clang__
#pragma clang assume_nonnull begin
#endif

enum {
    quantapAllowOpCreateProcessTap = 0,
    quantapAllowOpDestroyProcessTap = 1,
    quantapAllowOpAudioDeviceStart = 2,
    quantapAllowOpTapBufferFrameSize = 3,
    quantapAllowOpTapPropertyFormatSet = 4,
    quantapAllowOpMixNominalSampleRate = 5,
    quantapAllowOpMixPhysicalKeepLayout = 6,
    quantapAllowOpMixPhysicalInteger = 7,
    quantapAllowOpMoveSystemDefault = 8,
    quantapAllowOpBindTapToLoopbackStream = 9,
    quantapAllowOpRequestRecordPermission = 10,
    quantapAllowOpLocalDACInputEnableIO = 11,
    quantapAllowOpLocalDACAudioComponentInstanceNew = 12,
    quantapAllowOpTellApplicationMusic = 13
};

enum {
    quantapAllowMomentIdleInstall = 0,
    quantapAllowMomentMixClockWrite = 1,
    quantapAllowMomentMixRateSwitch = 2,
    quantapAllowMomentNativeDepth = 3,
    quantapAllowMomentDSPPipeChange = 4,
    quantapAllowMomentBitExactDiagnostic = 5,
    quantapAllowMomentStartIngest = 6,
    quantapAllowMomentStopIngest = 7,
    quantapAllowMomentVolumeModeSwitch = 8,
    quantapAllowMomentDACFirstPin = 9,
    quantapAllowMomentLocalDACHog = 10,
    quantapAllowMomentTapIORecover = 11,
    quantapAllowMomentMusicLaunch = 12,
    quantapAllowMomentMusicHelperRelaunch = 13,
    quantapAllowMomentMusicAppQuit = 14,
    quantapAllowMomentProcessTeardown = 15,
    quantapAllowMomentWindowFocus = 16,
    /// TAP-stream grid hunt Nominal Sets (`MixClockAuthority.gridHunt`).
    quantapAllowMomentGridHunt = 17,
    /// Post grid-lock Music restart from 0:00 (Apple Events tell).
    quantapAllowMomentPostLockRestart = 18,
    /// Start: force Music sound volume to 100 before grid hunt park.
    quantapAllowMomentMusicVolumeForce = 19
};

int quantap_allow_once_grant(int op);
int quantap_allow_once_requires(int op, int moment);

typedef struct QuantapTapLifeSnap {
    int tapInstalled;
    int ioRunning;
    int tapHALBusy;
    int micGranted;
    int musicPIDLive;
    int ioStartArmed;
    int tccMinted;
    int reclocking;
} QuantapTapLifeSnap;

int quantap_allow_once_permits(int op, int moment, QuantapTapLifeSnap snapshot);

enum {
    quantapTapEventInstall = 0,
    quantapTapEventMixRateSwitch = 1,
    quantapTapEventDSPPipeChange = 2,
    quantapTapEventBitExactDiagnostic = 3,
    quantapTapEventNativeDepth = 4,
    quantapTapEventStartIngest = 5,
    quantapTapEventStopIngest = 6,
    quantapTapEventTapIOStopped = 7,
    quantapTapEventMusicQuit = 8,
    quantapTapEventProcessTeardown = 9
};

enum {
    quantapTapActionCreate = 0,
    quantapTapActionWaitSheet = 1,
    quantapTapActionRecoverIO = 2,
    quantapTapActionReclockInPlace = 3,
    quantapTapActionIngestOnly = 4,
    quantapTapActionDestroy = 5,
    quantapTapActionNone = 6
};

int quantap_tap_lifecycle_action(int event, QuantapTapLifeSnap snapshot);

enum {
    /// Case order matches `MixClockAuthority`.
    quantapMixAuthorityNone = 0,
    /// TAP grid hunt walk / park.
    quantapMixAuthorityGridHunt = 1
};

enum {
    quantapMixTriggerClockDrift = 0,
    quantapMixTriggerTapFormat = 1,
    quantapMixTriggerUserOverride = 2,
    quantapMixTriggerSession = 3,
    quantapMixTriggerGridHunt = 4
};

enum {
    quantapMixPathIdleLastLog = 0,
    quantapMixPathFollowMusicMenu = 1,
    quantapMixPathUserOverride = 2,
    quantapMixPathStartIngest = 3,
    quantapMixPathTapFormat = 4,
    quantapMixPathDisplayTimer = 5,
    quantapMixPathDACMixFollow = 6,
    quantapMixPathNativeDepth = 7,
    quantapMixPathDSPPipe = 8,
    quantapMixPathGridHunt = 9
};

enum {
    quantapMixDumpWriteUSBInteger = 0,
    quantapMixDumpWriteKeepLayout = 1,
    quantapMixDumpWriteNominalOnly = 2
};

typedef struct QuantapMixClockPlanC {
    int writeMixClock;
    int authority;
    int mixFollowRebuildsPackedPipe;
} QuantapMixClockPlanC;

#if defined(__cplusplus) || !defined(__OBJC__)
int quantap_mix_clock_authority_may_set(int authority);
int quantap_mix_clock_authority_writer(int trigger);
int quantap_mix_clock_authority_may_write(int trigger);
int quantap_mix_clock_authority_may_rebuild(int trigger);
QuantapMixClockPlanC quantap_mix_clock_plan_mix_follow(
    int trigger,
    int mixAlreadyAtTarget,
    int pipeMatches);
QuantapMixClockPlanC quantap_mix_clock_plan_for_path(
    int path,
    int originIsLog,
    int hasStoredHz,
    double storedHz,
    int mixAlreadyAtTarget,
    int pipeMatches);
double quantap_mix_clock_broadcast_hz(double fileHz);
int quantap_mix_clock_broadcast_is_detour(double dumpHz, double fileHz);
#endif

int quantap_mix_dump_hal_write(int isMixDumpDevice, int tapMinted, int ioStartArmed);
int quantap_mix_dump_may_move_system_default(int tapMinted, int ioStartArmed);
int quantap_mix_dump_is_music(
    uint32_t device,
    uint32_t loopback,
    int musicSharesLocalDAC,
    uint32_t output,
    uint32_t tapAggregate);
int quantap_mix_dump_is_device(
    uint32_t device,
    uint32_t loopback,
    int musicSharesLocalDAC,
    uint32_t output,
    uint32_t tapAggregate,
    uint32_t localDACClock,
    int processTapCapture);
#if defined(__cplusplus) || !defined(__OBJC__)
int quantap_mix_dump_nominal_may_set(int isMusicMixDump, int processTapCapture, int authority);
#endif

int quantap_tap_grid_may_absorb(int cadenceAllowsPack, double measuredHz);

int quantap_tap_grid_should_park_confirm(
    int skipped, int cadenceLost, double measuredHz);

enum {
    quantapNativeKindUnchanged = 0,
    quantapNativeKindDepthOnly = 1,
    quantapNativeKindRateChanged = 2
};

enum {
    quantapNativeActionNone = 0,
    quantapNativeActionRebuildHandoff = 1,
    quantapNativeActionReclockMix = 2
};

int quantap_native_commit_kind(double prevRate, int prevBits, double nextRate, int nextBits);
int quantap_native_commit_action(int kind, int packedMatches);
int quantap_native_commit_should_reclock(int kind, double nativeRate, double mixRate);
int quantap_same_clock_join_may_reset_grid_ramp(void);
int quantap_same_clock_join_should_idle(
    int kind,
    int tapIOArmed,
    int mixMatchesNative,
    int packedMatches,
    int alreadyLive);

int quantap_mix_hunt_ready_may_unmute(int tapCadenceMatches, int cadenceLost, double measuredHz);
#if defined(__cplusplus) || !defined(__OBJC__)
int quantap_mix_hunt_hold_should_drain(int digitallySilent);
#endif

int quantap_mix_hunt_fade_out_frames(void);
int quantap_mix_hunt_fade_in_frames(void);
int quantap_mix_hunt_fade_in_after_hold_frames(void);
int quantap_mix_hunt_fade_in_for_hold(int heldLocalDAC);
enum { quantapPrerollTapIOProcs = 5 };
int quantap_preroll_samples(double sampleRate);
enum { quantapKeepProveHeadroomTapIOProcs = 2 };
int quantap_keep_prove_hold_samples(void);
int quantap_play_hold_samples(double sampleRate);

#if defined(__cplusplus) || !defined(__OBJC__)
int quantap_play_path_dac_egress_lead_frames(int dspMixL);
int quantap_dsp_run_ingress_preroll_frames(double parkHz);
#endif
void quantap_music_player_position_note(double seconds);
double quantap_music_player_position(void);
int quantap_hunt_preroll_samples(double sampleRate);
double quantap_clock_domain_wait_poll_seconds(void);
int quantap_clock_domain_underrun_streak(void);
double quantap_clock_domain_clock_rate(double sampleRate);
int quantap_clock_domain_dac_frames(double sampleRate, int ioProcFrames);
int quantap_ring_consumer_floor_frames(int leadFrames, int readFrames);

#ifdef __clang__
#pragma clang assume_nonnull end
#endif

#ifdef __cplusplus
}
#endif
