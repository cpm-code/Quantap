#include "DSPParameterSession.h"
#include "DSPKernelBridge.h"
#include "DSPParameterPresentationBridge.h"
#include "DSPPolicyBridge.h"
#include "HostPipeDSPChromeBridge.h"
#include "SourceToSinkSettingsLog.hpp"
#include "DSPPersistedSettingsBridge.h"
#include "PipeModeBridge.h"
#include "DSPRestoreSession.h"
#include "FixedText.hpp"
#include <cstring>

namespace {

int32_t clampPresetMode(int32_t mode) {
    return quantap_dsp_multiplier_mode_clamp(mode);
}

int soloClampMultiplier(int multiplier, int mode) {
    const int live = multiplier > 1 ? multiplier : 1;
    if (live >= 2) {
        return live;
    }
    const int design = mode == quantapDSPMultiplierModeAuto ? 4 : mode;
    return design > live ? design : live;
}

void clampLiveSnap(QuantapDSPParameterLiveSnap* snap) {
    const int l = soloClampMultiplier(snap->multiplier, snap->multiplierMode);
    snap->convolve = quantap_dsp_clamp_convolve(snap->convolve, snap->phase);
    snap->solo = quantap_dsp_clamp_solo_delta(
        snap->solo, snap->phase, snap->convolve, l);
}

void applyPhase(int32_t phase, const QuantapDSPParameterLiveSnap* in, QuantapDSPParameterLiveSnap* out) {
    *out = *in;
    out->phase = phase;
    clampLiveSnap(out);
}

void applySoloDelta(int on, const QuantapDSPParameterLiveSnap* in, QuantapDSPParameterLiveSnap* out) {
    *out = *in;
    const int l = soloClampMultiplier(in->multiplier, in->multiplierMode);
    out->solo = quantap_dsp_clamp_solo_delta(on, out->phase, out->convolve, l);
}

void applyConvolve(int32_t convolve, const QuantapDSPParameterLiveSnap* in, QuantapDSPParameterLiveSnap* out) {
    *out = *in;
    out->convolve = convolve;
    clampLiveSnap(out);
}

void enablingSoloDelta(const QuantapDSPParameterLiveSnap* in, QuantapDSPParameterLiveSnap* out) {
    const int l = soloClampMultiplier(in->multiplier, in->multiplierMode);
    if (quantap_dsp_shows_solo_delta(in->convolve, in->phase, l) != 0) {
        *out = *in;
    } else {
        applyPhase(quantapDSPPhaseHybridTransient, in, out);
    }
    applySoloDelta(1, out, out);
}

int parametersMatchLivePreset(
    const QuantapDSPPersistedParameters* live, const QuantapDSPPersistedParameters* applied) {
    if (applied->upsampleMultiplierModeValue == quantapDSPMultiplierModeTimes1) {
        return live->isUpsamplingEnabledFlag == applied->isUpsamplingEnabledFlag &&
                       live->upsampleMultiplierModeValue == quantapDSPMultiplierModeTimes1
                   ? 1
                   : 0;
    }
    return live->isUpsamplingEnabledFlag == applied->isUpsamplingEnabledFlag &&
                   live->upsampleMultiplierModeValue == applied->upsampleMultiplierModeValue &&
                   live->upsampleFilterLengthValue == applied->upsampleFilterLengthValue &&
                   live->dspPhaseValue == applied->dspPhaseValue &&
                   live->dspPassbandValue == applied->dspPassbandValue &&
                   live->dspAllowImagingFlag == applied->dspAllowImagingFlag &&
                   live->prototypeValue == applied->prototypeValue &&
                   live->phaseMathValue == applied->phaseMathValue &&
                   live->hybridSplitValue == applied->hybridSplitValue &&
                   live->convolveValue == applied->convolveValue
               ? 1
               : 0;
}

} // namespace

