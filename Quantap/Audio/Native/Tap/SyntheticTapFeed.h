#pragma once

#include <stdint.h>

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

typedef struct QuantapSyntheticTapFeed QuantapSyntheticTapFeed;
typedef struct QuantapTapPath QuantapTapPath;

#if defined(__cplusplus) || !defined(__OBJC__)
QuantapSyntheticTapFeed* _Nullable quantap_synthetic_tap_feed_create(int32_t maxLoopFrames, int32_t maxCallbackFrames);
void quantap_synthetic_tap_feed_destroy(QuantapSyntheticTapFeed* _Nullable feed);
void quantap_synthetic_tap_feed_stop(QuantapSyntheticTapFeed* _Nullable feed);

/// Copies `frames` of stereo Float32 samples into the preallocated loop buffers while stopped.
/// Returns 1 on success, 0 when invalid or currently running.
int32_t quantap_synthetic_tap_feed_load(
    QuantapSyntheticTapFeed* _Nullable feed,
    const float* _Nullable left,
    const float* _Nullable right,
    int32_t frames);

/// Starts feeding `path` in `framesPerCallback` slices at `sampleRate`.
/// When `manual != 0`, no feeder thread is spawned; tests drive slices with `step_manual`.
int32_t quantap_synthetic_tap_feed_start(
    QuantapSyntheticTapFeed* _Nullable feed,
    QuantapTapPath* _Nullable path,
    double sampleRate,
    int32_t framesPerCallback,
    int32_t manual);

/// Pushes one callback slice in `manual` mode. Returns frames pushed (0 when not manual/running).
int32_t quantap_synthetic_tap_feed_step_manual(QuantapSyntheticTapFeed* _Nullable feed);

/// Total frames pushed since the last `start`.
uint64_t quantap_synthetic_tap_feed_frames_pushed(const QuantapSyntheticTapFeed* _Nullable feed);
#endif

#ifdef __cplusplus
uint64_t synthFeedNextDeadline(uint64_t deadline, uint64_t now, uint64_t period);
#endif

QUANTAP_C_BRIDGE_END
