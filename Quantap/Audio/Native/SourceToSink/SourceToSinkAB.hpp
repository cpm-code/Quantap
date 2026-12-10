#pragma once

#include "SourceToSinkInternal.hpp"
#include "DSPABDoor.h"

#include <algorithm>
#include <cstring>

namespace quantap {
namespace sourcesink {

inline bool abWantsCompare(const QuantapSourceToSinkLiveRun& live) {
    return live.abOutput == quantapDSPABOutputDual &&
           (live.abKind == quantapDSPABKindDSP || live.abKind == quantapDSPABKindPEQOff);
}

inline bool abCompareToneBypass(const QuantapSourceToSinkLiveRun& live) {
    return live.abKind == quantapDSPABKindPEQOff || live.abToneBypass != 0;
}

inline bool abSameCompare(const QuantapSourceToSinkLiveRun& a, const QuantapSourceToSinkLiveRun& b) {
    return a.abKind == b.abKind && a.abToneBypass == b.abToneBypass &&
           std::memcmp(&a.compare, &b.compare, sizeof(a.compare)) == 0;
}

/// B runs at A's L and block so lane frames line up.
inline QuantapLivePipelineKernelSnap abCompareSnap(const Slot* slot) {
    const QuantapLivePipelineKernelSnap live = wantedDSPKernelSnap(slot);
    if (slot->dspLive.abKind != quantapDSPABKindDSP) {
        return live;
    }
    QuantapLivePipelineKernelSnap b = slot->dspLive.compare;
    b.multiplier = live.multiplier;
    b.blockFrames = live.blockFrames;
    b.filterLength = b.filterLength > 0 ? quantap_dsp_sinc_tap_length_clamp(b.filterLength) : live.filterLength;
    return b;
}

struct ABAlign {
    int padB;
    int needTapFrames;
};

/// Group delay in TAP frames: peak / L + limiter look-ahead.
inline ABAlign abAlign(int peakA, int peakB, int multiplier, int lookA, int lookB) {
    const int L = std::max(multiplier, 1);
    const int delayA = std::max(peakA, 0) / L + std::max(lookA, 0);
    const int delayB = std::max(peakB, 0) / L + std::max(lookB, 0);
    const QuantapDSPABTapPad pad = quantap_dspab_tap_pad_frames(delayA, delayB);
    return {pad.padB, std::max(delayB, 0) + pad.padB};
}

void halApplyAB(Slot* slot);
void halDropCompare(Slot* slot);
QuantapToneEQ* halCompareTone(double hz, bool bypass);

} // namespace sourcesink
} // namespace quantap
