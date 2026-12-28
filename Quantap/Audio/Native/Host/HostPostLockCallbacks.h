#pragma once

#include <stdint.h>

#include "SessionExecutionRunContext.h"

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

/// Post-lock host callbacks for Apple events, HAL, and stable host helpers; registered once.
typedef struct QuantapHostPostLockPipe {
    double sampleRate;
    int32_t bitDepth;
    int32_t channels;
} QuantapHostPostLockPipe;

typedef struct QuantapHostPostLockDACSense {
    int32_t localDACMode;
    int32_t localDACLive;
    int32_t monitorLive;
    int32_t renderingTarget;
    int32_t clockAtLockedRate;
    int32_t idle;
} QuantapHostPostLockDACSense;

typedef struct QuantapHostPostLockGridSense {
    int32_t matches;
    int32_t lost;
    int32_t slidingOn;
    int32_t sawOffUnitDyadic;
} QuantapHostPostLockGridSense;

typedef struct QuantapHostPostLock {
    void (*_Nullable dacSense)(
        void* session,
        const QuantapHostPostLockPipe* pipe,
        QuantapHostPostLockDACSense* out);
    int32_t (*_Nullable taskCancelled)(void* session);
    void (*_Nullable logMixClock)(void* session, const char* line);
} QuantapHostPostLock;

#if defined(__cplusplus) || !defined(__OBJC__)
void quantap_host_post_lock_register(const QuantapHostPostLock* _Nullable callbacks);
#endif
void quantap_host_post_lock_publish_mode(int32_t localDACMode, int32_t monitorLive);
#if defined(__cplusplus) || !defined(__OBJC__)
void quantap_host_post_lock_sense_dac(
    void* _Nullable session,
    const QuantapHostPostLockPipe* _Nullable pipe,
    QuantapHostPostLockDACSense* out);
#endif

/// Cancel token observed by post-lock waits. Independent of Task.isCancelled.
void quantap_host_post_lock_cancel_set(int on);
#if defined(__cplusplus) || !defined(__OBJC__)
int quantap_host_post_lock_cancel_get(void);
/// Blocks up to `ns`; returns early when the cancel token is set.
void quantap_host_post_lock_hold(uint64_t ns);
#endif

/// Test sleep. Null restores `nanosleep`.
#if defined(__cplusplus) || !defined(__OBJC__)
void quantap_host_post_lock_set_sleep(void (*_Nullable sleepNs)(uint64_t ns));
#endif

#if defined(__cplusplus) || !defined(__OBJC__)
int32_t quantap_host_post_lock_wait_dac_ready(
    void* session,
    const QuantapHostPostLockPipe* pipe);
#endif

QUANTAP_C_BRIDGE_END
