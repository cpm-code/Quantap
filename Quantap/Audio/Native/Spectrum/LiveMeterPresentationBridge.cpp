#include "LiveMeterPresentationBridge.h"
#include "QuantapDbLin.hpp"
#include "LiveMeterPresentBridge.h"
#include "DSPToneEQ.h"
#include "PresentationTable.hpp"
#include <array>
#include <climits>
#include <cmath>
#include <cstdint>
#include <span>
#include "VUMeterPeakDelay.h"

// Meshes and ballistics must match the Swift they replaced bit for bit, so no fused multiply-add.
#pragma clang fp contract(off)

namespace {

constexpr double kMaxFrameHertz = 120;
constexpr float kMeterSilence = 0.00005f;
constexpr float kPaintQuantum = 0.0001f;
constexpr double kGPUMinDB = -60;
constexpr float kGPUSilence = 0.00001f;
constexpr double kMinFillPoints = 3;

int audible(float level) {
    return (std::isfinite(level) && level > kMeterSilence) ? 1 : 0;
}

// Swift.max / Swift.min argument order, so NaN and signed-zero results match the old Swift mesh.
double maxOf(double a, double b) { return b >= a ? b : a; }
double minOf(double a, double b) { return b < a ? b : a; }

// Live meter ballistics on the −60…0 dB scale (Swift `LevelMeterScale.db(from:)` threshold).
constexpr double kBallisticsMinDB = -60;

double meterNorm(float level) {
    const double db = level > 0.00001f ? quantap::linToDb(double(minOf(maxOf(level, 0), 1))) : -INFINITY;
    const double finite = std::isfinite(db) ? db : kBallisticsMinDB;
    return minOf(1, maxOf(0, (finite - kBallisticsMinDB) / -kBallisticsMinDB));
}

float meterAmp(double norm) {
    if (norm <= 0) return 0;
    const double db = kBallisticsMinDB + minOf(1, maxOf(0, norm)) * -kBallisticsMinDB;
    return float(quantap_tone_from_db(db));
}

float meterFluid(float current, float target, double dt) {
    const double curN = meterNorm(current);
    const double tgtN = meterNorm(target);
    const double tau = tgtN >= curN ? 0.008 : 0.22;
    const double alpha = 1 - std::exp(-dt / tau);
    const double nextN = curN + (tgtN - curN) * alpha;
    if (nextN <= 0.0002) return target < 0.00005f ? 0 : target;
    return meterAmp(nextN);
}

constexpr QuantapMeterColor kFillBarTrack{0.55f, 0.55f, 0.58f, 0.18f};

struct MeterSink {
    QuantapMeterVertex* out;
    int32_t cap;
    int32_t count = 0;

    void vertex(float x, float y, const QuantapMeterColor& c) {
        if (count >= cap) return;
        out[count++] = QuantapMeterVertex{x, y, c.r, c.g, c.b, c.a};
    }

    void rect(double x, double y, double width, double height, const QuantapMeterColor& c, double scale) {
        if (!(width > 0) || !(height > 0) || !(scale > 0)) return;
        const auto x0 = static_cast<float>(x * scale);
        const auto y0 = static_cast<float>(y * scale);
        const auto x1 = static_cast<float>((x + width) * scale);
        const auto y1 = static_cast<float>((y + height) * scale);
        vertex(x0, y0, c);
        vertex(x0, y1, c);
        vertex(x1, y0, c);
        vertex(x0, y1, c);
        vertex(x1, y1, c);
        vertex(x1, y0, c);
    }
};

QuantapMeterColor toneColor(double db, bool peak) {
    QuantapMeterColor color{};
    quantap_vu_meter_gpu_tone_color(db, peak ? 1 : 0, &color);
    return color;
}

double fillWidthFromDB(double db, double trackWidth, double floor, double ceiling) {
    const double width = trackWidth > 0 ? trackWidth : 0;
    const double raw = width * quantap_vu_gpu_fraction(db, floor, ceiling);
    const double grown = raw < kMinFillPoints ? kMinFillPoints : raw;
    return grown > width ? width : grown;
}

void appendVUFill(MeterSink& sink, float level, float hold, const QuantapMeterTrack& track, const QuantapVUMeterBarsIn& in) {
    if (!(track.width > 1) || !(track.height > 0)) return;
    const double db = quantap_vu_gpu_db(level);
    const double width = fillWidthFromDB(db, track.width, in.floor, in.ceiling);
    sink.rect(track.x, track.y, width, track.height, toneColor(db, false), in.scale);
    if (!(hold > quantap_live_meter_silence()) || !(track.width > 4)) return;
    const double holdDB = quantap_vu_gpu_db(hold);
    const double peakWidth = std::isfinite(holdDB) && holdDB > -1 ? 3.0 : 2.0;
    const double holdX = track.x + track.width * quantap_vu_gpu_fraction(holdDB, in.floor, in.ceiling);
    const double x = maxOf(track.x, minOf(track.x + track.width - peakWidth, holdX - peakWidth * 0.5));
    sink.rect(x, track.y, peakWidth, track.height, toneColor(holdDB, true), in.scale);
}

} // namespace

