#include "PolicyTables.h"
#include "QuantapDbLin.hpp"

#include <algorithm>
#include <cmath>

extern "C" {

#include "DACAUHALBridgeVolume.h"

void quantap_volume_chrome_defaults(
    int* percentMin,
    int* percentMax,
    int* safetyPercent,
    int* unknownDACFirstSwitchPercent,
    float* defaultDecibelResolution,
    float* softwareDecibelLo,
    float* softwareDecibelHi,
    float* releasePCMToleranceDb,
    double* chipMuteThreshold) {
    if (percentMin) *percentMin = 0;
    if (percentMax) *percentMax = 100;
    if (safetyPercent) *safetyPercent = 40;
    if (unknownDACFirstSwitchPercent) *unknownDACFirstSwitchPercent = 10;
    if (defaultDecibelResolution) *defaultDecibelResolution = 0.1f;
    if (softwareDecibelLo) *softwareDecibelLo = -60.0f;
    if (softwareDecibelHi) *softwareDecibelHi = 0.0f;
    if (releasePCMToleranceDb) *releasePCMToleranceDb = 1.5f;
    if (chipMuteThreshold) *chipMuteThreshold = 0.0001;
}

int quantap_volume_default_percent(void) { return 25; }

namespace {

constexpr double kFloorUnmutedScalar = 0.0002;

float defaultDecibelResolution() {
    float v = 0.5f;
    quantap_volume_chrome_defaults(
        nullptr, nullptr, nullptr, nullptr, &v, nullptr, nullptr, nullptr, nullptr);
    return v;
}

} // namespace

int quantap_volume_clamp_safety_percent(int percent) {
    if (percent == 60 || percent == 80 || percent == 100) return percent;
    return 40;
}

int quantap_volume_clamp_percent_at(int value, int allowAboveSafety, int safetyPercent) {
    int lo = 0, hi = 100;
    quantap_volume_chrome_defaults(&lo, &hi, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr);
    const int safety = quantap_volume_clamp_safety_percent(safetyPercent);
    const int capped = std::min(hi, std::max(lo, value));
    return allowAboveSafety ? capped : std::min(safety, capped);
}

int quantap_volume_clamp_percent(int value, int allowAboveSafety) {
    int safety = 40;
    quantap_volume_chrome_defaults(nullptr, nullptr, &safety, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr);
    return quantap_volume_clamp_percent_at(value, allowAboveSafety, safety);
}

double quantap_volume_clamp_scalar_at(double value, int allowAboveSafety, int safetyPercent) {
    const double lo = 0.0;
    const double hi = 1.0;
    const double safety = static_cast<double>(quantap_volume_clamp_safety_percent(safetyPercent)) / 100.0;
    if (!std::isfinite(value)) return allowAboveSafety ? hi : safety;
    const double scalar = std::min(hi, std::max(lo, value));
    return allowAboveSafety ? scalar : std::min(safety, scalar);
}

int quantap_volume_percent_from_scalar(double value) {
    if (!std::isfinite(value)) return 100;
    const double clamped = std::min(1.0, std::max(0.0, value));
    return quantap_volume_clamp_percent(static_cast<int>(std::llround(clamped * 100.0)), 1);
}

float quantap_volume_scalar_from_percent(int percent) {
    return static_cast<float>(quantap_volume_clamp_percent(percent, 1)) / 100.0f;
}

float quantap_volume_snap_decibels(float value, float rangeLo, float rangeHi, float resolution) {
    const float lo = std::min(rangeLo, rangeHi);
    const float hi = std::max(rangeLo, rangeHi);
    if (!std::isfinite(value)) return hi;
    const float step = (std::isfinite(resolution) && resolution > 0.0f) ? resolution : defaultDecibelResolution();
    return std::min(hi, std::max(lo, std::round(value / step) * step));
}

float quantap_volume_decibels(double scalar, float rangeLo, float rangeHi, float resolution) {
    const float s = static_cast<float>(std::min(1.0, std::max(0.0, std::isfinite(scalar) ? scalar : 1.0)));
    const float lo = std::min(rangeLo, rangeHi);
    const float hi = std::max(rangeLo, rangeHi);
    return quantap_volume_snap_decibels(lo + (hi - lo) * s, lo, hi, resolution);
}

double quantap_volume_scalar_from_decibels(float decibels, float rangeLo, float rangeHi) {
    const float lo = std::min(rangeLo, rangeHi);
    const float hi = std::max(rangeLo, rangeHi);
    const float span = hi - lo;
    if (!(span > 0.0f) || !std::isfinite(decibels)) return 1.0;
    const float clamped = std::min(hi, std::max(lo, decibels));
    return static_cast<double>((clamped - lo) / span);
}

float quantap_volume_linear_gain_db(float decibels, int muted, int stages) {
    if (muted) return 0.0f;
    if (!std::isfinite(decibels)) return 1.0f;
    if (decibels >= 0.0f) return 1.0f;
    const int n = std::max(1, stages);
    return quantap::dbToLin(std::max(decibels, -120.0f) * static_cast<float>(n));
}

int quantap_volume_slider_is_silent(double scalar, int muted) {
    double threshold = 0.0001;
    quantap_volume_chrome_defaults(
        nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, &threshold);
    const double s = std::isfinite(scalar) ? scalar : 1.0;
    return quantap_dac_volume_chip_muted(s, muted, threshold);
}

float quantap_volume_linear_gain(double scalar, int muted, float rangeLo, float rangeHi, int stages) {
    if (muted) return 0.0f;
    const double s = std::min(1.0, std::max(0.0, std::isfinite(scalar) ? scalar : 1.0));
    if (quantap_volume_slider_is_silent(s, 0) != 0) return 0.0f;
    if (s >= 1.0) return 1.0f;
    const float db = quantap_volume_decibels(s, rangeLo, rangeHi, defaultDecibelResolution());
    return quantap_volume_linear_gain_db(db, 0, stages);
}

int quantap_volume_serial_attenuator_stages(void) {
    // Channel elements are parked at 0 dB; only master carries the volume.
    return 1;
}

double quantap_volume_at_cap_slop(void) { return 0.0005; }

static double volumeSafetyScalar(int safetyPercent) {
    int percentMax = 100;
    quantap_volume_chrome_defaults(
        nullptr, &percentMax, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr);
    const double denom = percentMax > 0 ? static_cast<double>(percentMax) : 100.0;
    return static_cast<double>(quantap_volume_clamp_safety_percent(safetyPercent)) / denom;
}

int quantap_volume_louder_blocked(double scalar, int safetyPercent) {
    if (!std::isfinite(scalar)) return 1;
    return scalar >= volumeSafetyScalar(safetyPercent) - quantap_volume_at_cap_slop() ? 1 : 0;
}

int quantap_volume_set_clears_mute(double scalar) {
    return (std::isfinite(scalar) && quantap_volume_slider_is_silent(scalar, 0) == 0) ? 1 : 0;
}

int quantap_volume_above_safety_slop(double scalar, int safetyPercent) {
    return scalar > volumeSafetyScalar(safetyPercent) + quantap_volume_at_cap_slop() ? 1 : 0;
}

double quantap_volume_clamped_output_scalar(double value, int safetyPercent) {
    const double clamped = quantap_volume_clamp_scalar_at(value, 1, safetyPercent);
    const int pct = quantap_volume_clamp_percent_at(
        quantap_volume_percent_from_scalar(clamped), 0, safetyPercent);
    return static_cast<double>(quantap_volume_scalar_from_percent(pct));
}

double quantap_volume_nudge_capped_scalar(
    double current, int steps, int hasRange, float rangeLo, float rangeHi, int safetyPercent, float resolution) {
    const double cap = volumeSafetyScalar(safetyPercent);
    if (steps > 0 && quantap_volume_louder_blocked(current, safetyPercent) != 0) {
        return std::isfinite(current) ? current : cap;
    }
    const float step = (std::isfinite(resolution) && resolution > 0.0f) ? resolution : defaultDecibelResolution();
    const double next = quantap_volume_nudged_scalar(current, steps, hasRange, rangeLo, rangeHi, step);
    return quantap_volume_clamp_scalar_at(next, steps <= 0 ? 1 : 0, safetyPercent);
}

double quantap_volume_nudged_scalar(double scalar, int steps, int hasRange, float rangeLo, float rangeHi, float resolution) {
    const double current = std::min(1.0, std::max(0.0, std::isfinite(scalar) ? scalar : 1.0));
    if (steps == 0) return current;
    if (hasRange) {
        const float lo = std::min(rangeLo, rangeHi);
        const float hi = std::max(rangeLo, rangeHi);
        const float step = (std::isfinite(resolution) && resolution > 0.0f) ? resolution : defaultDecibelResolution();
        if (quantap_volume_slider_is_silent(current, 0) != 0) {
            if (steps < 0) return 0.0;
            if (steps == 1) return kFloorUnmutedScalar;
            const float next = quantap_volume_snap_decibels(lo + static_cast<float>(steps - 1) * step, lo, hi, step);
            return std::max(kFloorUnmutedScalar, quantap_volume_scalar_from_decibels(next, lo, hi));
        }
        const float db = quantap_volume_decibels(current, lo, hi, step);
        const float rawNext = db + static_cast<float>(steps) * step;
        if (steps < 0) {
            if (db <= lo + step * 0.5f || rawNext < lo - step * 0.5f) return 0.0;
            const float next = quantap_volume_snap_decibels(rawNext, lo, hi, step);
            if (next <= lo + step * 0.5f) return kFloorUnmutedScalar;
            return quantap_volume_scalar_from_decibels(next, lo, hi);
        }
        const float next = quantap_volume_snap_decibels(rawNext, lo, hi, step);
        return std::max(kFloorUnmutedScalar, quantap_volume_scalar_from_decibels(next, lo, hi));
    }
    const int nextPct = quantap_volume_clamp_percent(quantap_volume_percent_from_scalar(current) + steps, 1);
    return static_cast<double>(quantap_volume_scalar_from_percent(nextPct));
}

float quantap_volume_analog_decibels(double scalar, float rangeLo, float rangeHi, int stages) {
    const int n = stages > 1 ? stages : 1;
    return quantap_volume_decibels(scalar, rangeLo, rangeHi, defaultDecibelResolution()) * static_cast<float>(n);
}

double quantap_volume_scalar_preserving_analog(float analogDb, float rangeLo, float rangeHi, int stages) {
    if (!std::isfinite(analogDb)) return 1.0;
    const int n = stages > 1 ? stages : 1;
    const float lo = std::min(rangeLo, rangeHi);
    const float hi = std::max(rangeLo, rangeHi);
    const float perStage = analogDb / static_cast<float>(n);
    const float displayed = std::min(hi, std::max(lo, perStage));
    return quantap_volume_scalar_from_decibels(displayed, lo, hi);
}

double quantap_unit_volume_bump_scalar(
    double slider, double bumpDb, float rangeLo, float rangeHi, float ceilingDb) {
    if (!std::isfinite(bumpDb) || !std::isfinite(rangeLo) || !std::isfinite(rangeHi) ||
        !std::isfinite(ceilingDb) ||
        !(bumpDb > quantap_dac_volume_bump_epsilon_db()) ||
        !std::isfinite(slider) ||
        quantap_volume_slider_is_silent(slider, 0) != 0) {
        return slider;
    }
    const float lo = std::min(rangeLo, rangeHi);
    const float hi = std::max(rangeLo, rangeHi);
    const float current = quantap_volume_decibels(slider, lo, hi, defaultDecibelResolution());
    const float bump = static_cast<float>(bumpDb);
    const float aboveLo = std::max(0.0f, current - lo);
    const float effectiveBump = (bump > 0.0f && aboveLo < bump) ? aboveLo : bump;
    const float summed = current + effectiveBump;
    const float aboveFloor = summed >= lo ? summed : lo;
    const float underCeiling = ceilingDb < aboveFloor ? ceilingDb : aboveFloor;
    const float capped = hi < underCeiling ? hi : underCeiling;
    const double bumped = quantap_volume_scalar_from_decibels(capped, lo, hi);
    return std::max(slider, bumped);
}

int quantap_volume_peq_cap_pins_db(
    double slider, double lowersDb, float rangeLo, float rangeHi, float ceilingDb) {
    if (!std::isfinite(slider) || !std::isfinite(lowersDb)) return 0;
    if (!(lowersDb > quantap_dac_volume_bump_epsilon_db())) return 0;
    if (quantap_volume_slider_is_silent(slider, 0) != 0) return 0;
    const float lo = std::min(rangeLo, rangeHi);
    const float hi = std::max(rangeLo, rangeHi);
    if (!std::isfinite(lo) || !std::isfinite(hi) || !(hi > lo)) return 0;
    const float step = defaultDecibelResolution();
    const float current = quantap_volume_decibels(slider, lo, hi, step);
    float ceiling = std::isfinite(ceilingDb) ? ceilingDb : hi;
    if (ceiling > hi) ceiling = hi;
    if (ceiling < lo) ceiling = lo;
    const float remaining = ceiling - current;
    return (static_cast<float>(lowersDb) + 1e-3f >= remaining) ? 1 : 0;
}

int quantap_volume_peq_cap_mark_percent(
    double lowersDb, float rangeLo, float rangeHi, float ceilingDb, int safetyPercent) {
    if (!std::isfinite(lowersDb) || !(lowersDb > quantap_dac_volume_bump_epsilon_db())) return -1;
    const float lo = std::min(rangeLo, rangeHi);
    const float hi = std::max(rangeLo, rangeHi);
    if (!std::isfinite(lo) || !std::isfinite(hi)) return -1;
    float ceiling = std::isfinite(ceilingDb) ? ceilingDb : hi;
    if (ceiling > hi) ceiling = hi;
    if (ceiling < lo) ceiling = lo;
    const float step = defaultDecibelResolution();
    if (!(static_cast<float>(lowersDb) > step * 0.5f)) return -1;
    const float markDb = ceiling - static_cast<float>(lowersDb);
    const float shown = markDb < lo ? lo : markDb;
    const double scalar = quantap_volume_scalar_from_decibels(shown, lo, hi);
    const int percent = quantap_volume_percent_from_scalar(scalar);
    const int cap = quantap_volume_clamp_safety_percent(safetyPercent);
    if (percent >= cap) return -1;
    return percent < 0 ? 0 : percent;
}

float quantap_volume_clamp_unit_gain(float gain) {
    if (!std::isfinite(gain)) return 0.f;
    return std::min(1.f, std::max(0.f, gain));
}

float quantap_volume_clamp_unit_scalar_or_unity(float scalar) {
    if (!std::isfinite(scalar)) return 1.f;
    return std::min(1.f, std::max(0.f, scalar));
}

int quantap_volume_scalar_moved(double current, double queued) {
    return std::fabs(current - queued) > quantap_volume_at_cap_slop() ? 1 : 0;
}

int quantap_dac_volume_external_change_plan(
    int hardwareOwned,
    int handoffRunning,
    int hasChip,
    float chipDb,
    float lastWrittenTargetDb,
    int hasLastObserved,
    float lastObservedDb,
    float rangeLo,
    float rangeHi,
    int stages,
    double* outSliderScalar) {
    if (outSliderScalar != nullptr) {
        *outSliderScalar = 0.0;
    }
    // Software mode parks the chip at 0 dB; never treat that park as a slider change.
    if (hardwareOwned == 0 || handoffRunning != 0 || hasChip == 0) {
        return 0;
    }
    if (!std::isfinite(chipDb)) {
        return 0;
    }
    // Echo of our own Feature Unit write, including a half-step (0.25 dB) skip.
    if (quantap_dac_volume_needs_write(1, chipDb, lastWrittenTargetDb) == 0) {
        return 0;
    }
    // Stale pre-write observation (slow chip) is not an external change.
    if (hasLastObserved != 0 &&
        quantap_dac_volume_needs_write(1, chipDb, lastObservedDb) == 0) {
        return 0;
    }
    const double scalar =
        quantap_volume_scalar_preserving_analog(chipDb, rangeLo, rangeHi, stages);
    if (outSliderScalar != nullptr) {
        *outSliderScalar = scalar;
    }
    return 1;
}

} // extern "C"
