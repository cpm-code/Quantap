#include "DSPABDoor.h"

#include <algorithm>
#include <array>
#include <ranges>

namespace {

constexpr std::array kMultiplierModes = {0, 2, 4, 8, 16};

constexpr std::array kTargetNeedsDual = {0, 1, 1, 1};

constexpr std::array kOutputCost = {
    quantapDSPABCostLiveOnly,
    quantapDSPABCostHoldPack,
    quantapDSPABCostSecondInterpolator,
};

constexpr std::array<std::array<int, 3>, 3> kPlanTargetKind = {{
    {{quantapDSPABTargetHold, quantapDSPABTargetPEQ, quantapDSPABTargetPEQOff}},
    {{quantapDSPABTargetDSP, quantapDSPABTargetDSP, quantapDSPABTargetDSP}},
    {{quantapDSPABTargetHold, quantapDSPABTargetHold, quantapDSPABTargetHold}},
}};

int clampMultiplierMode(int raw) {
    return std::ranges::find(kMultiplierModes, raw) != std::ranges::end(kMultiplierModes) ? raw : 0;
}

int planTargetKind(int interp, int peq) {
    if (interp < 0 || interp > 2 || peq < 0 || peq > 2) {
        return quantapDSPABTargetHold;
    }
    return kPlanTargetKind[static_cast<std::size_t>(interp)][static_cast<std::size_t>(peq)];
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

int quantap_dspab_output_resolve(int interp, int peq) {
    if (interp == quantapDSPABSlotBypass) {
        return quantapDSPABOutputHold;
    }
    if (interp == quantapDSPABSlotLive && peq == quantapDSPABSlotLive) {
        return quantapDSPABOutputLiveFIR;
    }
    return quantapDSPABOutputDual;
}

int quantap_dspab_output_needs_dual(int interp, int peq, int toneShaping) {
    if (quantap_dspab_output_resolve(interp, peq) != quantapDSPABOutputDual) {
        return 0;
    }
    if (interp == quantapDSPABSlotLive && peq == quantapDSPABSlotBypass) {
        return ((toneShaping != 0) ? 1 : 0);
    }
    return 1;
}

int quantap_dspab_output_effective(int interp, int peq, int toneShaping) {
    const int raw = quantap_dspab_output_resolve(interp, peq);
    if (raw == quantapDSPABOutputDual && quantap_dspab_output_needs_dual(interp, peq, toneShaping) == 0) {
        return quantapDSPABOutputLiveFIR;
    }
    return raw;
}

int quantap_dspab_kind_resolve(int interp, int peq) {
    switch (quantap_dspab_output_resolve(interp, peq)) {
    case quantapDSPABOutputLiveFIR:
    case quantapDSPABOutputHold:
        return quantapDSPABKindNone;
    default:
        if (interp == quantapDSPABSlotPreset) {
            return quantapDSPABKindDSP;
        }
        if (peq == quantapDSPABSlotBypass) {
            return quantapDSPABKindPEQOff;
        }
        return quantapDSPABKindPEQCurve;
    }
}

int quantap_dspab_target_needs_dual_interpolator(int targetKind) {
    return (targetKind >= 0 && targetKind < static_cast<int>(kTargetNeedsDual.size()))
               ? kTargetNeedsDual[static_cast<std::size_t>(targetKind)]
               : 1;
}

int quantap_dspab_gate_on(int interp, int peq) {
    return ((interp != quantapDSPABSlotLive || peq != quantapDSPABSlotLive) ? 1 : 0);
}

int quantap_dspab_gate_action_resolve(int dspOn, int wantOn, int interp, int peq) {
    if (dspOn == 0) {
        return quantapDSPABGateNeedsDSP;
    }
    if (wantOn != 0) {
        return quantap_dspab_gate_on(interp, peq) != 0 ? quantapDSPABGateAlreadyOn : quantapDSPABGateHold;
    }
    return quantapDSPABGateLive;
}

int quantap_dspab_should_kick_second_interpolator(int hasPipeline, int kind) {
    return ((hasPipeline != 0 && kind != quantapDSPABKindNone) ? 1 : 0);
}

QuantapDSPABTapPad quantap_dspab_tap_pad_frames(int groupDelayA, int groupDelayB) {
    QuantapDSPABTapPad out = {0, 0};
    const int a = std::max(groupDelayA, 0);
    const int b = std::max(groupDelayB, 0);
    if (a < b) {
        out.padA = b - a;
    } else if (b < a) {
        out.padB = a - b;
    }
    return out;
}

QuantapDSPABTapPad quantap_dspab_egress_pad_frames(int delayOutA, int delayOutB) {
    return quantap_dspab_tap_pad_frames(delayOutA, delayOutB);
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
            out.block = quantapDSPABBlockPresetSameKnobs;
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

int quantap_dspab_cost_resolve(int output) {
    return (output >= 0 && output < static_cast<int>(kOutputCost.size()))
               ? kOutputCost[static_cast<std::size_t>(output)]
               : quantapDSPABCostLiveOnly;
}

void quantap_dspab_plan(const QuantapDSPABPlanFacts* facts, QuantapDSPABPlan* out) {
    if (out == nullptr) {
        return;
    }
    *out = QuantapDSPABPlan{};
    if (facts == nullptr) {
        return;
    }
    const int interp = facts->interp;
    const int peq = facts->peq;
    const int dspOn = facts->dspOn;
    const int running = facts->running;
    const int toneShaping = facts->toneShaping;
    out->cycleAction = quantap_dspab_cycle_action_resolve(dspOn);
    out->output = quantap_dspab_output_resolve(interp, peq);
    out->needsDual = quantap_dspab_output_needs_dual(interp, peq, toneShaping);
    out->effectiveOutput = quantap_dspab_output_effective(interp, peq, toneShaping);
    out->kind = quantap_dspab_kind_resolve(interp, peq);
    out->cost = quantap_dspab_cost_resolve(out->effectiveOutput);
    out->gateAction = quantap_dspab_gate_action_resolve(dspOn, facts->wantGateOn, interp, peq);
    out->gateOn = quantap_dspab_gate_on(interp, peq);
    out->shouldKick = quantap_dspab_should_kick_second_interpolator(facts->hasPipeline, out->kind);
    out->liveToneBypass = (interp == quantapDSPABSlotBypass && peq == quantapDSPABSlotBypass) ? 1 : 0;
    out->compareToneBypass = (interp != quantapDSPABSlotBypass && peq == quantapDSPABSlotBypass) ? 1 : 0;
    out->secondLive = (out->output == quantapDSPABOutputDual && running != 0) ? 1 : 0;
    out->keepDual = (out->output == quantapDSPABOutputDual) ? 1 : 0;
    out->radiosEnabled = dspOn;
    out->reminderTriangle = (out->gateOn != 0 && out->secondLive != 0) ? 1 : 0;
    out->presetRadioEnabled = (dspOn != 0 && facts->presetReady != 0) ? 1 : 0;
    out->targetKind = planTargetKind(interp, peq);
}

} // extern "C"
