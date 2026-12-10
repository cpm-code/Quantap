#pragma once

#include <AudioToolbox/AudioUnit.h>
#include <CoreAudio/AudioHardware.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#ifdef __clang__
#pragma clang assume_nonnull begin
#endif

enum {
    quantapDACAUHALRebuildNone = 0,
    quantapDACAUHALRebuildAdoptInPlace = 1,
    quantapDACAUHALRebuildMintNewUnit = 2
};

enum {
    quantapDACSettledSoftReopen = 0,
    quantapDACSettledOpenEgressOnly = 1,
    quantapDACSettledFullAdopt = 2,
    quantapDACSettledStaySilent = 3
};

int quantap_dac_auhal_volume_mode_switch(
    int wantInteger, int haveInteger, int unitLive, int physicalNeedsRestamp);

enum {
    quantapDACAUHALClientRestartNone = 0,
    quantapDACAUHALClientRestartAdoptInPlace = 1,
    quantapDACAUHALClientRestartSkipDeclined = 3
};

int quantap_dac_auhal_client_restart_plan(
    int hasWidth,
    int haveWidth,
    int wantWidth,
    int clockAlreadySet,
    int analogOwned,
    int declined,
    int haveInteger,
    double declineRateHz,
    double currentRateHz,
    int wantInteger,
    int unitLive);

int quantap_dac_auhal_volume_latch_restarts_client(
    int pipeChanged, int retryAfterDecline);

enum {
    quantapDACVolumeLatchPipeChanged = 1,
    quantapDACVolumeLatchRestartsClient = 2
};

/// Returns `quantapDACVolumeLatch*` bits.
int quantap_dac_auhal_volume_latch_plan(
    int haveMatchPipe, int haveDepth, int wantMatchPipe, int wantDepth, int declined);

int quantap_dac_auhal_defers_client_restart_for_pipe_rebuild(int rebuildsPipe);

int quantap_dac_auhal_skips_clock_write_when_already_set(int already);

/// hasWidth=0 → false (nil physical Get during USB shell rebuild).
int quantap_dac_auhal_physical_needs_restamp(
    int hasWidth, int haveWidth, int wantWidth, int clockAlreadySet);

int quantap_dac_auhal_skips_adopt_stop_when_already_rendering(
    int clockMatched, int ringMatches, int clientRateMatched);

int quantap_dac_auhal_adopt_skip_stop_plan(
    int mismatchedBefore, int ringMatches, double clientRate, double clockRate);

int quantap_dac_auhal_skips_play_when_already_rendering(
    int clockMatched, int ringMatches, int clientRateMatched);

int quantap_dac_auhal_accepts_pcm_after_play(int staySilent);

int quantap_dac_auhal_skips_mute_stop_when_already_stopped(int isLive, int hasUnit);

int quantap_dac_auhal_may_park_silent_resume(
    int parkedSilentKeepAUHAL, int alreadySettledAtWant);

int quantap_dac_auhal_allows_soft_reopen_play(int clientRateMatched);

int quantap_dac_auhal_settled_play_action(
    int isLive, int clientRateMatched, int phaseIsSettling, int skipMixPendingFinal);

int quantap_dac_auhal_restores_wanted_gain_after_start(int staySilent);

int quantap_dac_auhal_want_integer_client(int usbOwned, int declined);

int quantap_dac_auhal_skips_declined_usb_restart(
    int analogOwned,
    int declined,
    int haveInteger,
    int physicalNeedsRestamp,
    double declineRateHz,
    double currentRateHz);

int quantap_dac_auhal_clears_integer_decline(int wasOwned, int nowOwned);

int quantap_dac_auhal_clears_integer_decline_on_ready_commit(void);

int quantap_dac_auhal_force_integer_retry(
    int haveInteger,
    int clockMatched,
    int clientRateMatched,
    double currentRateHz,
    int phase,
    double phaseTargetHz);

enum {
    quantapDACIntegerRetryClearDecline = 1,
    quantapDACIntegerRetryForceRestart = 2,
    quantapDACIntegerRetryAlignRing = 4
};

