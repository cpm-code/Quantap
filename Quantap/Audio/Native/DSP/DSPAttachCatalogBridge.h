#pragma once

#include <stdint.h>

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

enum {
    quantapLoopAttachKeep = 0,
    quantapLoopAttachLive = 1,
    quantapLoopAttachAbandoned = 2,
    quantapLoopAttachTimeout = 3
};

enum {
    quantapOPRARowSkip = 0,
    quantapOPRARowVendor = 1,
    quantapOPRARowProduct = 2,
    quantapOPRARowEQ = 3
};

int32_t quantap_dsp_loop_attach_wait_poll(int32_t kernelsMatch, int32_t threadActive, int32_t designInFlight);
int32_t quantap_dsp_loop_attach_wait_deadline(void);
int32_t quantap_dsp_loop_attach_may_reuse(int32_t threadActive, int32_t designInFlight);
int32_t quantap_dsp_loop_attach_live_satisfies(int32_t threadActive, int32_t kernelsMatch);
int32_t quantap_dsp_loop_attach_must_build_after_wait(
    int32_t threadActive,
    int32_t dspEnabled,
    int32_t kernelsMatch);
int32_t quantap_dsp_loop_attach_must_adopt_tap_clock(
    int32_t dspEnabled,
    double tapHz,
    double ringHz,
    int32_t liveMultiplier,
    int32_t wantMultiplier);
double quantap_dsp_loop_attach_design_join_seconds(void);
uint64_t quantap_dsp_loop_attach_design_join_poll_ns(void);
int32_t quantap_dsp_loop_attach_join_retains_pipeline(void);

int32_t quantap_opra_refresh_interval_seconds(void);
int32_t quantap_opra_stale_after_seconds(void);
int32_t quantap_opra_row_kind(const char* _Nullable type);
int32_t quantap_opra_accepts_product_type(const char* _Nullable productType);
int32_t quantap_opra_product_subtype(const char* _Nullable raw, char* _Nonnull dest, int32_t cap);
int32_t quantap_opra_is_headphone_subtype(const char* _Nullable subtype);
int32_t quantap_opra_band_accepts(const char* _Nullable type, int32_t hasFrequency);
int32_t quantap_opra_eq_accepts(const char* _Nullable author, int32_t bandCount);
int32_t quantap_opra_snapshot_ok(int32_t vendorCount, int32_t productCount, int32_t eqCount);
int32_t quantap_opra_search_keep(
    const char* _Nullable query,
    const char* _Nullable productName,
    const char* _Nullable vendorName,
    const char* _Nullable productID,
    const char* _Nullable subtype,
    const char* _Nullable blurb,
    int32_t index);

int quantap_dsp_live_pipeline_access_requires_snapshot(void);
const char* quantap_dsp_live_pipeline_access_check_script(void);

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
