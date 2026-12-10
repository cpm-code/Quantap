#include "SpectrumPolicyDoor.h"

#include "LiveMeterPresentDoor.h"

#include "AudioDeadlinePolicy.h"
#include "AudioDeadlineShared.h"
#include "MixPlaybackDoor.h"
#include "SpectrumKnobPaintDoor.h"
#include "SpectrumTraceBuild.h"

#include <cmath>
#include <algorithm>
#include <vector>

namespace {

constexpr double kDBFSCardFloorDb = -110.0;
const double kDbPerBitExact = 20.0 * std::log10(2.0);
constexpr double kRecordingContentPercentile = 0.05;
constexpr int kRecordingBitDepthMin = 1;
constexpr int kRecordingBitDepthMax = 32;

int sameRate(double painted, double chrome) {
    if (std::isnan(painted) && std::isnan(chrome)) return 1;
    return ((painted == chrome) ? 1 : 0);
}

bool overlaySnapshotEqual(
    double ax, double ay, double aw, double ah,
    double af, double ac, int ag, double ar,
    double bx, double by, double bw, double bh,
    double bf, double bc, int bg, double br) {
    return ax == bx && ay == by && aw == bw && ah == bh && af == bf && ac == bc && ag == bg && ar == br;
}

int displayDenseEnough(double hzPerPixel, double mixBinHz) {
    if (!std::isfinite(mixBinHz) || !(mixBinHz > 0.0) || !std::isfinite(hzPerPixel)) {
        return 0;
    }
    return hzPerPixel >= mixBinHz ? 1 : 0;
}

bool recordingFloorSlam(
    double db,
    double gridExcludeDb,
    double silenceFloorDb,
    double nearFloorMarginDb) {
    if (!std::isfinite(db)) {
        return true;
    }
    const double margin = nearFloorMarginDb;
    if (std::isfinite(silenceFloorDb) && db <= silenceFloorDb + margin) {
        return true;
    }
    if (std::isfinite(gridExcludeDb) && db <= gridExcludeDb + margin) {
        return true;
    }
    return false;
}

} // namespace

