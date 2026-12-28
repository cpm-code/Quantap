#pragma once

#include <stdint.h>

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

enum {
    quantapSignalPathHopMusic = 0,
    quantapSignalPathHopMix = 1,
    quantapSignalPathHopSource = 2,
    quantapSignalPathHopDSP = 3,
    quantapSignalPathHopEgress = 4,
    quantapSignalPathHopSink = 5,
    quantapSignalPathHopVolume = 6,
    quantapSignalPathHopCount = 7
};

enum {
    quantapSignalPathToneGreen = 0,
    quantapSignalPathToneBlue = 1,
    quantapSignalPathToneAmber = 2,
    quantapSignalPathToneRed = 3,
    quantapSignalPathToneNeutral = 4
};

typedef struct QuantapSignalPathFacts {
    uint64_t generation;
    int32_t hunting;
    int32_t musicUnsafe;
    char musicConflictDetail[80];
    int32_t hasMusicSnapshot;
    int32_t looksConfirmedLossless;
    int32_t musicHasConflicts;
    int32_t streamQualityIsHiRes;
    int32_t losslessEnabled;
    int32_t soundVolume;
    char mixDetail[80];
    char sourceDetail[80];
    int32_t sourceProven;
    int32_t dspOn;
    int32_t dspMultiplier;
    char dspFilterName[80];
    char convolutionName[80];
    char egressDetail[80];
    char sinkDetail[80];
    int32_t sinkArmed;
    int32_t volumeIsDAC;
} QuantapSignalPathFacts;

typedef struct QuantapSignalPathHopPresentation {
    int32_t id;
    char detail[80];
    int32_t tone;
} QuantapSignalPathHopPresentation;

typedef struct QuantapSignalPathPresentation {
    uint64_t generation;
    QuantapSignalPathHopPresentation hops[8];
    int32_t hopCount;
} QuantapSignalPathPresentation;

void quantap_signal_path_presentation(
    const QuantapSignalPathFacts* _Nullable facts,
    QuantapSignalPathPresentation* _Nullable out);

void quantap_signal_path_idle(QuantapSignalPathPresentation* _Nullable out);

void quantap_signal_path_sink_detail(
    const char* _Nullable deviceName, char* _Nullable out, int cap);

void quantap_signal_path_dsp_filter_name(
    const char* _Nullable matchedPreset,
    int convolve,
    int phase,
    int multiplier,
    char* _Nullable out,
    int cap);

void quantap_signal_path_dsp_status_filter_short(
    const char* _Nullable filterName, char* _Nullable out, int cap);

void quantap_signal_path_music_hygiene_detail(
    int hasSnapshot,
    int looksConfirmedLossless,
    int musicHasConflicts,
    int streamQualityIsHiRes,
    int losslessEnabled,
    int soundVolume,
    char* _Nullable out,
    int cap);

int quantap_signal_path_presentations_on(int sessionEnabled, int livePipelineAttached);

/// DSP hop paints live only once the DAC accepts; hunting / held / handoff before that shows no DSP.
int quantap_signal_path_dsp_presents_live(int dspOn, int hunting, int dacAccepting);

QUANTAP_C_BRIDGE_END
