#include "SpectrumFFTInternal.hpp"
#include <memory>
#include "SpectrumPolicyDoor.h"
#include "SpectrumTraceBuild.h"
#include "AudioDeadlineShared.h"
#include "SpectrumFFT.h"
#include <cmath>
#include <cstdio>
#include "SpectrumPresentClock.hpp"
#include <algorithm>

double* quantap_spectrum_hop_state_power_work(QuantapSpectrumHopState* hop, int count) {
    if (hop == nullptr || count <= 0) {
        return nullptr;
    }
    if (static_cast<int>(hop->powerWork.size()) != count) {
        hop->powerWork.assign(static_cast<size_t>(count), 0.0);
    }
    return hop->powerWork.data();
}

double* quantap_spectrum_hop_state_hold_until(QuantapSpectrumHopState* hop) {
    if (hop == nullptr || hop->secondaryHoldUntil.empty()) {
        return nullptr;
    }
    return hop->secondaryHoldUntil.data();
}

void quantap_spectrum_hop_state_clear_secondary(QuantapSpectrumHopState* hop) {
    if (hop == nullptr) {
        return;
    }
    hop->magDbSecondary.clear();
    hop->magDbSecondarySpare.clear();
    hop->secondaryHoldUntil.clear();
}

void quantap_spectrum_hop_state_ensure_secondary(QuantapSpectrumHopState* hop, int count, float fill) {
    if (hop == nullptr || count < 0) {
        return;
    }
    if (static_cast<int>(hop->magDbSecondary.size()) != count) {
        if (count == 0) {
            hop->magDbSecondary.clear();
            hop->secondaryHoldUntil.clear();
            return;
        }
        hop->magDbSecondary.assign(static_cast<size_t>(count), fill);
        hop->secondaryHoldUntil.assign(static_cast<size_t>(count), 0.0);
    }
}

const float* quantap_spectrum_hop_state_mag_db(const QuantapSpectrumHopState* hop, int other) {
    if (hop == nullptr) {
        return nullptr;
    }
    const auto& live = other ? hop->magDbOther : hop->magDb;
    return live.empty() ? nullptr : live.data();
}

int quantap_spectrum_hop_state_secondary_count(const QuantapSpectrumHopState* hop) {
    if (hop == nullptr) {
        return 0;
    }
    return static_cast<int>(hop->magDbSecondary.size());
}

const float* quantap_spectrum_hop_state_secondary(const QuantapSpectrumHopState* hop) {
    if (hop == nullptr || hop->magDbSecondary.empty()) {
        return nullptr;
    }
    return hop->magDbSecondary.data();
}

void quantap_spectrum_hop_state_lane(
    const QuantapSpectrumHopState* hop,
    int slot,
    int wantSecondary,
    QuantapSpectrumHopLane* out) {
    if (out == nullptr) {
        return;
    }
    *out = QuantapSpectrumHopLane{};
    if (hop == nullptr) {
        return;
    }
    out->db = quantap_spectrum_hop_state_mag_db(hop, slot);
    out->dbCount = quantap_spectrum_hop_state_paint_live_count(hop, slot);
    if (wantSecondary == 0) {
        return;
    }
    out->secondary = quantap_spectrum_hop_state_secondary(hop);
    out->secondaryCount = quantap_spectrum_hop_state_secondary_count(hop);
}

extern "C" double quantap_pcm_min_rate(void);

