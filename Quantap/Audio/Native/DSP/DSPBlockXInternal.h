#pragma once

#include "DSPBlock.h"
#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

QuantapCascade* _Nullable quantap_cascade_assemble(
    int filterLength,
    int blockFrames,
    int multiplier,
    int prototype,
    int* _Nullable stagesOut);

void quantap_cascade_destroy(QuantapCascade* _Nullable cascade);
void quantap_cascade_reset(QuantapCascade* _Nullable cascade);
void quantap_cascade_process(
    QuantapCascade* _Nullable cascade,
    const double* _Nonnull inL,
    const double* _Nonnull inR,
    double* _Nonnull outL,
    double* _Nonnull outR);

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

/// Binaural / HRTF speaker virtualization code (see DSPBinaural.h). Thread-safe; takes effect at the next block.
void quantap_dsp_block_set_binaural(QuantapDSPBlock* _Nullable block, int code);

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

void quantap_dsp_run_retain(QuantapDSPRun* _Nullable run);

void quantap_dsp_run_release(QuantapDSPRun* _Nullable run);

void quantap_dsp_run_set_chrome_wanted(QuantapDSPRun* _Nullable run, int wanted);

void quantap_dsp_run_set_chrome_mask(QuantapDSPRun* _Nullable run, uint32_t mask);

int quantap_dsp_run_peek_chrome(QuantapDSPRun* _Nullable run, QuantapDSPChrome* _Nullable chrome);

void quantap_dsp_run_pop_chrome(QuantapDSPRun* _Nullable run);

int quantap_dsp_run_peek_compare_chrome(QuantapDSPRun* _Nullable run, QuantapDSPChrome* _Nullable chrome);

void quantap_dsp_run_pop_compare_chrome(QuantapDSPRun* _Nullable run);

/// Wake the DSP worker if it is waiting on this ingress ring.
void quantap_dsp_run_kick_ingress(void* _Nullable ring);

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

void quantap_dsp_run_set_binaural(QuantapDSPRun* _Nullable run, int code);

void quantap_dsp_run_set_loudness(QuantapDSPRun* _Nullable run, uint64_t code);

void quantap_dsp_run_set_dither(QuantapDSPRun* _Nullable run, int mode);

void quantap_dsp_run_set_bits(QuantapDSPRun* _Nullable run, int outputBits);

void quantap_dsp_run_set_ceiling(QuantapDSPRun* _Nullable run, double db);

void quantap_dsp_run_set_transport(QuantapDSPRun* _Nullable run, int packedBytesPerFrame, int ceilingBytes);

void quantap_dsp_run_set_egress_lead(QuantapDSPRun* _Nullable run, int frames);

/// Generation stamped on egress writes from blocks read after this call (0 = untagged).
void quantap_dsp_run_set_egress_gen(QuantapDSPRun* _Nullable run, uint32_t gen);

void quantap_dsp_run_request_reset(QuantapDSPRun* _Nullable run);

void quantap_dsp_run_set_compare_aligned(
    QuantapDSPRun* _Nullable run,
    QuantapDSPBlock* _Nullable compare,
    int padAOut,
    int padBOut,
    int needTapFrames,
    int toneBypass);

void quantap_dsp_run_set_compare_gain(QuantapDSPRun* _Nullable run, double gainB);

void quantap_dsp_run_set_compare_crossfeed(QuantapDSPRun* _Nullable run, int code);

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

void quantap_tone_eq_push_scheduled(
    QuantapToneEQ* _Nullable eq,
    const QuantapToneBlob* _Nullable blob,
    uint64_t boundaryByte);

QUANTAP_C_BRIDGE_END
