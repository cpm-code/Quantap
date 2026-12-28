#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#ifdef __clang__
#pragma clang assume_nonnull begin
#endif

/// Ingest depthVerdict for TapGridWindowVoter; do not use sliding-grid fold here (tables differ).
typedef enum QuantapTapDepthKind : int32_t {
    quantapTapDepthPerfect16 __attribute__((swift_name("perfect16"))) = 0,
    quantapTapDepthPerfect24 __attribute__((swift_name("perfect24"))) = 1,
    quantapTapDepthModified24 __attribute__((swift_name("modified24"))) = 2
} __attribute__((enum_extensibility(open))) QuantapTapDepthKind;

enum {
    quantapTapPayloadUnknown = 0,
    quantapTapPayloadFloat32 = 1,
    quantapTapPayloadInt16 = 2,
    quantapTapPayloadInt24 = 3,
    quantapTapPayloadFloat24 = 4,
    quantapTapPayloadModified24 = 5
};

typedef struct QuantapTapDepthPresentation {
    char confirmTokenBuf[24];
    char windowNameBuf[40];
    int32_t isBitPerfect;
} QuantapTapDepthPresentation;

void quantap_tap_depth_presentation(int32_t code, QuantapTapDepthPresentation* _Nullable out);
int32_t quantap_tap_depth_parse_confirm(const char* _Nullable name);

int quantap_tap_depth_verdict(
    int padZeros,
    int padMaterialStrays,
    int padConsidered,
    int windowFrames,
    float minPadRateForScaled16);

#if defined(__cplusplus) || !defined(__OBJC__)
double quantap_tap_pack_cadence_tol(void);
double quantap_tap_pack_input_rate(double mix, double tapASBD, int ioStartArmed);
#endif
int quantap_tap_pack_cadence_allows(double measuredHz, double packHz, int lost);
#if defined(__cplusplus) || !defined(__OBJC__)
/// Same-rate keep while locked; ignores `lost` so gapless blips still pack.
int quantap_tap_pack_may_gapless_keep(double packHz, double trustedHz, int lost);
#endif
int quantap_tap_cadence_window_matches_wanted(double measuredHz, double wantHz, int lost);

#ifdef __clang__
#pragma clang assume_nonnull end
#endif

#ifdef __cplusplus
}
#endif
