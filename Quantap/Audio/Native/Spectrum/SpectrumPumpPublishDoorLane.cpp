#include "SpectrumPumpPublishDoorInternal.hpp"
#include "SpectrumPolicyDoor.h"
#include "SpectrumSharedBufferDoor.h"
#include "FixedText.hpp"
#include "PaintTable.hpp"

#include <algorithm>
#include <array>
#include <cstring>
#include <span>
#include <vector>

namespace SpectrumPumpPublish {

constexpr double kDeltaClipDb = 48.0;

int ratesMatch(double a, double b) {
    return quantap_hal_rate_matches(a, b);
}

void clearLane(SpectrumPumpLaneScratch* lane) {
    lane->db.clear();
    lane->dbSecondary.clear();
    lane->sampleRate = 0;
    lane->fftSize = 0;
}

void snapshotLane(
    const QuantapSpectrumPumpAnalyserIn* in,
    int otherChannel,
    SpectrumPumpLaneScratch* out) {
    clearLane(out);
    if (in == nullptr || in->hop == nullptr) {
        return;
    }
    const int slot = otherChannel ? 1 : 0;
    const int dbCount = quantap_spectrum_hop_state_paint_live_count(in->hop, slot);
    if (dbCount <= 0) {
        return;
    }
    const float* dbPtr = quantap_spectrum_hop_state_mag_db(in->hop, slot);
    if (dbPtr == nullptr) {
        return;
    }
    out->db.assign(dbPtr, dbPtr + dbCount);
    out->sampleRate = in->sampleRate;
    out->fftSize = in->fftSize;
    if (!otherChannel && !in->secondaryNone) {
        const int secCount = quantap_spectrum_hop_state_secondary_count(in->hop);
        const float* secPtr = quantap_spectrum_hop_state_secondary(in->hop);
        if (secCount > 0 && secPtr != nullptr) {
            out->dbSecondary.assign(secPtr, secPtr + secCount);
        }
    }
}

void snapshotRawDb(const QuantapSpectrumPumpAnalyserIn* in, std::vector<float>* out) {
    out->clear();
    if (in == nullptr || in->hop == nullptr) {
        return;
    }
    const int n = quantap_spectrum_hop_state_bin_count(in->hop);
    if (n <= 0) {
        return;
    }
    const double* mag = quantap_spectrum_hop_state_mag(in->hop, 0);
    if (mag == nullptr) {
        return;
    }
    out->assign(static_cast<size_t>(n), static_cast<float>(kFloorDb));
    quantap_spectrum_fft_raw_db(mag, n, kFloorDb, out->data());
}

void copyLaneScratch(const SpectrumPumpLaneScratch* src, SpectrumPumpLaneScratch* out) {
    out->db.assign(src->db.begin(), src->db.end());
    out->dbSecondary.assign(src->dbSecondary.begin(), src->dbSecondary.end());
    out->sampleRate = src->sampleRate;
    out->fftSize = src->fftSize;
}

void hzAlignLane(const SpectrumPumpLaneScratch* src, const SpectrumPumpLaneScratch* ref, SpectrumPumpLaneScratch* out) {
    if (src == nullptr || ref == nullptr || out == nullptr) {
        return;
    }
    if (src->db.empty() || ref->db.empty()) {
        copyLaneScratch(src, out);
        return;
    }
    if (!(src->sampleRate >= kPCMMinRate) || src->fftSize <= 0 || !(ref->sampleRate >= kPCMMinRate) || ref->fftSize <= 0) {
        copyLaneScratch(src, out);
        return;
    }
    const int n = ref->fftSize / 2 + 1;
    const bool hasSec = !src->dbSecondary.empty();
    out->db.assign(static_cast<size_t>(n), -std::numeric_limits<float>::infinity());
    if (hasSec) {
        out->dbSecondary.assign(static_cast<size_t>(n), -std::numeric_limits<float>::infinity());
    } else {
        out->dbSecondary.clear();
    }
    int outCount = 0;
    int outSecCount = 0;
    const int code = quantap_spectrum_hz_align(
        src->db.data(),
        static_cast<int>(src->db.size()),
        hasSec ? src->dbSecondary.data() : nullptr,
        hasSec ? static_cast<int>(src->dbSecondary.size()) : 0,
        src->sampleRate,
        src->fftSize,
        static_cast<int>(ref->db.size()),
        ref->sampleRate,
        ref->fftSize,
        out->db.data(),
        n,
        hasSec ? out->dbSecondary.data() : nullptr,
        n,
        &outCount,
        hasSec ? &outSecCount : nullptr);
    if (code == 0) {
        copyLaneScratch(src, out);
        return;
    }
    if (code == 1) {
        copyLaneScratch(src, out);
        out->sampleRate = ref->sampleRate;
        out->fftSize = ref->fftSize;
        return;
    }
    out->sampleRate = ref->sampleRate;
    out->fftSize = ref->fftSize;
    out->db.resize(static_cast<size_t>(outCount));
    if (hasSec) {
        out->dbSecondary.resize(static_cast<size_t>(outSecCount));
    }
}

void deltaDbLane(
    const SpectrumPumpLaneScratch* reference,
    const SpectrumPumpLaneScratch* candidate,
    SpectrumPumpLaneScratch* out) {
    clearLane(out);
    if (candidate == nullptr || candidate->db.empty() || !(candidate->sampleRate >= kPCMMinRate) || candidate->fftSize <= 0) {
        return;
    }
    out->db.assign(candidate->db.size(), 0.f);
    out->sampleRate = candidate->sampleRate;
    out->fftSize = candidate->fftSize;
    const float* ref = reference != nullptr ? reference->db.data() : nullptr;
    const int refCount = reference != nullptr ? static_cast<int>(reference->db.size()) : 0;
    const double refRate = reference != nullptr ? reference->sampleRate : 0;
    const int refFFT = reference != nullptr ? reference->fftSize : 0;
    quantap_spectrum_delta_db(
        ref,
        refCount,
        refRate,
        refFFT,
        candidate->db.data(),
        static_cast<int>(candidate->db.size()),
        candidate->sampleRate,
        candidate->fftSize,
        kFloorDb,
        kDeltaClipDb,
        out->db.data());
}

const SpectrumPumpLaneScratch* laneEnd(
    int end,
    const SpectrumPumpLaneScratch* tap,
    const SpectrumPumpLaneScratch* dsp,
    const SpectrumPumpLaneScratch* compare,
    const SpectrumPumpLaneScratch* hold,
    const SpectrumPumpLaneScratch* shaped) {
    switch (end) {
    case quantapSpectrumDeltaEndSource:
        return tap;
    case quantapSpectrumDeltaEndDSP:
        return dsp;
    case quantapSpectrumDeltaEndShaped:
        return shaped;
    case quantapSpectrumDeltaEndHold:
        return hold;
    case quantapSpectrumDeltaEndCompare:
        return compare;
    default:
        return tap;
    }
}

int resolveDeltaKind(int dspLive, int deltaA, int deltaB) {
    if (!dspLive) {
        return 0;
    }
    if (deltaA == quantapSpectrumDeltaEndDSP && deltaB == quantapSpectrumDeltaEndSource) {
        return 1;
    }
    if (deltaA == quantapSpectrumDeltaEndShaped && deltaB == quantapSpectrumDeltaEndSource) {
        return 2;
    }
    if (deltaA == quantapSpectrumDeltaEndShaped && deltaB == quantapSpectrumDeltaEndDSP) {
        return 3;
    }
    if (deltaA == quantapSpectrumDeltaEndHold && deltaB == quantapSpectrumDeltaEndSource) {
        return 4;
    }
    if (deltaA == quantapSpectrumDeltaEndShaped && deltaB == quantapSpectrumDeltaEndHold) {
        return 5;
    }
    if (deltaA == quantapSpectrumDeltaEndCompare && deltaB == quantapSpectrumDeltaEndDSP) {
        return 6;
    }
    if (deltaA == quantapSpectrumDeltaEndDSP && deltaB == quantapSpectrumDeltaEndHold) {
        return 7;
    }
    return 0;
}

double laneNyquist(const SpectrumPumpLaneScratch* lane) {
    if (lane == nullptr || !(lane->sampleRate >= kPCMMinRate)) {
        return 0;
    }
    return lane->sampleRate / 2.0;
}

void genericDeltaLane(
    int deltaA,
    int deltaB,
    int dspLive,
    const SpectrumPumpLaneScratch* tap,
    const SpectrumPumpLaneScratch* dsp,
    const SpectrumPumpLaneScratch* compare,
    const SpectrumPumpLaneScratch* hold,
    const SpectrumPumpLaneScratch* shaped,
    SpectrumPumpLaneScratch* out) {
    clearLane(out);
    if (!dspLive || deltaA == deltaB) {
        return;
    }
    const SpectrumPumpLaneScratch* candidate = laneEnd(deltaA, tap, dsp, compare, hold, shaped);
    const SpectrumPumpLaneScratch* reference = laneEnd(deltaB, tap, dsp, compare, hold, shaped);
    if (candidate == nullptr || candidate->db.empty()) {
        return;
    }
    deltaDbLane(reference, candidate, out);
}

int combSpacingIsPeriodic(const std::vector<double>& peaks) {
    constexpr int kMinPeaks = 6;
    constexpr double kMaxSpacingRelDev = 0.20;
    if (static_cast<int>(peaks.size()) < kMinPeaks) return 0;
    thread_local std::vector<double> spacings;
    if (spacings.capacity() < 64) spacings.reserve(64);
    spacings.clear();
    for (size_t i = 1; i < peaks.size(); ++i) {
        const double d = peaks[i] - peaks[i - 1];
        if (d > 0) spacings.push_back(d);
    }
    if (static_cast<int>(spacings.size()) < kMinPeaks - 1) return 0;
    double sum = 0;
    for (double s : spacings) sum += s;
    const double mean = sum / static_cast<double>(spacings.size());
    if (mean <= 0) return 0;
    double varSum = 0;
    for (double s : spacings) varSum += (s - mean) * (s - mean);
    const double rel = std::sqrt(varSum / static_cast<double>(spacings.size())) / mean;
    return rel <= kMaxSpacingRelDev ? 1 : 0;
}

int combDetectTapLinear(const QuantapSpectrumPumpAnalyserIn* in, double sampleRate, int fftSize) {
    if (in == nullptr || in->hop == nullptr || !(sampleRate >= kPCMMinRate) || fftSize <= 0) {
        return 0;
    }
    const int count = quantap_spectrum_hop_state_bin_count(in->hop);
    const double* mag = quantap_spectrum_hop_state_mag(in->hop, 0);
    if (mag == nullptr || count <= 8) return 0;
    constexpr double kCombMinLinear = 0.01;
    constexpr double kCombProminenceRatio = 1.9952623149688795;
    constexpr double kMinPeakHz = 100.0;
    thread_local std::vector<double> peaks;
    if (peaks.capacity() < 64) peaks.reserve(64);
    peaks.clear();
    const int last = count - 1;
    const double binHz = sampleRate / static_cast<double>(fftSize);
    for (int k = 1; k < last; ++k) {
        const double hz = static_cast<double>(k) * binHz;
        if (hz < kMinPeakHz) continue;
        const double v = mag[k];
        if (std::isfinite(v) && v >= kCombMinLinear &&
            v >= mag[k - 1] * kCombProminenceRatio &&
            v >= mag[k + 1] * kCombProminenceRatio) {
            peaks.push_back(hz);
        }
    }
    return combSpacingIsPeriodic(peaks);
}

} // namespace SpectrumPumpPublish

