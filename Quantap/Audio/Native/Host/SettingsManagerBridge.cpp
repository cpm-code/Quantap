#include "SettingsManagerBridge.h"
#include "MusicRateSeedBridge.h"
#include "MixPlaybackBridge.h"
#include "PresentationTable.hpp"
#include "TextOps.hpp"
#include <cstring>
#include <string>
#include <cstddef>

namespace {

int scopesForAction(int action) {
    switch (action) {
    case quantapSettingsManagerActionResetListeningDefaults:
        return quantapSettingsManagerStorageListeningReset;
    case quantapSettingsManagerActionForgetLocalDAC:
        return quantapSettingsManagerStorageLocalDACForgetOne;
    case quantapSettingsManagerActionForgetAllLocalDACs:
        return quantapSettingsManagerStorageLocalDACForgetAll;
    case quantapSettingsManagerActionForgetRemoteRenderer:
        return quantapSettingsManagerStorageRemoteForgetOne;
    case quantapSettingsManagerActionForgetAllRemoteRenderers:
        return quantapSettingsManagerStorageRemoteForgetAll;
    case quantapSettingsManagerActionClearTrackSampleRateHistory:
        return quantapSettingsManagerStorageTrackRateClearAll;
    case quantapSettingsManagerActionClearCurrentTrackSampleRate:
        return quantapSettingsManagerStorageTrackRateRemoveOne;
    default:
        return 0;
    }
}

} // namespace

extern "C" {

int quantap_settings_manager_action_count(void) {
    return quantapSettingsManagerActionCount;
}

int quantap_settings_manager_action_valid(int action) {
    return ((action >= 0 && action < quantapSettingsManagerActionCount) ? 1 : 0);
}

int quantap_settings_manager_may_apply(
    int action, int hasUID, int hasProfileKey, int hasTrackIdentity) {
    if (!quantap_settings_manager_action_valid(action)) {
        return 0;
    }
    switch (action) {
    case quantapSettingsManagerActionForgetLocalDAC:
        return ((hasUID != 0) ? 1 : 0);
    case quantapSettingsManagerActionForgetRemoteRenderer:
        return ((hasProfileKey != 0) ? 1 : 0);
    case quantapSettingsManagerActionClearCurrentTrackSampleRate:
        return ((hasTrackIdentity != 0) ? 1 : 0);
    default:
        return 1;
    }
}

int quantap_settings_manager_storage_scopes(int action) {
    if (!quantap_settings_manager_action_valid(action)) {
        return 0;
    }
    return scopesForAction(action);
}

int quantap_settings_manager_session_effects(int action, int hasTrackIdentity) {
    if (!quantap_settings_manager_action_valid(action)) {
        return 0;
    }
    int effects = 0;
    switch (action) {
    case quantapSettingsManagerActionResetListeningDefaults:
        effects |= quantapSettingsManagerSessionReloadListeningDefaults;
        break;
    case quantapSettingsManagerActionForgetRemoteRenderer:
    case quantapSettingsManagerActionForgetAllRemoteRenderers:
        effects |= quantapSettingsManagerSessionLoadRendererProfiles;
        break;
    case quantapSettingsManagerActionClearTrackSampleRateHistory:
        effects |= quantapSettingsManagerSessionClearGridHuntPendingLock;
        break;
    case quantapSettingsManagerActionClearCurrentTrackSampleRate:
        if (hasTrackIdentity != 0) {
            effects |= quantapSettingsManagerSessionClearGridHuntPendingLock;
        }
        break;
    default:
        break;
    }
    return effects;
}

void quantap_settings_manager_plan(
    int action,
    int hasUID,
    int hasProfileKey,
    int hasTrackIdentity,
    QuantapSettingsManagerPlan* out) {
    if (out == nullptr) {
        return;
    }
    out->mayApply = quantap_settings_manager_may_apply(
        action, hasUID, hasProfileKey, hasTrackIdentity);
    out->storageScopes = out->mayApply != 0 ? quantap_settings_manager_storage_scopes(action) : 0;
    out->sessionEffects =
        quantap_settings_manager_session_effects(action, hasTrackIdentity);
}

} // extern "C"