int32_t quantap_dsp_parameter_compatible_applies(
    int32_t kind, int32_t phase, int32_t convolve, int32_t multiplier) {
    switch (kind) {
    case quantapDSPParameterKindPassband:
    case quantapDSPParameterKindAllowImaging:
        return quantap_dsp_passband_applies(phase, convolve, multiplier) != 0 ? 1 : 0;
    case quantapDSPParameterKindPrototype:
        return quantap_dsp_prototype_applies(phase, convolve, multiplier) != 0 ? 1 : 0;
    case quantapDSPParameterKindPhaseMath:
        return quantap_dsp_phase_math_applies(phase, convolve, multiplier) != 0 ? 1 : 0;
    case quantapDSPParameterKindHybridSplit:
        return quantap_dsp_split_applies(phase, convolve, multiplier) != 0 ? 1 : 0;
    default:
        return 1;
    }
}

int32_t quantap_dsp_parameter_log_line(
    int32_t kind, const QuantapDSPParameterSampleWork* work, char* buf, int32_t cap) {
    if (work == nullptr || buf == nullptr || cap <= 0) {
        return 0;
    }
    QuantapDSPParameterPresentation paint = {};
    const char* label = nullptr;
    int32_t flagOn = 0;
    int32_t taps = 0;
    switch (kind) {
    case quantapDSPParameterKindFilterLength:
        taps = work->nextTaps;
        break;
    case quantapDSPParameterKindPassband:
        quantap_dsp_passband_presentation(work->nextPassband, &paint);
        label = paint.shortLabelBuf;
        break;
    case quantapDSPParameterKindAllowImaging:
        flagOn = work->nextImaging;
        break;
    case quantapDSPParameterKindSoloDelta:
        flagOn = work->nextSolo;
        break;
    case quantapDSPParameterKindPhase:
        quantap_dsp_phase_presentation(work->nextPhase, &paint);
        label = paint.shortLabelBuf;
        break;
    case quantapDSPParameterKindPrototype:
        quantap_dsp_prototype_presentation(work->nextPrototype, &paint);
        label = paint.shortLabelBuf;
        break;
    case quantapDSPParameterKindPhaseMath:
        quantap_dsp_phase_math_presentation(work->nextPhaseMath, &paint);
        label = paint.shortLabelBuf;
        break;
    case quantapDSPParameterKindHybridSplit:
        quantap_dsp_hybrid_split_presentation(work->nextHybridSplit, &paint);
        label = paint.shortLabelBuf;
        break;
    case quantapDSPParameterKindConvolve:
        quantap_dsp_convolve_presentation(work->nextConvolve, &paint);
        label = paint.shortLabelBuf;
        break;
    default:
        return 0;
    }
    return quantap_dsp_parameter_log_format(kind, taps, flagOn, label, buf, cap);
}