extern "C" {

double quantap_live_meter_max_frame_hertz(void) { return kMaxFrameHertz; }

float quantap_live_meter_silence(void) { return kMeterSilence; }

float quantap_live_meter_presentation_quantum(void) { return kPaintQuantum; }

float quantap_live_meter_preferred_frame_hertz(int32_t screenMaximum, int32_t choice) {
    return quantap_display_paint_preferred_hertz(choice, screenMaximum, kMaxFrameHertz);
}

int32_t quantap_live_meter_is_audible(float level) { return audible(level); }

int32_t quantap_live_meter_may_skip_frame(
    float instantL,
    float instantR,
    float left,
    float right,
    float holdL,
    float holdR) {
    return (audible(instantL) == 0 && audible(instantR) == 0 && audible(left) == 0 && audible(right) == 0 && audible(holdL) == 0 && audible(holdR) == 0)
               ? 1
               : 0;
}

float quantap_live_meter_presentation_key(float level) {
    const float finite = std::isfinite(level) ? (level > 0 ? level : 0) : 0;
    return std::round(finite / kPaintQuantum) * kPaintQuantum;
}

int64_t quantap_live_meter_label_bucket(double db) {
    if (!std::isfinite(db)) {
        return INT64_MIN;
    }
    const double scaled = db * 10.0;
    if (!std::isfinite(scaled) || scaled < static_cast<double>(INT64_MIN) ||
        scaled >= static_cast<double>(INT64_MAX)) {
        return scaled < 0.0 ? INT64_MIN : INT64_MAX;
    }
    return int64_t(std::round(scaled));
}

double quantap_vu_gpu_min_db(void) { return kGPUMinDB; }

double quantap_vu_gpu_db(float level) {
    if (!(level > kGPUSilence) || level <= 0.0f) {
        return -INFINITY;
    }
    const float clamped = level > 1.0f ? 1.0f : level;
    return quantap::linToDb(double(clamped));
}

double quantap_vu_gpu_fraction(double db, double floor, double ceiling) {
    const double span = ceiling - floor;
    if (!(span > 0)) {
        return 0;
    }
    const double finite = std::isfinite(db) ? db : floor;
    const double clamped = finite < floor ? floor : (finite > ceiling ? ceiling : finite);
    return (clamped - floor) / span;
}

double quantap_vu_gpu_fill_width(
    float level,
    double trackWidth,
    double floor,
    double ceiling) {
    return fillWidthFromDB(quantap_vu_gpu_db(level), trackWidth, floor, ceiling);
}

float quantap_fill_bar_preferred_frame_hertz(int32_t screenMaximum, double maxFrameHertz) {
    const int display = screenMaximum > 60 ? int(screenMaximum) : 60;
    if (!std::isfinite(maxFrameHertz) || !(maxFrameHertz > 1.0)) {
        return 1.0f;
    }
    const double bounded = maxFrameHertz < static_cast<double>(INT32_MAX)
                               ? maxFrameHertz
                               : static_cast<double>(INT32_MAX);
    const int cap = int(std::round(bounded));
    const int hop = cap > 1 ? cap : 1;
    return float(display < hop ? display : hop);
}

int32_t quantap_vu_meter_build_bars(const QuantapVUMeterBarsIn* in, QuantapMeterVertex* out, int32_t cap) {
    if (in == nullptr || out == nullptr || cap <= 0 || !(in->scale > 0)) return 0;
    MeterSink sink{out, cap};
    appendVUFill(sink, in->left, in->holdLeft, in->trackL, *in);
    appendVUFill(sink, in->right, in->holdRight, in->trackR, *in);
    return sink.count;
}

int32_t quantap_fill_bar_build(
    const QuantapFillBarLane* lanes,
    int32_t laneCount,
    double width,
    double height,
    double scale,
    QuantapMeterVertex* out,
    int32_t cap) {
    if (lanes == nullptr || out == nullptr || cap <= 0 || laneCount <= 0) return 0;
    if (!(scale > 0) || !(width > 1) || !(height > 1)) return 0;
    constexpr double inset = 3.0;
    const double trackWidth = width - inset * 2;
    if (!(trackWidth > 1)) return 0;
    const double gap = laneCount > 1 ? 2.0 : 0;
    const double laneH = maxOf(2, (height - gap * double(laneCount - 1)) / double(laneCount));
    MeterSink sink{out, cap};
    for (int32_t index = 0; index < laneCount; ++index) {
        const QuantapFillBarLane& lane = lanes[index];
        const double y = double(index) * (laneH + gap);
        sink.rect(inset, y, trackWidth, laneH, kFillBarTrack, scale);
        const double peak = minOf(1, maxOf(0, lane.peak));
        if (lane.showWait != 0 && peak > 0) {
            sink.rect(inset, y, trackWidth * peak, laneH, lane.waitColor, scale);
        }
        const double fill = minOf(1, maxOf(0, lane.fill));
        if (fill > 0) {
            sink.rect(inset + 1, y + 1, maxOf(2, trackWidth * fill - 2), maxOf(1, laneH - 2), lane.fillColor, scale);
        }
        const double markX = inset + trackWidth * peak;
        sink.rect(markX - 0.5, y, 1, laneH, lane.marker, scale);
    }
    return sink.count;
}

double quantap_delay_fill_fraction(int frames, int multiplier, int taps) {
    if (taps <= 0) return 0.0;
    const int filled = std::max(0, frames) * std::max(multiplier, 1);
    const double portion = static_cast<double>(filled) / static_cast<double>(taps);
    return portion > 1.0 ? 1.0 : portion;
}

double quantap_delay_fill_sync(double seconds, double target) {
    if (!(target > 0.0) || !std::isfinite(seconds)) return 0.0;
    const double portion = seconds / target;
    if (portion < 0.0) return 0.0;
    return portion > 1.0 ? 1.0 : portion;
}

void quantap_sync_fill_smooth_step(
    double* shown, int* primed, double sample, double dt, double seconds, double gapHoldSeconds) {
    if (shown == nullptr || primed == nullptr || !std::isfinite(sample)) return;
    const double clamped = sample > 0.0 ? sample : 0.0;
    if (*primed == 0) {
        *shown = clamped;
        *primed = 1;
        return;
    }
    if (!std::isfinite(dt) || !(dt > 0.0) || !std::isfinite(seconds) || !(seconds > 0.0) ||
        !std::isfinite(gapHoldSeconds) || dt > gapHoldSeconds) {
        return;
    }
    const double alpha = 1.0 - std::exp(-dt / seconds);
    *shown += (clamped - *shown) * alpha;
}

double quantap_sync_fill_smooth_push(
    double* shown,
    int* primed,
    int* hasClock,
    double* lastTime,
    double sample,
    double now,
    double seconds,
    double gapHoldSeconds) {
    if (shown == nullptr || primed == nullptr || hasClock == nullptr || lastTime == nullptr) return 0.0;
    const double dt = (*hasClock != 0 && std::isfinite(now)) ? now - *lastTime : 0.0;
    if (std::isfinite(now)) {
        *lastTime = now;
        *hasClock = 1;
    }
    quantap_sync_fill_smooth_step(shown, primed, sample, dt, seconds, gapHoldSeconds);
    return *shown;
}

void quantap_live_meter_ballistics_step(QuantapLiveMeterChannel* channel, float instant, double dt, double now) {
    if (channel == nullptr) return;
    channel->level = meterFluid(channel->level, instant, dt);
    if (instant >= channel->hold) {
        channel->hold = instant;
        channel->holdUntil = now + (instant >= 0.8913f ? 3.0 : 1.7);
        return;
    }
    if (now < channel->holdUntil) return;
    const auto fall = float(1 - std::exp(-dt / 0.28));
    channel->hold = float(maxOf(channel->level, channel->hold + (instant - channel->hold) * fall));
    if (channel->hold < kMeterSilence) channel->hold = instant;
}

} // extern "C"

