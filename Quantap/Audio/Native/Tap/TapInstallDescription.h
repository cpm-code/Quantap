#pragma once

#include <CoreFoundation/CoreFoundation.h>
#include <stddef.h>
#include <stdint.h>

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

/// Dump stream-0 bind, or no bind.
enum {
    quantapTapInstallBindNone = 0,
    quantapTapInstallBindDeviceStream = 1,
};

/// `CATapUnmuted` / `CATapMuted` for policy tests (not the ObjC enum values).
enum {
    quantapTapInstallMuteUnmuted = 0,
    quantapTapInstallMuteMuted = 1,
};

/// UserDefaults keys shared with Capture (`AudioCaptureEngineExtra2`).
extern const char* const quantap_tap_install_tap_uuid_defaults_key;
extern const char* const quantap_tap_install_aggregate_uid_defaults_key;

/// Bind intent before UID resolution (loopback present + Allow stream-0); returns `BindNone` unless both are set.
int quantap_tap_install_bind_kind(int hasLoopbackUID, int permitBindStream0);

#if defined(__cplusplus) || !defined(__OBJC__)
/// Mute when `muteMixdownWhenNoStream0` is set, including dump stream-0 Create.
int quantap_tap_install_mute_behavior(int muteMixdownWhenNoStream0);
#endif

typedef struct QuantapTapInstallDescriptionInput {
    uint32_t process;
    const char* _Nullable mixDumpDeviceUID;
    const char* _Nonnull tapUUIDUtf8;
    const char* _Nullable displayName;
    int hasLoopbackUID;
    int permitBindStream0;
    int muteMixdownWhenNoStream0;
} QuantapTapInstallDescriptionInput;

typedef struct QuantapTapInstallDescriptionFacts {
    int stream0;
    int isMixdown;
    int muteBehavior;
} QuantapTapInstallDescriptionFacts;

#if defined(__cplusplus) || !defined(__OBJC__)
/// Pure policy / layout — no `CATapDescription` allocation.
int quantap_tap_install_description_facts(
    const QuantapTapInstallDescriptionInput* _Nonnull input,
    QuantapTapInstallDescriptionFacts* _Nonnull out);

/// Retained `CATapDescription*` as `void*`. Release with `quantap_tap_install_release_description`.
void* _Nullable quantap_tap_install_create_description(
    const QuantapTapInstallDescriptionInput* _Nonnull input);

void quantap_tap_install_release_description(void* _Nullable description);

/// Read or mint stable ids (`rotate` non-zero forces new).
void quantap_tap_install_store_tap_uuid(char* _Nonnull out, size_t cap, int rotate);
void quantap_tap_install_store_aggregate_uid(char* _Nonnull out, size_t cap, int rotate);

/// Retained aggregate CFDictionary (caller `CFRelease`).
CFDictionaryRef _Nullable quantap_tap_install_create_aggregate_dict(
    const char* _Nonnull tapUUIDUtf8,
    const char* _Nonnull aggregateUIDUtf8);
#endif

QUANTAP_C_BRIDGE_END