extern "C" {

int quantap_music_soft_ride_leave_preferred_hz(
    int hasFileHz, double fileHz,
    int hasParkHz, double parkHz,
    int historyEnabled,
    int hasIdentity,
    int hasLookupHz, double lookupHz,
    double* outHz) {
    if (outHz == nullptr) return 0;
    double walk = 0.0;
    if (quantap_music_file_play_seed_hz(hasFileHz, fileHz, &walk) != 0) {
        *outHz = walk;
        return 1;
    }
    if (quantap_music_trusted_walk_seed_hz(hasParkHz, parkHz, &walk) != 0) {
        *outHz = walk;
        return 1;
    }
    if (historyEnabled == 0 || hasIdentity == 0) return 0;
    if (quantap_music_trusted_walk_seed_hz(hasLookupHz, lookupHz, &walk) != 0) {
        *outHz = walk;
        return 1;
    }
    return 0;
}

int quantap_music_soft_keep_stash_park_seed_hz(
    int hasNotifySeedHz, double notifySeedHz,
    double lockedHz,
    int hasFileHz, double fileHz,
    double* outHz) {
    if (outHz == nullptr) return 0;
    double locked = 0.0;
    if (quantap_music_file_play_seed_hz(1, lockedHz, &locked) == 0) return 0;
    double file = 0.0;
    if (quantap_music_file_play_seed_hz(hasFileHz, fileHz, &file) != 0 &&
        quantap_hal_rate_matches(file, locked) == 0) {
        *outHz = file;
        return 1;
    }
    double seed = 0.0;
    if (quantap_music_trusted_walk_seed_hz(hasNotifySeedHz, notifySeedHz, &seed) != 0 &&
        quantap_hal_rate_matches(seed, locked) == 0) {
        *outHz = seed;
        return 1;
    }
    return 0;
}

} // extern "C"

