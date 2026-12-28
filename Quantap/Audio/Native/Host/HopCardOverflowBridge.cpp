#include "HopCardOverflowBridge.h"

#include <algorithm>
#include <cmath>

namespace quantap {
namespace hopcard {

constexpr double kSliceWidth = 36;
// At 760 pt inner width Music + Source + DAC get 238 pt each after DSP hides; at 1040 pt all 4 fit.
constexpr double kMinExpandedWidth = 236;
constexpr double kOuterSpacing = 12;
constexpr double kGroupSpacing = 8;
constexpr double kWidthEps = 0.001;
constexpr int kSlotCount = quantapHopCardSlotCount;
constexpr int kPriority[] = {
    quantapHopCardSlotHTTPRx,
    quantapHopCardSlotHTTPTx,
    quantapHopCardSlotDSP,
    quantapHopCardSlotTap,
    quantapHopCardSlotDAC,
    quantapHopCardSlotMusic,
};

constexpr bool isHugWeight(double weight) { return weight <= 0; }

int bit(int slot) { return 1 << slot; }

bool hasBit(int32_t mask, int slot) { return (mask & bit(slot)) != 0; }

double groupWeight(int shown, int collapsed) {
    if (shown <= 0) return 1;
    const int hidden = std::max(collapsed, 0);
    const int expanded = shown - hidden;
    if (expanded <= 0) return 0;
    return static_cast<double>(expanded);
}

void columnWidths(
    double totalWidth,
    double spacing,
    const double* weights,
    const double* hugIdeals,
    int count,
    double* outWidths) {
    const double gaps = spacing * static_cast<double>(std::max(count - 1, 0));
    const double avail = std::max(totalWidth - gaps, 0.0);
    double hugTotal = 0;
    double flexWeightTotal = 0;
    for (int i = 0; i < count; ++i) {
        if (isHugWeight(weights[i])) {
            hugTotal += std::max(hugIdeals[i], 0.0);
        } else {
            flexWeightTotal += std::max(weights[i], 0.01);
        }
    }
    if (flexWeightTotal <= 0) {
        if (hugTotal <= 0) {
            const double share = count > 0 ? avail / static_cast<double>(count) : 0;
            for (int i = 0; i < count; ++i) outWidths[i] = share;
            return;
        }
        const double scale = hugTotal > avail && hugTotal > 0 ? avail / hugTotal : 1;
        for (int i = 0; i < count; ++i) outWidths[i] = std::max(hugIdeals[i], 0.0) * scale;
        return;
    }
    double flexAvail = avail - hugTotal;
    double hugScale = 1;
    if (flexAvail < 0) {
        hugScale = hugTotal > 0 ? avail / hugTotal : 1;
        flexAvail = 0;
    }
    for (int i = 0; i < count; ++i) {
        if (isHugWeight(weights[i])) {
            outWidths[i] = std::max(hugIdeals[i], 0.0) * hugScale;
        } else {
            outWidths[i] = flexAvail * (std::max(weights[i], 0.01) / flexWeightTotal);
        }
    }
}

void layoutGroup(
    double groupWidth,
    const int* slots,
    int slotCount,
    int32_t presentMask,
    int32_t collapsedMask,
    double* slotWidths) {
    double weights[kSlotCount];
    double hugs[kSlotCount];
    int indexOf[kSlotCount];
    int n = 0;
    for (int i = 0; i < slotCount; ++i) {
        const int slot = slots[i];
        if (!hasBit(presentMask, slot)) continue;
        indexOf[n] = slot;
        if (hasBit(collapsedMask, slot)) {
            weights[n] = 0;
            hugs[n] = kSliceWidth;
        } else {
            weights[n] = 1;
            hugs[n] = 0;
        }
        ++n;
    }
    if (n == 0) return;
    double widths[kSlotCount];
    columnWidths(groupWidth, kGroupSpacing, weights, hugs, n, widths);
    for (int i = 0; i < n; ++i) slotWidths[indexOf[i]] = widths[i];
}

bool fits(double totalWidth, int32_t presentMask, int32_t collapsedMask, double musicHugWidth, double* slotWidths) {
    for (int i = 0; i < kSlotCount; ++i) slotWidths[i] = 0;

    const int processSlots[] = {quantapHopCardSlotTap, quantapHopCardSlotDSP};
    const int outputSlots[] = {quantapHopCardSlotHTTPTx, quantapHopCardSlotHTTPRx, quantapHopCardSlotDAC};

    int processShown = 0, processCollapsed = 0;
    for (int slot : processSlots) {
        if (!hasBit(presentMask, slot)) continue;
        ++processShown;
        if (hasBit(collapsedMask, slot)) ++processCollapsed;
    }
    int outputShown = 0, outputCollapsed = 0;
    for (int slot : outputSlots) {
        if (!hasBit(presentMask, slot)) continue;
        ++outputShown;
        if (hasBit(collapsedMask, slot)) ++outputCollapsed;
    }

    const bool hasMusic = hasBit(presentMask, quantapHopCardSlotMusic);
    const bool hasProcess = processShown > 0;
    const bool hasOutput = outputShown > 0;

    double weights[3];
    double hugs[3];
    int kinds[3];
    int n = 0;
    auto push = [&](int kind, double weight, double hug) {
        kinds[n] = kind;
        weights[n] = weight;
        hugs[n] = hug;
        ++n;
    };

    if (hasMusic) {
        if (hasBit(collapsedMask, quantapHopCardSlotMusic)) {
            push(0, 0, kSliceWidth);
        } else if (musicHugWidth > 0) {
            push(0, 0, musicHugWidth);
        } else {
            push(0, 1, 0);
        }
    }
    if (hasProcess) {
        const double w = groupWeight(processShown, processCollapsed);
        if (w <= 0) {
            const double ideal =
                kSliceWidth * static_cast<double>(processShown) + kGroupSpacing * static_cast<double>(std::max(processShown - 1, 0));
            push(1, 0, ideal);
        } else {
            push(1, w, 0);
        }
    }
    if (hasOutput) {
        const double w = groupWeight(outputShown, outputCollapsed);
        if (w <= 0) {
            const double ideal =
                kSliceWidth * static_cast<double>(outputShown) + kGroupSpacing * static_cast<double>(std::max(outputShown - 1, 0));
            push(2, 0, ideal);
        } else {
            push(2, w, 0);
        }
    }
    if (n == 0) return true;

    double outer[3];
    columnWidths(totalWidth, kOuterSpacing, weights, hugs, n, outer);
    double musicW = 0, processW = 0, outputW = 0;
    for (int i = 0; i < n; ++i) {
        if (kinds[i] == 0) musicW = outer[i];
        if (kinds[i] == 1) processW = outer[i];
        if (kinds[i] == 2) outputW = outer[i];
    }
    if (hasMusic) slotWidths[quantapHopCardSlotMusic] = musicW;
    if (hasProcess) layoutGroup(processW, processSlots, 2, presentMask, collapsedMask, slotWidths);
    if (hasOutput) layoutGroup(outputW, outputSlots, 3, presentMask, collapsedMask, slotWidths);

    for (int slot = 0; slot < kSlotCount; ++slot) {
        if (!hasBit(presentMask, slot) || hasBit(collapsedMask, slot)) continue;
        const double need = (slot == quantapHopCardSlotMusic && musicHugWidth > 0)
                                ? musicHugWidth
                                : kMinExpandedWidth;
        if (slotWidths[slot] + kWidthEps < need) return false;
    }
    return true;
}

static int expandedCount(int32_t presentMask, int32_t collapsedMask) {
    int n = 0;
    for (int slot = 0; slot < kSlotCount; ++slot) {
        if (hasBit(presentMask, slot) && !hasBit(collapsedMask, slot)) ++n;
    }
    return n;
}

} // namespace hopcard
} // namespace quantap

