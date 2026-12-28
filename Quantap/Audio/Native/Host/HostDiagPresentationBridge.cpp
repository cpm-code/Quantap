#include "HostDiagPresentationBridge.h"
#include "FixedText.hpp"
#include "PresentationTable.hpp"
#include "TextOps.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <span>
#include <string>
#include <string_view>
#include <utility>

using quantap::textOps::isAsciiWs;
using quantap::textOps::lower;

namespace {

constexpr auto kToneMajorHz = std::to_array({20.0, 100.0, 1000.0, 10000.0});
constexpr auto kToneMinorHz = std::to_array({50.0, 200.0, 500.0, 2000.0, 5000.0, 20000.0});
constexpr auto kToneDbTicks = std::to_array({-18.0, -12.0, -6.0, 0.0, 6.0, 12.0, 18.0});
constexpr auto kToneBandHue = std::to_array({0.58, 0.08, 0.33, 0.78, 0.12, 0.45, 0.91, 0.18, 0.70, 0.02});

struct SpectrumGPUColorRow {
    int32_t code{};
    float r{};
    float g{};
    float b{};
    float a{};
};

constexpr auto kSpectrumGPUColor = std::to_array<SpectrumGPUColorRow>({
    {quantapSpectrumGPUColorBlue, 0.04f, 0.52f, 1, 1},
    {quantapSpectrumGPUColorTeal, 0.19f, 0.69f, 0.78f, 0.9f},
    {quantapSpectrumGPUColorTealSolid, 0.19f, 0.69f, 0.78f, 1},
    {quantapSpectrumGPUColorTealFaint, 0.19f, 0.69f, 0.78f, 0.55f},
    {quantapSpectrumGPUColorOrange, 1, 0.58f, 0, 0.7f},
    {quantapSpectrumGPUColorOrangeSolid, 1, 0.58f, 0, 1},
    {quantapSpectrumGPUColorPurple, 0.69f, 0.32f, 0.87f, 0.9f},
    {quantapSpectrumGPUColorIndigo, 0.35f, 0.34f, 0.84f, 0.95f},
    {quantapSpectrumGPUColorPink, 1, 0.18f, 0.33f, 0.9f},
    {quantapSpectrumGPUColorShaped, 0.30f, 0.85f, 0.45f, 0.95f},
});

int32_t copyDoubles(std::span<const double> src, double* out, int32_t cap) {
    const int count = std::min(int(src.size()), cap > 0 ? cap : 0);
    if (out != nullptr && count > 0) std::copy_n(src.begin(), count, out);
    return int32_t(src.size());
}

std::string trim(const char* raw) {
    return std::string(quantap::textOps::trim(
        raw != nullptr ? std::string_view(raw) : std::string_view{}, isAsciiWs));
}

constexpr std::pair<const char*, const char*> kLANByName[] = {
    {"wi-fi", "wifi"},
    {"wifi", "wifi"},
    {"wlan", "wifi"},
    {"ethernet", "cable.connector"},
    {"thunderbolt", "cable.connector"},
    {"usb", "cable.connector"},
    {"dongle", "cable.connector"},
};

const char* lanSymbol(std::string_view typ, std::string_view pretty) {
    if (typ == "IEEE80211") return "wifi";
    if (typ == "Ethernet") return "cable.connector";
    for (const auto& [key, sym] : kLANByName) {
        if (pretty.find(key) != std::string_view::npos) return sym;
    }
    return "network";
}

} // namespace

