#pragma once

#include <stdint.h>

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

/* Grid chrome phases as painted on CaptureChrome — not GridSession.policyCode
 * (which folds playing into hunting). */
enum {
    quantapSignalPathPhaseIdle = 0,
    quantapSignalPathPhaseHunting = 1,
    quantapSignalPathPhaseHeld = 2,
    quantapSignalPathPhaseHandingOff = 3,
    quantapSignalPathPhasePlaying = 4
};

int32_t quantap_signal_path_is_hunting(int32_t streaming, int32_t phase);
int32_t quantap_signal_path_park_known(
    int32_t sinkArmed, double clockHz, double loopbackHz, double minRate,
    int32_t hadProvenLock);
int32_t quantap_signal_path_source_proven(
    int32_t hunting, int32_t showsBitPerfect, int32_t streaming, int32_t parkKnown);
void quantap_signal_path_mix_detail(
    int32_t hunting,
    int32_t hasClock, const char* _Nullable clockLabel,
    int32_t hasLoopback, const char* _Nullable loopbackLabel,
    char* _Nullable out, int cap);
void quantap_signal_path_source_detail(
    int32_t hunting, int32_t showsBitPerfect, int32_t nativeBits,
    const char* _Nullable hopWord, const char* _Nullable quality,
    int32_t streaming, int32_t parkKnown,
    char* _Nullable out, int cap);

int32_t quantap_dsp_off_pick_bits(int32_t liveBits, int32_t musicBits);

typedef struct QuantapDSPOffPipe {
    double sampleRate;
    int32_t bitDepth;
    int32_t channels;
} QuantapDSPOffPipe;

QuantapDSPOffPipe quantap_dsp_off_mix_pipe(
    double mixHz, int32_t liveBits, int32_t channels, double minRate, double fallbackRate);

/// DSP-off adopt: 1 keeps the analyser pipe (a hunt grid rate at the mix clock).
/// 0 fills `fallback` with the mix rate at `bits`, stereo at minimum.
int32_t quantap_dsp_off_adopt_keeps_pipe(
    double pipeHz, int32_t pipeChannels, double mixHz, int32_t bits, QuantapDSPOffPipe* _Nonnull fallback);

QUANTAP_C_BRIDGE_END
