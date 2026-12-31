#pragma once

typedef struct QuantapDSPNanos {
    uint64_t widen;
    uint64_t peq;
    uint64_t loudness;
    uint64_t render;
    uint64_t limit;
    uint64_t pack;
    uint64_t xfeed;
    uint64_t abWrite;
} QuantapDSPNanos;

QuantapHybrid* _Nullable quantap_hybrid_assemble(
    int phaseTransient,
    int blockFrames,
    int multiplier,
    double sampleRate,
    int filterLength,
    int passbandCode,
    int allowImaging,
    int prototype,
    int spectralMix,
    int hpssSplit,
    QuantapHybridInfo* _Nullable info);
void quantap_hybrid_copy_probe(
    const QuantapHybrid* _Nullable hybrid,
    double* _Nullable linL,
    double* _Nullable alignedL,
    double* _Nullable mixDelayed);

QuantapBandwidth* _Nullable quantap_bandwidth_assemble(
    int blockFrames,
    int multiplier,
    double sampleRate,
    int filterLength,
    int passbandCode,
    int allowImaging,
    int prototype,
    int hpssSplit,
    QuantapHybridInfo* _Nullable info);

/// Nonzero when Hold should pack this block (always on hearing/leaving Hold; every 8th block otherwise unless comparing/overflowing).
int quantap_may_pack_diagnostic_hold(
    int hearingHold,
    int leavingHold,
    int compareActive,
    int tapInOverflowing,
    uint64_t block);

#if defined(__cplusplus) || !defined(__OBJC__)
void quantap_dsp_block_process(
    QuantapDSPBlock* _Nullable block,
    const float* _Nonnull src,
    uint8_t* _Nonnull packed,
    float* _Nullable toneTap,
    int grid,
    int toneABBypass,
    QuantapDSPNanos* _Nullable nanos,
    float* _Nonnull peakL,
    float* _Nonnull peakR);

/// Deinterleave int32 words to planar float64 (`word / 2^31`).
void quantap_dsp_lift_i32(
    const int32_t* _Nonnull src,
    double* _Nonnull left,
    double* _Nonnull right,
    int frames);

void quantap_dsp_block_process_words(
    QuantapDSPBlock* _Nullable block,
    const int32_t* _Nonnull src,
    uint8_t* _Nullable packed,
    float* _Nullable toneTap,
    int toneABBypass,
    QuantapDSPNanos* _Nullable nanos,
    float* _Nonnull peakL,
    float* _Nonnull peakR);
#endif

typedef struct QuantapDSPChrome {
    const double* _Nullable outL;
    const double* _Nullable outR;
    int outFrames;
    const float* _Nullable tone;
    int toneFrames;
    /// FIR+limiter-aligned Mix-rate TAP matching `outL`/`packed`.
    const float* _Nullable hold;
    int holdFrames;
    /// Pre-PEQ TAP with the same delay as `hold`: the Analyser's Source / Hold.
    const float* _Nullable dry;
    int dryFrames;
    /// 1 when a non-bypass PEQ / Tone stage shaped this block (`hold` is post-PEQ).
    int toneOn;
    const uint8_t* _Nullable packed;
    int outputBits;
    float peakL;
    float peakR;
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
    int32_t limitDelaySamples;
    double tapRate;
    double pipeRate;
    uint64_t tapFrames;
    uint64_t widenNs;
    uint64_t peqNs;
    uint64_t renderNs;
    uint64_t limitNs;
    uint64_t packNs;
    uint64_t totalNs;
    uint64_t xfeedNs;
    int laneHold;
    int laneCompare;
    uint64_t compareFrames;
    int compareReady;
} QuantapDSPChrome;

QuantapDSPRun* _Nullable quantap_dsp_run_create(void);
void quantap_dsp_run_destroy(QuantapDSPRun* _Nullable run);
enum {
    quantapDSPChromeMaskOut = 1 << 0,
    quantapDSPChromeMaskTone = 1 << 1,
    quantapDSPChromeMaskHold = 1 << 2,
    quantapDSPChromeMaskDry = 1 << 3,
    quantapDSPChromeMaskPacked = 1 << 4,
    quantapDSPChromeMaskCompare = 1 << 5,
    quantapDSPChromeMaskAll = 0x3F
};

void quantap_dsp_run_start(
    QuantapDSPRun* _Nullable run,
    QuantapDSPBlock* _Nullable block,
    void* _Nullable ingressRing,
    void* _Nullable egressRing);
void quantap_dsp_run_request_stop(QuantapDSPRun* _Nullable run);
void quantap_dsp_run_join(QuantapDSPRun* _Nullable run);
void quantap_dsp_run_publish_rate(
    QuantapDSPRun* _Nullable run,
    double rate,
    const double* _Nullable xoTaps,
    int xoTapCount,
    const QuantapToneBlob* _Nullable tone);
void quantap_dsp_run_set_compare(
    QuantapDSPRun* _Nullable run,
    QuantapDSPBlock* _Nullable compare,
    int padB,
    int needTapFrames,
    int toneBypass);
void quantap_dsp_run_set_hold_delay(QuantapDSPRun* _Nullable run, int delayFrames);

#define QUANTAP_DSP_LANE_DITHER_SEED 0xAB1A4E5Du
enum {
    quantapDSPLaneLive = 0,
    quantapDSPLaneCompare = 1,
    quantapDSPLaneHold = 2
};
enum {
    quantapDSPLaneNone = 0,
    quantapDSPLaneFade = 1,
    quantapDSPLaneSnap = 2
};
typedef struct QuantapDSPLaneDither {
    uint32_t state;
    double prevL;
    double prevR;
} QuantapDSPLaneDither;
