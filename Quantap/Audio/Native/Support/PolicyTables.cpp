#include "PolicyTablesInternal.hpp"
#include "AudioDeadlinePolicy.h"
#include "GridHuntAllowanceBridge.h"
#include <atomic>
#include <cmath>
#include "AudioDeadlineShared.h"
#include "PolicyTables.h"
#include "PresentationTable.hpp"
#include "QuantapPCMWord.hpp"
#include "TapHALBridge.h"
#include <array>
#include "AudioDeadline.h"

extern "C" {

int quantap_mix_clock_authority_may_set(int authority) {
    return on(authority == quantapMixAuthorityGridHunt);
}

int quantap_mix_clock_authority_writer(int trigger) {
    if (trigger == quantapMixTriggerGridHunt || trigger == quantapMixTriggerUserOverride) {
        return quantapMixAuthorityGridHunt;
    }
    return quantapMixAuthorityNone;
}

int quantap_mix_clock_authority_may_write(int trigger) {
    return quantap_mix_clock_authority_may_set(quantap_mix_clock_authority_writer(trigger));
}

int quantap_mix_clock_authority_may_rebuild(int trigger) {
    return quantap_mix_clock_authority_may_write(trigger);
}

static QuantapMixClockPlanC plan(int write, int authority, int rebuild) {
    QuantapMixClockPlanC out;
    out.writeMixClock = on(write);
    out.authority = authority;
    out.mixFollowRebuildsPackedPipe = on(rebuild);
    return out;
}

QuantapMixClockPlanC quantap_mix_clock_plan_mix_follow(
    int trigger,
    int mixAlreadyAtTarget,
    int pipeMatches) {
    if (mixAlreadyAtTarget) {
        int rebuild = !pipeMatches && quantap_mix_clock_authority_may_rebuild(trigger);
        return plan(1, quantapMixAuthorityNone, rebuild);
    }
    if (quantap_mix_clock_authority_may_write(trigger)) {
        return plan(1, quantap_mix_clock_authority_writer(trigger), 0);
    }
    return plan(1, quantapMixAuthorityNone, 0);
}

QuantapMixClockPlanC quantap_mix_clock_plan_for_path(
    int path,
    int originIsLog,
    int hasStoredHz,
    double storedHz,
    int mixAlreadyAtTarget,
    int pipeMatches) {
    switch (path) {
    case quantapMixPathIdleLastLog:
        (void)originIsLog;
        (void)hasStoredHz;
        (void)storedHz;
        return plan(1, quantapMixAuthorityNone, 0);
    case quantapMixPathFollowMusicMenu:
        (void)originIsLog;
        return plan(1, quantapMixAuthorityNone, 0);
    case quantapMixPathUserOverride:
        return quantap_mix_clock_plan_mix_follow(
            quantapMixTriggerGridHunt, mixAlreadyAtTarget, pipeMatches);
    case quantapMixPathGridHunt:
        if (mixAlreadyAtTarget) {
            return plan(1, quantapMixAuthorityNone, 0);
        }
        return plan(1, quantapMixAuthorityGridHunt, 0);
    case quantapMixPathNativeDepth:
    case quantapMixPathDSPPipe:
        return plan(0, quantapMixAuthorityNone, 0);
    case quantapMixPathStartIngest:
    case quantapMixPathTapFormat:
    case quantapMixPathDisplayTimer:
    case quantapMixPathDACMixFollow:
    default:
        return plan(1, quantapMixAuthorityNone, 0);
    }
}

double quantap_mix_clock_broadcast_hz(double fileHz) {
    return quantap_sanitized_rate(fileHz, kPCMMinRate);
}

int quantap_mix_clock_broadcast_is_detour(double dumpHz, double fileHz) {
    if (!liveRate(dumpHz) || !liveRate(fileHz)) return 0;
    double dump = quantap_sanitized_rate(dumpHz, kPCMMinRate);
    double file = quantap_sanitized_rate(fileHz, kPCMMinRate);
    return on(quantap_hal_rate_matches(dump, file) == 0);
}

int quantap_mix_dump_hal_write(int isMixDumpDevice, int tapMinted, int ioStartArmed) {
    if (!isMixDumpDevice) return quantapMixDumpWriteUSBInteger;
    QuantapTapLifeSnap snap = flags(tapMinted, ioStartArmed);
    if (quantap_allow_once_permits(quantapAllowOpMixPhysicalKeepLayout, quantapAllowMomentMixClockWrite, snap)) {
        return quantapMixDumpWriteKeepLayout;
    }
    return quantapMixDumpWriteNominalOnly;
}

int quantap_mix_dump_may_move_system_default(int tapMinted, int ioStartArmed) {
    return quantap_allow_once_permits(
        quantapAllowOpMoveSystemDefault, quantapAllowMomentIdleInstall, flags(tapMinted, ioStartArmed));
}

int quantap_mix_dump_is_music(
    uint32_t device,
    uint32_t loopback,
    int musicSharesLocalDAC,
    uint32_t output,
    uint32_t tapAggregate) {
    if (!presentID(device)) return 0;
    if (device == loopback) return 1;
    if (musicSharesLocalDAC && device == output && device != tapAggregate) return 1;
    return 0;
}

int quantap_mix_dump_is_device(
    uint32_t device,
    uint32_t loopback,
    int musicSharesLocalDAC,
    uint32_t output,
    uint32_t tapAggregate,
    uint32_t localDACClock,
    int processTapCapture) {
    if (!presentID(device)) return 0;
    if (device == loopback) return 1;
    if (musicSharesLocalDAC && device == output) return 1;
    if (processTapCapture && device == tapAggregate && device != localDACClock) return 1;
    return 0;
}

int quantap_mix_dump_nominal_may_set(int isMusicMixDump, int processTapCapture, int authority) {
    if (isMusicMixDump && processTapCapture) return quantap_mix_clock_authority_may_set(authority);
    return 1;
}

int quantap_tap_io_start_gate_may_arm(int ioStartArmed) {
    if (ioStartArmed) return 0;
    return 1;
}

int quantap_tap_teardown_admits(int caller, int onHALWorker) {
    if (caller == quantapTapTeardownCallerTerminate) return 1;
    if (caller == quantapTapTeardownCallerWorker && onHALWorker) return 1;
    return 0;
}

int quantap_tap_io_buffer_may_set(int ioStartArmed) {
    return quantap_allow_once_permits(
        quantapAllowOpTapBufferFrameSize, quantapAllowMomentIdleInstall, flags(1, ioStartArmed));
}

int quantap_tap_device_start_may(int ioStartArmed) {
    return quantap_allow_once_permits(
        quantapAllowOpAudioDeviceStart, quantapAllowMomentIdleInstall, flags(1, ioStartArmed));
}

int quantap_tap_format_write_may_set(int tapMinted, int ioStartArmed) {
    return quantap_allow_once_permits(
        quantapAllowOpTapPropertyFormatSet, quantapAllowMomentMixClockWrite, flags(tapMinted, ioStartArmed));
}

int quantap_tap_grid_may_absorb(int cadenceAllowsPack, double measuredHz) {
    return mayAbsorb(cadenceAllowsPack, measuredHz);
}

int quantap_tap_grid_should_park_confirm(int skipped, int cadenceLost, double measuredHz) {
    if (skipped == 0) return 0;
    if (cadenceLost != 0) return 0;
    return measuredHz >= pcmMin() ? 1 : 0;
}

int quantap_native_commit_kind(double prevRate, int prevBits, double nextRate, int nextBits) {
    if (!liveRate(nextRate)) return quantapNativeKindUnchanged;
    if (!liveRate(prevRate)) return quantapNativeKindRateChanged;
    if (quantap_hal_rate_matches(prevRate, nextRate) == 0) return quantapNativeKindRateChanged;
    if (prevBits != nextBits) return quantapNativeKindDepthOnly;
    return quantapNativeKindUnchanged;
}

int quantap_native_commit_action(int kind, int packedMatches) {
    if (kind == quantapNativeKindRateChanged) return quantapNativeActionReclockMix;
    if (kind == quantapNativeKindUnchanged || kind == quantapNativeKindDepthOnly) {
        return packedMatches ? quantapNativeActionNone : quantapNativeActionRebuildHandoff;
    }
    return quantapNativeActionNone;
}

int quantap_native_commit_should_reclock(int kind, double nativeRate, double mixRate) {
    if (kind == quantapNativeKindRateChanged) return 1;
    if (!liveRate(nativeRate) || !liveRate(mixRate)) return 0;
    return on(quantap_hal_rate_matches(mixRate, nativeRate) == 0);
}

int quantap_same_clock_join_may_reset_grid_ramp(void) { return 0; }

int quantap_same_clock_join_should_idle(
    int kind,
    int tapIOArmed,
    int mixMatchesNative,
    int packedMatches,
    int alreadyLive) {
    if (kind == quantapNativeKindRateChanged || !tapIOArmed || !packedMatches) return 0;
    return on(mixMatchesNative || alreadyLive);
}

int quantap_mix_hunt_ready_may_unmute(int tapCadenceMatches, int cadenceLost, double measuredHz) {
    return mayUnmute(tapCadenceMatches, cadenceLost, measuredHz);
}

int quantap_mix_hunt_hold_should_drain(int digitallySilent) { return on(!digitallySilent); }

int quantap_mix_hunt_fade_out_frames(void) { return quantap_dac_play_block_lead_frames(0, 1); }
int quantap_mix_hunt_fade_in_frames(void) { return quantap_dac_play_block_lead_frames(0, 1); }
int quantap_mix_hunt_fade_in_after_hold_frames(void) { return quantap_dac_play_block_lead_frames(0, 2); }

int quantap_mix_hunt_fade_in_for_hold(int heldLocalDAC) {
    return heldLocalDAC ? quantap_mix_hunt_fade_in_after_hold_frames() : quantap_mix_hunt_fade_in_frames();
}

int quantap_preroll_samples(double) {
    return (int)quantapPrerollTapIOProcs * (int)quantapTapIOProcFrames;
}

int quantap_keep_prove_hold_samples(void) {
    const long long q = quantapTapIOProcFrames;
    const double fade = quantap_mix_hunt_fade_out_frames();
    long long procs = ((long long)fade + q - 1) / q + (long long)quantapKeepProveHeadroomTapIOProcs;
    return (int)(procs * q);
}

int quantap_play_path_dac_egress_lead_frames(int dspMixL) {
    return dspMixL != 0 ? 0 : -1;
}

int quantap_dsp_run_ingress_preroll_frames(double parkHz) {
    if (!(parkHz >= quantap_pcm_min_rate())) {
        return 0;
    }
    return quantap_play_hold_samples(parkHz);
}

int quantap_play_hold_samples(double sampleRate) {
    const int base = quantap_preroll_samples(sampleRate);
    const int keep = quantap_keep_prove_hold_samples();
    const long long q = quantapTapIOProcFrames;
    const long long fadeFrames = quantap_mix_hunt_fade_out_frames();
    const long long fadeProcs = (fadeFrames + q - 1) / q + 1;
    const long long scrubProcs = (long long)quantap_grid_hunt_allowance_scrub_units(sampleRate);
    const long long scrubCover = (scrubProcs + fadeProcs) * q;
    long long out = base;
    if (keep > out) out = keep;
    if (scrubCover > out) out = scrubCover;
    if (out > quantap::pcm::kInt32Max) return quantap::pcm::kInt32Max;
    return (int)out;
}

static std::atomic<double> gMusicPlayerPos{NAN};

void quantap_music_player_position_note(double seconds) {
    const double stored = (std::isfinite(seconds) && seconds >= 0.0) ? seconds : NAN;
    gMusicPlayerPos.store(stored, std::memory_order_relaxed);
}

double quantap_music_player_position(void) {
    return gMusicPlayerPos.load(std::memory_order_relaxed);
}

constexpr double kMusicSettingsDebounceSeconds = 2.0;
constexpr double kDeviceArmDebounceSeconds = 1.5;

double quantap_tap_music_settings_debounce_seconds(void) { return kMusicSettingsDebounceSeconds; }

double quantap_tap_device_arm_debounce_seconds(void) { return kDeviceArmDebounceSeconds; }

int quantap_tap_music_settings_may_refresh(int force, int hasLastRead, double secondsSinceLast) {
    if (force != 0) return 1;
    if (hasLastRead == 0) return 1;
    return on(secondsSinceLast >= quantap_tap_music_settings_debounce_seconds());
}

int quantap_tap_device_arm_may_attempt(int force, int hasLastArm, double secondsSinceLast) {
    if (force != 0) return 1;
    if (hasLastArm == 0) return 1;
    return on(secondsSinceLast >= quantap_tap_device_arm_debounce_seconds());
}

int quantap_tap_start_ingest_blocks_for_wait_sheet(int action) {
    return on(action == quantapTapActionWaitSheet);
}

} // extern "C"