namespace {

constexpr const char* kNeverClear[] = {
    "quantap.processTap.uuid",
    "quantap.processTap.aggregateUID",
    "upnp.server.uuid",
    "upnp.renderer.uuid",
};

constexpr const char* kListening[] = {
    "outputVolume",
    "outputVolumeMode",
    "outputVolumeSafetyPercent",
    "outputBalance",
    "unitVolumeDACBump",
    "lastMusicSampleRate",
    "lastMusicBitDepth",
    "useTrackSampleRateHistory",
    "useAlbumBadgeHuntHint",
    "gridHuntOrderPreset",
    "gridHuntOrderCustom",
    "ioprocAllowances",
    "always24BitPipe",
    "always32BitPipe",
    "dspOutputBits",
    "dspLimitCeilingDb",
    "dspISPHeadroom",
    "dspLoudnessEnabled",
    "dspLoudnessRefDb",
    "dspLoudnessStrength",
    "dacPhysicalBits",
    "httpStreamBody",
    "httpWavUnknownLength",
    "tapIOBufferDoublePeriod",
    "useAudioWorkgroup",
    "removeFade",
    "outputFadeInMs",
    "outputFadeOutMs",
    "allowLossyIntro",
    "tapPCMTraceEnabled",
    "tapPackTraceEnabled",
    "keepDigTracesWhileLive",
    "quantapLogAmount",
    "quantapLogComponents",
    "hiddenStageMeters",
    "collapsedHopCards",
    "spectrumEnable",
    "spectrumWindow",
    "spectrumSlope",
    "spectrumSmoothing",
    "spectrumAveraging",
    "spectrumChannel",
    "spectrumSecondary",
    "spectrumMetering",
    "spectrumPlotFloor",
    "spectrumZoom",
    "spectrumZoomLoHz",
    "spectrumZoomHiHz",
    "spectrumLegendHidden",
    "spectrumDeltaLegendHidden",
    "spectrumDeltaA",
    "spectrumDeltaB",
    "dspPhase",
    "dspPassband",
    "dspAllowImaging",
    "dspSoloDelta",
    "dspDither",
    "dspPrototype",
    "dspPhaseMath",
    "dspHybridSplit",
    "dspConvolve",
    "upsampleFilterLength",
    "isUpsamplingEnabled",
    "upsampleMultiplierMode",
    "dspUserConfigs",
    "dspToneCurve",
    "dspToneUserConfigs",
    "lanMonitorEnabled",
    "lanAdapterBSDName",
    "bitExactWAVDirectory",
    "bitExactLastWAVPath",
    "dashboardPanelOrder",
    "activeOutputProfileByEndpoint",
    "replayGainMode",
    "replayGainPreventClipping",
    "dsdPCMLowPass",
    "dsdPCMGain",
    "dsdPCMFilterPhase",
    "quantap.inputSource",
    "displayPaintRate",
    "quantap.peqLiveSpectrum",
    "quantap.peqLiveSpectrumOpacity",
    "quantap.crossfeedLastPreset",
    "diagnosticsTimingGridHeight",
};

constexpr const char* kRetiredListening[] = {
    "srcClearOutWindows",
    "audioPathRealtimeEnabled",
    "gaplessSameRateLenientGrid",
    "gridHuntPostCadenceSettleSamples",
    "gridHuntPostCadenceSettleSamples.44100",
    "gridHuntPostCadenceSettleSamples.48000",
    "gridHuntPostCadenceSettleSamples.88200",
    "gridHuntPostCadenceSettleSamples.96000",
    "gridHuntPostCadenceSettleSamples.176400",
    "gridHuntPostCadenceSettleSamples.192000",
    "dashboardPanelExpanded.diagDSP",
    "dashboardPanelExpanded.diagSpectrum",
    "outputVolumeAllowAboveSafety",
    "spectrumComparePair",
    "spectrumTruePeak",
    "spectrumUnderlay",
    "spectrumHopSource",
};

constexpr const char* kDashboardExpanded[] = {
    "dashboardPanelExpanded.dsp",
    "dashboardPanelExpanded.abCompare",
    "dashboardPanelExpanded.interpolator",
    "dashboardPanelExpanded.tone",
    "dashboardPanelExpanded.loudness",
    "dashboardPanelExpanded.dspOutput",
    "dashboardPanelExpanded.crossfeed",
    "dashboardPanelExpanded.profiles",
    "dashboardPanelExpanded.outputs",
    "dashboardPanelExpanded.remoteRenderers",
    "dashboardPanelExpanded.outputsDoP",
    "dashboardPanelExpanded.outputsSync",
    "dashboardPanelExpanded.diagnostics",
    "dashboardPanelExpanded.tapProbe",
    "dashboardPanelExpanded.diagCapture",
    "dashboardPanelExpanded.diagChrome",
    "dashboardPanelExpanded.diagBitExact",
    "dashboardPanelExpanded.diagTrace",
    "dashboardPanelExpanded.diagLogging",
    "dashboardPanelExpanded.analyser",
    "dashboardPanelExpanded.analyserCompare",
};

constexpr const char* kLocalDACForgetAll[] = {
    "localDACEndpointByUID",
    "outputVolumeModeByUID",
    "selectedMonitorUID",
    "ignoredUnknownDACUSBWarningUIDs",
    "unknownDACUSBQuietStartUIDs",
    "unknownDACUSBWarningAckedUIDs",
};

constexpr const char* kRemoteForgetAll[] = {
    "rendererProfiles",
    "lastLANProfileKey",
};

constexpr const char* kNamedKeys[] = {
    "localDACEndpointByUID",
    "outputVolumeModeByUID",
    "selectedMonitorUID",
    "ignoredUnknownDACUSBWarningUIDs",
    "unknownDACUSBQuietStartUIDs",
    "unknownDACUSBWarningAckedUIDs",
    "rendererProfiles",
    "lastLANProfileKey",
};

template <std::size_t N>
int32_t tableCount(const char* const (&)[N]) {
    return int32_t(N);
}

const char* const* keysForCatalog(int32_t catalog, int32_t* count) {
    switch (catalog) {
    case quantapSettingsManagerKeysNeverClear:
        *count = tableCount(kNeverClear);
        return kNeverClear;
    case quantapSettingsManagerKeysListening:
        *count = tableCount(kListening);
        return kListening;
    case quantapSettingsManagerKeysRetiredListening:
        *count = tableCount(kRetiredListening);
        return kRetiredListening;
    case quantapSettingsManagerKeysDashboardExpanded:
        *count = tableCount(kDashboardExpanded);
        return kDashboardExpanded;
    case quantapSettingsManagerKeysLocalDACForgetAll:
        *count = tableCount(kLocalDACForgetAll);
        return kLocalDACForgetAll;
    case quantapSettingsManagerKeysRemoteForgetAll:
        *count = tableCount(kRemoteForgetAll);
        return kRemoteForgetAll;
    default:
        *count = 0;
        return nullptr;
    }
}

int32_t pushOp(
    QuantapSettingsManagerPrefOp* out, int32_t cap, int32_t n, int32_t kind, int32_t payload) {
    if (out == nullptr || n >= cap) {
        return n;
    }
    out[n].kind = kind;
    out[n].catalogOrKey = payload;
    return n + 1;
}

} // namespace

