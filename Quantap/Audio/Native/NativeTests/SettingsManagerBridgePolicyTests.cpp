#include "NativeTestAssert.hpp"
#include "SettingsManagerBridge.h"
#include <cstring>

namespace sub_SettingsManagerBridgeCatalogPolicyTests {
namespace {

void testRetiredListeningKeysExactOrder() {
    char buf[quantapSettingsManagerKeyCap * quantapSettingsManagerKeyLen] = {};
    const int32_t n = quantap_settings_manager_copy_keys(
        quantapSettingsManagerKeysRetiredListening,
        buf,
        quantapSettingsManagerKeyCap,
        quantapSettingsManagerKeyLen);
    const char* want[] = {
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
    QUANTAP_NATIVE_EXPECT_EQ(n, int32_t(sizeof(want) / sizeof(want[0])));
    for (int32_t i = 0; i < n; ++i) {
        QUANTAP_NATIVE_EXPECT(
            std::strcmp(buf + i * quantapSettingsManagerKeyLen, want[i]) == 0);
    }
}

void testListeningAndNeverClearCatalogs() {
    char buf[quantapSettingsManagerKeyCap * quantapSettingsManagerKeyLen] = {};
    const int32_t listening = quantap_settings_manager_copy_keys(
        quantapSettingsManagerKeysListening,
        buf,
        quantapSettingsManagerKeyCap,
        quantapSettingsManagerKeyLen);
    QUANTAP_NATIVE_EXPECT_EQ(listening, 83);
    bool foundVolume = false;
    bool foundSafety = false;
    bool foundHistory = false;
    bool foundAlbumBadge = false;
    bool foundFadeIn = false;
    bool foundFadeOut = false;
    bool foundUnitVolumeDACBump = false;
    for (int32_t i = 0; i < listening; ++i) {
        const char* key = buf + i * quantapSettingsManagerKeyLen;
        if (std::strcmp(key, "outputVolume") == 0) foundVolume = true;
        if (std::strcmp(key, "outputVolumeSafetyPercent") == 0) foundSafety = true;
        if (std::strcmp(key, "useTrackSampleRateHistory") == 0) foundHistory = true;
        if (std::strcmp(key, "useAlbumBadgeHuntHint") == 0) foundAlbumBadge = true;
        if (std::strcmp(key, "outputFadeInMs") == 0) foundFadeIn = true;
        if (std::strcmp(key, "outputFadeOutMs") == 0) foundFadeOut = true;
        if (std::strcmp(key, "unitVolumeDACBump") == 0) foundUnitVolumeDACBump = true;
        QUANTAP_NATIVE_EXPECT(std::strcmp(key, "gaplessSameRateLenientGrid") != 0);
        QUANTAP_NATIVE_EXPECT(std::strcmp(key, "outputVolumeAllowAboveSafety") != 0);
        QUANTAP_NATIVE_EXPECT(std::strcmp(key, "spectrumComparePair") != 0);
        QUANTAP_NATIVE_EXPECT(std::strcmp(key, "spectrumTruePeak") != 0);
        QUANTAP_NATIVE_EXPECT(std::strcmp(key, "spectrumUnderlay") != 0);
        QUANTAP_NATIVE_EXPECT(std::strcmp(key, "spectrumHopSource") != 0);
    }
    QUANTAP_NATIVE_EXPECT(foundVolume);
    QUANTAP_NATIVE_EXPECT(foundSafety);
    QUANTAP_NATIVE_EXPECT(foundHistory);
    QUANTAP_NATIVE_EXPECT(foundAlbumBadge);
    QUANTAP_NATIVE_EXPECT(foundFadeIn);
    QUANTAP_NATIVE_EXPECT(foundFadeOut);
    QUANTAP_NATIVE_EXPECT(foundUnitVolumeDACBump);

    const int32_t neverClear = quantap_settings_manager_copy_keys(
        quantapSettingsManagerKeysNeverClear,
        buf,
        quantapSettingsManagerKeyCap,
        quantapSettingsManagerKeyLen);
    QUANTAP_NATIVE_EXPECT_EQ(neverClear, 4);
    QUANTAP_NATIVE_EXPECT(std::strcmp(buf, "quantap.processTap.uuid") == 0);

    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_settings_manager_copy_keys(
            quantapSettingsManagerKeysDashboardExpanded,
            buf,
            quantapSettingsManagerKeyCap,
            quantapSettingsManagerKeyLen),
        21);
}

void testNamedKeysAndTitles() {
    char buf[320];
    quantap_settings_manager_named_key(
        quantapSettingsManagerKeyLocalDACEndpoint, buf, int32_t(sizeof(buf)));
    QUANTAP_NATIVE_EXPECT(std::strcmp(buf, "localDACEndpointByUID") == 0);
    quantap_settings_manager_action_title(
        quantapSettingsManagerActionResetListeningDefaults, buf, int32_t(sizeof(buf)));
    QUANTAP_NATIVE_EXPECT(std::strcmp(buf, "Reset to defaults") == 0);
    quantap_settings_manager_action_help(
        quantapSettingsManagerActionResetListeningDefaults, buf, int32_t(sizeof(buf)));
    QUANTAP_NATIVE_EXPECT(std::strstr(buf, "Source-capture identity") != nullptr);
    QUANTAP_NATIVE_EXPECT(std::strstr(buf, "tap identity") == nullptr);
}

void testPrefPlanGuardsAndReset() {
    QuantapSettingsManagerPrefOp ops[16]{};
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_settings_manager_pref_plan(
            quantapSettingsManagerActionForgetLocalDAC, 0, 0, 0, ops, 16),
        0);
    const int32_t reset = quantap_settings_manager_pref_plan(
        quantapSettingsManagerActionResetListeningDefaults, 0, 0, 0, ops, 16);
    QUANTAP_NATIVE_EXPECT_EQ(reset, 3);
    QUANTAP_NATIVE_EXPECT_EQ(ops[0].kind, quantapSettingsManagerPrefRemoveCatalog);
    QUANTAP_NATIVE_EXPECT_EQ(ops[0].catalogOrKey, quantapSettingsManagerKeysListening);
    QUANTAP_NATIVE_EXPECT_EQ(ops[1].catalogOrKey, quantapSettingsManagerKeysRetiredListening);
    QUANTAP_NATIVE_EXPECT_EQ(ops[2].catalogOrKey, quantapSettingsManagerKeysDashboardExpanded);

