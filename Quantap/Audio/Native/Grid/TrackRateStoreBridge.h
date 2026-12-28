#pragma once

#include <stdint.h>

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

typedef struct QuantapTrackRateStore QuantapTrackRateStore;

/// Allocate a store for `path`. Does not open SQLite until warm-open or first
/// lookup / remember / remove / clear.
QuantapTrackRateStore* _Nullable quantap_track_rate_store_create(const char* path);

void quantap_track_rate_store_close(QuantapTrackRateStore* _Nullable store);

/// Open, migrate, and prepare statements. Idempotent once ready.
int32_t quantap_track_rate_store_warm_open(QuantapTrackRateStore* _Nullable store);

int32_t quantap_track_rate_store_is_ready(QuantapTrackRateStore* _Nullable store);

/// Returns 1 and writes `outRate` on a hit. Miss or failure returns 0.
int32_t quantap_track_rate_store_lookup(
    QuantapTrackRateStore* _Nullable store,
    int64_t key,
    int64_t* _Nullable outRate);

/// Insert or replace a grid-rate raw value (0...5). Invalid rate fails closed.
int32_t quantap_track_rate_store_remember(
    QuantapTrackRateStore* _Nullable store,
    int64_t key,
    int64_t rate);

/// Drop one key. Missing file or absent row succeeds without creating a DB.
int32_t quantap_track_rate_store_remove(QuantapTrackRateStore* _Nullable store, int64_t key);

/// Drop every row. Missing file succeeds without creating a DB. A warm
/// connection stays ready for the next park lookup.
int32_t quantap_track_rate_store_clear_all(QuantapTrackRateStore* _Nullable store);

/// Only a damaged file is worth deleting a user's remembered rates for.
int32_t quantap_track_rate_store_recreates_after_open_failure(int32_t code);

int32_t quantap_track_rate_store_busy_timeout_ms(void);

QUANTAP_C_BRIDGE_END
