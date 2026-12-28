#pragma once

#include <stdint.h>

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

typedef struct QuantapDSPParameterPresentation {
    char persistBuf[32];
    char pickerLabelBuf[72];
    char explainerPickerLabelBuf[96];
    char shortLabelBuf[40];
    char whatItIsBuf[192];
    char explainerShortBuf[48];
    char explainerCaptionBuf[192];
    int32_t menuSection;
    int32_t usesGain;
    int32_t usesTopology;
    int32_t usesSlope;
    double nyquistFraction;
    int32_t designCode;
} QuantapDSPParameterPresentation;

typedef enum QuantapDSPPhase : int32_t {
    quantapDSPPhaseLinear __attribute__((swift_name("linear"))) = 0,
    quantapDSPPhasePassbandLinear __attribute__((swift_name("passbandLinear"))) = 1,
    quantapDSPPhaseIntermediate __attribute__((swift_name("intermediate"))) = 2,
    quantapDSPPhaseMinimum __attribute__((swift_name("minimum"))) = 3,
    quantapDSPPhaseMaximum __attribute__((swift_name("maximum"))) = 4,
    quantapDSPPhaseApodizing __attribute__((swift_name("apodizing"))) = 5,
    quantapDSPPhaseMainLobe __attribute__((swift_name("mainLobe"))) = 6,
    quantapDSPPhaseGaussian __attribute__((swift_name("gaussian"))) = 7,
    quantapDSPPhaseHybridBands __attribute__((swift_name("hybridBands"))) = 8,
    quantapDSPPhaseHybridTransient __attribute__((swift_name("hybridTransient"))) = 9
} __attribute__((enum_extensibility(open))) QuantapDSPPhase;

typedef enum QuantapDSPPhaseMenuSection : int32_t {
    quantapDSPPhaseMenuPhase __attribute__((swift_name("phase"))) = 0,
    quantapDSPPhaseMenuRinging __attribute__((swift_name("ringing"))) = 1,
    quantapDSPPhaseMenuHybrid __attribute__((swift_name("hybrid"))) = 2
} __attribute__((enum_extensibility(open))) QuantapDSPPhaseMenuSection;

typedef enum QuantapDSPPassband : int32_t {
    quantapDSPPassbandBrickWall __attribute__((swift_name("brickWall"))) = 0,
    quantapDSPPassbandSteep __attribute__((swift_name("steep"))) = 1,
    quantapDSPPassbandSox __attribute__((swift_name("sox"))) = 2,
    quantapDSPPassbandRelaxed __attribute__((swift_name("relaxed"))) = 3
} __attribute__((enum_extensibility(open))) QuantapDSPPassband;

typedef enum QuantapDSPToneKind : int32_t {
    quantapDSPTonePeak __attribute__((swift_name("peak"))) = 0,
    quantapDSPToneLowShelf __attribute__((swift_name("lowShelf"))) = 1,
    quantapDSPToneHighShelf __attribute__((swift_name("highShelf"))) = 2,
    quantapDSPToneLowCut __attribute__((swift_name("lowCut"))) = 3,
    quantapDSPToneHighCut __attribute__((swift_name("highCut"))) = 4,
    quantapDSPToneNotch __attribute__((swift_name("notch"))) = 5,
    quantapDSPToneBandPass __attribute__((swift_name("bandPass"))) = 6,
    quantapDSPToneBandStop __attribute__((swift_name("bandStop"))) = 7
} __attribute__((enum_extensibility(open))) QuantapDSPToneKind;

typedef enum QuantapDSPPrototype : int32_t {
    quantapDSPPrototypeHann __attribute__((swift_name("hann"))) = 0,
    quantapDSPPrototypeKaiser __attribute__((swift_name("kaiser"))) = 1,
    quantapDSPPrototypeRemez __attribute__((swift_name("remez"))) = 2
} __attribute__((enum_extensibility(open))) QuantapDSPPrototype;

