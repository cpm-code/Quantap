#include "AlbumBadgeHuntHintBridge.h"

#include "GridHuntListen.h"
#include "GridHuntListenState.h"

#include <atomic>

namespace {

std::atomic<int32_t> gAlbumBadgeHint{quantapAlbumBadgeHintNone};

int32_t loadHint() {
    const int32_t hint = gAlbumBadgeHint.load(std::memory_order_relaxed);
    if (hint == quantapAlbumBadgeHintLossless || hint == quantapAlbumBadgeHintHiResLossless) {
        return hint;
    }
    return quantapAlbumBadgeHintNone;
}

int rateInHintFamily(int32_t hint, double hz) {
    const int bit = quantap_grid_hunt_rate_mask_bit(hz);
    if (bit < 0) return 0;
    if (hint == quantapAlbumBadgeHintLossless) return bit <= 1 ? 1 : 0;
    if (hint == quantapAlbumBadgeHintHiResLossless) return bit >= 2 ? 1 : 0;
    return 0;
}

} // namespace

extern "C" {

void quantap_grid_hunt_set_album_badge_hint(int32_t hint) {
    if (hint == quantapAlbumBadgeHintLossless || hint == quantapAlbumBadgeHintHiResLossless) {
        gAlbumBadgeHint.store(hint, std::memory_order_relaxed);
        return;
    }
    gAlbumBadgeHint.store(quantapAlbumBadgeHintNone, std::memory_order_relaxed);
}

int32_t quantap_grid_hunt_album_badge_hint(void) {
    return loadHint();
}

double quantap_grid_hunt_album_badge_hint_park_hz(void) {
    const int32_t hint = loadHint();
    if (hint == quantapAlbumBadgeHintNone) return 0;
    const int count = quantap_grid_hunt_order_count();
    for (int i = 0; i < count; ++i) {
        const double hz = quantap_grid_hunt_order_hz(i);
        if (rateInHintFamily(hint, hz) != 0) return hz;
    }
    return 0;
}

const char* quantap_grid_hunt_album_badge_hint_label(void) {
    switch (loadHint()) {
    case quantapAlbumBadgeHintLossless:
        return "lossless";
    case quantapAlbumBadgeHintHiResLossless:
        return "hi-res";
    default:
        return "none";
    }
}

void quantap_grid_hunt_album_badge_prioritize_queue(double* queue, int count) {
    if (queue == nullptr || count <= 1) return;
    const int32_t hint = loadHint();
    if (hint == quantapAlbumBadgeHintNone) return;
    const int n = count < quantapGridHuntRateCount ? count : quantapGridHuntRateCount;
    uint32_t present = 0;
    for (int i = 0; i < n; ++i) {
        const int bit = quantap_grid_hunt_rate_mask_bit(queue[i]);
        if (bit >= 0) present |= (uint32_t)(1u << bit);
    }
    double reordered[quantapGridHuntRateCount];
    int outCount = 0;
    const int orderCount = quantap_grid_hunt_order_count();
    for (int i = 0; i < orderCount && outCount < n; ++i) {
        const double hz = quantap_grid_hunt_order_hz(i);
        const int bit = quantap_grid_hunt_rate_mask_bit(hz);
        if (bit < 0 || (present & (uint32_t)(1u << bit)) == 0) continue;
        if (rateInHintFamily(hint, hz) == 0) continue;
        reordered[outCount++] = hz;
        present &= ~(uint32_t)(1u << bit);
    }
    for (int i = 0; i < n && outCount < n; ++i) {
        const int bit = quantap_grid_hunt_rate_mask_bit(queue[i]);
        if (bit >= 0 && (present & (uint32_t)(1u << bit)) == 0) continue;
        reordered[outCount++] = queue[i];
        if (bit >= 0) present &= ~(uint32_t)(1u << bit);
    }
    for (int i = 0; i < outCount; ++i) {
        queue[i] = reordered[i];
    }
}

} // extern "C"