namespace {

void applyParameterSoloGuide(
    QuantapDSPParameterSampleWork* work,
    const QuantapDSPParameterLiveSnap& live,
    QuantapDSPParameterLiveSnap& next) {
    work->wantOn = work->stage.hasWantOn != 0 && work->stage.wantOn != 0 ? 1 : 0;
    if (work->wantOn != 0) {
        enablingSoloDelta(&live, &next);
        work->stage.hasPhase = 1;
        work->stage.phase = next.phase;
        work->stage.hasConvolve = 1;
        work->stage.convolve = next.convolve;
        work->stage.hasSolo = 1;
        work->stage.solo = next.solo;
        work->nextPhase = next.phase;
        work->nextConvolve = next.convolve;
        work->nextSolo = next.solo;
        work->phaseChanged =
            next.phase != live.phase || next.convolve != live.convolve ? 1 : 0;
    } else {
        applySoloDelta(0, &live, &next);
        work->nextPhase = live.phase;
        work->nextConvolve = live.convolve;
        work->nextSolo = next.solo;
        work->phaseChanged = 0;
    }
}

void finalizeParameterSamplePolicyFlags(QuantapDSPParameterSampleWork* work, int32_t kind) {
    const int32_t preview = work->isPreview != 0 ? 1 : 0;
    const int isFilter = kind == quantapDSPParameterKindFilterLength ? 1 : 0;
    const int isSolo = kind == quantapDSPParameterKindSoloDelta ? 1 : 0;
    const int isSplit = kind == quantapDSPParameterKindHybridSplit ? 1 : 0;
    work->writesPrefsEarly = (isFilter == 0 && preview == 0) ? 1 : 0;
    work->publishesDelay = (isSolo == 0 && isSplit == 0) ? 1 : 0;
    work->syncsAB = isSolo == 0 ? 1 : 0;
    work->writesPrefsLate = (work->syncsAB != 0 && preview == 0 && isFilter != 0) ? 1 : 0;
    (void)quantap_dsp_parameter_log_line(
        kind, work, work->logLine, static_cast<int32_t>(sizeof(work->logLine)));
    if (work->syncsAB != 0 && preview == 0) {
        quantap::sourcesink::logSourceToSinkSettingsCaptureSkip("parameter-reconfig", kind);
    }
}

} // namespace

void quantap_dsp_parameter_sample_policy_fill(QuantapDSPParameterSampleWork* work) {
    if (work == nullptr) {
        return;
    }
    const int32_t kind = work->kind;
    const QuantapDSPParameterLiveSnap& live = work->live;
    work->applies = quantap_dsp_parameter_compatible_applies(
        kind, live.phase, live.convolve, live.multiplier);
    work->changed = 0;
    work->wantOn = 0;
    work->phaseChanged = 0;
    work->writesPrefsEarly = 0;
    work->writesPrefsLate = 0;
    work->publishesDelay = 0;
    work->syncsAB = 0;
    work->logLine[0] = '\0';
    QuantapDSPParameterLiveSnap next = live;
    switch (kind) {
    case quantapDSPParameterKindFilterLength: {
        const int taps = quantap_dsp_sinc_tap_length_clamp(work->stage.taps);
        work->nextTaps = taps;
        work->changed = live.filterLength != taps ? 1 : 0;
        break;
    }
    case quantapDSPParameterKindPassband:
        if (work->stage.hasPassband != 0) {
            work->nextPassband = work->stage.passband;
            work->changed = live.passband != work->stage.passband ? 1 : 0;
        }
        break;
    case quantapDSPParameterKindAllowImaging:
        if (work->stage.hasImaging != 0) {
            work->nextImaging = work->stage.imaging;
            work->changed = (live.imaging != 0) != (work->stage.imaging != 0) ? 1 : 0;
        }
        break;
    case quantapDSPParameterKindSoloDelta:
        if (work->stage.hasSolo != 0) {
            applySoloDelta(work->stage.solo, &live, &next);
            work->nextSolo = next.solo;
            work->changed = (live.solo != 0) != (next.solo != 0) ? 1 : 0;
        }
        break;
    case quantapDSPParameterKindPhase: {
        const int32_t phase =
            work->stage.hasPhase != 0 ? work->stage.phase : live.phase;
        applyPhase(phase, &live, &next);
        work->nextPhase = next.phase;
        work->nextConvolve = next.convolve;
        work->nextSolo = next.solo;
        work->changed =
            next.phase != live.phase || next.convolve != live.convolve ||
                    (live.solo != 0) != (next.solo != 0)
                ? 1
                : 0;
        break;
    }
    case quantapDSPParameterKindPrototype:
        if (work->stage.hasPrototype != 0) {
            work->nextPrototype = work->stage.prototype;
            work->changed = live.prototype != work->stage.prototype ? 1 : 0;
        }
        break;
    case quantapDSPParameterKindPhaseMath:
        if (work->stage.hasPhaseMath != 0) {
            work->nextPhaseMath = work->stage.phaseMath;
            work->changed = live.phaseMath != work->stage.phaseMath ? 1 : 0;
        }
        break;
    case quantapDSPParameterKindHybridSplit:
        if (work->stage.hasHybridSplit != 0) {
            work->nextHybridSplit = work->stage.hybridSplit;
            work->changed = live.hybridSplit != work->stage.hybridSplit ? 1 : 0;
        }
        break;
    case quantapDSPParameterKindConvolve: {
        const int32_t conv =
            work->stage.hasConvolve != 0 ? work->stage.convolve : live.convolve;
        applyConvolve(conv, &live, &next);
        work->nextConvolve = next.convolve;
        work->nextSolo = next.solo;
        work->changed =
            next.convolve != live.convolve || (live.solo != 0) != (next.solo != 0) ? 1 : 0;
        break;
    }
    case quantapDSPParameterKindSoloGuide:
        applyParameterSoloGuide(work, live, next);
        return;
    default:
        return;
    }
    if (work->applies == 0 || work->changed == 0) {
        return;
    }
    finalizeParameterSamplePolicyFlags(work, kind);
}

