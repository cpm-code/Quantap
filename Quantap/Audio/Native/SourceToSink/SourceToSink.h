#pragma once

#include <stdint.h>

#include "LivePipelineBridge.h"
#include "SpectrumFFTRing.h"
#include "USBPhysicalFormatBridge.h"

#include "QuantapCBridge.h"

QUANTAP_EXTERN_C_BEGIN

struct QuantapControl;
struct QuantapMixFollowFacts;
struct QuantapDACDeadline;
struct QuantapHardLeaveCommitBindings;

typedef struct QuantapSourceToSinkSourceChrome {
    double rate;
    int32_t bits;
    int32_t confirmWindows;
    int32_t confirmBits;
    /// 16 / 24; a 24-bit play does not drop when a later window looks like 16.
    int32_t payloadKind;
    int32_t slidingOn;
    int32_t slidingOff;
    int32_t slidingBuilding;
    int32_t tapInstalled;
    int32_t ioArmed;
    int32_t playing;
    /// `quantapTrackRatePhase*`.
    int32_t gridPhase;
    double lockedHz;
    int32_t huntArmed;
    int32_t dspOn;
    int32_t dspLive;
    double egressHz;
    int32_t multiplier;
    int32_t paintSlidingOnly;
    int32_t sawOffUnitDyadic;
    int32_t offIoprocRun;
    int32_t ioprocBudget;
    int32_t budgetIoprocUsed;
    int32_t offBurstHard;
    int32_t offIoprocTotal;
    int32_t silent;
    int32_t musicIO;
    int32_t modified24;
    int32_t cadenceReady;
    int32_t huntWhy;
    int32_t huntSweeps;
    uint32_t musicControlsSeq;
    double ioCycleUsage;
    double ioCyclePeak;
    int32_t ioBufferFrames;
    uint64_t ioCallbacks;
    int32_t ingestOn;
    double probeUs;
    double gridUs;
    double huntUs;
    double packUs;
    double convertUs;
    double stereoPackUs;
    double writeUs;
    int32_t silence;
    uint64_t tapDrops;
    double cadenceMeasuredHz;
    double cadenceExpectedHz;
    int32_t cadenceLost;
    int32_t noData;
    int32_t zeroData;
} QuantapSourceToSinkSourceChrome;

#if defined(__cplusplus) || !defined(__OBJC__)
int32_t quantap_source_to_sink_busy(const struct QuantapControl* _Nullable control);
#endif

void quantap_source_to_sink_test_clear_slots(void);

int32_t quantap_source_to_sink_copy_source_chrome(QuantapSourceToSinkSourceChrome* _Nullable out);

typedef struct QuantapSourceToSinkDSPChrome {
    uint64_t tapFrames;
    uint64_t compareFrames;
    float tonePeak;
    float deltaPeak;
    float limitGain;
    float outGainL;
    float outGainR;
    int32_t outGainActive;
    float limitTruePeakIn;
    int32_t limitOversampling;
    double limitDetectionRate;
    int32_t loudnessActive;
    int32_t peqDelaySamples;
    int32_t laneHold;
    int32_t laneCompare;
    int32_t compareReady;
    int32_t dspOn;
    int32_t dspLive;
    int32_t running;
    double tapRate;
    double pipeRate;
    int32_t blockFrames;
    int32_t multiplier;
    uint64_t widenNs;
    uint64_t peqNs;
    uint64_t xfeedNs;
    uint64_t renderNs;
    uint64_t limitNs;
    uint64_t packNs;
    uint64_t totalNs;
    uint64_t blocks;
    uint64_t ingressStarve;
    uint64_t egressMiss;
    uint64_t resetDiscard;
    int32_t ingestOn;
    int32_t peakIndex;
    int32_t limiterTapFrames;
    uint64_t overBudgetBlocks;
    double inputSeconds;
    double inputCapSeconds;
} QuantapSourceToSinkDSPChrome;

int32_t quantap_source_to_sink_copy_dsp_chrome(QuantapSourceToSinkDSPChrome* _Nullable out);

void quantap_source_to_sink_test_set_chrome(
    const QuantapSourceToSinkDSPChrome* _Nullable dsp,
    const QuantapSourceToSinkSourceChrome* _Nullable source);

#if defined(__cplusplus) || !defined(__OBJC__)
/// Returns 0: Stop leaves System Default on the mix dump so Music does not reopen the Local DAC.
int32_t quantap_source_to_sink_stop_restores_system_default(void);

int32_t quantap_source_to_sink_tap_create_muted(void);

int32_t quantap_source_to_sink_read_spectrum(
    uint32_t* _Nullable armed,
    float* _Nonnull dst,
    int32_t maxFrames,
    double* _Nullable rate);
#endif

void quantap_source_to_sink_set_dsp_chrome_wanted(int wanted);

#if defined(__cplusplus) || !defined(__OBJC__)
/// Drains DSP chrome into armed spectrum rings; `*lanes` bit 0 = hearing B, bit 1 = B primed.
int32_t quantap_spectrum_ring_fill_source_to_sink_dsp(QuantapSpectrumRing* _Nullable dspFeed,
                                                      QuantapSpectrumRing* _Nullable dspBFeed,
                                                      QuantapSpectrumRing* _Nullable holdFeed,
                                                      QuantapSpectrumRing* _Nullable toneFeed,
                                                      QuantapSpectrumRing* _Nullable shapedFeed,
                                                      int32_t* _Nullable lanes);