namespace {

struct MeterScalePaintRow {
    int32_t code{};
    const char* persist{};
    const char* menuTitle{};
    const char* caption{};
    const char* help{};
    const char* label{};
    double floor{};
    double ceiling{};
    double reference{};
    int32_t hasReference{};
    double loudSpan{};
    int32_t hasLoudSpan{};
};

constexpr auto kScalePreset = std::to_array<MeterScalePaintRow>({
    {
        .code = quantapMeterScalePresetPeak,
        .persist = "peak",
        .menuTitle = "Peak −60",
        .caption = "dBFS",
        .help = "True peak from −60 to 0 dBFS.",
        .floor = -60,
        .ceiling = 0,
    },
    {
        .code = quantapMeterScalePresetDeep24,
        .persist = "deep24",
        .menuTitle = "24-bit −144",
        .caption = "−144",
        .help = "True peak from −144 to 0. −96 is the 16-bit floor.",
        .floor = -144,
        .ceiling = 0,
        .reference = -96,
        .hasReference = 1,
    },
    {
        .code = quantapMeterScalePresetK14,
        .persist = "k14",
        .menuTitle = "K-14",
        .caption = "K14",
        .help = "True peak on a K-14 window, −64 to −10. The K-14 mark is −14 dBFS.",
        .floor = -64,
        .ceiling = -10,
        .reference = -14,
        .hasReference = 1,
    },
    {
        .code = quantapMeterScalePresetLUFS,
        .persist = "lufs",
        .menuTitle = "LUFS −16",
        .caption = "LUFS",
        .help = "True peak on an Apple Music loudness window, −46 to 0. The −16 mark is the target.",
        .floor = -46,
        .ceiling = 0,
        .reference = -16,
        .hasReference = 1,
    },
});

constexpr auto kZoomSpan = std::to_array<MeterScalePaintRow>({
    {.code = quantapLevelMeterZoomSpanDB12, .label = "12", .loudSpan = 12, .hasLoudSpan = 1},
    {.code = quantapLevelMeterZoomSpanDB24, .label = "24", .loudSpan = 24, .hasLoudSpan = 1},
});

struct VUMeterGPUTonePaintRow {
    int32_t code{};
    float r{};
    float g{};
    float b{};
    float a{};
    float peakR{};
    float peakG{};
    float peakB{};
    float peakA{};
};

constexpr auto kGPUTone = std::to_array<VUMeterGPUTonePaintRow>({
    {.code = quantapVUMeterGPUToneGreen, .r = 0.20f, .g = 0.78f, .b = 0.35f, .a = 1.f, .peakR = 0.92f, .peakG = 0.92f, .peakB = 0.94f, .peakA = 0.92f},
    {.code = quantapVUMeterGPUToneOrange, .r = 1.f, .g = 0.58f, .b = 0.f, .a = 1.f, .peakR = 0.92f, .peakG = 0.92f, .peakB = 0.94f, .peakA = 0.92f},
    {.code = quantapVUMeterGPUToneRed, .r = 1.f, .g = 0.23f, .b = 0.19f, .a = 1.f, .peakR = 1.f, .peakG = 0.23f, .peakB = 0.19f, .peakA = 1.f},
});

// Codes outside the tone table still paint the shared peak gray.
constexpr VUMeterGPUTonePaintRow kGPUToneMiss = {
    .peakR = 0.92f,
    .peakG = 0.92f,
    .peakB = 0.94f,
    .peakA = 0.92f,
};

} // namespace

