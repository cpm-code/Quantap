#pragma once

#include <stdint.h>

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

enum {
    quantapListenGoLive = 0,
    quantapListenRestampOutput = 1,
    quantapListenHoldMuted = 2,
    /// Unmeasured cadence on a rendering DAC goes live without mayUnmute.
    quantapListenGoLiveAfterStart = 3,
    quantapListenHoldMutedRetry = 4
};

#if defined(__cplusplus) || !defined(__OBJC__)
int quantap_listen_start_may_unmute(int tapCadenceMatches, int cadenceLost, double measuredHz);
#endif
int quantap_listen_start_action(
    int tapCadenceMatches,
    int cadenceLost,
    double measuredHz,
    int dacRendering,
    int reclockReady);
#if defined(__cplusplus) || !defined(__OBJC__)
int quantap_listen_action(
    int tapCadenceMatches,
    int cadenceLost,
    double measuredHz,
    int dacRendering,
    int reclockReady,
    int playing);
int quantap_listen_hold_retry_may_run(int startJob, int egressAccepting);

int quantap_source_to_sink_dsp_deadline_packed_egress(int dspOn, int dspRunLive, int egressRingLive);

/// Skip Mix park when playing at a live lock and confirmed track rate matches (or is unconfirmed).
int quantap_sourcesink_music_play_kick_may_mix_park(int playing, double lockedHz, double parkHz);
int quantap_sourcesink_music_play_kick_may_mix_park_at(
    int playing, double lockedHz, double parkHz, double confirmedTrackHz);

int quantap_source_to_sink_may_configure_dsp_feeder(int playing, double lockedHz);

/// True when Local DAC mode has no real DAC (device 0 or virtual mix device), so DSP rebuilds wait until a real DAC returns.
int quantap_sourcesink_local_dac_waiting_for_device(
    int usesLocalDAC,
    uint32_t outputDevice,
    uint32_t mixDevice);

int quantap_sourcesink_may_program_dac(double lockedHz);

double quantap_sourcesink_locked_egress_hz(double lockedHz, int dspOn, int multiplier);

int quantap_sourcesink_listen_min_egress_bytes(int multiplier, int bytesPerFrame);

int quantap_sourcesink_dsp_egress_ring_ceiling_bytes(
    int multiplier,
    int bytesPerFrame,
    int dspBlockFrames,
    double sourceRate);

/// At least the DSP reader's consumer floor (lead + block + TAP IOProc), min 65536.
int quantap_sourcesink_dsp_ingress_ceiling_bytes(
    int leadFrames,
    int blockFrames,
    int bytesPerFrame);
#endif

enum {
    quantapDSPFeedKeepAU = 0,
    quantapDSPFeedRestartAU = 1,
    quantapDSPFeedLiveHandoff = 2,
    quantapDSPFeedFresh = 3
};
#if defined(__cplusplus) || !defined(__OBJC__)
int quantap_sourcesink_dsp_feed_restart_kind(int hadRun, int keepsAU, int playing, int startJob);

int quantap_sourcesink_dsp_feed_keeps_au(int rebuildKeepsAU, int startJob, int unitRunning, int alreadyAtEgress);

int quantap_sourcesink_dsp_feed_ingest_on(int playing, int startJob);

int quantap_source_to_sink_au_want_integer_client(int usbAnalogOwned);

int quantap_source_to_sink_deadline_client_container_bytes(int auClientContainer, int endpointContainer);

int quantap_source_to_sink_deadline_client_bits(int auClientBits, int endpointBits);

int quantap_source_to_sink_deadline_grid_bits(int clientBits, int emitBits);

int quantap_source_to_sink_deadline_client_aligned_high(
    int auAlignedHigh,
    int containerBytes,
    int depthBits);

int quantap_source_to_sink_deadline_grid_aligned_high(int ringBytesPerFrame, int emitBits);

/// Listen after StartRenderer never retargets AUHAL; a second SetNominal clicks/warbles.
int quantap_source_to_sink_listen_may_retarget_au(void);

int quantap_source_to_sink_listen_may_prepare_transport(int listenEgressPolls);

/// Skip preroll reset when DAC is open and ring holds audio so ceiling gate does not starve callbacks.
int quantap_sourcesink_listen_may_reset_preroll(int alreadyAccepting, int ringBytes);

/// Hunt must not configure DSP while Start owns initial bring-up on the same ingress ring.
int quantap_sourcesink_hunt_may_configure_dsp(int startJob, int needsConfigure);

/// Live Mix×L->park hop uses DAC lead 0 (not play_hold -1) until ring repacks.
int quantap_sourcesink_park_dac_egress_lead_frames(int afterMixLTeardown);

int quantap_sourcesink_live_rate_handoff_defer(int playing, int egressRateChanges, int startJob);

int quantap_sourcesink_live_rate_handoff_may_program(double lockedHz, int primed);

int quantap_sourcesink_live_rate_handoff_should_set_nominal(double currentHz, double targetHz);

int quantap_sourcesink_live_rate_handoff_restarts_client(
    int unitRunning,
    double deviceHz,
    double clientHz,
    double targetHz,
    int clientIsFloat,
    int wantInteger);

/// Use pre-configure rate; DSP configure moves device to Mix×L before AUHAL client opens.
double quantap_sourcesink_open_client_hz(double capturedHz, double afterConfigureHz);

int quantap_sourcesink_live_rate_handoff_egress_primed(int outBytes, int multiplier, int bytesPerFrame);

