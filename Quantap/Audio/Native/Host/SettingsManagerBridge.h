#pragma once

#include <stdint.h>

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

/// `SettingsManagerAction` CaseIterable order.
enum {
    quantapSettingsManagerActionResetListeningDefaults = 0,
    quantapSettingsManagerActionForgetLocalDAC = 1,
    quantapSettingsManagerActionForgetAllLocalDACs = 2,
    quantapSettingsManagerActionForgetRemoteRenderer = 3,
    quantapSettingsManagerActionForgetAllRemoteRenderers = 4,
    quantapSettingsManagerActionClearTrackSampleRateHistory = 5,
    quantapSettingsManagerActionClearCurrentTrackSampleRate = 6,
};

enum { quantapSettingsManagerActionCount = 7 };

/// Storage scopes executed when `may_apply` is true.
enum {
    quantapSettingsManagerStorageListeningReset = 1 << 0,
    quantapSettingsManagerStorageLocalDACForgetOne = 1 << 1,
    quantapSettingsManagerStorageLocalDACForgetAll = 1 << 2,
    quantapSettingsManagerStorageRemoteForgetOne = 1 << 3,
    quantapSettingsManagerStorageRemoteForgetAll = 1 << 4,
    quantapSettingsManagerStorageTrackRateClearAll = 1 << 5,
    quantapSettingsManagerStorageTrackRateRemoveOne = 1 << 6,
};

/// Session queue follow-ups after apply (not HAL / tap lifecycle).
enum {
    quantapSettingsManagerSessionReloadListeningDefaults = 1 << 0,
    quantapSettingsManagerSessionLoadRendererProfiles = 1 << 1,
    quantapSettingsManagerSessionClearGridHuntPendingLock = 1 << 2,
};

int quantap_settings_manager_action_count(void);

#if defined(__cplusplus) || !defined(__OBJC__)
int quantap_settings_manager_action_valid(int action);

int quantap_settings_manager_may_apply(
    int action, int hasUID, int hasProfileKey, int hasTrackIdentity);

int quantap_settings_manager_storage_scopes(int action);

int quantap_settings_manager_session_effects(int action, int hasTrackIdentity);
#endif

typedef struct QuantapSettingsManagerPlan {
    int mayApply;
    int storageScopes;
    int sessionEffects;
} QuantapSettingsManagerPlan;

void quantap_settings_manager_plan(
    int action,
    int hasUID,
    int hasProfileKey,
    int hasTrackIdentity,
    QuantapSettingsManagerPlan* out);

enum {
    quantapSettingsManagerKeysNeverClear = 0,
    quantapSettingsManagerKeysListening = 1,
    quantapSettingsManagerKeysRetiredListening = 2,
    quantapSettingsManagerKeysDashboardExpanded = 3,
    quantapSettingsManagerKeysLocalDACForgetAll = 4,
    quantapSettingsManagerKeysRemoteForgetAll = 5
};

enum { quantapSettingsManagerKeyCap = 128,
       quantapSettingsManagerKeyLen = 64 };

enum {
    quantapSettingsManagerKeyLocalDACEndpoint = 0,
    quantapSettingsManagerKeyVolumeModeByUID = 1,
    quantapSettingsManagerKeySelectedMonitorUID = 2,
    quantapSettingsManagerKeyIgnoredUnknownDAC = 3,
    quantapSettingsManagerKeyQuietStartUnknownDAC = 4,
    quantapSettingsManagerKeyAckedUnknownDAC = 5,
    quantapSettingsManagerKeyRendererProfiles = 6,
    quantapSettingsManagerKeyLastRemoteRendererProfile = 7
};

enum {
    quantapSettingsManagerPrefRemoveCatalog = 1,
    quantapSettingsManagerPrefRewriteEndpointForgetUID = 2,
    quantapSettingsManagerPrefRewriteVolumeModesForgetUID = 3,
    quantapSettingsManagerPrefRemoveUIDFromNamedKey = 4,
    quantapSettingsManagerPrefClearNamedKeyIfEqualsUID = 5,
    quantapSettingsManagerPrefDropRendererProfile = 6,
    quantapSettingsManagerPrefClearNamedKeyIfEqualsProfile = 7,
    quantapSettingsManagerPrefTrackRateClearAll = 8,
    quantapSettingsManagerPrefTrackRateRemoveOne = 9
};

typedef struct QuantapSettingsManagerPrefOp {
    int32_t kind;
    int32_t catalogOrKey;
} QuantapSettingsManagerPrefOp;

/// Copies catalog keys into `buf` as `keyCap` slots of `keyLen` bytes. Returns count.
int32_t quantap_settings_manager_copy_keys(
    int32_t catalog, char* buf, int32_t keyCap, int32_t keyLen);

void quantap_settings_manager_named_key(int32_t code, char* buf, int32_t cap);

void quantap_settings_manager_action_title(int32_t action, char* buf, int32_t cap);
void quantap_settings_manager_action_help(int32_t action, char* buf, int32_t cap);

/// Storage ops to run after `may_apply`. `catalogOrKey` is a catalog or named-key code.
int32_t quantap_settings_manager_pref_plan(
    int action,
    int hasUID,
    int hasProfileKey,
    int hasTrackIdentity,
    QuantapSettingsManagerPrefOp* out,
    int32_t cap);

QUANTAP_C_BRIDGE_END
