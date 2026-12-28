#pragma once

#include <stdint.h>

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

enum { quantapDSPSourceBlockFrames = 4096 };
/// Output blocks past the unread lead. Preroll and the egress ceiling both use this count.
enum { quantapDACEgressPlayableBlocks = 2 };
#if defined(__cplusplus) || !defined(__OBJC__)
/// Unread DAC lead: one output block (source frames × L). A non-positive source uses `quantapDSPSourceBlockFrames`.
int quantap_dac_play_block_lead_frames(int sourceBlockFrames, int multiplier);
#endif
int quantap_clock_domain_dac_bytes(double sampleRate, int bytesPerFrame, int ioProcFrames);
int quantap_clock_domain_wait_attempts(double pollSeconds);
int quantap_clock_domain_fade_frames(double seconds, double sampleRate);
int quantap_clock_domain_underrun_action(int gotFrames, int wantFrames, int streak, int preRollMet);
int quantap_clock_domain_should_taper(int gotFrames, int wantFrames, int preRollMet);
int quantap_clock_domain_fade_apply_frames(int gotFrames, int wantFrames);
int quantap_clock_domain_packed_silence(const void* _Nullable bytes, int count);
float quantap_clock_domain_lock_miss_gain(int action, float gainStart);
double quantap_clock_domain_leftover_seconds(double sampleRate);
int quantap_clock_domain_leftover_frames(double sampleRate);
int quantap_clock_domain_leftover_drop(
    int gapFading,
    float gain,
    int discardedAfterResumeFrames,
    double sampleRate);
int quantap_clock_domain_fade_in_hold_frames(double sampleRate);
int quantap_clock_domain_may_fade_in(
    int gotFullSlice,
    int packedSilent,
    int egressAccepting,
    int gapFading,
    int fullFrames,
    double sampleRate,
    int discardingLeftover);

int quantap_fanout_max_chunk_frames(void);

double quantap_fanout_empty_poll_floor_seconds(void);

double quantap_fanout_empty_poll_seconds(double sampleRate);

#if defined(__cplusplus) || !defined(__OBJC__)
uint32_t quantap_fanout_wipe_barrier_sleep_usec(void);

uint32_t quantap_fanout_idle_sleep_usec(void);

uint32_t quantap_fanout_empty_poll_usec(double seconds);

int quantap_fanout_scratch_chunk_multiplier(void);
#endif

double quantap_clock_domain_fill_ceiling_seconds(
    double liveTarget,
    double lanLeadSeconds,
    int usesRemoteHTTP,
    int forDAC);

/// Clamp the scrub-offset dial to 0...2000 ms.
double quantap_pcm_ring_clamp_sync_ms(double ms);

/// Live ring target: fill floor (DSP leftover when upsampling) plus the scrub offset, capped at hold.
double quantap_pcm_ring_live_target_seconds(double syncMs, int dspOn, double tapRate);

/// Who holds the TAP play-path pre-roll: fanout, the source-to-sink DAC path, or DSP ingress (both 0).
void quantap_tap_egress_lead_plan(
    int dspOn,
    int needsFanout,
    double tapRate,
    int* _Nonnull outFanoutLead,
    int* _Nonnull outSourceToSinkLead);

double quantap_pcm_ring_hold_seconds(void);
double quantap_pcm_ring_min_live_seconds(void);
double quantap_pcm_ring_live_slack_seconds(void);

double quantap_pcm_ring_clamp_live_seconds(double seconds);

#if defined(__cplusplus) || !defined(__OBJC__)
double quantap_pcm_ring_live_fill_ceiling_seconds(
    double liveTarget,
    double fillCeiling,
    int hasFillCeiling);
#endif

void quantap_pcm_ring_set_live_seconds_plan(
    double seconds,
    double fillCeiling,
    int hasFillCeiling,
    double previousLive,
    double* _Nonnull outLiveTarget,
    double* _Nonnull outFillCeiling,
    int* _Nonnull outReduced);

double quantap_pcm_ring_default_live_fill_ceiling_seconds(void);

int quantap_pcm_ring_bytes_min_frames(void);

int quantap_pcm_ring_ingest_has_signal(float peakL, float peakR);

#if defined(__cplusplus) || !defined(__OBJC__)
int quantap_dsp_enable_block(int pointless, int capsUnresolved);
#endif
/// Endpoint rates are not known yet: unknown caps, or no rates without a no-shared-modes verdict.
/// The enable gate never blocks while this holds, so a saved DSP On is not clamped before caps land.
int quantap_dsp_caps_unresolved(int isUnknown, int ratesEmpty, int noSharedModes);
int quantap_dsp_last_stage_dither(int multiplier);
int quantap_dsp_diagnostic_hold_stride(void);

int64_t quantap_fnv1a64(const uint8_t* _Nullable bytes, int count);

QUANTAP_C_BRIDGE_END