extern "C" {

double quantap_hop_card_slice_width(void) { return quantap::hopcard::kSliceWidth; }
double quantap_hop_card_min_expanded_width(void) { return quantap::hopcard::kMinExpandedWidth; }
double quantap_hop_card_outer_spacing(void) { return quantap::hopcard::kOuterSpacing; }
double quantap_hop_card_group_spacing(void) { return quantap::hopcard::kGroupSpacing; }

double quantap_hop_card_group_weight(int shown, int collapsed) {
    return quantap::hopcard::groupWeight(shown, collapsed);
}

int quantap_hop_card_overflow_priority(int slot) {
    for (int i = 0; i < quantap::hopcard::kSlotCount; ++i) {
        if (quantap::hopcard::kPriority[i] == slot) return i;
    }
    return quantap::hopcard::kSlotCount;
}

int quantap_stage_card_row_column_widths(
    double totalWidth,
    double spacing,
    const double* weights,
    const double* hugIdeals,
    int count,
    double* outWidths) {
    if (count <= 0) return 0;
    if (weights == nullptr || hugIdeals == nullptr || outWidths == nullptr) return 0;
    quantap::hopcard::columnWidths(totalWidth, spacing, weights, hugIdeals, count, outWidths);
    return 1;
}

int32_t quantap_hop_card_overflow_hide_mask(
    double totalWidth,
    int32_t presentMask,
    int32_t userCollapsedMask,
    double musicHugWidth) {
    if (!(totalWidth > 0) || presentMask == 0) return 0;
    const int32_t user = userCollapsedMask & presentMask;
    int32_t hide = 0;
    double widths[quantap::hopcard::kSlotCount];
    if (quantap::hopcard::fits(totalWidth, presentMask, user, musicHugWidth, widths)) {
        return 0;
    }
    for (int slot : quantap::hopcard::kPriority) {
        if (!quantap::hopcard::hasBit(presentMask, slot)) continue;
        if (quantap::hopcard::hasBit(user, slot)) continue;
        if (quantap::hopcard::hasBit(hide, slot)) continue;
        if (quantap::hopcard::expandedCount(presentMask, user | hide) <= 1) break;
        hide |= quantap::hopcard::bit(slot);
        // Overflow cards collapse to a 36 pt slice rather than leaving the row.
        if (quantap::hopcard::fits(totalWidth, presentMask, user | hide, musicHugWidth, widths)) {
            return hide;
        }
    }
    return hide;
}

} // extern "C"