extern "C" {

void quantap_meter_scale_preset_presentation(int32_t code, QuantapMeterScalePresentation* out) {
    presentationFromTable(out, std::span{kScalePreset}, code);
}

void quantap_level_meter_zoom_span_presentation(int32_t code, QuantapMeterScalePresentation* out) {
    presentationFromTable(out, std::span{kZoomSpan}, code);
}

int32_t quantap_vu_meter_gpu_tone_from_db(double db) {
    if (std::isfinite(db) && db > -1) return quantapVUMeterGPUToneRed;
    if (std::isfinite(db) && db > -6) return quantapVUMeterGPUToneOrange;
    return quantapVUMeterGPUToneGreen;
}

void quantap_vu_meter_gpu_tone_presentation(int32_t code, QuantapVUMeterGPUTonePresentation* out) {
    if (out == nullptr) return;
    const auto* found = presentationFindByCode(std::span{kGPUTone}, code);
    presentationClear(out);
    presentationFill(out, found != nullptr ? *found : kGPUToneMiss);
}

void quantap_vu_meter_gpu_tone_color(double db, int32_t peak, QuantapMeterColor* out) {
    if (out == nullptr) return;
    const int32_t code = quantap_vu_meter_gpu_tone_from_db(db);
    const auto* found = presentationFindByCode(std::span{kGPUTone}, code);
    const auto& row = found != nullptr ? *found : kGPUToneMiss;
    if (peak != 0) {
        *out = QuantapMeterColor{row.peakR, row.peakG, row.peakB, row.peakA};
    } else {
        *out = QuantapMeterColor{row.r, row.g, row.b, row.a};
    }
}

} // extern "C"

