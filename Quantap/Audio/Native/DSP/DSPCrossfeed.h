#pragma once

#include <stdint.h>

#include "QuantapCBridge.h"

QUANTAP_EXTERN_C_BEGIN

/// Headphone crossfeed code: bits 0-1 preset (Off=0, Subtle=1, Natural=2, Wide=3), bit 2 bass-centre.
enum {
    quantapCrossfeedOff = 0,
    quantapCrossfeedSubtle = 1,
    quantapCrossfeedNatural = 2,
    quantapCrossfeedWide = 3,
    quantapCrossfeedPresetMask = 3,
    quantapCrossfeedBassCentre = 4,
    quantapCrossfeedCodeMask = 7,
};

/// Cross path on side signal only: `delaySamples` + 2nd-order critically damped bilinear LP at `cutoffHz` (total LF delay = `tauSeconds`).
typedef struct QuantapCrossfeedDesign {
    double sampleRate;
    double tauSeconds;
    double cutoffHz;
    double feedRatio; /// gx: contralateral over ipsilateral level at DC
    double crossGain; /// g = gx / (1 + gx)
    double w0;        /// tan(π·fc/fs)
    double a1;        /// low-pass feedback (w0 − 1)/(w0 + 1)
    double b;         /// low-pass feedforward w0/(1 + w0)
    double gb;        /// crossGain · b
    double delaySamples;
    double bassA1;    /// bass-centre 100 Hz low-pass feedback
    double bassB;     /// bass-centre 100 Hz low-pass feedforward
    double bassDepth; /// β, 0 when the option is off
    int32_t preset;
    int32_t active;
} QuantapCrossfeedDesign;

#if defined(__cplusplus) || !defined(__OBJC__)
double quantap_crossfeed_max_delay_seconds(void);
/// Off<->on crossfade (raised cosine).
double quantap_crossfeed_fade_seconds(void);
/// Preset<->preset parameter slew (linear).
double quantap_crossfeed_slew_seconds(void);
#endif

int32_t quantap_crossfeed_code_make(int32_t preset, int32_t bassCentre);
int32_t quantap_crossfeed_code_preset(int32_t code);
int32_t quantap_crossfeed_code_bass_centre(int32_t code);
int32_t quantap_crossfeed_code_clamp(int32_t code);
int32_t quantap_crossfeed_restore_code(int32_t hasSaved, int32_t saved);

#if defined(__cplusplus) || !defined(__OBJC__)
/// Fills `out` for `code` at `sampleRate` (clamped 8..768 kHz).
void quantap_crossfeed_design(int32_t code, double sampleRate, QuantapCrossfeedDesign* _Nullable out);
#endif

QUANTAP_EXTERN_C_END
