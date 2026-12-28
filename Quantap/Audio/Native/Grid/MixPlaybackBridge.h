#pragma once

#include <stdint.h>

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

enum {
    quantapMixSwitchKeepPlaying = 0,
    quantapMixSwitchRestoreLevel = 1,
    quantapMixSwitchRestampOutput = 2,
    quantapMixSwitchHoldMuted = 3
};

enum {
    quantapLocalDACStopSOAPStop = 0,
    quantapLocalDACStopSessionStopLocalDAC = 1,
    quantapLocalDACStopSessionStopRemoteRenderer = 2,
    quantapLocalDACStopLoopbackReclock = 3,
    quantapLocalDACStopServerShutdown = 4
};

enum {
    quantapLocalDACStopIOKeepHog = 0,
    quantapLocalDACStopReleaseAndDispose = 1
};

enum {
    quantapDSPEndpointKeep = 0,
    quantapDSPEndpointSessionOffPreserveStore = 1,
    quantapDSPEndpointRestoreOnFromStore = 2
};

enum {
    quantapEgressReasonPipeReadyOff = 0,
    quantapEgressReasonPipeReadyOn = 1,
    quantapEgressReasonVolumeWire = 2,
    quantapEgressReasonReadyOutput = 3,
    quantapEgressReasonHuntPlay = 4,
    quantapEgressReasonColdStart = 5
};

int quantap_mix_switch_playback_action(
    int mayUnmute,
    int packMatches,
    int outputLive,
    int pipeMatches,
    int clockMatches,
    int dacRendering,
    int digitallySilent);

int quantap_local_dac_stop_action(int reason);
int quantap_mix_clock_local_dac_fact(int action, int skipped);

#if defined(__cplusplus) || !defined(__OBJC__)
int quantap_dsp_endpoint_reconcile_action(
    int sessionOn,
    int storedOn,
    int blocked,
    int userChoseOff,
    int globalOff,
    int hunting,
    int gridPlaying,
    int handingOff);
#endif

int quantap_egress_clock_stays_silent(int reason);
int quantap_egress_clock_clock_only(int reason);

enum {
    quantapMixClockCaseFollowed = 0,
    quantapMixClockCaseHeld = 1,
    quantapMixClockCaseStalled = 2,
    quantapMixClockCaseCadenceLost = 3
};

int quantap_mix_hunt_unmute_action(int liveAction, int heldLocalDAC);

struct QuantapMixFollowFacts;

int quantap_local_dac_should_stop_for_device_change(uint32_t bound, uint32_t want, int isLiveOrExclusive);
int quantap_local_dac_nominal_lags_pipe(int haveValid, double have, double want);
int quantap_local_dac_may_reopen_clock_only(int dacIOLive);
/// DSP on and a live DSP output rate: that rate. Otherwise the source rate, including a below-floor DSP rate.
double quantap_local_dac_packed_sample_rate(int dspOn, double dspOutputHz, double sourceHz);
/// 1 when both rates are live PCM and they are not the same clock. Chrome then prints `laneHz`.
int quantap_local_dac_shows_lane_rate(double laneHz, double deviceHz);
#if defined(__cplusplus) || !defined(__OBJC__)
int quantap_dac_digitally_silent_with_fade(
    int snapshotSilent, int egressAccepting, int fadeFramesTotal, float fadeTo);
int quantap_local_dac_endpoint_volume_should_apply(int haveStored, double stored);
int quantap_local_dac_endpoint_volume_should_write(double clamped, double current);
#endif
int quantap_local_dac_endpoint_store_may_touch(int hasUID);
int quantap_local_dac_endpoint_store_may_set(int hasUID, int patchNonEmpty);
#if defined(__cplusplus) || !defined(__OBJC__)
void quantap_local_dac_oversample_arm_off_plan(double mixHz, double* _Nonnull outMixHz, int* _Nonnull outAllow);
void quantap_local_dac_oversample_arm_on_plan(double* _Nonnull outMixHz, int* _Nonnull outAllow);
void quantap_local_dac_dsp_off_gated_rate(
    double wantHz, int dspOn, double mixHz, double* _Nonnull outRate, int* _Nonnull outBlockedOversampled);
