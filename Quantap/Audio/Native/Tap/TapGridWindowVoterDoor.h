#pragma once

#include "TapGridBins.h"

#include <stdint.h>
#include "USBPhysicalFormatDoor.h"
#include <sys/types.h>

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

/// TapGridWindowVoter.absorb via quantap_grid_accumulate and quantap_tap_depth_verdict.
/// Do not call quantap_grid_merge or the sliding-grid fold.

typedef struct QuantapTapGridWindowVoter {
    int sampleAcc;
    QuantapGridVerdict window;
    int padZeros;
    int padConsidered;
    int commits;
    int hasLastDepth;
    int lastDepth; /* quantapTapDepth* when hasLastDepth != 0 */
} QuantapTapGridWindowVoter;

/// Full clear (new voter). Window → silence; commits/lastDepth cleared.
void quantap_tap_grid_window_voter_clear(QuantapTapGridWindowVoter* _Nonnull v);

/// Soft reset after commit / explicit reset: clears acc+window+pads;
/// preserves commits / lastDepth.
void quantap_tap_grid_window_voter_reset(QuantapTapGridWindowVoter* _Nonnull v);

/// One absorb step. Returns 1 and fills outs on commit; 0 otherwise.
/// `windowFrames` / `minPadRateForScaled16` are AudioFormatAnalyzer statics.
int quantap_tap_grid_window_voter_absorb(
    QuantapTapGridWindowVoter* _Nonnull voter,
    const QuantapGridVerdict* _Nonnull probe,
    int windowFrames,
    float minPadRateForScaled16,
    QuantapGridVerdict* _Nonnull outWindow,
    int* _Nonnull outPadZeros,
    int* _Nonnull outPadConsidered,
    int* _Nonnull outDepthKind);

/// Music IsRunningOutput plus loopback stream-0 physical — GET only.
typedef struct QuantapTapSourceSnapshotC {
    int32_t hasMusicIO;
    int32_t musicRunningOutput;
    uint32_t process;
    uint32_t stream0;
    double physHz;
    int32_t physBits;
} QuantapTapSourceSnapshotC;

typedef struct QuantapTapStartIdentityPin {
    double aggHz;
    double inPhysHz;
    int32_t inPhysBits;
    QuantapTapSourceSnapshotC source;
} QuantapTapStartIdentityPin;

typedef struct QuantapTapBufferSnap {
    uint32_t granted;
    uint32_t minimum;
    uint32_t maximum;
    int32_t status;
} QuantapTapBufferSnap;

/// BufferFrameSize / range GET.
int32_t quantap_tap_buffer_read(uint32_t device, QuantapTapBufferSnap* _Nullable out);

QUANTAP_C_BRIDGE_END