/// Returns `quantapDACIntegerRetry*` bits. `ringRate` 0 = unknown.
int quantap_dac_auhal_integer_retry_plan(
    int declined,
    int haveInteger,
    int clockMatched,
    int clientRateMatched,
    double declineRateHz,
    double currentRateHz,
    int phase,
    double phaseTargetHz,
    double ringRate,
    double wantRate);

int quantap_dac_auhal_records_integer_decline(
    int wantedInteger, int adoptedFloat, int triedIntegerCandidates);

int quantap_dac_auhal_writes_clock_after_unit_stopped(int alreadyMatched);

int quantap_dac_auhal_stops_without_uninitialize_on_play_rate_change(
    int isLive, int hasUnit, int clockWrite);

int quantap_dac_auhal_soft_ready_stop_plan(int wantClock, int alreadyMatched, int isLive, int hasUnit);
enum {
    quantapDACClaimWritesClock = 1,
    quantapDACClaimStopsUnit = 2
};

int quantap_dac_auhal_claim_plan(int hasUnit, int isLive, int playWillFollow, int parkedSilentKeepAUHAL, int rateChanged);
enum {
    quantapDACPostStartRestoreGain = 1,
    quantapDACPostStartReopenEgress = 2
};

int quantap_dac_auhal_post_start_plan(int staySilent);
enum {
    quantapDACParkResumeDo = 1,
    quantapDACParkResumeAcceptPCM = 2
};

int quantap_dac_auhal_park_silent_resume_plan(int parkedSilentKeepAUHAL, int alreadySettledAtWant, int staySilent);
enum {
    quantapDACAdoptUnitStopSkip = 0,
    quantapDACAdoptUnitStopSoftReady = 1,
    quantapDACAdoptUnitStopFull = 2
};

int quantap_dac_auhal_adopt_unit_stop_plan(int isLive, int hasUnit, int wantClock, int alreadyMatched);
enum {
    quantapDACSilentEnterFadeOut = 1,
    quantapDACSilentEnterHold = 2,
    quantapDACSilentEnterResumeAccepting = 4
};

int quantap_dac_silent_switch_enter_plan(int alreadySilent, float gain);
enum {
    quantapDACSilentResumeNone = 0,
    quantapDACSilentResumeBitPerfect = 1,
    quantapDACSilentResumeFade = 2,
    quantapDACSilentResumeSnap = 3
};

int quantap_dac_silent_switch_resume_gain_plan(int analogOwned, float gain);
enum {
    quantapDACMuteTeardownFadeOut = 1,
    quantapDACMuteTeardownHold = 2,
    quantapDACMuteTeardownStop = 4
};

int quantap_dac_mute_teardown_plan(int alreadySilent, float gain);

int quantap_dac_auhal_runs_initialize_before_start_after_stream_format(void);

int quantap_dac_auhal_reopens_egress_after_adopt_start(int staySilent);

int quantap_dac_auhal_initialize_succeeded(OSStatus status);

int quantap_dac_auhal_claim_dac_writes_clock(int hasUnit, int isLive, int playWillFollow, int parkedSilentKeepAUHAL);

int quantap_dac_auhal_claim_dac_stops_unit(int rateChanged, int writesClock);

#ifdef __clang__
#pragma clang assume_nonnull end
#endif
#include "DACAUHALDoorVolume.h"
#ifdef __clang__
#pragma clang assume_nonnull begin
#endif

int quantap_dac_silent_switch_always_resume_accepting(void);
int quantap_dac_silent_switch_settles_device_rate_before_resume(void);
int quantap_dac_adopt_mutes_before_stop(void);
int quantap_dac_adopt_settles_device_rate_before_start(void);
double quantap_dac_adopt_device_rate_settle_seconds(void);
int quantap_dac_adopt_restores_playback_after_start(int wasAccepting);
int quantap_dac_adopt_nests_integer_retry_inside_silent_switch(void);
int quantap_dac_adopt_fades_software_gain_on_silent_resume(void);
int quantap_dac_adopt_skips_restamp_when_clock_matched(void);
int quantap_dac_adopt_heals_feature_unit_only_after_clock_write(void);
int quantap_dac_adopt_heals_feature_unit_after_clock_write(int staySilent);
int quantap_dac_auhal_output_play(int hasUnit, int sameDevice);
int quantap_dac_auhal_loopback_start(int hasUnit);
OSStatus quantap_dac_auhal_stop(AudioUnit _Nullable unit);
OSStatus quantap_dac_auhal_uninitialize(AudioUnit _Nullable unit);
OSStatus quantap_dac_auhal_initialize(AudioUnit _Nullable unit);