namespace {

constexpr auto kAllowOpGrant = std::to_array<PresentationCodeIntRow>({
    {quantapAllowOpRequestRecordPermission, 0},
    {quantapAllowOpLocalDACInputEnableIO, 0},
    {quantapAllowOpLocalDACAudioComponentInstanceNew, 0},
    {quantapAllowOpCreateProcessTap, 1},
    {quantapAllowOpDestroyProcessTap, 1},
    {quantapAllowOpAudioDeviceStart, 1},
    {quantapAllowOpTapBufferFrameSize, 1},
    {quantapAllowOpTapPropertyFormatSet, 1},
    {quantapAllowOpMixPhysicalKeepLayout, 1},
    {quantapAllowOpMixPhysicalInteger, 1},
    {quantapAllowOpMoveSystemDefault, 1},
    {quantapAllowOpBindTapToLoopbackStream, 1},
    {quantapAllowOpTellApplicationMusic, 2},
});

} // namespace

extern "C" {

int quantap_allow_once_grant(int op) {
    return presentationIntByCode(std::span{kAllowOpGrant}, op, -1);
}

int quantap_allow_once_requires(int op, int moment) {
    if (op != quantapAllowOpMixNominalSampleRate) return 0;
    return on(moment == quantapAllowMomentMixRateSwitch || moment == quantapAllowMomentMixClockWrite ||
              moment == quantapAllowMomentGridHunt);
}

int quantap_tap_lifecycle_action(int event, QuantapTapLifeSnap snapshot) {
    switch (event) {
    case quantapTapEventMusicQuit:
        if (snapshot.musicPIDLive) return quantapTapActionNone;
        if (snapshot.tapInstalled && snapshot.ioStartArmed) return quantapTapActionNone;
        if (snapshot.reclocking && snapshot.tapInstalled) return quantapTapActionNone;
        return snapshot.tapInstalled ? quantapTapActionDestroy : quantapTapActionNone;
    case quantapTapEventProcessTeardown:
        return snapshot.tapInstalled ? quantapTapActionDestroy : quantapTapActionNone;
    case quantapTapEventMixRateSwitch:
        if (snapshot.tapHALBusy) return quantapTapActionWaitSheet;
        return snapshot.tapInstalled ? quantapTapActionReclockInPlace : quantapTapActionNone;
    case quantapTapEventDSPPipeChange:
    case quantapTapEventNativeDepth:
    case quantapTapEventBitExactDiagnostic:
        if (snapshot.tapHALBusy) return quantapTapActionWaitSheet;
        return snapshot.tapInstalled ? quantapTapActionIngestOnly : quantapTapActionNone;
    case quantapTapEventTapIOStopped:
        if (snapshot.tapHALBusy) return quantapTapActionWaitSheet;
        if (!snapshot.tapInstalled) return quantapTapActionNone;
        if (snapshot.ioStartArmed) return quantapTapActionNone;
        return quantapTapActionRecoverIO;
    case quantapTapEventStopIngest:
        if (snapshot.tapHALBusy) return quantapTapActionWaitSheet;
        if (snapshot.tapInstalled) return quantapTapActionIngestOnly;
        return installAction(snapshot);
    case quantapTapEventStartIngest:
        if (snapshot.tapHALBusy) return quantapTapActionWaitSheet;
        if (!snapshot.tapInstalled) return installAction(snapshot);
        if (snapshot.ioStartArmed) return quantapTapActionIngestOnly;
        return quantapTapActionRecoverIO;
    case quantapTapEventInstall:
    default:
        return installAction(snapshot);
    }
}

int quantap_allow_once_permits(int op, int moment, QuantapTapLifeSnap snapshot) {
    if (quantap_allow_once_requires(op, moment)) return 1;
    int minted = snapshot.tccMinted || snapshot.ioStartArmed;
    int preCreate = moment == quantapAllowMomentIdleInstall && !snapshot.tapInstalled && !snapshot.tccMinted &&
                    !snapshot.ioStartArmed && !snapshot.tapHALBusy;
    switch (op) {
    case quantapAllowOpTapPropertyFormatSet:
    case quantapAllowOpLocalDACInputEnableIO:
    case quantapAllowOpMixPhysicalInteger:
        return 0;
    case quantapAllowOpBindTapToLoopbackStream:
        return on(preCreate);
    case quantapAllowOpMixNominalSampleRate:
        return on(moment == quantapAllowMomentMixClockWrite || moment == quantapAllowMomentMixRateSwitch ||
                  moment == quantapAllowMomentGridHunt);
    case quantapAllowOpMixPhysicalKeepLayout:
    case quantapAllowOpMoveSystemDefault:
        return on(!minted);
    case quantapAllowOpAudioDeviceStart:
        if (snapshot.ioStartArmed) return 0;
        return on(moment == quantapAllowMomentIdleInstall || moment == quantapAllowMomentTapIORecover);
    case quantapAllowOpTapBufferFrameSize:
        return on(!snapshot.ioStartArmed && moment == quantapAllowMomentIdleInstall);
    case quantapAllowOpCreateProcessTap:
        return on(moment == quantapAllowMomentIdleInstall && !snapshot.tapInstalled && !snapshot.tccMinted &&
                  !snapshot.tapHALBusy);
    case quantapAllowOpDestroyProcessTap:
        if (moment == quantapAllowMomentProcessTeardown) return on(snapshot.tapInstalled);
        if (moment == quantapAllowMomentMusicAppQuit) {
            return on(quantap_tap_lifecycle_action(quantapTapEventMusicQuit, snapshot) == quantapTapActionDestroy);
        }
        return 0;
    case quantapAllowOpRequestRecordPermission:
        return on(moment == quantapAllowMomentIdleInstall && !minted && !snapshot.tapHALBusy);
    case quantapAllowOpLocalDACAudioComponentInstanceNew:
        return on(moment == quantapAllowMomentDACFirstPin);
    case quantapAllowOpTellApplicationMusic:
        return on(moment == quantapAllowMomentPostLockRestart || moment == quantapAllowMomentMusicVolumeForce);
    default:
        return 0;
    }
}

} // extern "C"

