#pragma once

#include <stdint.h>

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

/// `muteForPipeModeSwitch` order: live/streaming/audible branching, the DAC fade, and the play-path wipe; the host only clears the TCP carry.
enum {
    quantapPipeMuteSwitchHostDone = 0,
    quantapPipeMuteSwitchHostSample = 210,
    quantapPipeMuteSwitchHostHoldSilent = 211,
    quantapPipeMuteSwitchHostFadeThenWipe = 212,
    quantapPipeMuteSwitchHostFadeOutThenHold = 213
};

/// Host Sample writes engaged / streaming / silent / fade-then-wipe facts.
typedef struct QuantapPipeMuteSwitchSession {
    int32_t dacEngaged;      // cppcheck-suppress uninitMemberVarNoCtor
    int32_t isStreaming;     // cppcheck-suppress uninitMemberVarNoCtor
    int32_t digitallySilent; // cppcheck-suppress uninitMemberVarNoCtor
    int32_t fadeThenWipe;    // cppcheck-suppress uninitMemberVarNoCtor
    int32_t op;              // cppcheck-suppress uninitMemberVarNoCtor
    int32_t phase;           // cppcheck-suppress uninitMemberVarNoCtor
    void* _Nullable fanout;
    void* _Nullable packRing;
    void* _Nullable httpRing;
    void* _Nullable rendererRing;
} QuantapPipeMuteSwitchSession;

QUANTAP_C_BRIDGE_END
