#pragma once

#include "QuantapAtomic.h"
#include <AudioToolbox/AudioUnit.h>
#include <CoreAudio/AudioHardware.h>
#include <stdint.h>
#include "TapGridBins.h"

#ifdef __cplusplus
extern "C" {
#endif

#ifdef __clang__
#pragma clang assume_nonnull begin
#endif

typedef struct QuantapGridHunt QuantapGridHunt;

/// TAP HAL handoff: workloop copies into a pre-allocated slot without calling fn or malloc.
typedef void (*QuantapTapIngestFn)(void* _Nullable ctx, const AudioBufferList* abl);

typedef struct QuantapTapPath QuantapTapPath;

typedef struct QuantapTapPathPlan {
    void* _Nullable egressRing;
    void* _Nullable ingressRing;
    double mixRate;
    double tapRate;
    double outRate;
    double dspRate;
    int ingestOn;
    int musicClock;
    int dspOn;
    int ioStartArmed;
    int channels;
    int planar;
    int isFloat;
    int bits;
    int containerBytes;
    int alignedHigh;
    int outBytesPerSample;
    int outChannels;
    int packedBytesPerFrame;
    int packedCeiling;
    int dspBytesPerFrame;
    int dspCeiling;
    uint64_t* _Nullable cadenceWord;
    uint64_t* _Nullable hopWords;
    /// 1 while Bit tests Play owns packing so paused zeros do not flatten Source spectrum.
    int muteMusicSpectrum;
    /// Source Out grid (16 or 24; 0 -> 24 at read).
    int sourceOutBits;
    /// 1 = fill probe slots whenever free; 0 = skip while a ready slot awaits drain.
    int probeEager;
    /// Process hop: 0 = direct TAP->egress, 1 = identity noop (Mix->Mix), 2 = DSP xL.
    int processHop;
    uint32_t gen;
} QuantapTapPathPlan;

QuantapTapPath* _Nullable quantap_tap_path_create(void);
void quantap_tap_path_destroy(QuantapTapPath* _Nullable path);
void quantap_tap_path_retain(QuantapTapPath* _Nullable path);
void quantap_tap_path_release(QuantapTapPath* _Nullable path);
void quantap_tap_path_set_plan(QuantapTapPath* path, const QuantapTapPathPlan* plan);
void quantap_tap_path_update_mix_pack(
    QuantapTapPath* _Nullable path,
    double mixRate,
    double outRate,
    int outBits,
    int outChannels);
int quantap_tap_container_bytes(int planar, int isFloat, int bits, int bytesPerFrame, int channels);
void quantap_tap_path_reset_src(QuantapTapPath* _Nullable path);
void quantap_tap_path_wait_src(QuantapTapPath* _Nullable path);

typedef void (*QuantapSpectrumTapFn)(void* _Nullable ctx, const float* interleaved, int frames, double rate);
int quantap_tap_spectrum_feed_is_due(const uint32_t* _Nullable armed);

void quantap_tap_path_set_spectrum(
    QuantapTapPath* path,
    QuantapSpectrumTapFn _Nullable fn,
    void* _Nullable ctx,
    uint32_t* _Nullable armed);

/// Grid-hunt wake after a closed cadence window (`kind`: 0 = park/re-arm, 1 = apply).
typedef void (*QuantapGridHuntWakeFn)(void* _Nullable ctx, int kind);

typedef void (*QuantapTapIOHealthFn)(
    void* _Nullable ctx,
    int frames,
    double sampleRate,
    uint64_t totalNanoseconds,
    uint64_t gridNanoseconds,
    uint64_t huntNanoseconds,
    int ingestOn);

void quantap_tap_path_wait_side(QuantapTapPath* _Nullable path);

void quantap_tap_path_set_grid_hunt(
    QuantapTapPath* _Nullable path,
    QuantapGridHunt* _Nullable hunt,
    uint64_t* _Nullable cadenceWindowSeq,
    QuantapGridHuntWakeFn _Nullable wake,
    void* _Nullable wakeCtx);

/// Hold TAP writes until an all-zero IOProc followed by a non-zero sample.
void quantap_tap_path_arm_egress_on_first_sample(QuantapTapPath* _Nullable path);
/// Post-lock scrub hold: drop pre-seek audio until Off->non-Off or zero->sample after `note_seek_scrub_issued`.
void quantap_tap_path_arm_egress_for_seek(QuantapTapPath* _Nullable path);
void quantap_tap_path_note_seek_scrub_issued(QuantapTapPath* _Nullable path);
void quantap_tap_path_disarm_egress_hold(QuantapTapPath* _Nullable path);
int quantap_tap_path_egress_hold_state(const QuantapTapPath* _Nullable path);
int32_t quantap_tap_path_wait_pack_idle(QuantapTapPath* _Nullable path, uint64_t timeoutNs);
uint32_t quantap_tap_path_new_generation(QuantapTapPath* _Nullable path, const char* why, int32_t* _Nullable wiped);
uint32_t quantap_tap_path_generation(const QuantapTapPath* _Nullable path);

void quantap_tap_path_set_hunt_sensors(
    QuantapTapPath* _Nullable path,
    int modified24,
    int silent,
    float messyRate,
    float meanBest,
    int musicIO,
    int prove, int softFeed);
void quantap_tap_path_set_hunt_music_io(QuantapTapPath* _Nullable path, int musicIO);

/// Cached TAP native Hz for hunt; never query HAL from TAP IOProc/on_window.
void quantap_tap_path_set_hunt_tap_native_hz(
    QuantapTapPath* _Nullable path,
    double tapHz);

/// Control-thread reset mailbox; applied at the next `on_buffer` window without locking.
enum {
    quantapSlidingResetRate = 1,
    quantapSlidingResetDepth = 2
};

void quantap_tap_path_reset_sliding_grid(QuantapTapPath* _Nullable path);
void quantap_tap_path_reset_sliding_rate(QuantapTapPath* _Nullable path);
void quantap_tap_path_reset_sliding_depth(QuantapTapPath* _Nullable path);
uint32_t quantap_tap_path_sliding_reset_pending(const QuantapTapPath* _Nullable path);

int quantap_tap_path_sliding_is_on(const QuantapTapPath* _Nullable path);
int quantap_tap_path_ioproc_first_off(const QuantapTapPath* _Nullable path);
int quantap_tap_path_ioproc_saw_off_unit_dyadic(const QuantapTapPath* _Nullable path);
uint32_t quantap_tap_path_off_ioproc_total(const QuantapTapPath* _Nullable path);
int quantap_tap_path_off_burst_hard(const QuantapTapPath* _Nullable path);
int quantap_tap_path_off_ioproc_run(const QuantapTapPath* _Nullable path);
int quantap_tap_path_ioproc_budget(const QuantapTapPath* _Nullable path);
int quantap_tap_path_budget_ioproc_used(const QuantapTapPath* _Nullable path);
int quantap_tap_path_sliding_is_off(const QuantapTapPath* _Nullable path);
int quantap_tap_path_sliding_is_building(const QuantapTapPath* _Nullable path);
int quantap_tap_path_sliding_good_run(const QuantapTapPath* _Nullable path);
int quantap_tap_path_sliding_depth_material(const QuantapTapPath* _Nullable path);
int quantap_tap_path_sliding_confirm_windows(const QuantapTapPath* _Nullable path);
int quantap_tap_path_sliding_confirm_bits(const QuantapTapPath* _Nullable path);

typedef struct QuantapTapSlidingStatus {
    // cppcheck-suppress uninitMemberVarNoCtor
    int on;
    // cppcheck-suppress uninitMemberVarNoCtor
    int off;
    // cppcheck-suppress uninitMemberVarNoCtor
    int building;
    // cppcheck-suppress uninitMemberVarNoCtor
    int sawOffUnitDyadic;
    // cppcheck-suppress uninitMemberVarNoCtor
    int confirmWindows;
    // cppcheck-suppress uninitMemberVarNoCtor
    int offIoprocRun;
    // cppcheck-suppress uninitMemberVarNoCtor
    int ioprocBudget;
    // cppcheck-suppress uninitMemberVarNoCtor
    int budgetIoprocUsed;
    // cppcheck-suppress uninitMemberVarNoCtor
    int offBurstHard;
    // cppcheck-suppress uninitMemberVarNoCtor
    uint32_t offIoprocTotal;
} QuantapTapSlidingStatus;

void quantap_tap_path_sliding_status(
    const QuantapTapPath* _Nullable path,
    QuantapTapSlidingStatus* _Nonnull out);
uint64_t quantap_tap_path_cadence_encode(double hz, int lost);
void quantap_tap_path_cadence_decode(uint64_t word, double* _Nullable hz, int* _Nullable lost);
int quantap_tap_path_read_spectrum(QuantapTapPath* path, float* _Nullable dst, int maxFrames, double* _Nullable rate);

typedef struct QuantapTapProbeView {
    int numberBuffers;
    int channels[8];
    int bytes[8], offset[8];
    QuantapGridVerdict verdict;
    int32_t lsbBins[256];
} QuantapTapProbeView;

int quantap_tap_path_take_probe(
    QuantapTapPath* path,
    uint8_t* _Nullable dst,
    int dstBytes,
    QuantapTapProbeView* view);
void quantap_tap_path_on_buffer(QuantapTapPath* path, const AudioBufferList* _Nonnull abl, int spectrum) QUANTAP_RT;
void quantapTapPathConsume(void* _Nullable ctx, const AudioBufferList* _Nonnull abl);
/// 0 Music, 1 synthetic; switching to synthetic spins until Music consume drains (50 ms cap).
int32_t quantap_tap_path_set_input_source(QuantapTapPath* _Nullable path, int32_t synthetic);
#if QUANTAP_TEST_HOOKS
void quantap_tap_path_test_set_music_in_flight(QuantapTapPath* _Nullable path, int32_t value);
void quantap_tap_path_test_use_plan_once(const QuantapTapPathPlan* _Nullable plan);
void quantap_tap_path_test_read_side_wakes(
    QuantapTapPath* _Nullable path,
    int32_t* _Nullable park,
    int32_t* _Nullable apply);
#endif
void quantap_tap_path_take_ingress_peaks(QuantapTapPath* path, float* _Nullable l, float* _Nullable r);

#ifdef __clang__
#pragma clang assume_nonnull end
#endif

enum {
    quantapTapWriteOk = 0,
    quantapTapWriteSkipIngestOff = 1,
    quantapTapWriteSkipHold = 2,
    quantapTapWriteSkipPrerollOff = 3,
    quantapTapWriteSkipCadence = 4,
    quantapTapWriteSkipPackFail = 5,
    quantapTapWriteSkipRateMismatch = 6,
    quantapTapWriteSkipNoData = 7,
    quantapTapWriteSkipFrames = 8,
    quantapTapWriteSkipStaleGen = 9
};

int quantap_tap_write_skip_reason(
    int ingestOn,
    int egressOpen,
    int prerollOffDrop,
    int cadenceMiss,
    int rateMismatch,
    int packFail);

typedef struct QuantapTapPathIOHealth {
    double usage;
    double peak;
    int32_t bufferFrames;
    uint64_t callbacks;
    int32_t ingestOn;
    double totalUs;
    double gridUs;
    double huntUs;
    double packUs;
    double convertUs;
    double stereoPackUs;
    double writeUs;
    int32_t writeSkip;
    int32_t processHop;
    int32_t isFloat;
    int32_t containerBytes;
    uint32_t zeroRunFrames;
} QuantapTapPathIOHealth;

int32_t quantap_tap_path_copy_io_health(
    const QuantapTapPath* _Nullable path,
    QuantapTapPathIOHealth* _Nullable out);

void quantap_tap_path_bind_timing_io(QuantapTapPath* _Nullable path);
void quantap_tap_path_unbind_timing_io(QuantapTapPath* _Nullable path);

/// Drop-newest when full is intentional.
int quantap_tap_health_slots(void);

#ifdef __cplusplus
}
#endif
