#pragma once

#include <stdint.h>

/// Included from DACAUHALBridge.h between assume_nonnull end/begin (clang forbids #include inside assume_nonnull), so it keeps its own nullability region.
#ifdef __cplusplus
extern "C" {
#endif

#ifdef __clang__
#pragma clang assume_nonnull begin
#endif

int quantap_dac_auhal_volume_mode_may_restamp_physical(int dacIOLive);
#if defined(__cplusplus) || !defined(__OBJC__)
/// 0 skip, 1 restamp, 2 hunt hold (log, no USB program). Software mode never restamps here.
static inline int quantap_dac_volume_switch_restamp_action(
    int toHardware, int mayRestamp, int exclusive, uint32_t device, int usbOpen) {
    if (toHardware == 0 || mayRestamp == 0 || exclusive == 0 || device == 0) {
        return 0;
    }
    return usbOpen != 0 ? 1 : 2;
}
#endif
enum {
    quantapDACVolumeModeSoftware = 0,
    quantapDACVolumeModeHardware = 1
};
enum {
    quantapDACVolumeHandoffNone = 0,
    quantapDACVolumeHandoffSoftwareToHardware = 1,
    quantapDACVolumeHandoffHardwareToSoftware = 2
};
/// Hardware only when Feature Unit exists; unknown stays software until USB already used on that UID.
int quantap_dac_volume_mode_resolved(
    int hardwareAvailable,
    int storedHardware,
    int unknown,
    int alreadyUsedUSB);
int quantap_dac_volume_mode_is_live(int modeHardware, int hardwareAvailable);
int quantap_dac_volume_handoff(int wasLive, int nowLive);
int quantap_dac_volume_should_drop_session_pick(
    uint32_t previousID,
    const char* previousUID,
    uint32_t id,
    const char* uid);
int quantap_dac_volume_needs_row(int hasUID, int hasStoredRow);
int quantap_dac_volume_picker(int restoredHardware, int sessionWantsHardware);
enum {
    quantapDACVolumeStoreRawNone = 0,
    quantapDACVolumeStoreRawUID = 1,
    quantapDACVolumeStoreRawLegacy = 2
};
int quantap_dac_volume_store_raw_source(
    int hasUID,
    int hasStoredNonEmpty,
    int byUIDEmpty,
    int hasLegacyNonEmpty);
int quantap_dac_volume_store_may_mutate(int hasUID);
int quantap_unknown_dac_should_warn(int isUnknown, int hasUID, int uidIgnored);
int quantap_unknown_dac_should_quiet_start(int hasUID, int uidInQuietList);
int quantap_unknown_dac_can_dont_warn_again(int hasUID, int uidAcked);
int quantap_unknown_dac_should_remember(int hasUID, int dontWarnAgain, int allowed);
enum {
    quantapDACVolumeProfileMeasured = 0,
    quantapDACVolumeProfileBuiltin = 1,
    quantapDACVolumeProfileUnknown = 2
};
/// `out_stages` is 1: channel controls stay at 0 dB, so nothing stacks.
int quantap_dac_volume_profile_resolve(
    int looksLikeBuiltin, int hasHardwareVolumeMap, int* _Nullable out_stages);
int quantap_dac_volume_profile_analog_stages(int profileCode, int measuredStages);
/// −50 full left … 0 center … +50 full right.
int quantap_dac_balance_clamp(int percent);
float quantap_dac_balance_pan_scalar(int balance);
double quantap_dac_balance_coalesce_seconds(void);
uint64_t quantap_dac_balance_coalesce_ns(void);
int quantap_dac_balance_needs_commit(int current, int next);
enum {
    quantapDACVolumeWritePlanVolumeMute = 0,
    quantapDACVolumeWritePlanVolumeUnmute = 1,
    quantapDACVolumeWritePlanVolume = 2
};
enum {
    quantapDACHardwareVolumeKindNone = 0,
    quantapDACHardwareVolumeKindUSBDAC = 1,
    quantapDACHardwareVolumeKindBuiltin = 2,
    quantapDACHardwareVolumeKindDevice = 3
};
int quantap_dac_volume_chip_muted(double scalar, int muted, double threshold);
int quantap_dac_volume_write_plan(int chipMuted, int wasMuted);
int quantap_dac_volume_mute_needs_write(int hasCurrent, uint32_t current, int wantMuted);
/// Skip Feature Unit volume restamp when within half a chip step (0.25 dB).
int quantap_dac_volume_needs_write(int hasCurrent, float current, float want);
#if defined(__cplusplus) || !defined(__OBJC__)
/// Adopt external FU/HAL volume change into slider scalar (ignores echoes, stale reads, software mode, handoff, 0 dB park).
int quantap_dac_volume_external_change_plan(
    int hardwareOwned,
    int handoffRunning,
    int hasChip,
    float chipDb,
    float lastWrittenTargetDb,
    int hasLastObserved,
    float lastObservedDb,
    float rangeLo,
    float rangeHi,
    int stages,
    double* _Nullable outSliderScalar);
#endif
/// Channel elements stay at 0 dB when a master exists; otherwise every element gets `volumeDb`.
float quantap_dac_volume_element_db(uint32_t element, int hasMaster, float volumeDb);
/// Settled USB PCM gain is always 1 (chip mute + FU dB are the level).
float quantap_dac_volume_bit_perfect_pcm_gain(void);
#if defined(__cplusplus) || !defined(__OBJC__)
/// Mute current PCM on a volume request only while egress is not accepting.
int quantap_dac_volume_request_mutes_output(int mutesDigitalGain, int egressAccepting);
#endif

int quantap_dac_volume_is_safe_to_release_pcm(
    int hasLoudest, float loudest, float target, float tolerance);
int quantap_dac_hardware_volume_kind(
    int canSetVolume, int isWireless, int isUSB, int isBuiltIn);
/// `NeedsHardware` kept for caption; software volume applies the same PEQ makeup as USB.
enum {
    quantapDACVolumeBumpOff = 0,
    quantapDACVolumeBumpNeedsHardware = 1,
    quantapDACVolumeBumpPEQNotLower = 2,
    quantapDACVolumeBumpDACFull = 3,
    quantapDACVolumeBumpBumped = 4
};
double quantap_dac_volume_bump_epsilon_db(void);
#if defined(__cplusplus) || !defined(__OBJC__)
double quantap_dac_volume_bump_level_db(const double* _Nullable db, int count);
#endif
double quantap_dac_volume_bump_peq_lowers_db(double levelDb);
double quantap_dac_volume_bump_headroom_db(
    double currentDb, double ceilingDb);
double quantap_dac_volume_bump_decibels(
    int enabled, double peqLowersDb, double headroomDb);
int quantap_dac_volume_bump_decision(
    int enabled,
    int dspOn,
    int hearing,
    double levelDb,
    double currentDb,
    double ceilingDb,
    double* _Nullable out_bump_db);
#if defined(__cplusplus) || !defined(__OBJC__)
/// Frames to defer a PEQ-driven volume write so makeup lands with post-interpolator audio + 1 IO buffer.
int quantap_dac_volume_bump_align_frames(int alignToFIR, int holdDelay, int ioBufferFrames);
int quantap_dac_volume_bump_selected_io_frames(double sampleRateHz);
int quantap_dac_volume_bump_hold_delay_frames(
    int peakIndex, int multiplier, int limiterTapFrames);
uint64_t quantap_dac_volume_bump_align_delay_ns(
    int alignToFIR, int holdDelay, int ioBufferFrames, double sampleRateHz);
uint64_t quantap_dac_volume_bump_ring_delay_ns(int availFrames, double sampleRateHz);
#endif
#ifdef __clang__
#pragma clang assume_nonnull end
#endif

#ifdef __cplusplus
}
#endif