extern "C" {

int32_t quantap_settings_manager_copy_keys(
    int32_t catalog, char* buf, int32_t keyCap, int32_t keyLen) {
    int32_t count = 0;
    const char* const* keys = keysForCatalog(catalog, &count);
    if (buf == nullptr || keyCap <= 0 || keyLen <= 1 || keys == nullptr) {
        return 0;
    }
    const int32_t written = count < keyCap ? count : keyCap;
    for (int32_t i = 0; i < written; ++i) {
        presentationCopy(buf + std::size_t(i) * std::size_t(keyLen), std::size_t(keyLen), keys[i]);
    }
    return written;
}

void quantap_settings_manager_named_key(int32_t code, char* buf, int32_t cap) {
    if (buf == nullptr || cap <= 0) return;
    const int32_t n = tableCount(kNamedKeys);
    const char* text = (code >= 0 && code < n) ? kNamedKeys[code] : "";
    presentationCopy(buf, std::size_t(cap), text);
}

void quantap_settings_manager_action_title(int32_t action, char* buf, int32_t cap) {
    if (buf == nullptr || cap <= 0) return;
    const char* text = "";
    switch (action) {
    case quantapSettingsManagerActionResetListeningDefaults:
        text = "Reset to defaults";
        break;
    case quantapSettingsManagerActionForgetLocalDAC:
        text = "Forget this DAC";
        break;
    case quantapSettingsManagerActionForgetAllLocalDACs:
        text = "Forget all DACs";
        break;
    case quantapSettingsManagerActionForgetRemoteRenderer:
        text = "Forget this remote";
        break;
    case quantapSettingsManagerActionForgetAllRemoteRenderers:
        text = "Forget all remotes";
        break;
    case quantapSettingsManagerActionClearTrackSampleRateHistory:
        text = "Clear track sample-rate history";
        break;
    case quantapSettingsManagerActionClearCurrentTrackSampleRate:
        text = "Forget this track's sample rate";
        break;
    default:
        break;
    }
    presentationCopy(buf, std::size_t(cap), text);
}

void quantap_settings_manager_action_help(int32_t action, char* buf, int32_t cap) {
    if (buf == nullptr || cap <= 0) return;
    const char* text = "";
    switch (action) {
    case quantapSettingsManagerActionResetListeningDefaults:
        text = "DSP, Wire, Handoff, Always-24, volume (back to 25%), spectrum, and chrome prefs. Does not "
               "revoke System Audio or Microphone, and does not clear Source-capture identity.";
        break;
    case quantapSettingsManagerActionForgetLocalDAC:
        text = "Drops Wire / DSP / volume memory for the current Local DAC UID, including USB vs "
               "software pick and unknown-DAC warnings.";
        break;
    case quantapSettingsManagerActionForgetAllLocalDACs:
        text = "Clears every stored Local DAC endpoint row, volume-mode map, unknown-DAC warn "
               "lists, and preferred monitor UID.";
        break;
    case quantapSettingsManagerActionForgetRemoteRenderer:
        text = "Removes the saved profile for the selected remote renderer.";
        break;
    case quantapSettingsManagerActionForgetAllRemoteRenderers:
        text = "Clears all remote renderer profiles and the last-selected remote key.";
        break;
    case quantapSettingsManagerActionClearTrackSampleRateHistory:
        text = "Deletes remembered sample rates per Music track so grid hunt parks cold at 44.1 "
               "until a new lock. Does not Destroy Source capture or revoke System Audio.";
        break;
    case quantapSettingsManagerActionClearCurrentTrackSampleRate:
        text = "Deletes the remembered grid rate for the track Music is identifying so the next "
               "hunt parks cold at 44.1 for that track. Does not Destroy Source capture or revoke "
               "System Audio.";
        break;
    default:
        break;
    }
    presentationCopy(buf, std::size_t(cap), text);
}

int32_t quantap_settings_manager_pref_plan(
    int action,
    int hasUID,
    int hasProfileKey,
    int hasTrackIdentity,
    QuantapSettingsManagerPrefOp* out,
    int32_t cap) {
    if (out == nullptr || cap <= 0) {
        return 0;
    }
    if (quantap_settings_manager_may_apply(action, hasUID, hasProfileKey, hasTrackIdentity) == 0) {
        return 0;
    }
    int32_t n = 0;
    switch (action) {
    case quantapSettingsManagerActionResetListeningDefaults:
        n = pushOp(out, cap, n, quantapSettingsManagerPrefRemoveCatalog,
                   quantapSettingsManagerKeysListening);
        n = pushOp(out, cap, n, quantapSettingsManagerPrefRemoveCatalog,
                   quantapSettingsManagerKeysRetiredListening);
        n = pushOp(out, cap, n, quantapSettingsManagerPrefRemoveCatalog,
                   quantapSettingsManagerKeysDashboardExpanded);
        break;
    case quantapSettingsManagerActionForgetLocalDAC:
        n = pushOp(out, cap, n, quantapSettingsManagerPrefRewriteEndpointForgetUID, 0);
        n = pushOp(out, cap, n, quantapSettingsManagerPrefRewriteVolumeModesForgetUID, 0);
        n = pushOp(out, cap, n, quantapSettingsManagerPrefRemoveUIDFromNamedKey,
                   quantapSettingsManagerKeyIgnoredUnknownDAC);
        n = pushOp(out, cap, n, quantapSettingsManagerPrefRemoveUIDFromNamedKey,
                   quantapSettingsManagerKeyQuietStartUnknownDAC);
        n = pushOp(out, cap, n, quantapSettingsManagerPrefRemoveUIDFromNamedKey,
                   quantapSettingsManagerKeyAckedUnknownDAC);
        n = pushOp(out, cap, n, quantapSettingsManagerPrefClearNamedKeyIfEqualsUID,
                   quantapSettingsManagerKeySelectedMonitorUID);
        break;
    case quantapSettingsManagerActionForgetAllLocalDACs:
        n = pushOp(out, cap, n, quantapSettingsManagerPrefRemoveCatalog,
                   quantapSettingsManagerKeysLocalDACForgetAll);
        break;
    case quantapSettingsManagerActionForgetRemoteRenderer:
        n = pushOp(out, cap, n, quantapSettingsManagerPrefDropRendererProfile, 0);
        n = pushOp(out, cap, n, quantapSettingsManagerPrefClearNamedKeyIfEqualsProfile,
                   quantapSettingsManagerKeyLastRemoteRendererProfile);
        break;
    case quantapSettingsManagerActionForgetAllRemoteRenderers:
        n = pushOp(out, cap, n, quantapSettingsManagerPrefRemoveCatalog,
                   quantapSettingsManagerKeysRemoteForgetAll);
        break;
    case quantapSettingsManagerActionClearTrackSampleRateHistory:
        n = pushOp(out, cap, n, quantapSettingsManagerPrefTrackRateClearAll, 0);
        break;
    case quantapSettingsManagerActionClearCurrentTrackSampleRate:
        n = pushOp(out, cap, n, quantapSettingsManagerPrefTrackRateRemoveOne, 0);
        break;
    default:
        break;
    }
    return n;
}

} // extern "C"
