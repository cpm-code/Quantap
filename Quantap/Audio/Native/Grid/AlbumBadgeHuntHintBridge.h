#pragma once

#include <stdint.h>

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

enum {
    quantapAlbumBadgeHintNone = 0,
    quantapAlbumBadgeHintLossless = 1,
    quantapAlbumBadgeHintHiResLossless = 2
};

void quantap_grid_hunt_set_album_badge_hint(int32_t hint);
int32_t quantap_grid_hunt_album_badge_hint(void);
double quantap_grid_hunt_album_badge_hint_park_hz(void);
#if defined(__cplusplus) || !defined(__OBJC__)
const char* _Nonnull quantap_grid_hunt_album_badge_hint_label(void);
void quantap_grid_hunt_album_badge_prioritize_queue(double* _Nullable queue, int count);
#endif

QUANTAP_C_BRIDGE_END
