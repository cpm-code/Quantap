#include "RendererCapabilitiesDoor.h"
#include "RendererCapabilitiesDoorInternal.hpp"
#include <algorithm>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>
#include "FixedText.hpp"
#include "TextOps.hpp"
#include "AudioDeadlineShared.h"
#include "TapDepthDoor.h"

using namespace quantap::renderer_door;
using quantap::textOps::isAsciiWs;
using quantap::textOps::lower;
using quantap::textOps::trim;

extern "C" {

int quantap_renderer_sink_protocol_info(
    int channels,
    const double* modeRates,
    const int* modeDepths,
    int modeCount,
    const double* rates,
    int rateCount,
    const int* bitDepths,
    int depthCount,
    char* out,
    int cap) {
    if (out == nullptr || cap <= 0) return 0;
    out[0] = 0;
    const int ch = channels > 2 ? channels : 2;
    const double minRate = quantap_pcm_min_rate();
    std::vector<int> depths;
    std::vector<double> useRates;
    std::vector<std::pair<int, double>> advertised;
    if (modeCount > 0 && modeRates != nullptr && modeDepths != nullptr) {
        advertised.reserve(static_cast<size_t>(modeCount));
        for (int i = 0; i < modeCount; ++i) {
            advertised.emplace_back(modeDepths[i], modeRates[i]);
        }
    } else {
        if (depthCount > 0 && bitDepths != nullptr) {
            depths.assign(bitDepths, bitDepths + depthCount);
        } else {
            depths = {16, 24};
        }
        if (rateCount > 0 && rates != nullptr) {
            useRates.assign(rates, rates + rateCount);
            advertised.reserve(depths.size() * useRates.size());
            for (int depth : depths) {
                for (double rate : useRates) advertised.emplace_back(depth, rate);
            }
        } else {
            advertised.reserve(depths.size());
            for (int depth : depths) advertised.emplace_back(depth, 0);
        }
    }
    std::vector<char> acc;
    acc.reserve(512);
    const char* wav = "http-get:*:audio/wav:*";
    acc.insert(acc.end(), wav, wav + std::strlen(wav));
    std::vector<std::string> seen;
    seen.emplace_back(wav);
    char token[128];
    for (const auto& item : advertised) {
        const int depth = item.first;
        const double rate = item.second;
        FixedTextResult wrote{};
        if (rate >= minRate) {
            const double sanitized = quantap_sanitized_rate(rate, kPCMMinRate);
            const int hz = static_cast<int>(sanitized + (sanitized >= 0 ? 0.5 : -0.5));
            wrote = formatInto(token, "http-get:*:audio/L{};rate={};channels={}:*", depth, hz, ch);
        } else {
            wrote = formatInto(token, "http-get:*:audio/L{};channels={}:*", depth, ch);
        }
        if (wrote.truncated || token[0] == 0) continue;
        bool dup = false;
        for (const auto& prev : seen) {
            if (prev == token) {
                dup = true;
                break;
            }
        }
        if (dup) continue;
        seen.emplace_back(token);
        acc.push_back(',');
        acc.insert(acc.end(), token, token + std::strlen(token));
    }
    if (static_cast<int>(acc.size()) + 1 > cap) {
        out[0] = 0;
        return 0;
    }
    std::memcpy(out, acc.data(), acc.size());
    out[acc.size()] = 0;
    return static_cast<int>(acc.size());
}

int quantap_renderer_parse_sink_protocol_info(
    const char* raw,
    double* outRates,
    int outRateCap,
    int* outRateCount,
    int* outDepths,
    int outDepthCap,
    int* outDepthCount,
    QuantapStreamMode* outModes,
    int outModeCap,
    int* outModeCount,
    int* outChannels,
    int* outPCMRateOpen) {
    *outRateCount = 0;
    *outDepthCount = 0;
    *outModeCount = 0;
    *outChannels = 2;
    *outPCMRateOpen = 0;
    if (raw == nullptr) return 0;

    const std::string sink = quantap::textOps::stripSinkCData(raw);
    if (sink.empty()) return 0;

    std::vector<double> rates;
    std::vector<int> depths;
    std::vector<Mode> modes;
    int channels = 2;
    int pcmRateOpen = 0;

    size_t pos = 0;
    while (pos < sink.size()) {
        const size_t comma = sink.find(',', pos);
        std::string_view token =
            comma == std::string::npos ? std::string_view(sink).substr(pos)
                                       : std::string_view(sink).substr(pos, comma - pos);
        pos = comma == std::string::npos ? sink.size() : comma + 1;
        token = trim(token, isAsciiWs);
        if (token.empty()) continue;
        const std::string entry = lower(token);

        std::vector<int> tokenDepths;
        const int isL32 = contains(entry, "audio/l32");
        const int isL24 = contains(entry, "audio/l24");
        const int isL16 = contains(entry, "audio/l16");
        if (isL32) tokenDepths.push_back(32);
        if (isL24) tokenDepths.push_back(24);
        if (isL16) tokenDepths.push_back(16);
        const int isWAV =
            contains(entry, "audio/wav") || contains(entry, "audio/x-wav") || contains(entry, "audio/wave");
        if (isWAV && tokenDepths.empty()) {
            tokenDepths.push_back(16);
            tokenDepths.push_back(24);
        }

        const double rate = numericRate(entry);
        if (rate >= minRate()) {
            const double sanitized = quantap_sanitized_rate(rate, rate);
            bool haveR = false;
            for (double r : rates) {
                if (rateMatch(r, sanitized)) {
                    haveR = true;
                    break;
                }
            }
            if (!haveR) rates.push_back(sanitized);
            for (int depth : tokenDepths) {
                bool haveD = false;
                for (int d : depths) {
                    if (d == depth) {
                        haveD = true;
                        break;
                    }
                }
                if (!haveD) depths.push_back(depth);
                const Mode cand{sanitized, depth, 2};
                bool haveM = false;
                for (const Mode& m : modes) {
                    if (modeMatch(m.rate, m.depth, m.channels, 0, cand.rate, cand.depth, cand.channels, 0)) {
                        haveM = true;
                        break;
                    }
                }
                if (!haveM) modes.push_back(cand);
            }
        } else {
            for (int depth : tokenDepths) {
                bool haveD = false;
                for (int d : depths) {
                    if (d == depth) {
                        haveD = true;
                        break;
                    }
                }
                if (!haveD) depths.push_back(depth);
            }
            if (isWAV || contains(entry, "audio/l16") || contains(entry, "audio/l24") ||
                contains(entry, "audio/l32")) {
                pcmRateOpen = 1;
            }
        }
        const double ch = paramDouble(entry, "channels");
        if (ch >= 1.0) {
            const int ci = static_cast<int>(std::llround(ch));
            if (ci > channels) channels = ci;
        }
    }

    *outChannels = channels;
    *outPCMRateOpen = pcmRateOpen;
    writeSortedGrid(rates, depths, outRates, outRateCap, outRateCount, outDepths, outDepthCap, outDepthCount);
    if (pcmRateOpen) {
        *outModeCount = 0;
    } else {
        writeModes(modes, outModes, outModeCap, outModeCount);
    }
    return 1;
}

} // extern "C"

