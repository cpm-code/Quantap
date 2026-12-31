#include "DSPPolicyBridge.h"

#include "AudioDeadlinePolicy.h"

#include <algorithm>
#include <cstring>

namespace {

int dual(int phase) {
    return ((
                phase == quantapDSPPhaseHybridBands || phase == quantapDSPPhaseHybridTransient)
                ? 1
                : 0);
}

int passband(int phase) {
    switch (phase) {
    case quantapDSPPhaseLinear:
    case quantapDSPPhasePassbandLinear:
    case quantapDSPPhaseIntermediate:
    case quantapDSPPhaseMinimum:
    case quantapDSPPhaseMaximum:
    case quantapDSPPhaseHybridBands:
    case quantapDSPPhaseHybridTransient:
        return 1;
    default:
        return 0;
    }
}

int spectral(int convolve, int phase) {
    return ((convolve == quantapDSPConvolveSpectralMix && phase == quantapDSPPhaseHybridTransient) ? 1 : 0);
}

int halfband(int convolve, int phase, int multiplier) {
    const int L = multiplier > 1 ? multiplier : 1;
    return ((
                convolve == quantapDSPConvolveHalfband && L > 1 && !dual(phase))
                ? 1
                : 0);
}

int bandwidth(int convolve, int phase, int multiplier) {
    const int L = multiplier > 1 ? multiplier : 1;
    return ((
                convolve == quantapDSPConvolveBandwidthMix && L > 1 && !dual(phase))
                ? 1
                : 0);
}

int solo(int convolve, int phase, int multiplier) {
    return ((dual(phase) || bandwidth(convolve, phase, multiplier)) ? 1 : 0);
}

} // namespace

extern "C" int quantap_dsp_accepts24_any(
    int isUnknown,
    int noSharedModes,
    const int* modeDepths,
    int modeCount,
    const int* bitDepths,
    int depthCount) {
    if (isUnknown) return 1;
    if (noSharedModes) return 0;
    if (modeCount > 0) {
        if (modeDepths == nullptr) return 0;
        for (int i = 0; i < modeCount; ++i) {
            if (modeDepths[i] >= 24) return 1;
        }
        return 0;
    }
    if (depthCount <= 0 || bitDepths == nullptr) return 1;
    for (int i = 0; i < depthCount; ++i) {
        if (bitDepths[i] >= 24) return 1;
    }
    return 0;
}

extern "C" int quantap_dsp_pointless(
    int isUnknown,
    int ratesEmpty,
    int pcmRateOpen,
    int noSharedModes,
    double nativeSanitized,
    const int* allowed,
    int allowedCount,
    const double* rates,
    int rateCount,
    const double* modeRates,
    const int* modeDepths,
    int modeCount,
    const int* bitDepths,
    int depthCount) {
    if (isUnknown) return 0;
    if (noSharedModes) return 1;
    if (pcmRateOpen || ratesEmpty) {
        return !quantap_dsp_accepts24_any(
            isUnknown, noSharedModes, modeDepths, modeCount, bitDepths, depthCount);
    }
    int legal[32];
    const int cap = allowedCount < 32 ? allowedCount : 32;
    const int n = quantap_legal_multipliers(
        isUnknown,
        ratesEmpty,
        pcmRateOpen,
        noSharedModes,
        nativeSanitized,
        allowed,
        allowedCount,
        rates,
        rateCount,
        modeRates,
        modeDepths,
        modeCount,
        bitDepths,
        depthCount,
        legal,
        cap);
    const int highest = n > 0 ? legal[n - 1] : 1;
    if (highest > 1) return 0;
    return !quantap_format_accepts24(
        nativeSanitized,
        isUnknown,
        pcmRateOpen,
        noSharedModes,
        rates,
        rateCount,
        modeRates,
        modeDepths,
        modeCount,
        bitDepths,
        depthCount);
}

