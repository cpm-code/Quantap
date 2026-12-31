#pragma once

#include <stdint.h>

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

typedef struct QuantapMixClockLogState {
    double lastWant;
    double lastMix;
    int32_t lastAuthority;
    int32_t lastDidSet;
} QuantapMixClockLogState;

#if defined(__cplusplus) || !defined(__OBJC__)
/// Returns 1 and updates `state` when the log line should emit.
int quantap_mix_clock_log_due(
    QuantapMixClockLogState* _Nonnull state,
    int maySetAuthority,
    int didSet,
    double want,
    double mix,
    int authorityCode);
#endif

typedef struct QuantapMixClockFollowState {
    int32_t followsMusic;
} QuantapMixClockFollowState;

void quantap_mix_clock_follow_publish(QuantapMixClockFollowState* _Nonnull state, int followsMusic);
int quantap_mix_clock_follow_reads(const QuantapMixClockFollowState* _Nonnull state);
void quantap_mix_clock_follow_bind(QuantapMixClockFollowState* _Nullable state);
void quantap_mix_clock_follow_unbind(QuantapMixClockFollowState* _Nullable state);
int quantap_mix_clock_follow_bound_reads(void);

QUANTAP_C_BRIDGE_END