void quantap_local_dac_dsp_off_follow_pack_rate(
    double wantHz, double packHz, int dspOn, double* _Nonnull outRate, int* _Nonnull outFollowed);
void quantap_local_dac_dsp_off_refuse_plan(
    int followed, int changes, int blockedOversampled, int* _Nonnull outMayEmit, int* _Nonnull outEmitBlockLine);
int quantap_idle_local_dac_arm_should_claim(int usesLocalDAC, int isExclusive, int isLive);
int quantap_idle_local_dac_arm_may_write_clock(int holdsUnproven);
int quantap_dsp_toggle_live_buffer_should_defer_shrink(int streaming, int togglingOff, int willRebuild);
#endif
int quantap_local_dac_rate_matches_pipe(double have, double want);
#if defined(__cplusplus) || !defined(__OBJC__)
int quantap_local_dac_format_matches(
    double aRate, int aDepth, int aChannels, int aFloat, double bRate, int bDepth, int bChannels, int bFloat);
#endif
int quantap_local_dac_ring_matches_play_format(
    int isLive,
    double ringRate,
    int ringDepth,
    int ringChannels,
    int ringFloat,
    double wantRate,
    int wantDepth,
    int wantChannels,
    int wantFloat);
#if defined(__cplusplus) || !defined(__OBJC__)
int quantap_local_dac_is_rendering_rate(int isLive, double ringHz, double wantHz);
#endif

enum {
    quantapDACRetargetJobDeviceList = 0,
    quantapDACRetargetJobDACPick = 1,
    quantapDACRetargetJobPipeRetarget = 2
};
int quantap_dac_retarget_should_abort(
    uint64_t jobGeneration, uint64_t currentGeneration, int cancelled);
int quantap_dac_retarget_supersedes(int incomingJob, int runningJob);
enum {
    quantapDACRetargetGenDeviceList = 0,
    quantapDACRetargetGenDACRetarget = 1
};
void quantap_dac_retarget_incoming_plan(
    int incomingJob,
    int* outCancelDeviceList,
    int* outCancelDACRetarget,
    int* outGenerationKind);
uint32_t quantap_hal_monitor_resolve_id(
    uint32_t previous,
    int previousListed,
    uint32_t preferredMatch,
    uint32_t fallback,
    int fallbackListed,
    uint32_t firstID);
int quantap_hal_monitor_contains(uint32_t id, int listed);
enum {
    quantapHALMonitorRefreshNone = 0,
    quantapHALMonitorRefreshUnplug = 1,
    quantapHALMonitorRefreshReplug = 2,
    quantapHALMonitorRefreshPreferredAppear = 3
};
int quantap_hal_monitor_refresh_action(
    int previousGone, int uidReappeared, int usesLocalDAC, int uidsDiffer, int newUIDPresent);
void quantap_hal_monitor_refresh_plan(
    uint32_t liveID,
    uint32_t selectedAtStartID,
    uint32_t monPickID,
    int liveListed,
    int previousGone,
    int uidReappeared,
    int usesLocalDAC,
    int uidsDiffer,
    int newUIDPresent,
    int previousAndLiveUIDDiffer,
    int previousAndMonPickUIDDiffer,
    uint32_t* outChosenID,
    int* outAction,
    int* outResetVolumePick);