extern "C" {

/// Flat magnitude → dB with program tilt for the sync preview, using a temporary FFT kernel.
int quantap_spectrum_paint_flat_magnitude_db(
    const double* magnitude,
    int binCount,
    double sampleRate,
    int fftSize,
    double slopeDbPerOctave,
    double floorDb,
    float* outDb,
    int outCap) {
    if (magnitude == nullptr || outDb == nullptr || binCount <= 0 || outCap < binCount || fftSize <= 0) {
        return 0;
    }
    if (!(sampleRate >= quantap_pcm_min_rate())) {
        return 0;
    }
    QuantapSpectrumTrio trio{};
    quantap_spectrum_trio_create(&trio);
    if (trio.fft == nullptr) {
        return 0;
    }
    for (int i = 0; i < binCount; ++i) {
        outDb[i] = static_cast<float>(floorDb);
    }
    quantap_spectrum_fft_kernel_prepare_paint(
        trio.fft, binCount, sampleRate, fftSize, 0.0, slopeDbPerOctave);
    quantap_spectrum_fft_kernel_paint_db(trio.fft, magnitude, binCount, floorDb, outDb);
    quantap_spectrum_trio_destroy(&trio);
    return binCount;
}

double quantap_spectrum_recording_floor_window_seconds(double sampleRate) {
    const double rate =
        std::isfinite(sampleRate) && sampleRate >= quantap_pcm_min_rate() ? sampleRate : kPCMMinRate;
    constexpr int kIOProcWindowCount = 54;
    constexpr int kIOProcFrames = 4096;
    return static_cast<double>(kIOProcWindowCount * kIOProcFrames) / rate;
}

double quantap_spectrum_recording_floor_exclude_grid_db(int gridBits) {
    if (gridBits == 16 || gridBits == 24) {
        return quantap_spectrum_bit_floor_card_level_db(gridBits);
    }
    return -INFINITY;
}

double quantap_spectrum_recording_floor_exact_level_db(int bits) {
    const int n = bits > 0 ? bits : 1;
    return -(20.0 * std::log10(2.0) * static_cast<double>(n));
}

double quantap_spectrum_recording_floor_rounded_level_db(int bits) {
    return std::round(quantap_spectrum_recording_floor_exact_level_db(bits) * 100.0) / 100.0;
}

double quantap_spectrum_recording_floor_display_level_db(double levelDb, int gridBits) {
    int bits = 0;
    if (quantap_spectrum_recording_floor_aligned_bit_depth(levelDb, &bits) == 0) {
        return -INFINITY;
    }
    if ((gridBits == 16 || gridBits == 24) && bits >= gridBits) {
        return -INFINITY;
    }
    return quantap_spectrum_recording_floor_rounded_level_db(bits);
}

int quantap_spectrum_recording_floor_is_meaningful(double levelDb, int gridBits) {
    return std::isfinite(quantap_spectrum_recording_floor_display_level_db(levelDb, gridBits)) ? 1 : 0;
}

static void quantap_spectrum_copy_dash(char* out, int cap) {
    if (out == nullptr || cap <= 0) return;
    std::snprintf(out, static_cast<size_t>(cap), "—");
}

void quantap_spectrum_note_label(double hz, char* out, int cap) {
    if (out == nullptr || cap <= 0) return;
    if (!std::isfinite(hz) || !(hz > 0.0)) {
        quantap_spectrum_copy_dash(out, cap);
        return;
    }
    const double midi = 69.0 + 12.0 * std::log2(hz / 440.0);
    if (!std::isfinite(midi)) {
        quantap_spectrum_copy_dash(out, cap);
        return;
    }
    const int rounded = static_cast<int>(std::round(midi));
    if (rounded < 0 || rounded > 127) {
        quantap_spectrum_copy_dash(out, cap);
        return;
    }
    static const char* names[] = {"C", "C♯", "D", "D♯", "E", "F", "F♯", "G", "G♯", "A", "A♯", "B"};
    std::snprintf(out, static_cast<size_t>(cap), "%s%d", names[rounded % 12], rounded / 12 - 1);
}

void quantap_spectrum_hz_label(double hz, char* out, int cap) {
    if (out == nullptr || cap <= 0) return;
    if (!std::isfinite(hz) || !(hz > 0.0)) {
        quantap_spectrum_copy_dash(out, cap);
        return;
    }
    if (hz >= 1000.0) {
        const double k = hz / 1000.0;
        if (std::fabs(k - std::round(k)) < 0.05) {
            std::snprintf(out, static_cast<size_t>(cap), "%.0fk", k);
        } else {
            std::snprintf(out, static_cast<size_t>(cap), "%.1fk", k);
        }
        return;
    }
    if (hz >= 100.0) {
        std::snprintf(out, static_cast<size_t>(cap), "%.0f", hz);
        return;
    }
    std::snprintf(out, static_cast<size_t>(cap), "%.1f", hz);
}

void quantap_spectrum_db_label(double db, int digits, char* out, int cap) {
    if (out == nullptr || cap <= 0) return;
    if (!std::isfinite(db) || db <= -120.0) {
        std::snprintf(out, static_cast<size_t>(cap), "−∞");
        return;
    }
    const int width = digits > 0 ? digits : 0;
    std::snprintf(out, static_cast<size_t>(cap), "%.*f", width, db);
}

void quantap_spectrum_plot_axis_db_label(double db, char* out, int cap) {
    if (out == nullptr || cap <= 0) return;
    if (!std::isfinite(db)) {
        quantap_spectrum_copy_dash(out, cap);
        return;
    }
    const char* fixed = nullptr;
    if (std::fabs(db - -96.33) < 0.005)
        fixed = "−96.33";
    else if (std::fabs(db - -120.41) < 0.005)
        fixed = "−120.41";
    else if (std::fabs(db - -144.49) < 0.005)
        fixed = "−144.49";
    if (fixed != nullptr) {
        std::snprintf(out, static_cast<size_t>(cap), "%s", fixed);
        return;
    }
    char tmp[32];
    if (std::fabs(db - std::round(db)) < 1e-9) {
        std::snprintf(tmp, sizeof(tmp), "%.0f", db);
    } else {
        std::snprintf(tmp, sizeof(tmp), "%.2f", db);
    }
    int w = 0;
    for (int i = 0; tmp[i] != '\0' && w + 1 < cap; ++i) {
        if (tmp[i] == '-') {
            if (w + 3 >= cap) break;
            out[w++] = static_cast<char>(0xE2);
            out[w++] = static_cast<char>(0x88);
            out[w++] = static_cast<char>(0x92);
        } else {
            out[w++] = tmp[i];
        }
    }
    out[w] = '\0';
}

int quantap_spectrum_recording_floor_shows(double levelDb, double floor, double ceiling) {
    int bits = 0;
    if (quantap_spectrum_recording_floor_aligned_bit_depth(levelDb, &bits) == 0) return 0;
    const double aligned = quantap_spectrum_recording_floor_rounded_level_db(bits);
    if (!std::isfinite(aligned) || !std::isfinite(floor) || !std::isfinite(ceiling) || !(ceiling > floor)) {
        return 0;
    }
    return aligned >= floor && aligned < ceiling ? 1 : 0;
}

} // extern "C"