extern "C" void quantap_dsp_user_config_decide(
    const QuantapDSPUserConfigSamplePolicyIn* in,
    QuantapDSPUserConfigPlanOut* out) {
    if (out == nullptr) {
        return;
    }
    *out = {};
    if (in == nullptr || in->hasPreset == 0) {
        out->matches = 1;
        return;
    }
    QuantapDSPPersistedParameters next = in->liveParameters;
    next.isUpsamplingEnabledFlag = in->preset.configOn != 0 ? 1 : 0;
    next.upsampleMultiplierModeValue = clampPresetMode(in->preset.mode);
    next.upsampleFilterLengthValue = quantap_dsp_sinc_tap_length_clamp(in->preset.taps);
    next.dspPhaseValue = in->preset.phase;
    next.dspPassbandValue = in->preset.passband;
    next.dspAllowImagingFlag = in->preset.imaging != 0 ? 1 : 0;
    next.prototypeValue = in->preset.prototype;
    next.phaseMathValue = in->preset.phaseMath;
    next.hybridSplitValue = in->preset.hybridSplit;
    const int32_t conv = quantap_dsp_clamp_convolve(in->preset.convolve, in->preset.phase);
    next.convolveValue = conv;
    const int l = soloClampMultiplier(in->liveMultiplier, next.upsampleMultiplierModeValue);
    next.dspSoloDeltaFlag = quantap_dsp_clamp_solo_delta(
        in->liveParameters.dspSoloDeltaFlag, next.dspPhaseValue, conv, l);
    out->nextParameters = next;
    out->matches = parametersMatchLivePreset(&in->liveParameters, &next);
    if (out->matches != 0) {
        return;
    }
    out->configOn = next.isUpsamplingEnabledFlag;
    out->wantOn = next.isUpsamplingEnabledFlag;
    out->enableChanged = next.isUpsamplingEnabledFlag != (in->sessionOn != 0 ? 1 : 0) ? 1 : 0;
    out->isPreview = in->isPreview != 0 ? 1 : 0;
    out->rebuilds = (out->enableChanged == 0 && out->isPreview == 0) ? 1 : 0;
    if (in->configName != nullptr && in->configName[0] != '\0') {
        (void)quantap_dsp_user_config_preset_log_format(
            in->configName, out->logLine, static_cast<int32_t>(sizeof(out->logLine)));
    }
}