extern "C" {

void quantap_hal_probe_chip_label(
    const QuantapHALProbeFacts* facts,
    char* buf,
    int32_t cap) {
    if (buf == nullptr || cap <= 0) return;
    if (facts == nullptr) {
        buf[0] = '\0';
        return;
    }
    if (facts->ioCallbacks == 0) {
        presentationCopy(buf, size_t(cap), "IO …");
        return;
    }
    char frames[32];
    if (facts->ioBufferFrames > 0) {
        (void)formatInto(frames, " {:d}f", facts->ioBufferFrames);
    } else {
        frames[0] = '\0';
    }
    (void)formatInto(std::span<char>(buf, size_t(cap)), "IO {:.0f}/{:.0f} us{}", facts->probeUs, facts->packUs, frames);
}

void quantap_hal_overload_label(
    const QuantapHALOverloadFacts* facts,
    char* buf,
    int32_t cap) {
    if (buf == nullptr || cap <= 0) return;
    if (facts == nullptr) {
        buf[0] = '\0';
        return;
    }
    char dropped[48] = "";
    char stops[48] = "";
    char last[48] = "";
    if (facts->droppedIngests > 0) {
        (void)formatInto(dropped, " · dropped {}", int(facts->droppedIngests));
    }
    if (facts->abnormalStops > 0) {
        (void)formatInto(stops, " · IO stop {}", int(facts->abnormalStops));
    }
    if (facts->hasLastEvent != 0 && facts->lastEvent[0] != '\0') {
        (void)formatInto(last, " · last {}", facts->lastEvent);
    }
    (void)formatInto(std::span<char>(buf, size_t(cap)), "Source {} · DAC {}{}{}{}", int(facts->tapOverloads), int(facts->outputOverloads), dropped, stops, last);
}

void quantap_post_scrub_line(
    const char* tag,
    int32_t hasPos,
    double posSeconds,
    double measuredHz,
    int32_t matches,
    int32_t lost,
    int32_t musicIO,
    int32_t hold,
    int32_t splice,
    double sinceScrubSeconds,
    char* buf,
    int32_t cap) {
    if (buf == nullptr || cap <= 0) return;
    char pos[32];
    if (hasPos != 0) {
        (void)formatInto(pos, "{:.2f}", posSeconds);
    } else {
        presentationCopy(pos, sizeof(pos), "-");
    }
    const int cad = int(measuredHz + (measuredHz >= 0 ? 0.5 : -0.5));
    const int sinceMs = int((sinceScrubSeconds * 1000.0) + (sinceScrubSeconds >= 0 ? 0.5 : -0.5));
    (void)formatInto(
        std::span<char>(buf, size_t(cap)),
        "post-lock post-scrub {} pos={} cad={} match={} lost={} musicIO={} hold={} splice={} sinceScrub={}ms",
        tag != nullptr ? tag : "",
        pos,
        cad,
        matches != 0 ? 1 : 0,
        lost != 0 ? 1 : 0,
        musicIO != 0 ? 1 : 0,
        int(hold),
        int(splice),
        sinceMs);
}

double quantap_dsp_tone_plot_min_db(void) { return -24; }
double quantap_dsp_tone_plot_max_db(void) { return 24; }

double quantap_dsp_tone_plot_log_fraction(double hz, double minHz, double maxHz) {
    const double lo = std::log10(minHz);
    const double hi = std::log10(maxHz);
    const double span = (hi - lo) > 1e-9 ? (hi - lo) : 1e-9;
    const double clamped = hz < minHz ? minHz : hz;
    double t = (std::log10(clamped) - lo) / span;
    if (t < 0.0)
        t = 0.0;
    else if (t > 1.0)
        t = 1.0;
    return t;
}

double quantap_dsp_tone_plot_hz_at_fraction(double t, double minHz, double maxHz) {
    const double lo = std::log10(minHz);
    const double hi = std::log10(maxHz);
    return std::pow(10.0, lo + t * (hi - lo));
}

double quantap_dsp_tone_plot_db_fraction(double db) {
    const double minDb = quantap_dsp_tone_plot_min_db();
    const double maxDb = quantap_dsp_tone_plot_max_db();
    double t = (db - minDb) / (maxDb - minDb);
    if (t < 0.0)
        t = 0.0;
    else if (t > 1.0)
        t = 1.0;
    return t;
}

double quantap_dsp_tone_plot_db_at_fraction(double t) {
    const double minDb = quantap_dsp_tone_plot_min_db();
    const double maxDb = quantap_dsp_tone_plot_max_db();
    return maxDb - t * (maxDb - minDb);
}

double quantap_dsp_tone_log10_hz(double hz) { return std::log10(hz); }

double quantap_dsp_tone_hz_from_log10(double logHz) { return std::pow(10.0, logHz); }

int32_t quantap_dsp_tone_plot_major_hz(double* out, int32_t cap) {
    return copyDoubles(kToneMajorHz, out, cap);
}

int32_t quantap_dsp_tone_plot_minor_hz(double* out, int32_t cap) {
    return copyDoubles(kToneMinorHz, out, cap);
}

int32_t quantap_dsp_tone_plot_db_ticks(double* out, int32_t cap) {
    return copyDoubles(kToneDbTicks, out, cap);
}

void quantap_dsp_tone_plot_band_hsb(
    int32_t index,
    double* hue,
    double* saturation,
    double* brightness) {
    const int n = int(kToneBandHue.size());
    const int i = ((index % n) + n) % n;
    if (hue) *hue = kToneBandHue[std::size_t(i)];
    if (saturation) *saturation = 0.62;
    if (brightness) *brightness = 0.78;
}

QuantapRGBA quantap_spectrum_gpu_color(int32_t id) {
    if (const SpectrumGPUColorRow* row = presentationFindByCode(std::span{kSpectrumGPUColor}, id); row != nullptr)
        return {row->r, row->g, row->b, row->a};
    return {0, 0, 0, 0};
}

QuantapRGBA quantap_spectrum_gpu_fill(float r, float g, float b) {
    return {r, g, b, 0.18f};
}

void quantap_paths_app_support_name(char* out, int cap) {
    if (out == nullptr || cap <= 0) return;
    presentationCopy(out, std::size_t(cap), "Quantap");
}

int32_t quantap_paths_is_own_virtual_device(const char* name) {
    const std::string n = lower(name ? name : "");
    return (n.find("quantap") != std::string::npos || n.find("airaudio") != std::string::npos) ? 1 : 0;
}

void quantap_lan_pick_ipv4(const char* prefer, const char* packed, char* out, int cap) {
    if (out == nullptr || cap <= 0) return;
    const std::string want = trim(prefer);
    const char* p = packed ? packed : "";
    std::string first, routed;
    while (*p != '\0') {
        const std::string name = p;
        p += std::strlen(p) + 1;
        if (*p == '\0' && name.empty()) break;
        const std::string ip = p;
        if (*p != '\0') p += std::strlen(p) + 1;
        if (ip.empty()) continue;
        if (first.empty()) first = ip;
        if (!want.empty() && name == want) {
            presentationCopy(out, std::size_t(cap), ip.c_str());
            return;
        }
        if (routed.empty() && ip.rfind("169.254", 0) != 0) routed = ip;
    }
    if (!want.empty()) {
        presentationCopy(out, std::size_t(cap), "127.0.0.1");
        return;
    }
    presentationCopy(out, std::size_t(cap), routed.empty() ? (first.empty() ? "127.0.0.1" : first.c_str()) : routed.c_str());
}

int32_t quantap_lan_active_keep(const char* prefer, const char* name) {
    const std::string want = trim(prefer);
    if (want.empty()) return 1;
    return (name && want == name) ? 1 : 0;
}

void quantap_lan_system_image(const char* interfaceType, const char* displayName, char* out, int cap) {
    if (out == nullptr || cap <= 0) return;
    presentationCopy(
        out,
        std::size_t(cap),
        lanSymbol(interfaceType ? interfaceType : "", lower(displayName ? displayName : "")));
}

} // extern "C"
