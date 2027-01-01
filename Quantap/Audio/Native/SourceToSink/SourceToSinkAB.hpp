#pragma once

#include "SourceToSinkInternal.hpp"
#include "DSPABBridge.h"
#include "DSPBinaural.h"
#include "DSPCrossfeed.h"
#include "DSPLoudness.h"

#include <algorithm>
#include <cstring>

namespace quantap {
namespace sourcesink {

inline bool abCompareToneBypass(const QuantapSourceToSinkLiveRun& live) {
    return live.abKind == quantapDSPABKindPEQOff || live.abToneBypass != 0;
}

inline bool abUsesCustomCompareTone(const QuantapSourceToSinkLiveRun& live) {
    return abCompareToneBypass(live) || live.abKind == quantapDSPABKindPEQCurve || live.compareToneGen != 0;
}

inline bool abHoldNeedsCompareBlock(const QuantapSourceToSinkLiveRun& live) {
    if (live.abHoldArmed == 0 && live.abOutput != quantapDSPABOutputHold) {
        return false;
    }
    if (live.abKind == quantapDSPABKindPEQCurve) {
        return true;
    }
    const int xfA = quantap_crossfeed_code_preset(live.crossfeedCode);
    const int xfB = live.compareCrossfeedOverride > 0
                        ? quantap_crossfeed_code_preset(live.compareCrossfeedOverride - 1)
                        : xfA;
    const int bnA = quantap_binaural_code_preset(live.binauralCode);
    const int bnB = live.compareCrossfeedOverride > 0 ? 0 : bnA;
    const bool loudnessOn = quantap_loudness_code_enabled(live.loudnessCode) != 0;
    if (abCompareToneBypass(live)) {
        return loudnessOn || xfB != 0 || bnB != 0;
    }
    return live.compareCrossfeedOverride > 0 &&
           (bnA != 0 ||
            quantap_crossfeed_code_clamp(live.compareCrossfeedOverride - 1) !=
                quantap_crossfeed_code_clamp(live.crossfeedCode));
}

inline bool abWantsCompare(const QuantapSourceToSinkLiveRun& live) {
    return (live.abOutput == quantapDSPABOutputDual && live.abKind != quantapDSPABKindNone) ||
           abHoldNeedsCompareBlock(live);
}

inline bool abSameCompare(const QuantapSourceToSinkLiveRun& a, const QuantapSourceToSinkLiveRun& b) {
    return a.abKind == b.abKind && a.abToneBypass == b.abToneBypass &&
           abHoldNeedsCompareBlock(a) == abHoldNeedsCompareBlock(b) &&
           a.compareToneGen == b.compareToneGen &&
           std::memcmp(&a.compare, &b.compare, sizeof(a.compare)) == 0;
}

/// True when `built` and `want` differ only in the flat-bypass ReplayGain on/off flag on the same compare lane.
inline bool abIsFlatBypassPreGainTransition(
    const QuantapSourceToSinkLiveRun& built, const QuantapSourceToSinkLiveRun& want) {
    if (abCompareToneBypass(built) == abCompareToneBypass(want) ||
        !abUsesCustomCompareTone(built) || !abUsesCustomCompareTone(want) ||
        abHoldNeedsCompareBlock(built) != abHoldNeedsCompareBlock(want)) {
        return false;
    }
    const bool builtCustomInterp = built.abKind == quantapDSPABKindDSP;
    const bool wantCustomInterp = want.abKind == quantapDSPABKindDSP;
    if (builtCustomInterp != wantCustomInterp) {
        return false;
    }
    return !builtCustomInterp || std::memcmp(&built.compare, &want.compare, sizeof(built.compare)) == 0;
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
    int padAOut;
    int padBOut;
    int needTapFrames;
};

/// Exact DAC-sample egress alignment across Tone IR, interpolator, and limiter look-ahead.
inline ABAlign abAlign(
    int peakA, int peakB, int multiplier, int lookA, int lookB, int toneDelayTapA = 0, int toneDelayTapB = 0) {
    const int L = std::max(multiplier, 1);
    const int delayOutA = std::max(toneDelayTapA, 0) * L + std::max(peakA, 0) + std::max(lookA, 0) * L;
    const int delayOutB = std::max(toneDelayTapB, 0) * L + std::max(peakB, 0) + std::max(lookB, 0) * L;
    const QuantapDSPABTapPad pad = quantap_dspab_egress_pad_frames(delayOutA, delayOutB);
    const int needTapFrames = (std::max(delayOutA, delayOutB) + L - 1) / L;
    return {pad.padA, pad.padB, needTapFrames};
}

void halApplyAB(Slot* slot);
void halDropCompare(Slot* slot);
QuantapToneEQ* halCompareTone(double hz, bool bypass, bool useCustomCompareTone);
bool halCompareToneIsFlatCustomAtRate(const QuantapToneEQ* eq, double hz);
void halDetachCompareTone(QuantapToneEQ*& eq);

} // namespace sourcesink
} // namespace quantap