extern "C" void quantap_dsp_multiplier_mode_decide(
    const QuantapDSPMultiplierModeSamplePolicyIn* in,
    QuantapDSPMultiplierModePlanOut* out) {
    if (out == nullptr) {
        return;
    }
    *out = {};
    if (in == nullptr) {
        out->noop = 1;
        return;
    }
    QuantapDSPMultiplierModeSamplePolicyOut policy = {};
    quantap_dsp_multiplier_mode_sample_policy_fill(in, &policy);
    out->clamped = policy.clamped;
    if (policy.changed == 0) {
        out->noop = 1;
        return;
    }
    out->writePrefs = policy.isPreview == 0 ? 1 : 0;
    if (policy.isPreview == 0) {
        quantap::sourcesink::logSourceToSinkSettingsCaptureSkip("packed-rebuild", policy.clamped);
    }
}

namespace {

int designL(int32_t mode) {
    return mode == quantapDSPMultiplierModeAuto ? 4 : static_cast<int>(mode);
}

int32_t parseOrSeed(const char* raw, int32_t (*parse)(const char*), int32_t seed) {
    if (raw == nullptr) return seed;
    const int32_t code = parse(raw);
    return code < 0 ? seed : code;
}

} // namespace

extern "C" void quantap_dsp_persisted_settings_restore(
    int32_t hasEnabled,
    int32_t enabled,
    int32_t hasMode,
    int32_t mode,
    int32_t hasTaps,
    int32_t taps,
    const char* phaseRaw,
    const char* passbandRaw,
    int32_t hasImaging,
    int32_t imaging,
    int32_t hasSolo,
    int32_t solo,
    const char* prototypeRaw,
    const char* phaseMathRaw,
    const char* hybridSplitRaw,
    const char* convolveRaw,
    QuantapDSPPersistedParameters* out) {
    if (out == nullptr) return;
    const int32_t seedPhase = quantapDSPPhaseHybridTransient;
    const int32_t phase = parseOrSeed(phaseRaw, quantap_dsp_phase_parse, seedPhase);
    const int32_t seedConvolve = quantapDSPConvolveSpectralMix;
    const int32_t parsedConvolve = parseOrSeed(convolveRaw, quantap_dsp_convolve_parse, seedConvolve);
    const int32_t convolve = quantap_dsp_clamp_convolve(parsedConvolve, phase);
    const int32_t storedMode = hasMode != 0 ? mode : quantapDSPMultiplierModeAuto;
    const int32_t clampedMode = clampPresetMode(storedMode);
    const int32_t storedTaps = hasTaps != 0 ? taps : quantap_dsp_sinc_tap_length_default();
    const int32_t wantSolo = hasSolo != 0 ? solo : 0;
    out->isUpsamplingEnabledFlag = (hasEnabled != 0 ? enabled : 0) != 0 ? 1 : 0;
    out->upsampleMultiplierModeValue = clampedMode;
    out->upsampleFilterLengthValue = quantap_dsp_sinc_tap_length_clamp(storedTaps);
    out->dspPhaseValue = phase;
    out->dspPassbandValue = parseOrSeed(passbandRaw, quantap_dsp_passband_parse, quantapDSPPassbandBrickWall);
    out->dspAllowImagingFlag = (hasImaging != 0 ? imaging : 0) != 0 ? 1 : 0;
    out->dspSoloDeltaFlag = quantap_dsp_clamp_solo_delta(
        wantSolo, phase, convolve, designL(clampedMode));
    out->dspDitherValue = quantapDSPDitherHPTPDFShaped;
    out->prototypeValue = parseOrSeed(prototypeRaw, quantap_dsp_prototype_parse, quantapDSPPrototypeKaiser);
    out->phaseMathValue = parseOrSeed(phaseMathRaw, quantap_dsp_phase_math_parse, quantapDSPPhaseMathSoxLerp);
    out->hybridSplitValue = parseOrSeed(hybridSplitRaw, quantap_dsp_hybrid_split_parse, quantapDSPHybridSplitHPSS);
    out->convolveValue = convolve;
}