extern "C" int quantap_dsp_chrome_adopts_multiplier(int L, int dspLive) {
    return ((L >= 2 || (L == 1 && dspLive != 0)) ? 1 : 0);
}

extern "C" int quantap_dsp_uses_dual_interpolators(int phase) { return dual(phase); }

extern "C" int quantap_dsp_uses_passband(int phase) { return passband(phase); }

extern "C" int quantap_dsp_applies_spectral_mix(int convolve, int phase) {
    return spectral(convolve, phase);
}

extern "C" int quantap_dsp_applies_halfband(int convolve, int phase, int multiplier) {
    return halfband(convolve, phase, multiplier);
}

extern "C" int quantap_dsp_applies_bandwidth_mix(int convolve, int phase, int multiplier) {
    return bandwidth(convolve, phase, multiplier);
}

extern "C" int quantap_dsp_shows_solo_delta(int convolve, int phase, int multiplier) {
    return solo(convolve, phase, multiplier);
}

extern "C" void quantap_dsp_render_mode(
    int phase, int convolve, int multiplier, QuantapDSPRenderMode* out) {
    if (out == nullptr) return;
    out->mode = 0;
    out->phaseTransient = 0;
    out->spectralMix = 0;
    if (multiplier <= 1) return;
    if (dual(phase)) {
        out->mode = 1;
        out->phaseTransient = ((phase == quantapDSPPhaseHybridTransient) ? 1 : 0);
        out->spectralMix = spectral(convolve, phase);
        return;
    }
    if (bandwidth(convolve, phase, multiplier)) {
        out->mode = 2;
        return;
    }
    if (halfband(convolve, phase, multiplier)) {
        out->mode = 3;
        return;
    }
}

extern "C" int quantap_dsp_allowed_convolves(int phase, int* out, int outCap) {
    int codes[4];
    int n = 0;
    codes[n++] = quantapDSPConvolvePolyphase;
    if (phase == quantapDSPPhaseHybridTransient) {
        codes[n++] = quantapDSPConvolveSpectralMix;
    } else if (phase != quantapDSPPhaseHybridBands) {
        codes[n++] = quantapDSPConvolveHalfband;
        codes[n++] = quantapDSPConvolveBandwidthMix;
    }
    if (out == nullptr || outCap <= 0) return n;
    const int write = std::min(n, outCap);
    if (write > 0) std::copy_n(codes, write, out);
    return write;
}

extern "C" int quantap_dsp_allows_convolve(int convolve, int phase) {
    int codes[4];
    const int n = quantap_dsp_allowed_convolves(phase, codes, 4);
    for (int i = 0; i < n; ++i) {
        if (codes[i] == convolve) return 1;
    }
    return 0;
}

extern "C" int quantap_dsp_clamp_convolve(int convolve, int phase) {
    return quantap_dsp_allows_convolve(convolve, phase)
               ? convolve
               : quantapDSPConvolvePolyphase;
}

extern "C" int quantap_dsp_kernel_applies(int convolve, int phase, int multiplier) {
    return ((
                !halfband(convolve, phase, multiplier) && !bandwidth(convolve, phase, multiplier))
                ? 1
                : 0);
}

extern "C" int quantap_dsp_passband_applies(int phase, int convolve, int multiplier) {
    if (bandwidth(convolve, phase, multiplier)) return 1;
    if (halfband(convolve, phase, multiplier)) return 0;
    return passband(phase);
}

extern "C" int quantap_dsp_prototype_applies(int phase, int convolve, int multiplier) {
    if (halfband(convolve, phase, multiplier)) return 1;
    if (bandwidth(convolve, phase, multiplier)) return 1;
    return passband(phase);
}

extern "C" int quantap_dsp_phase_math_applies(int phase, int convolve, int multiplier) {
    return ((
                quantap_dsp_kernel_applies(convolve, phase, multiplier) && phase == quantapDSPPhaseIntermediate)
                ? 1
                : 0);
}