namespace {

double clipDeltaDb(double d, double clipDb) {
    if (!std::isfinite(d)) {
        return 0;
    }
    if (d > clipDb) {
        return clipDb;
    }
    if (d < -clipDb) {
        return -clipDb;
    }
    return d;
}

} // namespace

int quantap_spectrum_hold_expand(
    const float* tapInterleaved,
    int tapFrames,
    int multiplier,
    float* dest,
    int maxFrames) {
    if (tapInterleaved == nullptr || dest == nullptr || tapFrames <= 0 || maxFrames <= 0) {
        return 0;
    }
    const int copiesPerTap = multiplier > 0 ? multiplier : 1;
    int written = 0;
    for (int tapIndex = 0; written < maxFrames && tapIndex < tapFrames; ++tapIndex) {
        const float left = tapInterleaved[tapIndex * 2];
        const float right = tapInterleaved[tapIndex * 2 + 1];
        int copies = copiesPerTap;
        if (copies > maxFrames - written) {
            copies = maxFrames - written;
        }
        float* d = dest + written * 2;
        for (int c = 0; c < copies; ++c) {
            d[0] = left;
            d[1] = right;
            d += 2;
            ++written;
        }
    }
    return written;
}

void quantap_spectrum_delta_db(
    const float* reference,
    int referenceCount,
    double referenceRate,
    int referenceFFT,
    const float* candidate,
    int candidateCount,
    double candidateRate,
    int candidateFFT,
    double floorDb,
    double clipDb,
    float* out) {
    if (candidate == nullptr || out == nullptr || candidateCount <= 0 || candidateFFT <= 0) {
        return;
    }
    if (reference != nullptr && referenceCount == candidateCount &&
        referenceFFT == candidateFFT &&
        std::fabs(referenceRate - candidateRate) <= 1.0) {
        for (int k = 0; k < candidateCount; ++k) {
            const double cand = static_cast<double>(candidate[k]);
            const double ref = static_cast<double>(reference[k]);
            const double b = std::isfinite(cand) ? cand : floorDb;
            const double a = std::isfinite(ref) ? ref : floorDb;
            out[k] = static_cast<float>(clipDeltaDb(b - a, clipDb));
        }
        return;
    }
    const double binStepHz = candidateRate / static_cast<double>(candidateFFT);
    for (int k = 0; k < candidateCount; ++k) {
        const double hz = static_cast<double>(k) * binStepHz;
        const double cand = static_cast<double>(candidate[k]);
        const double ref =
            quantap_spectrum_interpolate_db(hz, reference, referenceCount, referenceRate, referenceFFT);
        const double b = std::isfinite(cand) ? cand : floorDb;
        const double a = std::isfinite(ref) ? ref : floorDb;
        out[k] = static_cast<float>(clipDeltaDb(b - a, clipDb));
    }
}

