#pragma once

typedef struct QuantapDSPNanos {
    uint64_t widen;
    uint64_t peq;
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
void quantap_hybrid_retune(QuantapHybrid* _Nullable hybrid, double sampleRate);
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

QuantapCascade* _Nullable quantap_cascade_assemble(
    int filterLength,
    int blockFrames,
    int multiplier,
    int prototype,
    int* _Nullable stagesOut);

QuantapDSPBlock* _Nullable quantap_dsp_block_create(
    int blockFrames,
    int multiplier,
    double sampleRate,
    int outputBits,
    int truePeak,
    double ceilingDb,
    int ditherMode,
    void* _Nullable upL,
    void* _Nullable upR,
    void* _Nullable quantizer,
    void* _Nullable limiter,
    QuantapToneEQ* _Nullable tone,
    const QuantapRenderBuild* _Nullable build);
float quantap_dsp_block_render(
    QuantapDSPBlock* _Nullable block,
    const double* _Nonnull inL,
    const double* _Nonnull inR,
    double* _Nonnull outL,
    double* _Nonnull outR,
    int solo);
void quantap_dsp_block_destroy(QuantapDSPBlock* _Nullable block);
void quantap_dsp_block_reset(QuantapDSPBlock* _Nullable block);
void quantap_dsp_block_set_bits(QuantapDSPBlock* _Nullable block, int outputBits);
void quantap_dsp_block_set_container(QuantapDSPBlock* _Nullable block, int containerBits);
void quantap_dsp_block_set_solo(QuantapDSPBlock* _Nullable block, int solo);
void quantap_dsp_block_set_dither(QuantapDSPBlock* _Nullable block, int mode);
/// Crossfeed code (see DSPCrossfeed.h). Thread-safe; takes effect at the next block.
void quantap_dsp_block_set_crossfeed(QuantapDSPBlock* _Nullable block, int code);
/// ISO 226 equal-loudness code (see DSPLoudness.h). Thread-safe; takes effect at the next block.
void quantap_dsp_block_set_loudness(QuantapDSPBlock* _Nullable block, uint64_t code);
void quantap_dsp_block_set_ceiling(QuantapDSPBlock* _Nullable block, double db);
const double* _Nullable quantap_dsp_block_out_l(const QuantapDSPBlock* _Nullable block);
const double* _Nullable quantap_dsp_block_out_r(const QuantapDSPBlock* _Nullable block);
float quantap_dsp_block_delta_peak(const QuantapDSPBlock* _Nullable block);
float quantap_dsp_block_limiter_gain(const QuantapDSPBlock* _Nullable block);

/// 1 when the block should build the pre-EQ tap: the spectrum is open, or Hold is using it.
int quantap_dsp_run_meter_tap_wanted(int chromeWanted, int hearingHold, int leavingHold);
/// 1 when the B-lane snapshot should be copied. The B filter still runs either way.
int quantap_dsp_run_compare_chrome_due(int compareOn, int chromeWanted);
/// 1 when analyser Source / Hold pre-EQ TAP or A/B Hold needs dry buffer.
int quantap_dsp_run_dry_lift_due(int hearingHold, int leavingHold, int chromeOn);
/// 1 when egress should stay silent until the FIR has filled to its peak hold.
int quantap_dsp_run_egress_silent_until_hold(uint64_t tapFrames, int holdDelay);

/// Nonzero when Hold should pack this block (always on hearing/leaving Hold; every 8th block otherwise unless comparing/overflowing).
int quantap_may_pack_diagnostic_hold(
    int hearingHold,
    int leavingHold,
    int compareActive,
    int tapInOverflowing,
    uint64_t block);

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
void quantap_dsp_run_retain(QuantapDSPRun* _Nullable run);
void quantap_dsp_run_release(QuantapDSPRun* _Nullable run);
enum {
    quantapDSPChromeMaskOut = 1 << 0,
    quantapDSPChromeMaskTone = 1 << 1,
    quantapDSPChromeMaskHold = 1 << 2,
    quantapDSPChromeMaskDry = 1 << 3,
    quantapDSPChromeMaskPacked = 1 << 4,
    quantapDSPChromeMaskCompare = 1 << 5,
    quantapDSPChromeMaskAll = 0x3F
};

void quantap_dsp_run_set_chrome_wanted(QuantapDSPRun* _Nullable run, int wanted);
void quantap_dsp_run_set_chrome_mask(QuantapDSPRun* _Nullable run, uint32_t mask);
int quantap_dsp_run_peek_chrome(QuantapDSPRun* _Nullable run, QuantapDSPChrome* _Nullable chrome);
void quantap_dsp_run_pop_chrome(QuantapDSPRun* _Nullable run);
int quantap_dsp_run_peek_compare_chrome(QuantapDSPRun* _Nullable run, QuantapDSPChrome* _Nullable chrome);
void quantap_dsp_run_pop_compare_chrome(QuantapDSPRun* _Nullable run);
/// Wake the DSP worker if it is waiting on this ingress ring.
void quantap_dsp_run_kick_ingress(void* _Nullable ring);
void quantap_dsp_run_start(
    QuantapDSPRun* _Nullable run,
    QuantapDSPBlock* _Nullable block,
    void* _Nullable ingressRing,
    void* _Nullable egressRing);
void quantap_dsp_run_request_stop(QuantapDSPRun* _Nullable run);
void quantap_dsp_run_join(QuantapDSPRun* _Nullable run);
int quantap_dsp_run_take_chrome(
    QuantapDSPRun* _Nullable run,
    QuantapDSPChrome* _Nullable chrome,
    double* _Nullable outL,
    double* _Nullable outR,
    int outCap,
    float* _Nullable tone,
    int toneCap,
    float* _Nullable hold,
    int holdCap,
    float* _Nullable dry,
    int dryCap,
    uint8_t* _Nullable packed,
    int packedCap);
void quantap_dsp_run_set_ingest(QuantapDSPRun* _Nullable run, int on);
void quantap_dsp_run_set_ab(QuantapDSPRun* _Nullable run, int hold, int hearCompare);
void quantap_dsp_run_set_hold_dry(QuantapDSPRun* _Nullable run, int dry);
void quantap_dsp_run_set_solo(QuantapDSPRun* _Nullable run, int solo);
/// Crossfeed code for the main and compare blocks (see DSPCrossfeed.h).
void quantap_dsp_run_set_crossfeed(QuantapDSPRun* _Nullable run, int code);
void quantap_dsp_run_set_loudness(QuantapDSPRun* _Nullable run, uint64_t code);
void quantap_dsp_run_set_dither(QuantapDSPRun* _Nullable run, int mode);
void quantap_dsp_run_set_bits(QuantapDSPRun* _Nullable run, int outputBits);
void quantap_dsp_run_set_ceiling(QuantapDSPRun* _Nullable run, double db);
void quantap_dsp_run_set_transport(QuantapDSPRun* _Nullable run, int packedBytesPerFrame, int ceilingBytes);
void quantap_dsp_run_set_egress_lead(QuantapDSPRun* _Nullable run, int frames);
/// Generation stamped on egress writes from blocks read after this call (0 = untagged).
void quantap_dsp_run_set_egress_gen(QuantapDSPRun* _Nullable run, uint32_t gen);
void quantap_dsp_run_request_reset(QuantapDSPRun* _Nullable run);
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
void quantap_dsp_run_set_compare_aligned(
    QuantapDSPRun* _Nullable run,
    QuantapDSPBlock* _Nullable compare,
    int padAOut,
    int padBOut,
    int needTapFrames,
    int toneBypass);
void quantap_dsp_run_set_compare_gain(QuantapDSPRun* _Nullable run, double gainB);
void quantap_dsp_run_set_compare_crossfeed(QuantapDSPRun* _Nullable run, int code);
void quantap_dsp_run_set_hold_delay(QuantapDSPRun* _Nullable run, int delayFrames);
void quantap_dsp_run_set_compare_chrome(QuantapDSPRun* _Nullable run, int on);
int quantap_dsp_run_take_compare_chrome(
    QuantapDSPRun* _Nullable run,
    QuantapDSPChrome* _Nullable chrome,
    double* _Nullable outL,
    double* _Nullable outR,
    int outCap);

void quantap_dsp_run_copy_display(
    const QuantapDSPRun* _Nullable run,
    QuantapDSPChrome* _Nullable chrome);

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
