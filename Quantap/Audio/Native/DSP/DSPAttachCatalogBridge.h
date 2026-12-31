#pragma once

#include <stdint.h>

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

enum {
    quantapOPRARowSkip = 0,
    quantapOPRARowVendor = 1,
    quantapOPRARowProduct = 2,
    quantapOPRARowEQ = 3
};

#if defined(__cplusplus) || !defined(__OBJC__)
int32_t quantap_dsp_loop_attach_must_adopt_tap_clock(
    int32_t dspEnabled,
    double tapHz,
    double ringHz,
    int32_t liveMultiplier,
    int32_t wantMultiplier);
#endif

int32_t quantap_opra_refresh_interval_seconds(void);
int32_t quantap_opra_stale_after_seconds(void);
int32_t quantap_opra_row_kind(const char* _Nullable type);
int32_t quantap_opra_accepts_product_type(const char* _Nullable productType);
int32_t quantap_opra_product_subtype(const char* _Nullable raw, char* _Nonnull dest, int32_t cap);
int32_t quantap_opra_is_headphone_subtype(const char* _Nullable subtype);
int32_t quantap_opra_band_accepts(const char* _Nullable type, int32_t hasFrequency);
int32_t quantap_opra_eq_accepts(const char* _Nullable author, int32_t bandCount);
int32_t quantap_opra_snapshot_ok(int32_t vendorCount, int32_t productCount, int32_t eqCount);

int32_t quantap_hybrid_delayed_click_mix(
    int32_t length,
    int32_t peakIndex,
    double* _Nullable out,
    int32_t outCap);

int32_t quantap_hybrid_click_combined(
    const double* _Nullable linear,
    const double* _Nullable alignedMin,
    int32_t count,
    double* _Nullable out);

QUANTAP_C_BRIDGE_END