/// Prefers `dspOutputCeilingBits` (24|32) so 16-bit `lastMusicFormat` never clamps a 24/32-bit DAC.
int quantap_sourcesink_park_endpoint_bits(int endpointBits, int dspOutputCeilingBits);

int quantap_sourcesink_endpoint_bits_ready(int endpointBits);

int quantap_sourcesink_live_rate_handoff_may_go_live(int primed, double lockedHz);

int quantap_sourcesink_listen_open_ring_holds(
    int alreadyOpen, int outBytes, int needBytes, int periodBytes);

int quantap_sourcesink_listen_holds_for_post_lock_restart(
    int playFromZeroCause, int postLockSpliceStep, int keepsOpeningFill, int leftoverWipe);

int quantap_sourcesink_physical_rate_lags(
    int waitsSoFar, int maxWaits, int hasPhysical, double physicalHz, double egressHz);

int quantap_sourcesink_go_live_cadence(
    int cancelled, int huntHolds, int cadenceMatches, int polls, int maxPolls);
#endif

enum {
    quantapPlayFromZeroCauseNone = 0,
    quantapPlayFromZeroCauseHuntFoundRate = 1
};

#if defined(__cplusplus) || !defined(__OBJC__)
int quantap_play_from_zero_permits(int cause);

int quantap_sourcesink_keep_opening_fill(int armed, double fillHz, double lockedHz);

int quantap_sourcesink_sleep_blocks_egress(int systemAsleep, int sleepStop);

int quantap_sourcesink_sleep_wake_clears_stop(int stopRan);

int quantap_sourcesink_power_notify_keep(int rootConnected, int portReady);

int quantap_sourcesink_play_log_may_emit(int poll);

void quantap_sourcesink_install_system_power_notify(void);

/// Sleep runs Stop; wake clears `sleepStop` only after Stop is queued (never starts playback).
void quantap_sourcesink_note_system_power(int asleep);

int quantap_sourcesink_device_change_may_resume(
    int resumePending, uint32_t device, int outputIsUnsafe, int sleepBlocks);
#endif

void quantap_sourcesink_note_device_change_stop(void);

int quantap_sourcesink_device_change_should_resume(uint32_t device, int outputIsUnsafe);

#if defined(__cplusplus) || !defined(__OBJC__)
int quantap_sourcesink_should_silence_missing_output(int playing, uint32_t bound, int boundListed);

void quantap_sourcesink_silence_bound_output_if_missing(void);
#endif

uint32_t quantap_sourcesink_unplug_recovery_device(void);

#if defined(__cplusplus) || !defined(__OBJC__)
int quantap_sourcesink_is_playing(void);
#endif
struct QuantapControl;
int quantap_sourcesink_is_playing_for(const struct QuantapControl* _Nullable control);

#if defined(__cplusplus) || !defined(__OBJC__)
int quantap_sourcesink_execution_is_playing(int hostSnapshot);

int quantap_sourcesink_copy_hunt_lock(
    int32_t* _Nullable phase, double* _Nullable lockedHz, int32_t* _Nullable streaming);
#endif

int quantap_local_dac_open_nominal_while_hunt_holds(
    uint32_t device, int bits, int channels, int onlyWhileHeld, double* _Nullable outHz);

void quantap_packed_pipe_abort_restore(void* _Nullable ctx);

#if defined(__cplusplus) || !defined(__OBJC__)
int quantap_sourcesink_keep_opening_fill_at(
    int armed, double fillHz, double lockedHz, double parkHz);
#endif

/// Rate-limit silent-source HAL probes (120 Hz VU pump vs coreaudiod IPC).
enum { quantapSilentNudgeCap = 8 };

#if defined(__cplusplus) || !defined(__OBJC__)
static inline uint64_t quantap_sourcesink_silent_nudge_gap_ns(void) {
    return 4000000000ull;
}

static inline int quantap_sourcesink_silent_nudge_due(
    int32_t count, uint64_t lastNs, uint64_t nowNs) {
    if (count >= quantapSilentNudgeCap || lastNs == 0 || nowNs < lastNs) {
        return 0;
    }
    return (nowNs - lastNs >= quantap_sourcesink_silent_nudge_gap_ns()) ? 1 : 0;
}
#endif

/// Keep format string in sync with fit test.
#define QUANTAP_SOURCESINK_PLAY_HEALTH_FMT                                     \
    "play health dac why=%d avail=%d lead=%d want=%d got=%d under=%d"          \
    " silent=%lld rd/s=%.0f hal/s=%.0f R=%.0f bpf=%d"                          \
    " dsp blk+%llu by+%llu gate+%llu miss+%llu starve+%llu rst+%llu ingest=%d" \
    " tapFr=%llu inB=%zu outB=%zu outFr=%d hg=%d peak=%.4g/%.4g"               \
    " skip=%d hop=%d ioIngest=%d float=%d cont=%d cb+%llu tdrop+%llu"          \
    " stale+%llu rstReq+%llu ioff+%llu inW+%llu inX+%llu"

#define QUANTAP_SOURCESINK_PLAY_DAC_WHY_FMT                            \
    "play dac-why dac why=%d live=%d egress=%d hunt=%d pre=%d lead=%d" \
    " want=%d got=%d under=%d"

#define QUANTAP_SOURCESINK_PLAY_SILENCE_FMT                         \
    "play silence kind=%s sub=%s skip=%d hop=%d handoff=%d hold=%d" \
    " phase=%d egress=%d reason=%d gain=%.3f"

QUANTAP_C_BRIDGE_END
