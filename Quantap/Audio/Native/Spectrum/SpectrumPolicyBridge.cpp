#include "SpectrumPolicyBridge.h"

#include "AudioDeadlinePolicy.h"
#include "AudioDeadlineShared.h"
#include "MeterSyntheticBridge.h"
#include "QuantapPCMWord.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>

namespace {

constexpr int kFFTSizes[] = {2048, 4096, 8192, 16384, 32768, 65536, 131072};
constexpr int kFFTCount = 7;
constexpr int kFFTDefault = 32768;
constexpr int kFFTMin = 2048;
constexpr int kFFTMax = 131072;
constexpr double kCDRate = kPCMMinRate;
constexpr double kCadenceHz = 120.0;
constexpr int kMaxStride = 16;

int liveRate(double rate) {
    return pcmRateLive(rate) ? 1 : 0;
}

QuantapSpectrumUsagePlan idlePlan(double sampleRate) {
    QuantapSpectrumUsagePlan p{};
    p.sampleRate = sampleRate;
    p.fftSize = kFFTDefault;
    p.hopFrames = 1;
    p.live = 0;
    return p;
}

} // namespace

extern "C" {

double quantap_spectrum_usage_target_bin_hz(void) {
    return kCDRate / static_cast<double>(kFFTDefault);
}

int quantap_spectrum_usage_choose_nearest(
    const int* sizes, const double* distances, int count) {
    int best = kFFTMin;
    double bestDistance = std::numeric_limits<double>::max();
    if (sizes == nullptr || distances == nullptr || count <= 0) return best;
    for (int i = 0; i < count; ++i) {
        const double distance = distances[i];
        if (distance < bestDistance) {
            bestDistance = distance;
            best = sizes[i];
        }
    }
    return best;
}

int quantap_spectrum_usage_nearest_fft(double sampleRate) {
    const double ideal =
        sampleRate * static_cast<double>(kFFTDefault) / kCDRate;
    if (!std::isfinite(ideal) || !(ideal > 0.0)) return kFFTDefault;
    int sizes[kFFTCount];
    double distances[kFFTCount];
    for (int i = 0; i < kFFTCount; ++i) {
        sizes[i] = kFFTSizes[i];
        distances[i] =
            std::fabs(std::log2(static_cast<double>(kFFTSizes[i]) / ideal));
    }
    return quantap_spectrum_usage_choose_nearest(sizes, distances, kFFTCount);
}

int quantap_spectrum_usage_hop_frames(int fftSize, double sampleRate) {
    int hop = std::max(std::max(fftSize, 1) / 2, 1);
    if (!std::isfinite(sampleRate) || !(sampleRate > 0.0)) return 1;
    const double frame = 1.0 / kCadenceHz;
    while (hop > 1 && static_cast<double>(hop) / sampleRate > frame) {
        hop /= 2;
    }
    return hop;
}

QuantapSpectrumUsagePlan quantap_spectrum_usage_resolve(double sampleRate) {
    if (liveRate(sampleRate) == 0) return idlePlan(sampleRate);
    const int size = quantap_spectrum_usage_nearest_fft(sampleRate);
    QuantapSpectrumUsagePlan p{};
    p.sampleRate = sampleRate;
    p.fftSize = size;
    p.hopFrames = quantap_spectrum_usage_hop_frames(size, sampleRate);
    p.live = 1;
    return p;
}

QuantapSpectrumUsagePlan quantap_spectrum_usage_matching_dsp(
    QuantapSpectrumUsagePlan tap, QuantapSpectrumUsagePlan dsp) {
    if (tap.live == 0 || dsp.live == 0 || !(tap.sampleRate > 0.0) ||
        !(dsp.sampleRate > 0.0) || !(dsp.fftSize > 0)) {
        return tap;
    }
    const double dspWindow =
        static_cast<double>(dsp.fftSize) / dsp.sampleRate;
    const double tapWindow =
        static_cast<double>(tap.fftSize) / tap.sampleRate;
    if (!(dspWindow > 0.0) || dspWindow >= tapWindow * 0.98) return tap;
    const double idealSamples = dspWindow * tap.sampleRate;
    const double asRate =
        idealSamples * kCDRate / static_cast<double>(kFFTDefault);
    int size = quantap_spectrum_usage_nearest_fft(asRate);
    if (size > tap.fftSize) size = tap.fftSize;
    if (size == tap.fftSize) return tap;
    QuantapSpectrumUsagePlan p{};
    p.sampleRate = tap.sampleRate;
    p.fftSize = size;
    p.hopFrames = quantap_spectrum_usage_hop_frames(size, tap.sampleRate);
    p.live = 1;
    return p;
}

QuantapSpectrumUsagePlan quantap_spectrum_usage_shorter(
    QuantapSpectrumUsagePlan a, QuantapSpectrumUsagePlan b) {
    const int aOK = (a.live != 0 && a.sampleRate > 0.0 && a.fftSize > 0) ? 1 : 0;
    const int bOK = (b.live != 0 && b.sampleRate > 0.0 && b.fftSize > 0) ? 1 : 0;
    if (aOK != 0 && bOK == 0) return a;
    if (bOK != 0 && aOK == 0) return b;
    if (aOK == 0) return a;
    const double aWindow = static_cast<double>(a.fftSize) / a.sampleRate;
    const double bWindow = static_cast<double>(b.fftSize) / b.sampleRate;
    if (!(aWindow > 0.0)) return b;
    if (!(bWindow > 0.0)) return a;
    return bWindow < aWindow ? b : a;
}

int quantap_spectrum_lrebin_max_stride(void) { return kMaxStride; }

int quantap_spectrum_lrebin_feed_frames(void) {
    return kFFTMax * kMaxStride;
}

int quantap_spectrum_lrebin_stride(int multiplier) {
    return std::min(std::max(multiplier, 1), kMaxStride);
}

int quantap_spectrum_lrebin_stride_rates(
    double pipeRate, double tapRate, int multiplier) {
    if (liveRate(pipeRate) != 0 && liveRate(tapRate) != 0 && tapRate > 1.0) {
        const double ratio = pipeRate / tapRate;
        if (std::isfinite(ratio) && ratio >= 0.5) {
            const int rounded = static_cast<int>(std::round(ratio));
            if (rounded >= 1) return quantap_spectrum_lrebin_stride(rounded);
        }
    }
    return quantap_spectrum_lrebin_stride(multiplier);
}

int quantap_spectrum_lrebin_source_frames(int tapFFT, int stride) {
    const int64_t prod = static_cast<int64_t>(std::max(tapFFT, 1)) * static_cast<int64_t>(std::max(stride, 1));
    return static_cast<int>(std::min<int64_t>(prod, quantap::pcm::kInt32Max));
}

int quantap_spectrum_lrebin_tap_phase(int peakIndex, int stride) {
    const int step = std::max(stride, 1);
    return std::max(peakIndex, 0) % step;
}

int quantap_spectrum_lrebin_tap_delay_frames(
    int peakIndex, int stride, int queuedTapFrames) {
    const int step = std::max(stride, 1);
    const int64_t total = static_cast<int64_t>(std::max(peakIndex, 0) / step) +
                          static_cast<int64_t>(std::max(queuedTapFrames, 0));
    return static_cast<int>(std::min<int64_t>(total, quantap::pcm::kInt32Max));
}

uint64_t quantap_spectrum_lrebin_source_hold_end(
    uint64_t musicEnd, int tapDelayFrames) {
    const uint64_t delay = static_cast<uint64_t>(std::max(tapDelayFrames, 0));
    return musicEnd > delay ? musicEnd - delay : 0;
}

uint64_t quantap_spectrum_lrebin_hold_end(
    uint64_t pipeCursor, int stride, int tapDelayFrames) {
    const uint64_t step = static_cast<uint64_t>(std::max(stride, 1));
    const uint64_t sourceAtPipe = pipeCursor / step;
    return quantap_spectrum_lrebin_source_hold_end(sourceAtPipe, tapDelayFrames);
}

uint64_t quantap_spectrum_lrebin_output_music_end(
    uint64_t tapFrames, int tapDelayFrames) {
    return quantap_spectrum_lrebin_source_hold_end(tapFrames, tapDelayFrames);
}

uint64_t quantap_spectrum_lrebin_hold_end_matching_pipe_lag(
    uint64_t holdHead,
    uint64_t pipeHead,
    uint64_t pipeEnd,
    int stride,
    int tapDelayFrames) {
    const uint64_t step = static_cast<uint64_t>(std::max(stride, 1));
    const uint64_t pipeLag = pipeHead > pipeEnd ? pipeHead - pipeEnd : 0;
    const uint64_t musicHopLag = pipeLag / step;
    const uint64_t delay = static_cast<uint64_t>(std::max(tapDelayFrames, 0));
    const uint64_t total = delay + musicHopLag;
    return holdHead > total ? holdHead - total : 0;
}

uint64_t quantap_spectrum_lrebin_music_end_for_pipe(
    uint64_t pipeCursor, int stride, uint64_t stamped) {
    const uint64_t step = static_cast<uint64_t>(std::max(stride, 1));
    const uint64_t pipeMusic = pipeCursor / step;
    if (stamped == 0) return pipeMusic;
    if (pipeMusic == 0) return stamped;
    return std::min(stamped, pipeMusic);
}

double quantap_spectrum_hold_zoh_rate(double tapRate, int multiplier) {
    const int copies = multiplier > 0 ? multiplier : 1;
    if (!pcmRateLive(tapRate)) {
        return 0.0;
    }
    return tapRate * static_cast<double>(copies);
}

namespace {

QuantapSpectrumUsagePlan resolveOverlayPlan(
    const QuantapSpectrumUsagePlan& dspPlan,
    const QuantapSpectrumUsagePlan& shapedPlan,
    int dspFeedHas,
    int shapedFeedHas) {
    if (dspFeedHas != 0 && shapedFeedHas != 0) {
        return quantap_spectrum_usage_shorter(dspPlan, shapedPlan);
    }
    if (shapedFeedHas != 0) {
        return shapedPlan;
    }
    return dspPlan;
}

void resolveDSPShapedCursors(
    const QuantapSpectrumHopGatesIn* in,
    int dspOn,
    int dspFeedLive,
    int shapedFeedLive,
    int dspHop,
    int* hasDSP,
    int* hasShaped,
    uint64_t* dspCursor,
    uint64_t* shapedCursor) {
    if (dspOn == 0) return;
    if (dspFeedLive != 0 && shapedFeedLive != 0) {
        const uint64_t peek = std::min(in->dspPeek, in->shapedPeek);
        const uint64_t last = (in->lastDSPSeq == 0 || in->lastShapedSeq == 0)
                                  ? 0
                                  : std::min(in->lastDSPSeq, in->lastShapedSeq);
        uint64_t shared = 0;
        if (quantap_spectrum_hop_cursor(last, peek, dspHop, &shared) != 0) {
            *hasDSP = 1;
            *hasShaped = 1;
            *dspCursor = shared;
            *shapedCursor = shared;
        }
    } else if (dspFeedLive != 0) {
        uint64_t solo = 0;
        if (quantap_spectrum_hop_cursor(in->lastDSPSeq, in->dspPeek, dspHop, &solo) != 0) {
            *hasDSP = 1;
            *dspCursor = solo;
        }
    } else if (shapedFeedLive != 0) {
        uint64_t solo = 0;
        if (quantap_spectrum_hop_cursor(in->lastShapedSeq, in->shapedPeek, dspHop, &solo) != 0) {
            *hasShaped = 1;
            *shapedCursor = solo;
        }
    }
}

void computeGateReadiness(
    const QuantapSpectrumHopGatesIn* in,
    int dspOn,
    int toneWanted,
    int hop,
    int holdHop,
    int dspFeedLive,
    int shapedFeedLive,
    int hasDSP,
    int hasShaped,
    int hasCompare,
    QuantapSpectrumHopGatesOut* out) {
    const int dspReady = (dspOn != 0 && out->dspPlan.live != 0 && hasDSP != 0) ? 1 : 0;
    const int shapedReady = (dspOn != 0 && out->shapedPlan.live != 0 && hasShaped != 0) ? 1 : 0;

    int tapReady =
        (out->tapPlan.live != 0 && quantap_spectrum_hop_should(in->lastTapSeq, in->tapPeek, hop) != 0) ? 1 : 0;
    if (dspOn != 0 && (dspReady != 0 || shapedReady != 0)) {
        tapReady =
            ((out->tapPlan.live != 0 || shapedReady != 0) && (dspReady != 0 || shapedReady != 0)) ? 1 : 0;
    } else if (dspOn != 0 && (dspFeedLive != 0 || shapedFeedLive != 0)) {
        tapReady = 0;
    }

    const int bReady = (in->bPeek > 0 && out->comparePlan.live != 0 && hasCompare != 0) ? 1 : 0;

    int holdReady =
        (dspOn != 0 && out->holdPlan.live != 0 && in->holdPeek > 0 &&
         quantap_spectrum_hop_should(in->lastHoldSeq, in->holdPeek, holdHop) != 0)
            ? 1
            : 0;
    if (dspOn != 0 && out->holdPlan.live != 0 && in->holdPeek > 0 && (dspReady != 0 || shapedReady != 0)) {
        holdReady = 1;
    } else if (dspOn != 0 && in->holdPeek == 0) {
        holdReady = 0;
    }

    const int toneReady =
        (toneWanted != 0 && out->tonePlan.live != 0 &&
         quantap_spectrum_hop_should(in->lastToneSeq, in->tonePeek, out->tonePlan.hopFrames) != 0)
            ? 1
            : 0;

    out->tapReady = tapReady;
    out->dspReady = dspReady;
    out->bReady = bReady;
    out->holdReady = holdReady;
    out->toneReady = toneReady;
    out->shapedReady = shapedReady;
    out->anyReady = tapReady | dspReady | bReady | holdReady | toneReady | shapedReady;
}

} // namespace

void quantap_spectrum_hop_gates_decide(
    const QuantapSpectrumHopGatesIn* in, QuantapSpectrumHopGatesOut* out) {
    QuantapSpectrumHopGatesOut z{};
    if (in == nullptr || out == nullptr) {
        if (out != nullptr) {
            *out = z;
        }
        return;
    }
    *out = z;

    const int dspOn = in->dspOn != 0 ? 1 : 0;
    const int toneWanted = in->toneWanted != 0 ? 1 : 0;
    const int sessionL = std::max(in->sessionMultiplier, 1);

    const QuantapSpectrumUsagePlan tapResolved =
        quantap_spectrum_usage_resolve(in->tapFeedRate);
    const QuantapSpectrumUsagePlan dspPlan = quantap_spectrum_usage_resolve(in->dspRate);
    const QuantapSpectrumUsagePlan shapedPlan = quantap_spectrum_usage_resolve(in->shapedRate);
    const QuantapSpectrumUsagePlan comparePlan = quantap_spectrum_usage_resolve(in->compareRate);
    const QuantapSpectrumUsagePlan tonePlan = quantap_spectrum_usage_resolve(in->toneRate);

    const QuantapSpectrumUsagePlan overlay = resolveOverlayPlan(
        dspPlan,
        shapedPlan,
        (in->dspPeek > 0 && dspPlan.live != 0) ? 1 : 0,
        (in->shapedPeek > 0 && shapedPlan.live != 0) ? 1 : 0);
    const QuantapSpectrumUsagePlan tapPlan =
        dspOn != 0 ? quantap_spectrum_usage_matching_dsp(tapResolved, overlay) : tapResolved;

    const double tapRateForL = (in->tapPeek > 0 || in->holdPeek > 0) ? in->tapFeedRate : 0.0;
    double pipeRateForL = 0.0;
    if (in->shapedPeek > 0 && liveRate(in->shapedRate) != 0) {
        pipeRateForL = in->shapedRate;
    } else if (in->dspPeek > 0 && liveRate(in->dspRate) != 0) {
        pipeRateForL = in->dspRate;
    }
    const int rebinStride =
        quantap_spectrum_lrebin_stride_rates(pipeRateForL, tapRateForL, sessionL);
    const QuantapSpectrumUsagePlan holdPlan =
        quantap_spectrum_usage_resolve(quantap_spectrum_hold_zoh_rate(in->holdFeedRate, rebinStride));

    const int hop = tapPlan.hopFrames;
    const int dspHop = std::max(hop, 1) * std::max(rebinStride, 1);
    const int holdHop = std::max(hop, 1);
    const int shapedFeedLive = (in->shapedPeek > 0 && shapedPlan.live != 0) ? 1 : 0;
    const int dspFeedLive = (in->dspPeek > 0 && dspPlan.live != 0) ? 1 : 0;

    int hasDSP = 0;
    int hasShaped = 0;
    uint64_t dspCursor = 0;
    uint64_t shapedCursor = 0;
    resolveDSPShapedCursors(
        in, dspOn, dspFeedLive, shapedFeedLive, dspHop, &hasDSP, &hasShaped, &dspCursor, &shapedCursor);

    int hasCompare = 0;
    uint64_t compareCursor = 0;
    if (quantap_spectrum_hop_cursor(in->lastDSPBSeq, in->bPeek, dspHop, &compareCursor) != 0) {
        hasCompare = 1;
    }

    out->tapPlan = tapPlan;
    out->dspPlan = dspPlan;
    out->comparePlan = comparePlan;
    out->holdPlan = holdPlan;
    out->tonePlan = tonePlan;
    out->shapedPlan = shapedPlan;
    out->multiplier = rebinStride;
    out->dspHop = dspHop;
    out->tapPhase = quantap_spectrum_lrebin_tap_phase(in->peakIndex, rebinStride);
    out->tapDelayFrames =
        quantap_spectrum_lrebin_tap_delay_frames(in->peakIndex, rebinStride, in->limiterTapFrames);
    out->alignUsesHold = (dspOn != 0 && in->holdPeek > 0) ? 1 : 0;
    out->hasDSPCursor = hasDSP;
    out->hasShapedCursor = hasShaped;
    out->hasCompareCursor = hasCompare;
    out->dspCursor = dspCursor;
    out->shapedCursor = shapedCursor;
    out->compareCursor = compareCursor;

    computeGateReadiness(
        in, dspOn, toneWanted, hop, holdHop, dspFeedLive, shapedFeedLive, hasDSP, hasShaped, hasCompare, out);
}

} // extern "C"