void quantap_vu_meter_peak_delay_reset(QuantapVUMeterPeakDelay* delay) {
    if (delay == nullptr) {
        return;
    }
    delay->head = 0;
    delay->count = 0;
    delay->held = 0;
    delay->holdL = 0.0f;
    delay->holdR = 0.0f;
    delay->delayArmed = 0;
    delay->smoothedDelayNs = 0;
    delay->slewStampNs = 0;
}

uint64_t quantap_vu_meter_peak_delay_ns(int lagFrames, double sampleRate) {
    if (lagFrames <= 0 || !std::isfinite(sampleRate) || !(sampleRate > 0.0)) {
        return 0;
    }
    const double ns = static_cast<double>(lagFrames) / sampleRate * 1.0e9;
    if (!std::isfinite(ns) || ns <= 0.0) {
        return 0;
    }
    if (ns >= static_cast<double>(UINT64_MAX)) {
        return UINT64_MAX;
    }
    return static_cast<uint64_t>(std::round(ns));
}

uint64_t quantap_vu_meter_peak_delay_slew(
    QuantapVUMeterPeakDelay* delay, uint64_t nowNs, uint64_t measuredNs) {
    if (delay == nullptr) {
        return measuredNs;
    }
    if (delay->delayArmed == 0) {
        delay->delayArmed = 1;
        delay->smoothedDelayNs = measuredNs;
        delay->slewStampNs = nowNs;
        return measuredNs;
    }
    if (nowNs < delay->slewStampNs) {
        return delay->smoothedDelayNs;
    }
    const uint64_t elapsed = nowNs - delay->slewStampNs;
    delay->slewStampNs = nowNs;
    uint64_t cur = delay->smoothedDelayNs;
    if (measuredNs >= cur) {
        const uint64_t gap = measuredNs - cur;
        cur += gap < elapsed ? gap : elapsed;
    } else {
        const uint64_t gap = cur - measuredNs;
        cur -= gap < elapsed ? gap : elapsed;
    }
    delay->smoothedDelayNs = cur;
    return cur;
}

void quantap_vu_meter_peak_delay_push(
    QuantapVUMeterPeakDelay* delay, uint64_t nowNs, float l, float r) {
    if (delay == nullptr) {
        return;
    }
    if (delay->count == kVUMeterPeakDelayCap) {
        delay->head = (delay->head + 1) % kVUMeterPeakDelayCap;
        delay->count -= 1;
    }
    const int at = (delay->head + delay->count) % kVUMeterPeakDelayCap;
    delay->ns[at] = nowNs;
    delay->l[at] = l;
    delay->r[at] = r;
    delay->count += 1;
}

void quantap_vu_meter_peak_delay_read(
    QuantapVUMeterPeakDelay* delay, uint64_t nowNs, uint64_t delayNs, float* l, float* r) {
    float outL = 0.0f;
    float outR = 0.0f;
    if (delay != nullptr && delay->held != 0) {
        outL = delay->holdL;
        outR = delay->holdR;
    }
    if (delay != nullptr && delay->count > 0) {
        int chosen = -1;
        int drop = 0;
        for (int i = 0; i < delay->count; ++i) {
            const int at = (delay->head + i) % kVUMeterPeakDelayCap;
            if (nowNs >= delay->ns[at] && nowNs - delay->ns[at] >= delayNs) {
                chosen = at;
                drop = i + 1;
            }
        }
        if (chosen >= 0) {
            outL = delay->l[chosen];
            outR = delay->r[chosen];
            delay->held = 1;
            delay->holdL = outL;
            delay->holdR = outR;
            delay->head = (delay->head + drop) % kVUMeterPeakDelayCap;
            delay->count -= drop;
        }
    }
    if (l) {
        *l = outL;
    }
    if (r) {
        *r = outR;
    }
}