extern "C" {

int quantap_dsp_off_restamp_pipe_ready_off_play_usb_sets(void) { return 1; }

int quantap_dsp_off_restamp_rebuild_usb_sets(int mixLiveAtTarget, int afterOffProgram) {
    if (afterOffProgram != 0) return 0;
    return mixLiveAtTarget != 0 ? 0 : 1;
}

int quantap_dsp_off_restamp_usb_sets_per_off_toggle(int mixLiveAfterPipeReadyOff) {
    return quantap_dsp_off_restamp_pipe_ready_off_play_usb_sets() +
           quantap_dsp_off_restamp_rebuild_usb_sets(mixLiveAfterPipeReadyOff, 1);
}

int quantap_remote_profile_dsp_intent_resolve(
    int profileEnabled, int allowed, int sessionOn, int* outShowProfileNotice) {
    if (outShowProfileNotice) *outShowProfileNotice = 0;
    const int wantOn = (profileEnabled != 0 && allowed != 0) ? 1 : 0;
    if (wantOn != 0) {
        return sessionOn != 0 ? quantapRemoteProfileDSPIntentKeep : quantapRemoteProfileDSPIntentOn;
    }
    if (sessionOn != 0) {
        if (outShowProfileNotice) *outShowProfileNotice = 1;
        return quantapRemoteProfileDSPIntentOff;
    }
    return quantapRemoteProfileDSPIntentKeep;
}

int quantap_dsp_intent_persisted_want_on(
    int userChoseOff, int hasGlobal, int global, int hasUID, int uidEnabled) {
    if (userChoseOff != 0) return 0;
    if (hasGlobal != 0 && global == 0) return 0;
    if (hasUID != 0) return uidEnabled != 0 ? 1 : 0;
    if (hasGlobal != 0) return global != 0 ? 1 : 0;
    return 0;
}

int quantap_dsp_intent_uid_needs_heal(
    int userChoseOff, int globalOff, int hasUID, int uidEnabled) {
    return ((userChoseOff != 0 || globalOff != 0) && hasUID != 0 && uidEnabled != 0) ? 1 : 0;
}

int quantap_dsp_intent_ready_mirrors_match(
    int sessionOn, int pipeModeReady, int pipeModeDSPOnReady) {
    if (pipeModeReady == 0) return 1;
    return ((sessionOn != 0) == (pipeModeDSPOnReady != 0)) ? 1 : 0;
}

} // extern "C"

namespace {

int nameDiffers(const char* stored, const char* expected) {
    if (stored == nullptr || expected == nullptr) {
        return 1;
    }
    return std::strcmp(stored, expected) != 0 ? 1 : 0;
}

const char* rawOrNull(int32_t has, const char* buf) {
    if (has == 0 || buf == nullptr || buf[0] == '\0') {
        return nullptr;
    }
    return buf;
}

} // namespace