#endif

int32_t quantap_source_to_sink_take_vu_peaks(
    float* _Nullable tapL,
    float* _Nullable tapR,
    float* _Nullable dspL,
    float* _Nullable dspR,
    int32_t* _Nullable dspOn);

int32_t quantap_source_to_sink_swift_routes_launch_hijack(void);

#if defined(__cplusplus) || !defined(__OBJC__)
int32_t quantap_source_to_sink_note_music_playing(void);
int32_t quantap_source_to_sink_note_music_playing_at(double confirmedHz);

int32_t quantap_source_to_sink_may_set_mix(void);

int32_t quantap_source_to_sink_may_set_mix_for_control(const struct QuantapControl* _Nullable control);

void quantap_source_to_sink_wipe_live_slot(const char* _Nullable why);
#endif

typedef struct QuantapPlayPathWipe {
    struct QuantapFanout* _Nullable fanout;
    struct QuantapPCMRing* _Nullable packRing;
    struct QuantapPCMRing* _Nullable httpRing;
    struct QuantapPCMRing* _Nullable rendererRing;
    struct QuantapDACDeadline* _Nullable deadline;
    /// 1: full slot wipe (resets DSP & silences hunt); 0: only bumps egress generation.
    int32_t silenceSlot;
} QuantapPlayPathWipe;

#if defined(__cplusplus) || !defined(__OBJC__)
void quantap_source_to_sink_wipe_play_path(const QuantapPlayPathWipe* _Nullable wipe, const char* _Nullable why);

int32_t quantap_source_to_sink_resolve_multiplier(
    int32_t modeFactorOrZero,
    double nativeHz,
    uint32_t dacMaxRateHz,
    int32_t dspOn);
#endif

/// Live DSP parameters applied without graph rebuild (`abOutput`: `quantapDSPABOutput*`, `abKind`: `quantapDSPABKind*`).
typedef struct QuantapSourceToSinkLiveRun {
    double limitCeilingDb;
    int32_t soloDelta;
    int32_t abOutput;
    int32_t abKind;
    int32_t abToneBypass;
    int32_t holdPeak;
    int32_t peakA;
    int32_t peakB;
    int32_t crossfeedCode;
    uint64_t loudnessCode;
    QuantapLivePipelineKernelSnap compare;
    int32_t abListenLane;
    int32_t compareCrossfeedOverride;
    double compareGainDb;
    uint32_t compareToneGen;
    int32_t abHoldArmed;
} QuantapSourceToSinkLiveRun;

void quantap_source_to_sink_stage_dsp_kernel(
    const QuantapLivePipelineKernelSnap* _Nullable kernel,
    QuantapSourceToSinkLiveRun live);

void quantap_source_to_sink_stage_tone(const QuantapToneBlob* _Nullable blob, double designHz);
void quantap_source_to_sink_stage_compare_tone(const QuantapToneBlob* _Nullable blob, double designHz);

double quantap_source_to_sink_tone_rate(int32_t* _Nullable stale);

/// Cached DAC chrome snapshot (no HAL property queries).
typedef struct QuantapSourceToSinkDACChrome {
    int32_t exclusive;
    int32_t live;
    int32_t playing;
    int32_t digitallySilent;
    int32_t halBusy;
    int32_t musicIO;
    int32_t egressAccepting;
    int32_t auClientIsFloat;
    int32_t auClientBits;
    int32_t auClientContainerBytes;
    int32_t auClientAlignedHigh;
    int32_t clientKind;
    int32_t integerDeclined;
    int32_t integerDeclineStatus;
    double integerDeclineRateHz;
    double physicalHz;
    double clientHz;
    uint32_t outputDevice;
    QuantapPhysicalFacts physicalFacts;
} QuantapSourceToSinkDACChrome;

int32_t quantap_source_to_sink_copy_dac_chrome(QuantapSourceToSinkDACChrome* _Nullable out);
#if defined(__cplusplus) || !defined(__OBJC__)
int32_t quantap_source_to_sink_live_handoff_idle(void);
#endif

int32_t quantap_source_to_sink_bind_dac_control(struct QuantapControl* _Nullable control);

#if defined(__cplusplus) || !defined(__OBJC__)
int32_t quantap_source_to_sink_may_accept_egress(void);
#endif
struct QuantapDACDeadline* _Nullable quantap_source_to_sink_copy_deadline(void);
struct QuantapDACDeadline* _Nullable quantap_source_to_sink_copy_deadline_for(const struct QuantapControl* _Nullable control);

#if defined(__cplusplus) || !defined(__OBJC__)
void quantap_source_to_sink_arm_http_feed(void);
void quantap_source_to_sink_arm_http_feed_from_path(
    const struct QuantapHardLeaveCommitBindings* _Nullable path);
void quantap_source_to_sink_disarm_http_feed(void);
#endif

/// Redirects the live DAC deadline to `ring` while preserving the integer AUHAL client.
int32_t quantap_source_to_sink_play_renderer_ring(
    void* _Nullable ring,
    double rate,
    int32_t bits,
    int32_t channels,
    int32_t bpf,
    int32_t accepting);

int32_t quantap_source_to_sink_release_renderer_ring(void);

int32_t quantap_source_to_sink_begin_synthetic_tap(
    const float* _Nullable left,
    const float* _Nullable right,
    int32_t frames,
    double sampleRate);

void quantap_source_to_sink_end_synthetic_tap(void);

QUANTAP_EXTERN_C_END