    const int32_t forget = quantap_settings_manager_pref_plan(
        quantapSettingsManagerActionForgetLocalDAC, 1, 0, 0, ops, 16);
    QUANTAP_NATIVE_EXPECT_EQ(forget, 6);
    QUANTAP_NATIVE_EXPECT_EQ(ops[0].kind, quantapSettingsManagerPrefRewriteEndpointForgetUID);
    QUANTAP_NATIVE_EXPECT_EQ(
        ops[5].kind, quantapSettingsManagerPrefClearNamedKeyIfEqualsUID);
}

} // namespace

int runSettingsManagerBridgeCatalogPolicyTests() {
    const int start = quantap::native_test::failureCount();
    testRetiredListeningKeysExactOrder();
    testListeningAndNeverClearCatalogs();
    testNamedKeysAndTitles();
    testPrefPlanGuardsAndReset();
    return quantap::native_test::failureCount() - start;
}
} // namespace sub_SettingsManagerBridgeCatalogPolicyTests

namespace {

void testActionCountAndValidity() {
    QUANTAP_NATIVE_EXPECT(quantap_settings_manager_action_count() == quantapSettingsManagerActionCount);
    QUANTAP_NATIVE_EXPECT(quantap_settings_manager_action_valid(-1) == 0);
    QUANTAP_NATIVE_EXPECT(quantap_settings_manager_action_valid(quantapSettingsManagerActionCount) == 0);
    for (int a = 0; a < quantapSettingsManagerActionCount; ++a) {
        QUANTAP_NATIVE_EXPECT(quantap_settings_manager_action_valid(a) == 1);
    }
}

void testMayApplyGuards() {
    QUANTAP_NATIVE_EXPECT(quantap_settings_manager_may_apply(quantapSettingsManagerActionForgetLocalDAC, 0, 0, 0) == 0);
    QUANTAP_NATIVE_EXPECT(quantap_settings_manager_may_apply(quantapSettingsManagerActionForgetLocalDAC, 1, 0, 0) == 1);
    QUANTAP_NATIVE_EXPECT(quantap_settings_manager_may_apply(quantapSettingsManagerActionForgetRemoteRenderer, 0, 0, 0) == 0);
    QUANTAP_NATIVE_EXPECT(quantap_settings_manager_may_apply(quantapSettingsManagerActionForgetRemoteRenderer, 0, 1, 0) == 1);
    QUANTAP_NATIVE_EXPECT(
        quantap_settings_manager_may_apply(
            quantapSettingsManagerActionClearCurrentTrackSampleRate, 0, 0, 0) == 0);
    QUANTAP_NATIVE_EXPECT(
        quantap_settings_manager_may_apply(
            quantapSettingsManagerActionClearCurrentTrackSampleRate, 0, 0, 1) == 1);
    QUANTAP_NATIVE_EXPECT(
        quantap_settings_manager_may_apply(
            quantapSettingsManagerActionResetListeningDefaults, 0, 0, 0) == 1);
}

void testStorageScopesEveryAction() {
    const int expected[quantapSettingsManagerActionCount] = {
        quantapSettingsManagerStorageListeningReset,
        quantapSettingsManagerStorageLocalDACForgetOne,
        quantapSettingsManagerStorageLocalDACForgetAll,
        quantapSettingsManagerStorageRemoteForgetOne,
        quantapSettingsManagerStorageRemoteForgetAll,
        quantapSettingsManagerStorageTrackRateClearAll,
        quantapSettingsManagerStorageTrackRateRemoveOne,
    };
    for (int a = 0; a < quantapSettingsManagerActionCount; ++a) {
        QUANTAP_NATIVE_EXPECT(quantap_settings_manager_storage_scopes(a) == expected[a]);
    }
    QUANTAP_NATIVE_EXPECT(quantap_settings_manager_storage_scopes(99) == 0);
}

void testPlanMatchesApplyGuards() {
    QuantapSettingsManagerPlan plan{};
    quantap_settings_manager_plan(
        quantapSettingsManagerActionForgetLocalDAC, 0, 0, 0, &plan);
    QUANTAP_NATIVE_EXPECT(plan.mayApply == 0);
    QUANTAP_NATIVE_EXPECT(plan.storageScopes == 0);
    QUANTAP_NATIVE_EXPECT(plan.sessionEffects == 0);
    quantap_settings_manager_plan(
        quantapSettingsManagerActionForgetLocalDAC, 1, 0, 0, &plan);
    QUANTAP_NATIVE_EXPECT(plan.mayApply == 1);
    QUANTAP_NATIVE_EXPECT(
        plan.storageScopes == quantapSettingsManagerStorageLocalDACForgetOne);
    QUANTAP_NATIVE_EXPECT(plan.sessionEffects == 0);
    quantap_settings_manager_plan(
        quantapSettingsManagerActionResetListeningDefaults, 0, 0, 0, &plan);
    QUANTAP_NATIVE_EXPECT(plan.mayApply == 1);
    QUANTAP_NATIVE_EXPECT(
        plan.sessionEffects == quantapSettingsManagerSessionReloadListeningDefaults);
}

void testSessionEffects() {
    QUANTAP_NATIVE_EXPECT(
        quantap_settings_manager_session_effects(
            quantapSettingsManagerActionResetListeningDefaults, 0) == quantapSettingsManagerSessionReloadListeningDefaults);
    QUANTAP_NATIVE_EXPECT(quantap_settings_manager_session_effects(quantapSettingsManagerActionForgetLocalDAC, 0) == 0);
    QUANTAP_NATIVE_EXPECT(quantap_settings_manager_session_effects(quantapSettingsManagerActionForgetAllLocalDACs, 0) == 0);
    QUANTAP_NATIVE_EXPECT(
        quantap_settings_manager_session_effects(
            quantapSettingsManagerActionForgetRemoteRenderer, 0) == quantapSettingsManagerSessionLoadRendererProfiles);
    QUANTAP_NATIVE_EXPECT(
        quantap_settings_manager_session_effects(
            quantapSettingsManagerActionForgetAllRemoteRenderers, 0) == quantapSettingsManagerSessionLoadRendererProfiles);
    QUANTAP_NATIVE_EXPECT(
        quantap_settings_manager_session_effects(
            quantapSettingsManagerActionClearTrackSampleRateHistory, 0) == quantapSettingsManagerSessionClearGridHuntPendingLock);
    QUANTAP_NATIVE_EXPECT(
        quantap_settings_manager_session_effects(
            quantapSettingsManagerActionClearCurrentTrackSampleRate, 0) == 0);
    QUANTAP_NATIVE_EXPECT(
        quantap_settings_manager_session_effects(
            quantapSettingsManagerActionClearCurrentTrackSampleRate, 1) == quantapSettingsManagerSessionClearGridHuntPendingLock);
}

} // namespace

int runSettingsManagerBridgePolicyTestsBase() {
    testActionCountAndValidity();
    testMayApplyGuards();
    testStorageScopesEveryAction();
    testPlanMatchesApplyGuards();
    testSessionEffects();
    return 0;
}

QUANTAP_NATIVE_TEST(SettingsManagerBridgePolicyTests) {
    if (runSettingsManagerBridgePolicyTestsBase() != 0) return 1;
    if (sub_SettingsManagerBridgeCatalogPolicyTests::runSettingsManagerBridgeCatalogPolicyTests() != 0) return 1;
    return 0;
}