void quantap_dsp_restore_rewrite_flags_fill(
    const QuantapDSPPersistedParameters* restored,
    int32_t hasStoredTaps,
    int32_t storedTaps,
    int32_t hasStoredMode,
    int32_t storedMode,
    const char* storedDither,
    const char* storedConvolve,
    int32_t hasStoredSolo,
    int32_t storedSolo,
    int32_t hasStoredCeiling,
    double storedCeiling,
    QuantapDSPRestorePlanOut* plan) {
    if (plan == nullptr) {
        return;
    }
    plan->rewriteDither = 0;
    plan->ditherPersistBuf[0] = '\0';
    plan->rewriteTaps = 0;
    plan->rewriteMode = 0;
    plan->rewriteConvolve = 0;
    plan->convolvePersistBuf[0] = '\0';
    plan->rewriteSolo = 0;
    plan->rewriteCeiling = 0;
    if (restored == nullptr) {
        return;
    }
    QuantapDSPParameterPresentation ditherPaint = {};
    quantap_dsp_dither_presentation(quantapDSPDitherHPTPDFShaped, &ditherPaint);
    plan->rewriteDither = nameDiffers(storedDither, ditherPaint.persistBuf);
    if (plan->rewriteDither != 0) {
        copyCStr(plan->ditherPersistBuf, ditherPaint.persistBuf);
    }
    plan->rewriteTaps =
        hasStoredTaps == 0 || storedTaps != restored->upsampleFilterLengthValue ? 1 : 0;
    plan->rewriteMode =
        hasStoredMode != 0 &&
                clampPresetMode(storedMode) != restored->upsampleMultiplierModeValue
            ? 1
            : 0;
    QuantapDSPParameterPresentation convolvePaint = {};
    quantap_dsp_convolve_presentation(restored->convolveValue, &convolvePaint);
    plan->rewriteConvolve = nameDiffers(storedConvolve, convolvePaint.persistBuf);
    if (plan->rewriteConvolve != 0) {
        copyCStr(plan->convolvePersistBuf, convolvePaint.persistBuf);
    }
    if (hasStoredSolo == 0) {
        plan->rewriteSolo = 1;
    } else {
        const int stored = storedSolo != 0 ? 1 : 0;
        const int restoredSoloFlag = restored->dspSoloDeltaFlag != 0 ? 1 : 0;
        plan->rewriteSolo = stored != restoredSoloFlag ? 1 : 0;
    }
    if (hasStoredCeiling == 0) {
        plan->rewriteCeiling = 1;
    } else {
        const double applied =
            quantap_dsp_limit_ceiling_db(quantap_dsp_limit_ceiling_clamp(storedCeiling));
        plan->rewriteCeiling = storedCeiling != applied ? 1 : 0;
    }
}

extern "C" void quantap_dsp_restore_decide(
    const QuantapDSPRestoreSamplePolicyIn* in, QuantapDSPRestorePlanOut* out) {
    if (out == nullptr) {
        return;
    }
    *out = {};
    if (in == nullptr) {
        out->noop = 1;
        return;
    }
    QuantapDSPPersistedParameters restored = {};
    quantap_dsp_persisted_settings_restore(
        in->hasEnabled,
        in->enabled,
        in->hasMode,
        in->mode,
        in->hasTaps,
        in->taps,
        rawOrNull(in->hasPhaseRaw, in->phaseRaw),
        rawOrNull(in->hasPassbandRaw, in->passbandRaw),
        in->hasImaging,
        in->imaging,
        in->hasSolo,
        in->solo,
        rawOrNull(in->hasPrototypeRaw, in->prototypeRaw),
        rawOrNull(in->hasPhaseMathRaw, in->phaseMathRaw),
        rawOrNull(in->hasHybridSplitRaw, in->hybridSplitRaw),
        rawOrNull(in->hasConvolveRaw, in->convolveRaw),
        &restored);
    out->restoredParameters = restored;
    out->hasStoredCeiling = in->hasStoredCeiling;
    out->storedCeilingDb = in->hasStoredCeiling != 0 ? in->storedCeiling : 0;
    const int32_t sessionOn = restored.isUpsamplingEnabledFlag != 0 ? 1 : 0;
    out->userChoseOff = sessionOn != 0 ? 0 : 1;
    out->pipeDSPOn = sessionOn;
    out->allowOversampled = sessionOn;
    out->isPreview = in->isPreview != 0 ? 1 : 0;
    if (out->userChoseOff != 0 && in->usesLocalDAC != 0 && out->isPreview == 0) {
        out->healPersist =
            quantap_dsp_intent_uid_needs_heal(1, 1, in->hasUIDEnabled, in->uidEnabled);
    }
    quantap_dsp_restore_rewrite_flags_fill(
        &restored,
        in->hasTaps,
        in->taps,
        in->hasMode,
        in->mode,
        rawOrNull(in->hasStoredDither, in->storedDither),
        rawOrNull(in->hasStoredConvolve, in->storedConvolve),
        in->hasStoredSolo,
        in->storedSolo,
        in->hasStoredCeiling,
        in->storedCeiling,
        out);
}