typedef enum QuantapDSPPhaseMath : int32_t {
    quantapDSPPhaseMathSoxLerp __attribute__((swift_name("soxLerp"))) = 0,
    quantapDSPPhaseMathCepstral __attribute__((swift_name("cepstral"))) = 1
} __attribute__((enum_extensibility(open))) QuantapDSPPhaseMath;

typedef enum QuantapDSPHybridSplit : int32_t {
    quantapDSPHybridSplitComplementary __attribute__((swift_name("complementary"))) = 0,
    quantapDSPHybridSplitHPSS __attribute__((swift_name("hpss"))) = 1
} __attribute__((enum_extensibility(open))) QuantapDSPHybridSplit;

typedef enum QuantapDSPConvolve : int32_t {
    quantapDSPConvolvePolyphase __attribute__((swift_name("polyphase"))) = 0,
    quantapDSPConvolveSpectralMix __attribute__((swift_name("spectralMix"))) = 1,
    quantapDSPConvolveHalfband __attribute__((swift_name("halfband"))) = 2,
    quantapDSPConvolveBandwidthMix __attribute__((swift_name("bandwidthMix"))) = 3
} __attribute__((enum_extensibility(open))) QuantapDSPConvolve;

typedef enum QuantapDSPDither : int32_t {
    quantapDSPDitherHPTPDFShaped __attribute__((swift_name("hpTPDFShaped"))) = 0,
    quantapDSPDitherHPTPDF __attribute__((swift_name("hpTPDF"))) = 1,
    quantapDSPDitherTPDF __attribute__((swift_name("tpdf"))) = 2,
    quantapDSPDitherRPDF __attribute__((swift_name("rpdf"))) = 3,
    quantapDSPDitherTruncate __attribute__((swift_name("truncate"))) = 4,
    quantapDSPDitherPsychoacoustic __attribute__((swift_name("psychoacoustic"))) = 5
} __attribute__((enum_extensibility(open))) QuantapDSPDither;

void quantap_dsp_phase_presentation(int32_t code, QuantapDSPParameterPresentation* _Nullable out);
int32_t quantap_dsp_phase_parse(const char* _Nullable raw);
void quantap_dsp_phase_menu_section_presentation(int32_t code, QuantapDSPParameterPresentation* _Nullable out);
int32_t quantap_dsp_phase_menu_section_parse(const char* _Nullable raw);

void quantap_dsp_passband_presentation(int32_t code, QuantapDSPParameterPresentation* _Nullable out);
int32_t quantap_dsp_passband_parse(const char* _Nullable raw);

void quantap_dsp_tone_kind_presentation(int32_t code, QuantapDSPParameterPresentation* _Nullable out);
int32_t quantap_dsp_tone_kind_parse(const char* _Nullable raw);

void quantap_dsp_prototype_presentation(int32_t code, QuantapDSPParameterPresentation* _Nullable out);
int32_t quantap_dsp_prototype_parse(const char* _Nullable raw);

void quantap_dsp_phase_math_presentation(int32_t code, QuantapDSPParameterPresentation* _Nullable out);
int32_t quantap_dsp_phase_math_parse(const char* _Nullable raw);

void quantap_dsp_hybrid_split_presentation(int32_t code, QuantapDSPParameterPresentation* _Nullable out);
int32_t quantap_dsp_hybrid_split_parse(const char* _Nullable raw);

void quantap_dsp_convolve_presentation(int32_t code, QuantapDSPParameterPresentation* _Nullable out);
int32_t quantap_dsp_convolve_parse(const char* _Nullable raw);

void quantap_dsp_dither_presentation(int32_t code, QuantapDSPParameterPresentation* _Nullable out);
int32_t quantap_dsp_dither_parse(const char* _Nullable raw);