/// Initialize; on integer-layout failure, uninitialize, install `fallback`, and retry.
typedef struct QuantapDACInitFallback {
    AudioStreamBasicDescription client; // cppcheck-suppress uninitMemberVarNoCtor
    int triedInteger;                   // cppcheck-suppress uninitMemberVarNoCtor
    OSStatus status;                    // cppcheck-suppress uninitMemberVarNoCtor
    int formatRejected;                 // cppcheck-suppress uninitMemberVarNoCtor
} QuantapDACInitFallback;

void quantap_dac_auhal_initialize_with_float_fallback(
    AudioUnit _Nullable unit,
    AudioStreamBasicDescription client,
    int triedInteger,
    int integerLayout,
    int alreadyInitializedOK,
    const AudioStreamBasicDescription* _Nullable fallback,
    QuantapDACInitFallback* _Nullable out);

OSStatus quantap_dac_auhal_start(AudioUnit _Nullable unit);
OSStatus quantap_dac_auhal_stop_uninitialize(AudioUnit _Nullable unit);
OSStatus quantap_dac_auhal_set_stream_format_input(
    AudioUnit _Nullable unit, AudioStreamBasicDescription* _Nonnull asbd);

/// Integer AUHAL Input candidates: physical ASBD at `rate`, then its planar/interleaved twin (0 if non-integer).
int quantap_dac_integer_client_candidates(
    const AudioStreamBasicDescription* _Nullable physical,
    double rate,
    AudioStreamBasicDescription* _Nullable out,
    int cap);

/// Tries integer candidates when `wantInteger` and physical rate matches `clock`; otherwise non-interleaved float.
typedef struct QuantapDACInputClientResult {
    AudioStreamBasicDescription client;
    // cppcheck-suppress uninitMemberVarNoCtor
    int triedInteger;
    // cppcheck-suppress uninitMemberVarNoCtor
    OSStatus status;
} QuantapDACInputClientResult;

void quantap_dac_auhal_apply_input_client(
    AudioUnit _Nullable unit,
    double clock,
    int wantInteger,
    const AudioStreamBasicDescription* _Nullable physical,
    QuantapDACInputClientResult* _Nonnull out);
OSStatus quantap_dac_auhal_get_stream_format_input(
    AudioUnit _Nullable unit, AudioStreamBasicDescription* _Nonnull out_asbd);
OSStatus quantap_dac_auhal_find_hal_output(
    AudioComponent _Nullable* _Nonnull out);
OSStatus quantap_dac_auhal_instance_new(
    AudioComponent _Nonnull component,
    AudioComponentInstance _Nullable* _Nonnull outUnit);
/// Output EnableIO only. Never Input — that is a Microphone mint.
OSStatus quantap_dac_auhal_enable_output_io(AudioUnit _Nullable unit);
OSStatus quantap_dac_auhal_set_current_device(
    AudioUnit _Nullable unit, AudioDeviceID device);
/// MaximumFramesPerSlice on Global scope element 0 before AudioUnitInitialize.
OSStatus quantap_dac_auhal_set_max_frames_per_slice(
    AudioUnit _Nullable unit, UInt32 maxFrames);
OSStatus quantap_dac_auhal_register_render_callback(
    AudioUnit _Nullable unit,
    AURenderCallback _Nullable callback,
    void* _Nullable refCon);
OSStatus quantap_dac_auhal_dispose(AudioUnit _Nullable unit);
#ifdef __clang__
#pragma clang assume_nonnull end
#endif
#ifdef __cplusplus
}
#endif