void quantapSpectrumHop::peakHoldStep(
    const float* live,
    const float* previous,
    float* held,
    double* until,
    int count,
    double now,
    double dtSeconds,
    double holdSeconds,
    int allTime) {
    if (live == nullptr || previous == nullptr || held == nullptr || until == nullptr || count <= 0) {
        return;
    }
    const double steps = dtSeconds * quantapSpectrumPresent::kNominalHopHz;
    const bool unitStep = std::fabs(steps - 1.0) <= 1e-6;
    for (int k = 0; k < count; ++k) {
        const float sample = live[k];
        const float before = previous[k];
        if (sample >= before) {
            held[k] = sample;
            until[k] = now + holdSeconds;
        } else if (allTime == 0 && now >= until[k] && now > 0) {
            const double perStep = std::min((now - until[k]) * 0.7, 1.0);
            const double blend = unitStep
                                     ? perStep
                                     : quantapSpectrumPresent::ballisticBlend(
                                           perStep, dtSeconds, quantapSpectrumPresent::kNominalHopHz);
            held[k] = before + (sample - before) * static_cast<float>(blend);
        } else {
            held[k] = before;
        }
    }
}

QuantapSpectrumHopState* quantap_spectrum_hop_create(void) {
    return std::make_unique<QuantapSpectrumHopState>().release();
}

void quantap_spectrum_hop_state_destroy(QuantapSpectrumHopState* hop) {
    auto owned = std::unique_ptr<QuantapSpectrumHopState>(hop);
}

void quantap_spectrum_hop_state_rebuild(QuantapSpectrumHopState* hop, int fftN, float floorDb) {
    if (hop == nullptr) {
        return;
    }
    const int n = fftN > 0 ? fftN : 0;
    const int bins = n / 2 + 1;
    const size_t samples = static_cast<size_t>(n) * 2;
    const size_t binCount = static_cast<size_t>(bins);
    hop->fifo.assign(samples, 0.f);
    hop->fifoLinear.assign(samples, 0.f);
    clearFIFO(hop);
    hop->mag.assign(binCount, 0.0);
    hop->magOther.assign(binCount, 0.0);
    hop->avgMag.assign(binCount, 0.0);
    hop->avgMagOther.assign(binCount, 0.0);
    hop->hasAvg = 0;
    hop->hasAvgOther = 0;
    hop->avgCount = 0;
    hop->avgCountOther = 0;
    hop->magDb.assign(binCount, floorDb);
    hop->magDbSpare.assign(binCount, floorDb);
    hop->magDbOther.assign(binCount, floorDb);
    hop->magDbOtherSpare.assign(binCount, floorDb);
    hop->magDbSecondary.assign(binCount, floorDb);
    hop->magDbSecondarySpare.assign(binCount, floorDb);
    hop->secondaryHoldUntil.assign(binCount, 0.0);
    hop->powerWork.assign(binCount, 0.0);
    hop->averageNow = 0;
    hop->averageNowOther = 0;
    hop->holdNow = 0;
}

void quantap_spectrum_hop_state_clear_fifo(QuantapSpectrumHopState* hop) {
    if (hop == nullptr) {
        return;
    }
    clearFIFO(hop);
}