typedef enum QuantapDSPMultiplierMode : int32_t {
    quantapDSPMultiplierModeAuto __attribute__((swift_name("auto"))) = 0,
    quantapDSPMultiplierModeTimes1 __attribute__((swift_name("times1"))) = 1,
    quantapDSPMultiplierModeTimes2 __attribute__((swift_name("times2"))) = 2,
    quantapDSPMultiplierModeTimes4 __attribute__((swift_name("times4"))) = 4,
    quantapDSPMultiplierModeTimes8 __attribute__((swift_name("times8"))) = 8,
    quantapDSPMultiplierModeTimes16 __attribute__((swift_name("times16"))) = 16
} __attribute__((enum_extensibility(open))) QuantapDSPMultiplierMode;

#if defined(__cplusplus) || !defined(__OBJC__)
int32_t quantap_dsp_multiplier_mode_clamp(int32_t code);
#endif
void quantap_dsp_multiplier_mode_picker_label(int32_t mode, char* _Nullable out, int cap);

typedef struct QuantapDSPMultiplierPickerRow {
    int32_t modeCode;
    int32_t landsOnCode;
} QuantapDSPMultiplierPickerRow;

int32_t quantap_dsp_multiplier_picker_rows(
    int32_t currentMode,
    const int32_t* _Nullable allowed,
    int allowedCount,
    int32_t resolved,
    QuantapDSPMultiplierPickerRow* _Nullable out,
    int cap);
void quantap_dsp_multiplier_picker_row_label(
    int32_t mode, int32_t landsOn, char* _Nullable out, int cap);

typedef struct QuantapDSPRemoteRendererMenu {
    int32_t isOff;
    int32_t modeCode;
} QuantapDSPRemoteRendererMenu;

int32_t quantap_dsp_remote_renderer_menu_parse(
    const char* _Nullable tag, QuantapDSPRemoteRendererMenu* _Nullable out);
void quantap_dsp_remote_renderer_menu_tag(
    int32_t isOff, int32_t mode, char* _Nullable out, int cap);

enum {
    quantapDSPExplainerStoryMake = 0,
    quantapDSPExplainerStoryHold = 1,
    quantapDSPExplainerStoryCompare = 2
};

typedef struct QuantapDSPExplainerFacts {
    int32_t mode;
    int32_t enabled;
    int32_t autoMode;
    int32_t multiplier;
    int32_t taps;
    int32_t phase;
    int32_t convolve;
    int32_t prototype;
    int32_t passband;
    int32_t allowImaging;
    int32_t phaseMath;
    int32_t hybridSplit;
    int32_t soloDelta;
    int32_t toneShaping;
    int32_t toneABBypass;
    int32_t outputBits;
    double delaySeconds;
    double delayRemainingSeconds;
    double trimDb;
    double limitCeilingDb;
    int32_t abPEQOff;
    int32_t abFilling;
    char outputRateLabel[40];
    char abName[48];
    char lastStageChrome[80];
    char lastStagePath[320];
    int32_t crossfeedCode;
} QuantapDSPExplainerFacts;

typedef struct QuantapDSPExplainerStoryPresentation {
    char headlineBuf[256];
    char timingBuf[320];
    char ringBuf[256];
    char extraBuf[1024];
    char fillCaptionBuf[192];
    char pipelineFilterBuf[128];
    char chipsBuf[8][40];
    int32_t chipCount;
} QuantapDSPExplainerStoryPresentation;

typedef struct QuantapDSPComboCopyPresentation {
    char headlineBuf[256];
    char paragraphs[8][512];
    int32_t paragraphCount;
} QuantapDSPComboCopyPresentation;

void quantap_dsp_explainer_story_presentation(
    const QuantapDSPExplainerFacts* _Nullable facts,
    QuantapDSPExplainerStoryPresentation* _Nullable out);

void quantap_dsp_combo_copy_presentation(
    const QuantapDSPExplainerFacts* _Nullable facts,
    QuantapDSPComboCopyPresentation* _Nullable out);

QUANTAP_C_BRIDGE_END
