#include "AudioDeadlineShared.h"
#include "AudioDeadlinePolicyInternal.hpp"
#include "FixedText.hpp"
#include "RendererCapabilitiesDoor.h"
#include "USBPhysicalFormatDoor.h"

extern "C" {

double quantap_pcm_min_rate(void) { return kPCMMinRate; }

double quantap_pcm_max_rate(void) { return kPCMMaxRate; }

int quantap_pcm_rate_count(void) { return kPCMRateCount; }

double quantap_pcm_rate_at(int index) {
    if (index < 0 || index >= kPCMRateCount) return 0.0;
    return kPCMRates[index];
}

int quantap_stream_rate_is_live(double rate) {
    return std::isfinite(rate) && rate >= quantap_pcm_min_rate() ? 1 : 0;
}

double quantap_pcm_live_rate_or(double rate, double fallback) {
    return rate >= quantap_pcm_min_rate() ? rate : fallback;
}

int quantap_dac_max_slice_frames(void) { return kMaxSliceFrames; }

double quantap_sanitized_rate(double rate, double fallback) {
    return sanitizedRate(rate, fallback);
}

void quantap_rate_label(double sampleRate, int framesPerSecond, char* buf, int cap) {
    if (buf == nullptr || cap <= 0) return;
    static constexpr struct {
        int fps;
        const char* text;
    } kRows[] = {
        {kPCMIntRate44100, "44.1 kHz"},
        {kPCMIntRate48000, "48 kHz"},
        {kPCMIntRate88200, "88.2 kHz"},
        {kPCMIntRate96000, "96 kHz"},
        {kPCMIntRate176400, "176.4 kHz"},
        {kPCMIntRate192000, "192 kHz"},
        {kPCMIntRate352800, "352.8 kHz"},
        {kPCMIntRate384000, "384 kHz"},
        {kPCMIntRate705600, "705.6 kHz"},
        {kPCMIntRate768000, "768 kHz"},
    };
    for (const auto& row : kRows) {
        if (framesPerSecond == row.fps) {
            copyCStr(buf, static_cast<size_t>(cap), row.text);
            return;
        }
    }
    if (sampleRate >= 1000.0) {
        (void)formatInto(std::span<char>(buf, static_cast<size_t>(cap)), "{:.1f} kHz", sampleRate / 1000.0);
        return;
    }
    (void)formatInto(std::span<char>(buf, static_cast<size_t>(cap)), "{} Hz", framesPerSecond);
}

int quantap_pcm_width(int bits) { return pcmWidth(bits); }

int quantap_tap_width(int bits) { return tapWidth(bits); }

double quantap_stream_cap_rate(double source, const double* available, int count) {
    return streamCapRate(source, available, count);
}

int quantap_stream_cap_depth(int source, const int* available, int count) {
    return streamCapDepth(source, available, count);
}

int quantap_dsp_output_allowed(int rendererMax, int* out, int cap) {
    return dspOutputAllowed(rendererMax, out, cap);
}

int quantap_dsp_is_follow(int bits) { return bits == 0; }

int quantap_dsp_output_following(int rendererMax) { return dspFollowingWidth(rendererMax); }

int quantap_dsp_output_clamp(int pick, int rendererMax) { return dspClampWidth(pick, rendererMax); }

int quantap_dsp_picker_choices(int rendererMax, int* out, int cap) {
    int allowed[2];
    if (quantap_dsp_output_allowed(rendererMax, allowed, 2) == 0) return 0;
    const int shown[3] = {0, 24, 32};
    return writePickerChoices(shown, 3, out, cap);
}

int quantap_dsp_is_enabled(int bits, int rendererMax) { return dspEnabledWidth(bits, rendererMax); }

int quantap_dsp_live_emit_bits(int isFloat, int bitDepth) {
    if (isFloat) return 24;
    if (bitDepth >= 32) return 32;
    if (bitDepth > 0 && bitDepth <= 16) return 16;
    return 24;
}

int quantap_held_same_rate_keep_live(
    double liveRate,
    double nextRate,
    int streaming) {
    if (!streaming) return 0;
    if (!(liveRate >= kPCMMinRate)) return 0;
    // Same TAP clock while streaming: hold both 24→16 and 16→24 instead of restarting the Local DAC on every depth flip.
    // Idle Stop or a real rate hop still follows the next file.
    if (quantap_hal_rate_matches(nextRate, liveRate) == 0) return 0;
    return 1;
}

int quantap_source_depth_held24(int playing, int atStart, int held24, int confirmBits) {
    if (playing == 0 || atStart != 0) return 0;
    if (confirmBits == 24) return 1;
    return held24 != 0 ? 1 : 0;
}

int quantap_source_depth_for_play(int playing, int atStart, int held24, int confirmBits) {
    if (playing != 0 && atStart == 0 && held24 != 0) return 24;
    if (confirmBits == 16 || confirmBits == 24) return confirmBits;
    return 0;
}

const char* quantap_always24_help(void) { return kAlways24Help; }

const char* quantap_always24_help_for_dsp(int dspOn) {
    return dspOn ? kAlways24HelpDSP : kAlways24Help;
}

const char* quantap_always32_help(void) { return kAlways32Help; }

const char* quantap_always32_help_for_dsp(int dspOn) {
    return dspOn ? kAlways32HelpDSP : kAlways32Help;
}

int quantap_format_contains_rate(
    double rate,
    int isUnknown,
    int pcmRateOpen,
    int noSharedModes,
    const double* rates,
    int rateCount,
    const double* modeRates,
    int modeCount,
    int depthCount) {
    return formatContainsRate(rate, {isUnknown, pcmRateOpen, noSharedModes, rates, rateCount, modeRates, nullptr, modeCount, nullptr, depthCount});
}

int quantap_format_accepts24(
    double rate,
    int isUnknown,
    int pcmRateOpen,
    int noSharedModes,
    const double* rates,
    int rateCount,
    const double* modeRates,
    const int* modeDepths,
    int modeCount,
    const int* bitDepths,
    int depthCount) {
    return formatAccepts24(rate, {isUnknown, pcmRateOpen, noSharedModes, rates, rateCount, modeRates, modeDepths, modeCount, bitDepths, depthCount});
}

int quantap_legal_multipliers(
    int isUnknown,
    int ratesEmpty,
    int pcmRateOpen,
    int noSharedModes,
    double nativeSanitized,
    const int* allowed,
    int allowedCount,
    const double* rates,
    int rateCount,
    const double* modeRates,
    const int* modeDepths,
    int modeCount,
    const int* bitDepths,
    int depthCount,
    int* out,
    int outCap) {
    if (ratesEmpty) return 0;
    const PCMFormatCapsView caps{isUnknown, pcmRateOpen, noSharedModes, rates, rateCount, modeRates, modeDepths, modeCount, bitDepths, depthCount};
    return fillLegal(caps, nativeSanitized, allowed, allowedCount, out, outCap);
}

int quantap_multiplier_resolved(
    int factorOrZero,
    const int* legal,
    int legalCount,
    int minLive) {
    return multiplierResolved(factorOrZero, legal, legalCount, minLive);
}

int quantap_resolved_multiplier(
    int typed,
    int factorOrZero,
    int rawMode,
    int isUnknown,
    int ratesEmpty,
    int pcmRateOpen,
    int noSharedModes,
    double nativeSanitized,
    const int* allowed,
    int allowedCount,
    int minLive,
    const double* rates,
    int rateCount,
    const double* modeRates,
    const int* modeDepths,
    int modeCount,
    const int* bitDepths,
    int depthCount) {
    const PCMFormatCapsView caps{isUnknown, pcmRateOpen, noSharedModes, rates, rateCount, modeRates, modeDepths, modeCount, bitDepths, depthCount};
    return resolvedMultiplier(typed, factorOrZero, rawMode, caps, ratesEmpty, nativeSanitized, allowed, allowedCount, minLive);
}

int quantap_dac_is_follow(int bits) { return bits == 0; }

int quantap_dac_allowed(
    const int* advertised,
    int advertisedCount,
    int packedBits,
    int* out,
    int cap) {
    return dacAllowed(advertised, advertisedCount, packedBits, out, cap);
}

int quantap_dac_following(int packedBits, const int* advertised, int advertisedCount) {
    return dacFollowingWidth(packedBits, advertised, advertisedCount);
}

int quantap_dac_clamp(
    int pick,
    const int* advertised,
    int advertisedCount,
    int packedBits) {
    int choices[4];
    int count = dacAllowed(advertised, advertisedCount, packedBits, choices, 4);
    if (count == 0) return pcmWidth(pick);
    for (int i = 0; i < count; ++i) {
        if (choices[i] == pick) return pick;
    }
    if (packedBits >= 32) {
        for (int i = 0; i < count; ++i) {
            if (choices[i] == 32) return 32;
        }
    }
    for (int i = 0; i < count; ++i) {
        if (choices[i] == 32) return 32;
    }
    return choices[count - 1];
}

int quantap_dac_match_pipe(int packedBits, int deviceBits) {
    return pcmWidth(packedBits) == pcmWidth(deviceBits);
}

int quantap_dac_drops_dsp32_to_24(int wireBits, int dspBits, int dspAllows24) {
    return pcmWidth(wireBits) == 24 && pcmWidth(dspBits) >= 32 && dspAllows24;
}

int quantap_dac_tracks_dsp_output(int wireBits) {
    return pcmWidth(wireBits) >= 24;
}

int quantap_dac_picker_choices(
    const int* advertised,
    int advertisedCount,
    int packedBits,
    int* out,
    int cap) {
    int choices[4];
    if (dacAllowed(advertised, advertisedCount, packedBits, choices, 4) == 0) return 0;
    const int shown[4] = {0, 16, 24, 32};
    return writePickerChoices(shown, 4, out, cap);
}

int quantap_dac_is_enabled(
    int bits,
    const int* advertised,
    int advertisedCount,
    int packedBits) {
    if (advertised == nullptr || advertisedCount <= 0) return 0;
    if (bits == 0) return 1;
    int choices[4];
    int count = dacAllowed(advertised, advertisedCount, packedBits, choices, 4);
    int width = pcmWidth(bits);
    for (int i = 0; i < count; ++i) {
        if (choices[i] == width) return 1;
    }
    return 0;
}

int quantap_dsp_output_ceiling(
    int rendererMax,
    int localDAC,
    int wireFollowsInput,
    int pinnedWireBits) {
    int ceiling = rendererMax;
    if (localDAC != 0 && wireFollowsInput == 0) {
        const int pinned = pcmWidth(pinnedWireBits);
        if (pinned < ceiling) {
            ceiling = pinned;
        }
    }
    return ceiling;
}

int quantap_dac_advertised(
    int isUnknown,
    const int* depths,
    int depthCount,
    int* out,
    int cap) {
    if (isUnknown != 0 || out == nullptr || cap <= 0 || depths == nullptr || depthCount <= 0) {
        return 0;
    }
    int uniq[16];
    int n = 0;
    for (int i = 0; i < depthCount; ++i) {
        const int width = pcmWidth(depths[i]);
        bool seen = false;
        for (int j = 0; j < n; ++j) {
            if (uniq[j] == width) {
                seen = true;
                break;
            }
        }
        if (!seen && n < 16) {
            uniq[n++] = width;
        }
    }
    std::sort(uniq, uniq + n);
    const int written = n < cap ? n : cap;
    for (int i = 0; i < written; ++i) {
        out[i] = uniq[i];
    }
    return written;
}

int quantap_dac_input_bits(int hopWidthCode) {
    switch (hopWidthCode) {
    case quantapHopWidthInt16:
    case quantapHopWidthInt16in32:
        return 16;
    case quantapHopWidthInt24:
    case quantapHopWidthInt16in24:
    case quantapHopWidthInt24in32:
        return 24;
    case quantapHopWidthInt32:
        return 32;
    default:
        return 16;
    }
}

int quantap_renderer_ceiling_sanitize(
    double rate,
    int depth,
    double* outRate,
    int* outDepth) {
    if (outRate == nullptr || outDepth == nullptr) {
        return 0;
    }
    double listed[16];
    const int32_t listedCount = quantap_usb_pcm_rates(listed, 16);
    for (int32_t i = 0; i < listedCount; ++i) {
        if (quantap_hal_rate_matches(listed[i], rate) != 0) {
            *outRate = listed[i];
            *outDepth = pcmWidth(depth);
            return 1;
        }
    }
    return 0;
}

} // extern "C"
