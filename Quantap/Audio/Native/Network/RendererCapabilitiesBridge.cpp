#include "AudioDeadlinePolicy.h"
#include "FixedText.hpp"
#include "MixPlaybackBridge.h"
#include "RendererCapabilitiesBridgeInternal.hpp"
#include "USBPhysicalFormatBridge.h"

#include <algorithm>
#include <cmath>
#include <cstring>

using namespace quantap::renderer_bridge;

namespace {

void rateLabel(double rate, char* out, int cap) {
    const double sr = quantap_sanitized_rate(rate, 44'100.0);
    const int fps = int(std::llround(sr));
    quantap_rate_label(rate, fps, out, cap);
}

void joinDepths(const int32_t* depths, int32_t count, const char* emptyToken, char* out, int cap) {
    if (out == nullptr || cap <= 0) return;
    if (depths == nullptr || count <= 0) {
        copyCStr(out, static_cast<size_t>(cap), emptyToken);
        return;
    }
    out[0] = '\0';
    for (int32_t i = 0; i < count; ++i) {
        const std::size_t used = std::strlen(out);
        if (used + 1 >= static_cast<size_t>(cap)) break;
        if (i > 0) {
            copyCStr(out + used, static_cast<size_t>(cap) - used, "/");
        }
        const std::size_t used2 = std::strlen(out);
        if (used2 + 1 >= static_cast<size_t>(cap)) break;
        char piece[16];
        (void)formatInto(piece, "{}", depths[i]);
        copyCStr(out + used2, static_cast<size_t>(cap) - used2, piece);
    }
}

// Appends rate labels with `sep`; `liveOnce` keeps live rates once each, as listed.
void appendRates(const double* rates, int32_t count, const char* sep, bool liveOnce, char* out, std::size_t cap) {
    if (rates == nullptr || out == nullptr || cap == 0) return;
    for (int32_t i = 0; i < count; ++i) {
        if (!std::isfinite(rates[i])) continue;
        bool skip = liveOnce && rates[i] < quantap_pcm_min_rate();
        for (int32_t j = 0; liveOnce && j < i && !skip; ++j) {
            if (!std::isfinite(rates[j])) continue;
            skip = std::llround(rates[j]) == std::llround(rates[i]);
        }
        if (skip) continue;
        char label[64];
        rateLabel(liveOnce ? double(std::llround(rates[i])) : rates[i], label, int(sizeof(label)));
        const std::size_t used = std::strlen(out);
        if (used >= cap) return;
        (void)formatIntoChecked(out + used, cap - used, "{}{}", used > 0 ? sep : "", label);
    }
}

int hasDepth(const int32_t* depths, int32_t count, int want) {
    if (depths == nullptr || count <= 0) return 0;
    for (int32_t i = 0; i < count; ++i) {
        if (depths[i] == want) {
            return 1;
        }
    }
    return 0;
}

} // namespace
extern "C" {

int quantap_hop_usb_word(int bits, int containerBytes) {
    if (containerBytes == 4) {
        if (bits >= 32) return quantapHopWidthInt32;
        if (bits >= 24) return quantapHopWidthInt24;
        if (bits >= 16) return quantapHopWidthInt16in32;
        return quantapHopWidthInt32;
    }
    if (bits >= 32) return quantapHopWidthInt32;
    if (bits >= 24 || containerBytes == 3) return quantapHopWidthInt24;
    if (bits >= 16 || containerBytes == 2) return quantapHopWidthInt16;
    return -1;
}

int quantap_renderer_max_bit_depth(
    double rate,
    const double* modeRates,
    const int* modeDepths,
    int modeCount,
    const int* bitDepths,
    int depthCount) {
    if (modeRates != nullptr && modeDepths != nullptr && modeCount > 0) {
        int best = -1;
        int any = 0;
        int atRateBest = -1;
        int atRateAny = 0;
        for (int i = 0; i < modeCount; ++i) {
            const int w = widthOf(modeDepths[i]);
            if (!any || w > best) {
                best = w;
                any = 1;
            }
            if (rateMatch(modeRates[i], rate)) {
                if (!atRateAny || w > atRateBest) {
                    atRateBest = w;
                    atRateAny = 1;
                }
            }
        }
        if (atRateAny) return atRateBest;
        return any ? best : -1;
    }
    if (bitDepths == nullptr || depthCount <= 0) return -1;
    int best = widthOf(bitDepths[0]);
    for (int i = 1; i < depthCount; ++i) {
        const int w = widthOf(bitDepths[i]);
        if (w > best) best = w;
    }
    return best;
}

int quantap_renderer_advertised_grid(
    int pcmRateOpen,
    int channels,
    const double* rates,
    int rateCount,
    const int* bitDepths,
    int depthCount,
    const double* modeRates,
    const int* modeDepths,
    int modeCount,
    QuantapStreamMode* outModes,
    int outCap) {
    std::vector<Mode> grid;
    fillAdvertised(
        pcmRateOpen, channels, rates, rateCount, bitDepths, depthCount, modeRates, modeDepths,
        modeCount, grid);
    int count = 0;
    writeModes(grid, outModes, outCap, &count);
    return count;
}

void quantap_renderer_cap(
    double srcRate,
    int srcDepth,
    int srcChannels,
    int pcmRateOpen,
    int channels,
    const double* rates,
    int rateCount,
    const int* bitDepths,
    int depthCount,
    const double* modeRates,
    const int* modeDepths,
    int modeCount,
    double* outRate,
    int* outDepth,
    int* outChannels) {
    if (outRate == nullptr || outDepth == nullptr || outChannels == nullptr) return;
    const int ch = channels > 0
                       ? std::min(std::max(srcChannels, 2), std::max(channels, 2))
                       : std::max(srcChannels, 2);
    const int srcW = widthOf(srcDepth);
    *outChannels = ch;
    *outRate = srcRate;
    *outDepth = srcW;
    if (pcmRateOpen) {
        if (bitDepths != nullptr && depthCount > 0) {
            *outDepth = quantap_stream_cap_depth(srcW, bitDepths, depthCount);
        }
        return;
    }
    std::vector<Mode> grid;
    fillKeeping(
        channels, srcRate, srcDepth, rates, rateCount, bitDepths, depthCount, modeRates, modeDepths,
        modeCount, grid);
    if (grid.empty()) return;

    for (const Mode& m : grid) {
        if (modeMatch(m.rate, m.depth, ch, 0, srcRate, srcW, ch, 0)) {
            *outRate = m.rate;
            *outDepth = m.depth;
            return;
        }
    }

    std::vector<Mode> notAbove;
    for (const Mode& m : grid) {
        if (m.rate <= srcRate + 1.0 && m.depth <= srcW) notAbove.push_back(m);
    }
    if (Mode* best = highest(notAbove)) {
        *outRate = best->rate;
        *outDepth = best->depth;
        return;
    }

    std::vector<double> gridRates;
    gridRates.reserve(grid.size());
    for (const Mode& m : grid) gridRates.push_back(m.rate);
    const double rate = quantap_stream_cap_rate(
        srcRate, gridRates.data(), static_cast<int>(gridRates.size()));
    std::vector<int> depthPool;
    for (const Mode& m : grid) {
        if (rateMatch(m.rate, rate)) depthPool.push_back(m.depth);
    }
    if (depthPool.empty()) {
        for (const Mode& m : grid) depthPool.push_back(m.depth);
    }
    *outRate = rate;
    *outDepth = quantap_stream_cap_depth(
        srcW, depthPool.data(), static_cast<int>(depthPool.size()));
}

int quantap_endpoint_limits_tap_rate(
    int capsUnknown, int pcmRateOpen, double wantedHz, double cappedHz, double minRate) {
    if (capsUnknown != 0 || pcmRateOpen != 0) return 0;
    if (!(wantedHz >= minRate)) return 0;
    return cappedHz + 1.0 < wantedHz ? 1 : 0;
}

int quantap_renderer_accepts(
    double rate,
    int depth,
    int channels,
    int isFloat,
    int isUnknown,
    int pcmRateOpen,
    int noSharedModes,
    const double* rates,
    int rateCount,
    const int* bitDepths,
    int depthCount,
    const double* modeRates,
    const int* modeDepths,
    int modeCount) {
    if (noSharedModes) return 0;
    if (isUnknown) return 1;
    const int want = widthOf(depth);
    if (pcmRateOpen) {
        if (bitDepths == nullptr || depthCount <= 0) return 1;
        for (int i = 0; i < depthCount; ++i) {
            if (widthOf(bitDepths[i]) == want) return 1;
        }
        return 0;
    }
    std::vector<Mode> grid;
    fillAdvertised(0, channels, rates, rateCount, bitDepths, depthCount, modeRates, modeDepths, modeCount, grid);
    if (grid.empty()) return 0;
    for (const Mode& m : grid) {
        if (modeMatch(m.rate, m.depth, m.channels, 0, rate, want, channels, isFloat)) return 1;
    }
    return 0;
}

int quantap_renderer_usb_grid(
    double maxRate,
    int maxDepth,
    double* outRates,
    int outRateCap,
    int* outRateCount,
    int* outDepths,
    int outDepthCap,
    int* outDepthCount,
    QuantapStreamMode* outModes,
    int outModeCap,
    int* outModeCount) {
    const double hi = quantap_sanitized_rate(maxRate, maxRate);
    const int depth = widthOf(maxDepth);
    std::vector<int> depths = depth >= 32   ? std::vector<int>{16, 24, 32}
                              : depth >= 24 ? std::vector<int>{16, 24}
                                            : std::vector<int>{16};

    double usb[16];
    const int32_t usbCount = quantap_usb_pcm_rates(usb, 16);
    std::vector<double> rates;
    for (int32_t i = 0; i < usbCount; ++i) {
        if (usb[i] <= hi + 1.0) rates.push_back(usb[i]);
    }
    std::vector<Mode> modes;
    for (double r : rates) {
        for (int d : depths) modes.push_back(Mode{r, d, 2});
    }
    const int rateCap = std::max(0, outRateCap);
    int rn = static_cast<int>(rates.size());
    if (rn > rateCap) rn = rateCap;
    if (outRates && rn > 0) std::copy_n(rates.begin(), rn, outRates);
    if (outRateCount != nullptr) *outRateCount = rn;
    const int depthCap = std::max(0, outDepthCap);
    int dn = static_cast<int>(depths.size());
    if (dn > depthCap) dn = depthCap;
    if (outDepths && dn > 0) std::copy_n(depths.begin(), dn, outDepths);
    if (outDepthCount != nullptr) *outDepthCount = dn;
    writeModes(modes, outModes, outModeCap, outModeCount);
    return 1;
}

void paintCapsHopTokens(
    const QuantapRendererCapsLabelFacts* facts,
    QuantapRendererCapsLabelPresentation* out,
    double lo,
    double hi,
    int haveRange) {
    out->hasHopRateToken = 0;
    if (facts->userCeiling != 0 && haveRange != 0 && hi > 0) {
        char buf[64];
        rateLabel(hi, buf, int(sizeof(buf)));
        (void)formatInto(out->hopRateToken, "max {}", buf);
        out->hasHopRateToken = 1;
    } else if (haveRange != 0 && lo > 0) {
        char loBuf[64], hiBuf[64];
        rateLabel(lo, loBuf, int(sizeof(loBuf)));
        rateLabel(hi, hiBuf, int(sizeof(hiBuf)));
        if (quantap_hal_rate_matches(lo, hi) != 0) {
            copyCStr(out->hopRateToken, loBuf);
        } else {
            const std::size_t loLen = std::strlen(loBuf);
            if (loLen >= 4 && std::strcmp(loBuf + loLen - 4, " kHz") == 0) loBuf[loLen - 4] = '\0';
            (void)formatInto(out->hopRateToken, "{}–{}", loBuf, hiBuf);
        }
        out->hasHopRateToken = 1;
    }
    if (facts->isUnknown != 0) {
        copyCStr(out->hopCapsLabel, "—");
    } else if (out->hasHopRateToken == 0) {
        copyCStr(out->hopCapsLabel, out->hopDepthToken);
    } else {
        (void)formatInto(out->hopCapsLabel, "{} · {}", out->hopDepthToken, out->hopRateToken);
    }
}

void paintCapsDetailAndSummary(
    const QuantapRendererCapsLabelFacts* facts,
    QuantapRendererCapsLabelPresentation* out,
    double lo,
    double hi,
    int haveRange) {
    char depthLine[96];
    joinDepths(
        facts->bitDepths,
        facts->depthCount,
        facts->isUnknown != 0 ? "PCM" : "16/24-bit",
        depthLine,
        int(sizeof(depthLine)));
    const int32_t* depths = facts->bitDepths;
    if (facts->userCeiling != 0 && haveRange != 0) {
        const char* bits = hasDepth(depths, facts->depthCount, 32) != 0   ? "16/24/32-bit"
                           : hasDepth(depths, facts->depthCount, 24) != 0 ? "16/24-bit"
                                                                          : "16-bit";
        char hiBuf[64];
        rateLabel(hi, hiBuf, int(sizeof(hiBuf)));
        (void)formatInto(out->detailLabel, "{} · user max {}", bits, hiBuf);
    } else if (facts->rateCount <= 0 || facts->rates == nullptr) {
        if (facts->pcmRateOpen != 0) {
            (void)formatInto(out->detailLabel, "{} · WAV/LPCM any PCM rate", depthLine);
        } else if (facts->isUnknown != 0) {
            copyCStr(out->detailLabel, sizeof(out->detailLabel), "rates not advertised");
        } else {
            (void)formatInto(out->detailLabel, "{} · rates not advertised", depthLine);
        }
    } else {
        char ratesBuf[256] = {};
        appendRates(facts->rates, facts->rateCount, " / ", false, ratesBuf, sizeof(ratesBuf));
        if (facts->pcmRateOpen != 0) {
            (void)formatInto(out->detailLabel, "{} · WAV any PCM rate (DLNA LPCM lists {})", depthLine, ratesBuf);
        } else {
            (void)formatInto(out->detailLabel, "{} · {}", depthLine, ratesBuf);
        }
    }
    if (facts->userCeiling != 0 || facts->pcmRateOpen != 0) {
        copyCStr(out->summary, sizeof(out->summary), out->detailLabel);
    } else if (haveRange != 0 && lo > 0) {
        char loBuf[64], hiBuf[64];
        rateLabel(lo, loBuf, int(sizeof(loBuf)));
        rateLabel(hi, hiBuf, int(sizeof(hiBuf)));
        if (quantap_hal_rate_matches(lo, hi) != 0) {
            (void)formatInto(out->summary, "{} · {}", depthLine, loBuf);
        } else {
            (void)formatInto(out->summary, "{} · {}–{}", depthLine, loBuf, hiBuf);
        }
    } else {
        (void)formatInto(out->summary, "{} · rates not advertised", depthLine);
    }
}

void quantap_renderer_caps_label_presentation(
    const QuantapRendererCapsLabelFacts* facts,
    QuantapRendererCapsLabelPresentation* out) {
    if (out == nullptr) return;
    *out = QuantapRendererCapsLabelPresentation{};
    if (facts == nullptr) return;
    joinDepths(
        facts->bitDepths, facts->depthCount, "16/24", out->hopDepthToken, int(sizeof(out->hopDepthToken)));
    double lo = 0;
    double hi = 0;
    int haveRange = 0;
    if (facts->rates != nullptr && facts->rateCount > 0) {
        for (int32_t i = 0; i < facts->rateCount; ++i) {
            const double r = facts->rates[i];
            if (!std::isfinite(r)) continue;
            if (haveRange == 0) {
                lo = r;
                hi = r;
                haveRange = 1;
            } else {
                if (r < lo) lo = r;
                if (r > hi) hi = r;
            }
        }
    }
    paintCapsHopTokens(facts, out, lo, hi, haveRange);
    paintCapsDetailAndSummary(facts, out, lo, hi, haveRange);
    if (facts->isUnknown != 0) {
        out->accepts24 = 1;
    } else if (facts->noSharedModes != 0) {
        out->accepts24 = 0;
    } else if (facts->modeCount > 0 && facts->modeDepths != nullptr) {
        out->accepts24 = 0;
        for (int32_t i = 0; i < facts->modeCount && out->accepts24 == 0; ++i) {
            out->accepts24 = facts->modeDepths[i] >= 24;
        }
    } else if (facts->depthCount <= 0 || facts->bitDepths == nullptr) {
        out->accepts24 = 1;
    } else {
        out->accepts24 = hasDepth(facts->bitDepths, facts->depthCount, 24);
    }
    (void)formatInto(out->capsHover, "Depth {}", out->hopDepthToken);
    appendRates(facts->rates, facts->rateCount, "\n", true, out->capsHover, sizeof(out->capsHover));
}

} // extern "C"