/// Returns 1 only when `picked` is non-zero and differs from `previous` so same-device refreshes do not cancel Start.
int quantap_hal_monitor_pick_should_retarget(uint32_t previous, uint32_t picked);
int quantap_hal_monitor_sort_rank(int looksLikeExternalDAC, int profileUnknown, int looksLikeBuiltin);
uint32_t quantap_hal_monitor_safe_fallback_id(uint32_t measuredID, uint32_t builtinID, uint32_t knownID);
uint32_t quantap_hal_loopback_pick_id(uint32_t preferredID, uint32_t driverID, uint32_t firstID);
#if defined(__cplusplus) || !defined(__OBJC__)
uint32_t quantap_hal_alert_output_id(uint32_t builtinID, uint32_t firstID);
uint32_t quantap_hal_music_mix_id(uint32_t loopbackID, uint32_t builtinID, uint32_t hardwareID, uint32_t firstID);
int quantap_hal_transport_is_wireless(uint32_t transportType);
#endif
int quantap_hal_rate_matches(double have, double want);
int quantap_hal_loopback_sort_rank(int isPreferred, int isDriver);
#if defined(__cplusplus) || !defined(__OBJC__)
int quantap_hal_loopback_channels_preferred(int inputChannels, int outputChannels);
#endif
int quantap_hal_name_excluded_loopback(const char* name, int isOwnVirtualDevice);
int quantap_hal_name_is_loopback_driver(const char* name, const char* _Nullable uid);
int quantap_hal_loopback_is_preferred(
    const char* name, const char* _Nullable uid, int inputChannels, int outputChannels);
int quantap_hal_device_is_wireless(const char* name, uint32_t transportType);
/// Built-in transport (`'bltn'`) or a built-in speaker name.
int quantap_hal_device_is_builtin(const char* name, uint32_t transportType);
#if defined(__cplusplus) || !defined(__OBJC__)
/// HDMI (`'hdmi'`) or DisplayPort (`'dprt'`), or a display name.
int quantap_hal_device_is_display(const char* name, uint32_t transportType);
#endif
/// 1 for built-in, wireless, or display outputs. Those must not start mid-play.
int quantap_hal_monitor_output_is_unsafe(const char* name, uint32_t transportType);
/// 1 when the Local DAC picker may list this output and `setMonitorOutput` may accept it.
/// Display and wireless names and transports return 0. Built-in speakers return 1.
int quantap_hal_monitor_may_pick(const char* name, uint32_t transportType);
/// 1 when an unplug replacement may start. 0 for no device or an unsafe output.
int quantap_hal_monitor_may_adopt_replacement(uint32_t id, int outputIsUnsafe);
int quantap_local_dac_pipe_bit_depth(int bitDepth);
int quantap_local_dac_ring_channels(int channels);

#if defined(__cplusplus) || !defined(__OBJC__)
void quantap_tap_shell_wait_plan(
    double* _Nonnull ioTimeoutSeconds,
    uint64_t* _Nonnull ioPollNanoseconds,
    uint64_t* _Nonnull cadencePollNanoseconds,
    int* _Nonnull rateWaitAttempts,
    int* _Nonnull slowLogMilliseconds);
#endif
uint64_t quantap_mix_cadence_wait_poll_nanoseconds(void);
enum {
    quantapMixCadenceWaitAbort = 0,
    quantapMixCadenceWaitYieldToHunt = 1,
    quantapMixCadenceWaitComplete = 2,
    quantapMixCadenceWaitKeepWaiting = 3
};
int quantap_mix_cadence_wait_poll(
    int cancelled, int generationMatches, int huntHoldsUntilLock, int cadenceMatches, int mixStampTrusted);
enum {
    quantapCancelledWaitProceed = 0,
    quantapCancelledWaitStop = 1
};
int quantap_cancelled_wait_step(int cancelled);
enum {
    quantapMixCadenceMissIONotArmed = 0,
    quantapMixCadenceMissCadenceLost = 1,
    quantapMixCadenceMissCadenceUnset = 2,
    quantapMixCadenceMissMixNotAtWant = 3,
    quantapMixCadenceMissTapBehind = 4,
    quantapMixCadenceMissTapAhead = 5,
    quantapMixCadenceMissCadenceMismatch = 6
};
int quantap_mix_cadence_wait_miss_why(
    double wantHz, double mixHz, double measuredHz, int lost, int ioStartArmed, double tapNativeHz);