extern "C" int quantap_dsp_split_applies(int phase, int convolve, int multiplier) {
    return solo(convolve, phase, multiplier);
}

extern "C" int quantap_dsp_clamp_solo_delta(int onFlag, int phase, int convolve, int multiplier) {
    return ((onFlag && solo(convolve, phase, multiplier)) ? 1 : 0);
}

extern "C" void quantap_dsp_compatible_snapshot(
    int phase, int convolve, int multiplier, int soloOn, QuantapDSPCompatibleSnapshot* out) {
    if (out == nullptr) return;
    *out = QuantapDSPCompatibleSnapshot{};
    int codes[4] = {};
    const int n = quantap_dsp_allowed_convolves(phase, codes, 4);
    out->allowedConvolveCount = n;
    for (int i = 0; i < n; ++i) {
        out->allowedConvolves[i] = codes[i];
    }
    out->allowsConvolve = quantap_dsp_allows_convolve(convolve, phase);
    out->clampedConvolve = quantap_dsp_clamp_convolve(convolve, phase);
    out->usesDualInterpolators = quantap_dsp_uses_dual_interpolators(phase);
    out->usesPassband = quantap_dsp_uses_passband(phase);
    out->appliesSpectralMix = quantap_dsp_applies_spectral_mix(convolve, phase);
    out->appliesHalfband = quantap_dsp_applies_halfband(convolve, phase, multiplier);
    out->appliesBandwidthMix = quantap_dsp_applies_bandwidth_mix(convolve, phase, multiplier);
    out->showsSoloDelta = quantap_dsp_shows_solo_delta(convolve, phase, multiplier);
    out->kernelApplies = quantap_dsp_kernel_applies(convolve, phase, multiplier);
    out->passbandApplies = quantap_dsp_passband_applies(phase, convolve, multiplier);
    out->prototypeApplies = quantap_dsp_prototype_applies(phase, convolve, multiplier);
    out->phaseMathApplies = quantap_dsp_phase_math_applies(phase, convolve, multiplier);
    out->splitApplies = quantap_dsp_split_applies(phase, convolve, multiplier);
    out->clampedSoloDelta = quantap_dsp_clamp_solo_delta(soloOn, phase, convolve, multiplier);
}

extern "C" int quantap_opra_kind(const char* type) {
    if (type == nullptr) return -1;
    if (std::strcmp(type, "peak_dip") == 0) return quantapDSPTonePeak;
    if (std::strcmp(type, "low_shelf") == 0) return quantapDSPToneLowShelf;
    if (std::strcmp(type, "high_shelf") == 0) return quantapDSPToneHighShelf;
    if (std::strcmp(type, "high_pass") == 0) return quantapDSPToneLowCut;
    if (std::strcmp(type, "low_pass") == 0) return quantapDSPToneHighCut;
    if (std::strcmp(type, "band_pass") == 0) return quantapDSPToneBandPass;
    if (std::strcmp(type, "band_stop") == 0) return quantapDSPToneBandStop;
    return -1;
}

extern "C" int quantap_opra_slope_legal(int slope) {
    static const int kLegal[] = {6, 12, 18, 24, 30, 36};
    for (int v : kLegal) {
        if (v == slope) return 1;
    }
    return 0;
}

extern "C" int quantap_dsp_kernel_cache_cap(void) { return 8; }

extern "C" int quantap_dsp_kernel_cache_put_evict(int orderCount, int keyAlreadyPresent) {
    if (keyAlreadyPresent) return 0;
    return ((orderCount >= quantap_dsp_kernel_cache_cap()) ? 1 : 0);
}

extern "C" int quantap_dsp_cold_should_reconfigure_after_reconcile(
    int sessionOnBefore, int sessionOnAfter) {
    return (sessionOnAfter != 0 && sessionOnBefore != 0) ? 1 : 0;
}