extern "C" {

namespace {

constexpr float kCombMinPeakDb = -40.f;
constexpr float kCombProminenceDb = 6.f;
constexpr double kCombMinPeakHz = 100.0;

} // namespace

int quantap_spectrum_comb_detect(
    const float* bins, int count, double sampleRate, int fftSize) {
    if (bins == nullptr || count <= 8 || !(sampleRate >= kPCMMinRate) || fftSize <= 0) {
        return 0;
    }
    thread_local std::vector<double> peaks;
    thread_local std::vector<double> spacings;
    if (peaks.capacity() < 64) {
        peaks.reserve(64);
        spacings.reserve(64);
    }
    peaks.clear();
    const int last = count - 1;
    for (int k = 1; k < last; ++k) {
        const double hz = static_cast<double>(k) * sampleRate / static_cast<double>(fftSize);
        if (hz < kCombMinPeakHz) {
            continue;
        }
        const float v = bins[k];
        if (std::isfinite(v) && v >= kCombMinPeakDb && v - bins[k - 1] >= kCombProminenceDb &&
            v - bins[k + 1] >= kCombProminenceDb) {
            peaks.push_back(hz);
        }
    }
    return SpectrumPumpPublish::combSpacingIsPeriodic(peaks);
}

namespace {

constexpr PaintLabelRow kSpectrumDeltaEndLabels[] = {
    {quantapSpectrumDeltaEndSource, "Source"},
    {quantapSpectrumDeltaEndDSP, "DSP Unshaped"},
    {quantapSpectrumDeltaEndShaped, "DSP Shaped"},
    {quantapSpectrumDeltaEndHold, "Hold"},
    {quantapSpectrumDeltaEndCompare, "Compare"},
};

const char* deltaEndPickerLabel(int end) {
    if (const PaintLabelRow* row = paintFindByCode(std::span(kSpectrumDeltaEndLabels), end)) {
        return row->label;
    }
    return "Source";
}

} // namespace

void quantap_spectrum_delta_end_title(int deltaA, int deltaB, char* dest, int cap) {
    if (dest == nullptr || cap <= 0) {
        return;
    }
    (void)formatInto(
        std::span<char>(dest, static_cast<std::size_t>(cap)),
        "{} \xe2\x88\x92 {}",
        deltaEndPickerLabel(deltaA),
        deltaEndPickerLabel(deltaB));
}

} // extern "C"