double quantap_mix_cadence_wait_budget_seconds(double wantHz);
int quantap_mix_cadence_wait_max_polls(double wantHz);
int quantap_dsp_pipe_may_commit_prepare(uint64_t jobGeneration, uint64_t currentGeneration, int sessionDSPOn);
int quantap_dsp_pipe_may_commit_on(uint64_t jobGeneration, uint64_t currentGeneration, int sessionDSPOn);
#if defined(__cplusplus) || !defined(__OBJC__)
int quantap_write_mix_clock_may_refresh_nominal(
    int path, int hasPath, int tapIOStartArmed, int authorityMaySet);
double quantap_software_volume_ramp_seconds(void);
double quantap_local_dac_fade_default_seconds(void);
double quantap_local_dac_volume_handoff_delay_seconds(void);
int quantap_local_dac_pcm_release_max_attempts(void);
double quantap_local_dac_pcm_release_retry_seconds(void);
double quantap_local_dac_physical_settle_poll_seconds(void);
#endif

typedef enum QuantapMixClockHuntGridVerdict : int32_t {
    quantapMixClockHuntGridVerdictUnresolved __attribute__((swift_name("unresolved"))) = 0,
    quantapMixClockHuntGridVerdictPerfect16 __attribute__((swift_name("perfect16"))) = 1,
    quantapMixClockHuntGridVerdictPerfect24 __attribute__((swift_name("perfect24"))) = 2,
    quantapMixClockHuntGridVerdictModified __attribute__((swift_name("modified"))) = 3,
    quantapMixClockHuntGridVerdictSilent __attribute__((swift_name("silent"))) = 4,
    quantapMixClockHuntGridVerdictDark __attribute__((swift_name("dark"))) = 5
} __attribute__((enum_extensibility(open))) QuantapMixClockHuntGridVerdict;

typedef enum QuantapMixClockLocalDACFact : int32_t {
    quantapMixClockLocalDACFactKeep __attribute__((swift_name("keep"))) = 0,
    quantapMixClockLocalDACFactLevel __attribute__((swift_name("level"))) = 1,
    quantapMixClockLocalDACFactRestamp __attribute__((swift_name("restamp"))) = 2,
    quantapMixClockLocalDACFactHold __attribute__((swift_name("hold"))) = 3,
    quantapMixClockLocalDACFactSkip __attribute__((swift_name("skip"))) = 4
} __attribute__((enum_extensibility(open))) QuantapMixClockLocalDACFact;

typedef enum QuantapGridHuntRate : int32_t {
    quantapGridHuntRateHz44100 __attribute__((swift_name("hz44100"))) = 0,
    quantapGridHuntRateHz48000 __attribute__((swift_name("hz48000"))) = 1,
    quantapGridHuntRateHz88200 __attribute__((swift_name("hz88200"))) = 2,
    quantapGridHuntRateHz96000 __attribute__((swift_name("hz96000"))) = 3,
    quantapGridHuntRateHz176400 __attribute__((swift_name("hz176400"))) = 4,
    quantapGridHuntRateHz192000 __attribute__((swift_name("hz192000"))) = 5
} __attribute__((enum_extensibility(open))) QuantapGridHuntRate;

void quantap_mix_clock_hunt_grid_verdict_persist(int32_t code, char* _Nullable out, int cap);
int32_t quantap_mix_clock_hunt_grid_verdict_parse(const char* _Nullable raw);
void quantap_mix_clock_local_dac_fact_persist(int32_t code, char* _Nullable out, int cap);
int32_t quantap_mix_clock_local_dac_fact_parse(const char* _Nullable raw);
double quantap_grid_hunt_rate_hz(int32_t code);
int32_t quantap_grid_hunt_rate_from_raw(int64_t raw);

QUANTAP_C_BRIDGE_END

#ifdef __cplusplus
#include "AudioDeadlineShared.h"

namespace quantap::policy {
inline int liveRate(double hz) noexcept { return pcmRateLive(hz) ? 1 : 0; }
inline int ratesMatch(double a, double b) noexcept { return pcmRatesMatch(a, b) ? 1 : 0; }
} // namespace quantap::policy
#endif