int quantap_spectrum_hop_state_pending_frames(const QuantapSpectrumHopState* hop) {
    if (hop == nullptr) {
        return 0;
    }
    return hop->fifoFilled;
}

void quantap_spectrum_hop_state_append_fifo(QuantapSpectrumHopState* hop, const float* src, int frames, int capacity) {
    appendFIFO(hop, src, frames, capacity);
}

void quantap_spectrum_hop_state_linearize_fifo(QuantapSpectrumHopState* hop, int capacity) {
    linearizeFIFO(hop, capacity);
}

const float* quantap_spectrum_hop_state_linear_samples(const QuantapSpectrumHopState* hop) {
    if (hop == nullptr || hop->fifoLinear.empty()) {
        return nullptr;
    }
    return hop->fifoLinear.data();
}

void quantap_spectrum_hop_state_clear_averages(QuantapSpectrumHopState* hop) {
    if (hop == nullptr) {
        return;
    }
    hop->hasAvg = 0;
    hop->hasAvgOther = 0;
    hop->avgCount = 0;
    hop->avgCountOther = 0;
    hop->averageNow = 0;
    hop->averageNowOther = 0;
}

void quantap_spectrum_hop_state_reset_secondary(QuantapSpectrumHopState* hop, float floorDb) {
    if (hop == nullptr) {
        return;
    }
    fillFloat(hop->magDbSecondary, floorDb);
    std::fill(hop->secondaryHoldUntil.begin(), hop->secondaryHoldUntil.end(), 0.0);
    hop->holdNow = 0;
}

void quantap_spectrum_hop_state_reset_paint(QuantapSpectrumHopState* hop, float floorDb) {
    if (hop == nullptr) {
        return;
    }
    fillFloat(hop->magDb, floorDb);
    fillFloat(hop->magDbSpare, floorDb);
    fillFloat(hop->magDbOther, floorDb);
    fillFloat(hop->magDbOtherSpare, floorDb);
}

int quantap_spectrum_hop_state_bin_count(const QuantapSpectrumHopState* hop) {
    if (hop == nullptr) {
        return 0;
    }
    return static_cast<int>(hop->mag.size());
}

double* quantap_spectrum_hop_state_mag(QuantapSpectrumHopState* hop, int other) {
    if (hop == nullptr) {
        return nullptr;
    }
    auto& plane = other ? hop->magOther : hop->mag;
    return plane.empty() ? nullptr : plane.data();
}

void quantap_spectrum_hop_state_blend_average(QuantapSpectrumHopState* hop, int other, int infinite, double alpha) {
    if (hop == nullptr) {
        return;
    }
    auto& mag = other ? hop->magOther : hop->mag;
    auto& slot = other ? hop->avgMagOther : hop->avgMag;
    int& has = other ? hop->hasAvgOther : hop->hasAvg;
    int& count = other ? hop->avgCountOther : hop->avgCount;
    const int n = static_cast<int>(mag.size());
    if (n <= 0) {
        return;
    }
    if (static_cast<int>(slot.size()) != n) {
        slot.assign(mag.begin(), mag.end());
        has = 1;
        count = 1;
        return;
    }
    quantap_spectrum_fft_blend_average(mag.data(), slot.data(), n, &has, &count, infinite, alpha);
}

float* quantap_spectrum_hop_state_rotate_paint(QuantapSpectrumHopState* hop, int slot, int count, float fill) {
    if (hop == nullptr) {
        return nullptr;
    }
    std::vector<float>* live = hopPaintVec(hop, slot, false);
    std::vector<float>* spare = hopPaintVec(hop, slot, true);
    rotatePaintTarget(*live, *spare, count, fill);
    return live->empty() ? nullptr : live->data();
}

const float* quantap_spectrum_hop_state_paint_spare(const QuantapSpectrumHopState* hop, int slot) {
    if (hop == nullptr) {
        return nullptr;
    }
    const std::vector<float>* spare = hopPaintVec(hop, slot, true);
    return spare->empty() ? nullptr : spare->data();
}

int quantap_spectrum_hop_state_paint_live_count(const QuantapSpectrumHopState* hop, int slot) {
    if (hop == nullptr) {
        return 0;
    }
    return static_cast<int>(hopPaintVec(hop, slot, false)->size());
}
