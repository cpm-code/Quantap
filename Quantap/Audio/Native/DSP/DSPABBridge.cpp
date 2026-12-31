#include "DSPABBridge.h"
#include "DSPParameterPresentationBridge.h"

#include <algorithm>

namespace {

int clampMultiplierMode(int raw) {
    return quantap_dsp_multiplier_mode_clamp(raw);
}

} // namespace

extern "C" {

int quantap_dspab_slot_cycle(int slot, int presetReady) {
    if (slot == quantapDSPABSlotLive) {
        return presetReady != 0 ? quantapDSPABSlotPreset : quantapDSPABSlotBypass;
    }
    if (slot == quantapDSPABSlotPreset) {
        return quantapDSPABSlotBypass;
    }
    return quantapDSPABSlotLive;
}

int quantap_dspab_cycle_action_resolve(int dspOn) {
    return dspOn != 0 ? quantapDSPABCycleCycle : quantapDSPABCycleNeedsDSP;
}

QuantapDSPABTapPad quantap_dspab_egress_pad_frames(int delayOutA, int delayOutB) {
    QuantapDSPABTapPad out = {0, 0};
    const int a = std::max(delayOutA, 0);
    const int b = std::max(delayOutB, 0);
    if (a < b) {
        out.padA = b - a;
    } else if (b < a) {
        out.padB = a - b;
    }
    return out;
}

int quantap_dspab_resolved_l_matches(int liveMode, int liveL, int presetMode, int presetResolvedL) {
    if (clampMultiplierMode(liveMode) == clampMultiplierMode(presetMode)) {
        return 1;
    }
    return ((std::max(presetResolvedL, 1) == std::max(liveL, 1)) ? 1 : 0);
}

QuantapDSPABVerdict quantap_dspab_verdict(
    int targetKind,
    int dspEnabled,
    int liveL,
    int toneShaping,
    int hasDSPPreset,
    int dspUpsamplingEnabled,
    int liveMatchesDSP,
    int hasResolvedPresetL,
    int resolvedPresetL,
    int hasPEQPreset,
    int peqCurveShaping) {
    QuantapDSPABVerdict out = {quantapDSPABBlockAllow, liveL, liveL};
    if (dspEnabled == 0) {
        out.block = quantapDSPABBlockDSPOff;
        return out;
    }
    switch (targetKind) {
    case quantapDSPABTargetHold:
        return out;
    case quantapDSPABTargetPEQOff:
        if (toneShaping == 0) {
            out.block = quantapDSPABBlockPEQNeedsShaping;
        }
        return out;
    case quantapDSPABTargetDSP:
        if (hasDSPPreset == 0) {
            out.block = quantapDSPABBlockPresetMissing;
            return out;
        }
        if (dspUpsamplingEnabled == 0) {
            out.block = quantapDSPABBlockPresetDSPOff;
            return out;
        }
        if (liveMatchesDSP != 0) {
            out.block = quantapDSPABBlockPresetSameParameters;
            return out;
        }
        {
            const int want = std::max(hasResolvedPresetL ? resolvedPresetL : liveL, 1);
            const int live = std::max(liveL, 1);
            out.liveL = live;
            out.wantL = want;
            if (want != live) {
                out.block = quantapDSPABBlockPresetDifferentL;
            }
            return out;
        }
    case quantapDSPABTargetPEQ:
        if (hasPEQPreset == 0) {
            out.block = quantapDSPABBlockPresetMissing;
            return out;
        }
        if (peqCurveShaping == 0) {
            out.block = quantapDSPABBlockPEQNotShaping;
        }
        return out;
    default:
        return out;
    }
}

} // extern "C"