extern "C" {

int quantap_hunt_preroll_samples(double sampleRate) {
    long long hz = (long long)std::llround(clockRate(sampleRate));
    const int q = quantapTapIOProcFrames;
    // Four IOProcs at 44.1 kHz (~186 ms). Other rates match that duration
    // (round(hz * 4 / 44100)). Locked leave-lock is the Source window, not this.
    const long long anchorHz = kPCMIntRate44100;
    const long long anchorProcs = 4;
    long long procs = (hz * anchorProcs + anchorHz / 2) / anchorHz;
    if (procs < 1) procs = 1;
    return (int)(procs * (long long)q);
}
double quantap_clock_domain_wait_poll_seconds(void) { return 0.008; }
int quantap_clock_domain_underrun_streak(void) { return 3; }

double quantap_clock_domain_clock_rate(double sampleRate) { return clockRate(sampleRate); }

int quantap_clock_domain_dac_frames(double sampleRate, int ioProcFrames) {
    int fromSamples = quantap_play_hold_samples(sampleRate);
    int io = ioProcFrames > 1 ? ioProcFrames : 1;
    int floor4 = io * 4;
    if (floor4 <= fromSamples) return fromSamples;
    const int q = quantapTapIOProcFrames;
    int n = (floor4 + q - 1) / q;
    return n * q;
}

int quantap_ring_consumer_floor_frames(int leadFrames, int readFrames) {
    const long long q = quantapTapIOProcFrames;
    const long long need = (long long)std::max(leadFrames, 0) + std::max(readFrames, 0) + q;
    const long long whole = ((need + q - 1) / q) * q;
    return (int)std::min<long long>(whole, quantap::pcm::kInt32Max / 64);
}

int quantap_dac_play_block_lead_frames(int sourceBlockFrames, int multiplier) {
    const int source = sourceBlockFrames > 0 ? sourceBlockFrames : quantapDSPSourceBlockFrames;
    const int mult = multiplier > 1 ? multiplier : 1;
    if (source > quantap::pcm::kInt32Max / mult) return quantap::pcm::kInt32Max / 64;
    return source * mult;
}

int quantap_clock_domain_dac_bytes(double sampleRate, int bytesPerFrame, int ioProcFrames) {
    int bpf = bytesPerFrame > 1 ? bytesPerFrame : 1;
    return bpf * quantap_clock_domain_dac_frames(sampleRate, ioProcFrames);
}

int quantap_clock_domain_wait_attempts(double pollSeconds) {
    double poll = (std::isfinite(pollSeconds) && pollSeconds > 0) ? pollSeconds : quantap_clock_domain_wait_poll_seconds();
    double denom = poll > 0.001 ? poll : 0.001;
    const double cover =
        static_cast<double>(quantap_mix_hunt_fade_in_after_hold_frames()) / pcmMin();
    double attempts = std::ceil((cover * 3.0) / denom);
    return std::max(40, (int)attempts);
}

int quantap_clock_domain_fade_frames(double seconds, double sampleRate) {
    return fadeFrames(seconds, sampleRate);
}

int quantap_clock_domain_underrun_action(int gotFrames, int wantFrames, int streak, int preRollMet) {
    if (!preRollMet) return 0;
    if (wantFrames <= 0 || gotFrames >= wantFrames) return 0;
    if (streak < quantap_clock_domain_underrun_streak()) return 0;
    return 1;
}

int quantap_clock_domain_should_taper(int gotFrames, int wantFrames, int preRollMet) {
    return on(preRollMet && wantFrames > 0 && gotFrames > 0 && gotFrames < wantFrames);
}

int quantap_clock_domain_fade_apply_frames(int gotFrames, int wantFrames) {
    if (quantap_clock_domain_should_taper(gotFrames, wantFrames, 1)) return std::max(gotFrames, 1);
    return std::max(wantFrames, 1);
}

int quantap_clock_domain_packed_silence(const void* bytes, int count) {
    if (!bytes || count <= 0) return 0;
    auto* p = (const uint8_t*)bytes;
    for (int i = 0; i < count; i++) {
        if (p[i] != 0) return 0;
    }
    return 1;
}

float quantap_clock_domain_lock_miss_gain(int action, float gainStart) {
    return action == 1 ? 0.f : gainStart;
}

double quantap_clock_domain_leftover_seconds(double sampleRate) {
    double tapRate = clockRate(sampleRate);
    double block = 4096.0 / std::max(tapRate, pcmMin());
    return std::min(8.0, std::max(0.05, block * 2.0 + 0.05));
}

int quantap_clock_domain_leftover_frames(double sampleRate) {
    return fadeFrames(quantap_clock_domain_leftover_seconds(sampleRate), sampleRate);
}

int quantap_clock_domain_leftover_drop(
    int gapFading,
    float gain,
    int discardedAfterResumeFrames,
    double sampleRate) {
    if (!gapFading) return 0;
    int quiet = !std::isfinite(gain) || gain < 0.0005f;
    if (!quiet) return 0;
    int need = quantap_clock_domain_leftover_frames(sampleRate);
    return discardedAfterResumeFrames < need ? 1 : 0;
}

int quantap_clock_domain_fade_in_hold_frames(double sampleRate) {
    return fadeFrames(0, sampleRate);
}

int quantap_clock_domain_may_fade_in(
    int gotFullSlice,
    int packedSilent,
    int egressAccepting,
    int gapFading,
    int fullFrames,
    double sampleRate,
    int discardingLeftover) {
    if (!gotFullSlice || packedSilent || !egressAccepting || !gapFading || discardingLeftover) return 0;
    return on(fullFrames >= quantap_clock_domain_fade_in_hold_frames(sampleRate));
}

} // extern "C"