using namespace quantap::renderer_door;

extern "C" {

int quantap_packed_native_bits(int musicBits, int tapBits) {
    if (musicBits <= 16 || tapBits <= 16) return 16;
    return 24;
}

int quantap_packed_always24_rebuilds(int dspOn) { return on(dspOn == 0); }

int quantap_packed_always32_rebuilds(int dspOn) { return quantap_packed_always24_rebuilds(dspOn); }

int quantap_packed_always32_allowed(int rendererMax) { return on(rendererMax >= 32); }

int quantap_packed_handoff_widened(int nativeBits, int handoffBits, int lock24) {
    if (lock24 == 0) return 0;
    return on(nativeBits <= 16 && handoffBits >= 24);
}

int quantap_packed_native_matches_pipe(
    double nativeRate,
    int nativeDepth,
    int nativeChannels,
    double pipeRate,
    int pipeDepth,
    int pipeChannels,
    int always24) {
    if (modeMatch(nativeRate, nativeDepth, nativeChannels, 0, pipeRate, pipeDepth, pipeChannels, 0)) {
        return 1;
    }
    if (always24 == 0) return 0;
    return on(
        rateMatch(nativeRate, pipeRate) && nativeChannels == pipeChannels && nativeDepth <= pipeDepth);
}

double quantap_packed_play_rate(double capture, int dspL) {
    const int L = dspL > 1 ? dspL : 1;
    if (!(capture >= minRate())) return 0.0;
    return capture * static_cast<double>(L);
}

int quantap_packed_play_rate_matches_capture(
    double pipe, double mix, double tap, int dspL) {
    const int L = dspL > 1 ? dspL : 1;
    const double capture = mix >= minRate() ? mix : tap;
    if (!(pipe >= minRate()) || !(capture >= minRate())) return 0;
    if (quantap_hal_rate_matches(pipe, capture * static_cast<double>(L)) == 0) return 0;
    if (pipe >= 176000.0 && tap >= minRate() && quantap_hal_rate_matches(tap * static_cast<double>(L), pipe) == 0) {
        return 0;
    }
    return 1;
}

int quantap_packed_mix_hal_writes_local_dac(int loopbackPresent, int musicSharesLocalDAC) {
    return on(loopbackPresent == 0 && musicSharesLocalDAC != 0);
}

int quantap_packed_dac_match(
    int hasPacked,
    double packedRate,
    int packedDepth,
    int packedChannels,
    double deviceHz,
    int capsUnknown,
    int capsNoShared,
    int capsPCMOpen,
    int capsChannels,
    const double* rates,
    int rateCount,
    const int* bitDepths,
    int depthCount,
    const double* modeRates,
    const int* modeDepths,
    int modeCount) {
    if (hasPacked == 0 || !(packedRate >= minRate())) return quantapDACMatchNil;
    if (capsUnknown) return quantapDACMatchNil;
    if (capsNoShared) return quantapDACMatchMismatch;
    if (quantap_renderer_accepts(
            packedRate, packedDepth, packedChannels, 0, 0, capsPCMOpen, 0, rates, rateCount,
            bitDepths, depthCount, modeRates, modeDepths, modeCount)) {
        if (deviceHz >= minRate() && !rateMatch(deviceHz, packedRate)) {
            // SRC only when this DAC cannot run packed Hz.
            const int contains = quantap_format_contains_rate(
                packedRate, 0, capsPCMOpen, 0, rates, rateCount, modeRates, modeCount,
                depthCount);
            if (!contains) return quantapDACMatchSrc;
        }
        return quantapDACMatchMatch;
    }
    double outRate = packedRate;
    int outDepth = packedDepth;
    int outCh = packedChannels;
    quantap_renderer_cap(
        packedRate, packedDepth, packedChannels, capsPCMOpen, capsChannels, rates, rateCount,
        bitDepths, depthCount, modeRates, modeDepths, modeCount, &outRate, &outDepth, &outCh);
    if (modeMatch(outRate, outDepth, outCh, 0, packedRate, packedDepth, packedChannels, 0)) {
        return quantapDACMatchMismatch;
    }
    return quantapDACMatchSrc;
}

int quantap_packed_hop_native_bits(int kind, int confirmed, int modified, int musicBits) {
    if (modified != 0) return 24;
    if (kind == quantapTapPayloadInt16) return 16;
    if (confirmed != 0) return 24;
    return musicBits >= 24 ? 24 : 16;
}

int quantap_hop_width_native(int bits) {
    const int width = widthOf(bits);
    if (width >= 32) return quantapHopWidthInt32;
    if (width >= 24) return quantapHopWidthInt24;
    return quantapHopWidthInt16;
}

int quantap_hop_width_packed_container(int nativeBits, int handoffBits) {
    const int native = quantap_tap_width(nativeBits);
    const int handoff = widthOf(handoffBits);
    if (handoff >= 32) {
        if (native <= 16) return quantapHopWidthInt16in32;
        if (native >= 32) return quantapHopWidthInt32;
        return quantapHopWidthInt24in32;
    }
    if (handoff <= 16) return quantapHopWidthInt16;
    if (native <= 16) return quantapHopWidthInt16in24;
    return quantapHopWidthInt24;
}

int quantap_hop_width_tap_identified(int modified, int nativeBits) {
    if (modified != 0) return quantapHopWidthUnknown;
    return quantap_hop_width_native(nativeBits);
}

int quantap_usb_matrix_packed(int pipeBits) {
    return quantap_hop_width_native(pipeBits);
}

int quantap_usb_matrix_auhal(int pipeBits, int deviceBits) {
    if (deviceBits >= 32) {
        if (pipeBits >= 32) return quantapHopWidthInt32;
        if (pipeBits >= 24) return quantapHopWidthInt24in32;
        return quantapHopWidthInt16in32;
    }
    if (deviceBits <= 16) return quantapHopWidthInt16;
    return quantapHopWidthInt24;
}

int quantap_usb_matrix_device_hop(int deviceBits) {
    if (deviceBits >= 32) return quantapHopWidthInt32;
    if (deviceBits >= 24) return quantapHopWidthInt24;
    return quantapHopWidthInt16;
}

int quantap_source_pack_widened_music_bits(
    int musicBits, int kind, int depthConfirmed, int modified, int playing) {
    if (playing == 0 || musicBits > 16 || depthConfirmed == 0) return 0;
    if (kind == quantapTapPayloadInt16) return 0;
    const int native = quantap_packed_hop_native_bits(kind, 1, modified, musicBits);
    if (native < 24) return 0;
    return 24;
}

int quantap_needs_packed_pipe_rebuild(int dspEnabled, int always24, int always32) {
    return on(dspEnabled != 0 || always24 != 0 || always32 != 0);
}

int quantap_renderer_intersect(
    int aUnknown,
    int aNoShared,
    int aPCMOpen,
    int aChannels,
    const double* aRates,
    int aRateCount,
    const int* aDepths,
    int aDepthCount,
    const double* aModeRates,
    const int* aModeDepths,
    int aModeCount,
    int bUnknown,
    int bNoShared,
    int bPCMOpen,
    int bChannels,
    const double* bRates,
    int bRateCount,
    const int* bDepths,
    int bDepthCount,
    const double* bModeRates,
    const int* bModeDepths,
    int bModeCount,
    int* outChannels,
    double* outRates,
    int outRateCap,
    int* outRateCount,
    int* outDepths,
    int outDepthCap,
    int* outDepthCount,
    QuantapStreamMode* outModes,
    int outModeCap,
    int* outModeCount) {
    *outRateCount = 0;
    *outDepthCount = 0;
    *outModeCount = 0;
    *outChannels = 2;
    if (aNoShared || bNoShared) return 0;
    if (aUnknown) {
        return copyOtherGrid(
            bChannels, bPCMOpen, bRates, bRateCount, bDepths, bDepthCount, bModeRates, bModeDepths,
            bModeCount, outChannels, outRates, outRateCap, outRateCount, outDepths, outDepthCap,
            outDepthCount, outModes, outModeCap, outModeCount);
    }
    if (bUnknown) {
        return copyOtherGrid(
            aChannels, aPCMOpen, aRates, aRateCount, aDepths, aDepthCount, aModeRates, aModeDepths,
            aModeCount, outChannels, outRates, outRateCap, outRateCount, outDepths, outDepthCap,
            outDepthCount, outModes, outModeCap, outModeCount);
    }
    std::vector<Mode> a;
    std::vector<Mode> b;
    fillAdvertised(
        aPCMOpen, aChannels, aRates, aRateCount, aDepths, aDepthCount, aModeRates, aModeDepths,
        aModeCount, a);
    fillAdvertised(
        bPCMOpen, bChannels, bRates, bRateCount, bDepths, bDepthCount, bModeRates, bModeDepths,
        bModeCount, b);
    if (a.empty()) {
        return copyOtherGrid(
            bChannels, bPCMOpen, bRates, bRateCount, bDepths, bDepthCount, bModeRates, bModeDepths,
            bModeCount, outChannels, outRates, outRateCap, outRateCount, outDepths, outDepthCap,
            outDepthCount, outModes, outModeCap, outModeCount);
    }
    if (b.empty()) {
        return copyOtherGrid(
            aChannels, aPCMOpen, aRates, aRateCount, aDepths, aDepthCount, aModeRates, aModeDepths,
            aModeCount, outChannels, outRates, outRateCap, outRateCount, outDepths, outDepthCap,
            outDepthCount, outModes, outModeCap, outModeCount);
    }
    std::vector<Mode> shared;
    for (const Mode& ma : a) {
        bool inB = false;
        for (const Mode& mb : b) {
            if (modeMatch(ma.rate, ma.depth, ma.channels, 0, mb.rate, mb.depth, mb.channels, 0)) {
                inB = true;
                break;
            }
        }
        if (!inB) continue;
        bool seen = false;
        for (const Mode& s : shared) {
            if (modeMatch(s.rate, s.depth, s.channels, 0, ma.rate, ma.depth, ma.channels, 0)) {
                seen = true;
                break;
            }
        }
        if (!seen) shared.push_back(ma);
    }
    if (shared.empty()) return 0;
    const int ch = std::min(std::max(aChannels, 2), std::max(bChannels, 2));
    copyCapsFromModes(
        shared, ch, outChannels, outRates, outRateCap, outRateCount, outDepths, outDepthCap,
        outDepthCount, outModes, outModeCap, outModeCount);
    return 1;
}

int quantap_hop_width_physical(
    int isFloat,
    int planar,
    int channels,
    int bytesPerFrame,
    int bitsPerChannel,
    int softwareVolume) {
    if (isFloat) return quantapHopWidthFloat32;
    const int ch = channels > 1 ? channels : 1;
    const int container = planar ? bytesPerFrame : (ch > 0 ? bytesPerFrame / ch : 0);
    const int code = quantap_hop_usb_word(bitsPerChannel, container);
    if (code >= 0) return code;
    if (softwareVolume) return quantapHopWidthUnknown;
    return -1;
}

} // extern "C"