extern "C" {

int quantap_spectrum_plot_should_paint(int panelExpanded, int windowVisible) {
    return ((panelExpanded != 0 && windowVisible != 0) ? 1 : 0);
}

int quantap_spectrum_plot_link_paused(int appHidden, int allowsPaint, int anyPlotVisible) {
    // A visible window stays live when Quantap is not frontmost. Pause only when
    // hidden, paint is held, or no view is visible (occluded or miniaturised).
    return ((appHidden != 0 || allowsPaint == 0 || anyPlotVisible == 0) ? 1 : 0);
}

int quantap_spectrum_plot_should_redraw_on_unpause(int wasPaused, int paused) {
    return ((wasPaused != 0 && paused == 0) ? 1 : 0);
}

int quantap_spectrum_plot_defers_chrome_reveal_after_present(int metalTraces) {
    return ((metalTraces != 0) ? 1 : 0);
}

int quantap_spectrum_plot_same_rate(double painted, double chrome) {
    return sameRate(painted, chrome);
}

int quantap_spectrum_plot_background_needs_redraw(
    int paintedDSPLive,
    double paintedTapNyquist,
    double paintedOverlayNyquist,
    int paintedSourceOutBits,
    int chromeDSPLive,
    double chromeTapNyquist,
    double chromeOverlayNyquist,
    int chromeSourceOutBits) {
    if (chromeDSPLive != paintedDSPLive) return 1;
    if (chromeSourceOutBits != paintedSourceOutBits) return 1;
    if (sameRate(paintedTapNyquist, chromeTapNyquist) == 0) return 1;
    if (sameRate(paintedOverlayNyquist, chromeOverlayNyquist) == 0) return 1;
    return 0;
}

float quantap_spectrum_plot_preferred_frame_hertz(int screenMaximum, double fftHertz, int choice) {
    return quantap_display_paint_preferred_hertz(choice, screenMaximum, fftHertz);
}

int quantap_spectrum_plot_needs_layout_paint(
    double boundsWidth,
    double boundsHeight,
    double paintedWidth,
    double paintedHeight,
    double plotWidth,
    double plotHeight,
    double minPlotExtent) {
    if (!(plotWidth > minPlotExtent) || !(plotHeight > minPlotExtent)) return 0;
    return ((boundsWidth != paintedWidth || boundsHeight != paintedHeight) ? 1 : 0);
}

int quantap_spectrum_bitfloor_overlay_should_apply(
    double plotWidth, double plotHeight,
    double floorDb, double ceilDb,
    double minPlotExtent,
    int hasPrevious,
    double prevPlotX, double prevPlotY, double prevPlotWidth, double prevPlotHeight,
    double prevFloorDb, double prevCeilDb, int prevGridBits, double prevRecordingFloorDb,
    double nextPlotX, double nextPlotY, double nextPlotWidth, double nextPlotHeight,
    double nextFloorDb, double nextCeilDb, int nextGridBits, double nextRecordingFloorDb) {
    if (!(plotWidth > minPlotExtent) || !(plotHeight > minPlotExtent)) return 0;
    if (!std::isfinite(floorDb) || !std::isfinite(ceilDb) || !(ceilDb > floorDb)) return 0;
    if (!hasPrevious) return 1;
    return overlaySnapshotEqual(
               prevPlotX, prevPlotY, prevPlotWidth, prevPlotHeight,
               prevFloorDb, prevCeilDb, prevGridBits, prevRecordingFloorDb,
               nextPlotX, nextPlotY, nextPlotWidth, nextPlotHeight,
               nextFloorDb, nextCeilDb, nextGridBits, nextRecordingFloorDb)
               ? 0
               : 1;
}

double quantap_spectrum_plot_floor_resolved(
    int plotFloorKind,
    int meteringIsDBFS,
    double meteringFloorDb,
    int gridBits) {
    if (!meteringIsDBFS) return meteringFloorDb;
    switch (plotFloorKind) {
    case quantapSpectrumPlotFloorAuto:
        return gridBits > 0 ? quantap_spectrum_bit_floor_card_level_db(gridBits) : kDBFSCardFloorDb;
    case quantapSpectrumPlotFloorDBFS110:
        return kDBFSCardFloorDb;
    default:
        return kDBFSCardFloorDb;
    }
}

double quantap_spectrum_bit_floor_exact_level_db(int bits) {
    const int clamped = quantap_spectrum_source_out_clamped_bits(bits > 0 ? bits : 1);
    const double n = static_cast<double>(clamped);
    return -(20.0 * std::log10(std::pow(2.0, n)));
}

double quantap_spectrum_bit_floor_db_per_bit(void) { return kDbPerBitExact; }

double quantap_spectrum_bit_floor_legend_level_db(int bits) {
    const double n = static_cast<double>(bits > 0 ? bits : 1);
    return -(20.0 * std::log10(std::pow(2.0, n)));
}

int quantap_spectrum_recording_floor_is_slam(
    double db, double gridExcludeDb, double silenceFloorDb, double nearFloorMarginDb) {
    return recordingFloorSlam(db, gridExcludeDb, silenceFloorDb, nearFloorMarginDb) ? 1 : 0;
}

int quantap_spectrum_recording_floor_level_db(
    const float* bins,
    int count,
    double gridExcludeDb,
    double silenceFloorDb,
    double nearFloorMarginDb,
    double percentile,
    double* outLevelDb) {
    if (outLevelDb == nullptr || bins == nullptr || count <= 0) {
        return 0;
    }
    thread_local std::vector<double> content;
    content.clear();
    if (content.capacity() < static_cast<size_t>(count)) {
        content.reserve(std::max(static_cast<size_t>(count), static_cast<size_t>(quantapSpectrumMaxBins)));
    }
    for (int i = 0; i < count; ++i) {
        const double db = static_cast<double>(bins[i]);
        if (recordingFloorSlam(db, gridExcludeDb, silenceFloorDb, nearFloorMarginDb)) {
            continue;
        }
        content.push_back(db);
    }
    if (content.empty()) {
        return 0;
    }
    const double p = std::isfinite(percentile)
                         ? std::min(1.0, std::max(0.0, percentile))
                         : kRecordingContentPercentile;
    if (content.size() == 1) {
        *outLevelDb = content[0];
        return 1;
    }
    const int index = static_cast<int>(std::floor((static_cast<double>(content.size() - 1) * p)));
    const size_t clamped = std::min(content.size() - 1, static_cast<size_t>(std::max(0, index)));
    std::nth_element(content.begin(), content.begin() + static_cast<ptrdiff_t>(clamped), content.end());
    *outLevelDb = content[clamped];
    return 1;
}

int quantap_spectrum_recording_floor_aligned_bit_depth(double levelDb, int* outBits) {
    if (outBits == nullptr || !std::isfinite(levelDb)) {
        return 0;
    }
    const double raw = -levelDb / kDbPerBitExact;
    if (!std::isfinite(raw)) {
        return 0;
    }
    const int bits = static_cast<int>(std::llround(raw));
    if (bits < kRecordingBitDepthMin || bits > kRecordingBitDepthMax) {
        return 0;
    }
    *outBits = bits;
    return 1;
}

int quantap_spectrum_fft_fanout_plan(int readyHops) {
    return readyHops >= 2 ? quantapSpectrumFFTFanoutConcurrent
                          : quantapSpectrumFFTFanoutSerial;
}

int quantap_spectrum_display_should_collapse_to_mix(
    double hzPerPixel, double mixBinHz, double mixNyquist, double fMax) {
    if (std::isfinite(mixNyquist) && mixNyquist > 0.0 && std::isfinite(fMax) && fMax > mixNyquist * 1.01) {
        return 0;
    }
    return displayDenseEnough(hzPerPixel, mixBinHz);
}

int quantap_spectrum_display_should_share_mix_passband(
    double hzPerPixel, double mixBinHz, double mixNyquist, double fMin, double fMax) {
    if (!std::isfinite(mixNyquist) || !(mixNyquist > 0.0)) {
        return 0;
    }
    if (std::isfinite(fMin) && fMin >= mixNyquist * 0.99) return 0;
    if (!std::isfinite(fMax) || fMax <= mixNyquist * 1.01) return 0;
    return displayDenseEnough(hzPerPixel, mixBinHz);
}

double quantap_spectrum_interpolate_db(
    double hz, const float* bins, int count, double sampleRate, int fftSize) {
    if (bins == nullptr || count <= 0 || fftSize <= 0 || !std::isfinite(hz) || hz < 0.0) {
        return -INFINITY;
    }
    if (!(sampleRate >= quantap_pcm_min_rate())) return -INFINITY;
    const double nyquist = sampleRate / 2.0;
    if (hz > nyquist) return -INFINITY;
    const double bin = hz * static_cast<double>(fftSize) / sampleRate;
    if (bin <= 0.0) return static_cast<double>(bins[0]);
    const int k = static_cast<int>(bin);
    if (k >= count - 1) return static_cast<double>(bins[count - 1]);
    const double t = bin - static_cast<double>(k);
    const double a = static_cast<double>(bins[k]);
    const double b = static_cast<double>(bins[k + 1]);
    if (!std::isfinite(a)) return b;
    if (!std::isfinite(b)) return a;
    return a + (b - a) * t;
}

int quantap_spectrum_hz_align(
    const float* src,
    int srcCount,
    const float* srcSec,
    int srcSecCount,
    double srcRate,
    int srcFFT,
    int refCount,
    double refRate,
    int refFFT,
    float* out,
    int outCap,
    float* outSec,
    int outSecCap,
    int* outCount,
    int* outSecCount) {
    if (outCount != nullptr) *outCount = 0;
    if (outSecCount != nullptr) *outSecCount = 0;
    if (src == nullptr || srcCount <= 0 || !pcmRateLive(srcRate) || srcFFT <= 0) return 0;
    if (refCount <= 0 || !pcmRateLive(refRate) || refFFT <= 0) return 0;
    if (quantap_hal_rate_matches(srcRate, refRate) != 0 && srcFFT == refFFT) return 1;
    const int n = refFFT / 2 + 1;
    if (out == nullptr || outCap < n) return 0;
    const bool hasSec = srcSec != nullptr && srcSecCount > 0;
    if (hasSec && (outSec == nullptr || outSecCap < n)) return 0;
    const double refBinHz = refRate / static_cast<double>(refFFT);
    const double srcNyquist = srcRate / 2.0;
    for (int i = 0; i < n; ++i) {
        out[i] = -INFINITY;
        if (hasSec) outSec[i] = -INFINITY;
    }
    for (int i = 0; i < n; ++i) {
        const double hz = static_cast<double>(i) * refBinHz;
        if (hz > srcNyquist + refBinHz * 0.5) break;
        out[i] = static_cast<float>(quantap_spectrum_interpolate_db(hz, src, srcCount, srcRate, srcFFT));
        if (hasSec) {
            outSec[i] = static_cast<float>(
                quantap_spectrum_interpolate_db(hz, srcSec, srcSecCount, srcRate, srcFFT));
        }
    }
    if (outCount != nullptr) *outCount = n;
    if (outSecCount != nullptr) *outSecCount = hasSec ? n : 0;
    return 2;
}

int quantap_spectrum_passband_mix_shared(
    float* lane,
    int laneCount,
    float* laneSec,
    int laneSecCount,
    double laneRate,
    int laneFFT,
    const float* mix,
    int mixCount,
    const float* mixSec,
    int mixSecCount,
    double mixRate,
    int mixFFT) {
    if (lane == nullptr || laneCount <= 0 || !pcmRateLive(laneRate) || laneFFT <= 0) return 0;
    if (mix == nullptr || mixCount <= 0 || !pcmRateLive(mixRate) || mixFFT <= 0) return 0;
    const double mixNyquist = mixRate / 2.0;
    if (!std::isfinite(mixNyquist) || !(mixNyquist > 0.0)) return 0;
    const bool hasSec = laneSec != nullptr && laneSecCount > 0 && mixSec != nullptr && mixSecCount > 0;
    const double binHz = laneRate / static_cast<double>(laneFFT);
    for (int i = 0; i < laneCount; ++i) {
        const double hz = static_cast<double>(i) * binHz;
        if (hz > mixNyquist) break;
        lane[i] = static_cast<float>(quantap_spectrum_interpolate_db(hz, mix, mixCount, mixRate, mixFFT));
        if (hasSec && i < laneSecCount) {
            laneSec[i] = static_cast<float>(
                quantap_spectrum_interpolate_db(hz, mixSec, mixSecCount, mixRate, mixFFT));
        }
    }
    return 1;
}

} // extern "C"
