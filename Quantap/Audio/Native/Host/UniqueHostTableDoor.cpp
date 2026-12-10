#include "UniqueHostTableDoor.h"
#include "TextOps.hpp"

#include "AudioDeadlinePolicy.h"
#include "DSPKernelDoor.h"
#include "DSPKnobPaintDoor.h"
#include "GridHuntListen.h"
#include "HTTPStreamMath.h"

#include <cmath>
#include <cstring>
#include <string>
#include <string_view>
#include "AudioDeadlineShared.h"

using quantap::textOps::isLineWs;
using quantap::textOps::trim;

#include "FixedText.hpp"

namespace {

constexpr char kEllipsis[] = "\xE2\x80\xA6";
constexpr char kEmDash[] = "\xE2\x80\x94";
constexpr char kMiddot[] = "\xC2\xB7";
constexpr char kTimes[] = "\xC3\x97";

int utf8ScalarCount(const char* s, int nbytes) {
    int n = 0;
    int i = 0;
    while (i < nbytes) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        if ((c & 0x80) == 0)
            i += 1;
        else if ((c & 0xE0) == 0xC0)
            i += 2;
        else if ((c & 0xF0) == 0xE0)
            i += 3;
        else if ((c & 0xF8) == 0xF0)
            i += 4;
        else
            i += 1;
        if (i <= nbytes)
            ++n;
        else
            break;
    }
    return n;
}

int utf8TakeScalars(const char* s, int want, int nbytes) {
    int n = 0;
    int i = 0;
    while (n < want && i < nbytes) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        int step = 1;
        if ((c & 0x80) == 0)
            step = 1;
        else if ((c & 0xE0) == 0xC0)
            step = 2;
        else if ((c & 0xF0) == 0xE0)
            step = 3;
        else if ((c & 0xF8) == 0xF0)
            step = 4;
        if (i + step > nbytes) break;
        i += step;
        ++n;
    }
    return i;
}

} // namespace

extern "C" int quantap_track_note_clip(const char* raw, int limit, char* out, int cap) {
    if (out == nullptr || cap <= 0) return 0;
    out[0] = 0;
    if (raw == nullptr) raw = "";
    if (limit < 0) limit = 0;
    const int nbytes = static_cast<int>(std::strlen(raw));
    const int count = utf8ScalarCount(raw, nbytes);
    if (count <= limit) return copyCStrOrFail(out, cap, raw);
    int trimLen = utf8TakeScalars(raw, limit, nbytes);
    while (trimLen > 0 && isLineWs(static_cast<unsigned char>(raw[trimLen - 1]))) {
        --trimLen;
    }
    constexpr int ellipsisLen = static_cast<int>(sizeof(kEllipsis) - 1);
    if (trimLen + ellipsisLen + 1 > cap) {
        out[0] = 0;
        return 0;
    }
    if (trimLen > 0) {
        std::memcpy(out, raw, static_cast<size_t>(trimLen));
    }
    std::memcpy(out + trimLen, kEllipsis, static_cast<size_t>(ellipsisLen) + 1);
    return trimLen + ellipsisLen;
}

extern "C" int quantap_track_note_prompt(
    const char* artist,
    const char* title,
    const char* album,
    char* out,
    int cap) {
    const std::string cleaned = std::string(trim(album != nullptr ? std::string_view(album) : std::string_view{}, isLineWs));
    const bool missing = cleaned.empty() || cleaned == kEmDash;
    const std::string albumLine = missing
                                      ? "The album name was not reported. Do not guess which album or which remaster this recording is."
                                      : "It is from the album '" + cleaned + "'. Use that album name. Do not substitute a different release.";
    const char* art = artist != nullptr ? artist : "";
    const char* ttl = title != nullptr ? title : "";
    char buf[2048];
    (void)formatInto(
        buf,
        "Act as a music historian. Provide details for the song '{}' by '{}'.\n"
        "{}\n"
        "If you cannot supply real details for this recording, set isWellKnown to false and leave trackStory, albumContext, and funFact empty. You may still set genre to the broad style.\n"
        "isWellKnown false means you could not create details — not that the track lacks published history.\n"
        "Do not invent session credits, chart positions, or a remaster year. Leave a fact out rather than guess.\n",
        ttl,
        art,
        albumLine.c_str());
    return copyCStrOrFail(out, cap, buf);
}

extern "C" int quantap_track_rate_key_kind(const char* storageKey) {
    if (storageKey == nullptr) return quantapTrackRateKeyKindNone;
    if (std::strncmp(storageKey, "pid:", 4) == 0) return quantapTrackRateKeyKindPID;
    if (std::strncmp(storageKey, "tk:", 3) == 0) return quantapTrackRateKeyKindTK;
    return quantapTrackRateKeyKindNone;
}

extern "C" int quantap_renderer_profile_summary(
    int hasCeiling,
    double maxRate,
    int maxDepth,
    int streamBody,
    int dspEnabled,
    int dspAuto,
    int dspMultiplier,
    char* out,
    int cap) {
    char rate[64];
    rate[0] = 0;
    if (hasCeiling != 0) {
        const int fps = static_cast<int>(std::llround(quantap_sanitized_rate(maxRate, kPCMMinRate)));
        quantap_rate_label(maxRate, fps, rate, static_cast<int>(sizeof rate));
    }
    const char* body = streamBody == quantapHTTPStreamBodyLPCM ? "Raw PCM" : "WAV";
    char first[80];
    if (hasCeiling != 0)
        (void)formatInto(first, "{}-bit {}", maxDepth, rate);
    else
        copyCStr(first, sizeof first, "set max PCM");
    char dsp[48];
    if (dspEnabled == 0)
        copyCStr(dsp, sizeof dsp, "DSP off");
    else if (dspAuto != 0)
        copyCStr(dsp, sizeof dsp, "DSP Auto");
    else
        (void)formatInto(dsp, "DSP {}{}", dspMultiplier, kTimes);
    char buf[192];
    (void)formatInto(buf, "{} {} {} {} {}", first, kMiddot, body, kMiddot, dsp);
    return copyCStrOrFail(out, cap, buf);
}

extern "C" double quantap_intended_final_egress_hz(
    double mixHz,
    double formatHz,
    double lastMusicHz,
    double dspOffMixHz,
    int32_t isUpsamplingEnabled,
    int32_t upsampleMultiplier,
    int32_t resolvedLiveL,
    int32_t designMultiplier,
    int32_t wantOS) {
    const double minRate = quantap_pcm_min_rate();
    double mix = mixHz;
    if (mix < minRate) {
        const double cands[3] = {formatHz, lastMusicHz, dspOffMixHz};
        for (double hz : cands) {
            if (hz < minRate) continue;
            if (quantap_grid_hunt_rate_mask_bit(hz) >= 0 || isUpsamplingEnabled == 0) {
                mix = hz;
                break;
            }
        }
    }
    if (mix < minRate) return 0;
    int L = upsampleMultiplier > 1 ? upsampleMultiplier : 1;
    if (L < 2) {
        if (resolvedLiveL >= 2)
            L = resolvedLiveL;
        else
            L = designMultiplier > 1 ? designMultiplier : 1;
    }
    if (L <= 1) return 0;
    if (wantOS == 0) return 0;
    return quantap_sanitized_rate(mix * static_cast<double>(L), kPCMMinRate);
}

extern "C" int quantap_track_rate_key_kind_label(int kind, char* out, int cap) {
    const char* label = "none";
    if (kind == quantapTrackRateKeyKindPID)
        label = "pid";
    else if (kind == quantapTrackRateKeyKindTK)
        label = "tk";
    return copyCStrOrFail(out, cap, label);
}

namespace {

int knownMultiplierMode(int32_t code) {
    switch (code) {
    case quantapDSPMultiplierModeTimes2:
    case quantapDSPMultiplierModeTimes4:
    case quantapDSPMultiplierModeTimes8:
    case quantapDSPMultiplierModeTimes16:
        return code;
    default:
        return quantapDSPMultiplierModeAuto;
    }
}

bool flag(int32_t v) { return v != 0; }

} // namespace

extern "C" void quantap_renderer_profile_sanitize(QuantapRendererProfile* p) {
    if (p == nullptr) return;
    const int depth = p->hasMaxDepth != 0 ? p->maxDepthBits : 32; // DACPhysicalDepth.default
    if (p->hasMaxRate != 0) {
        double rate = 0;
        int outDepth = 0;
        p->hasMaxRate = quantap_renderer_ceiling_sanitize(p->maxRateHz, depth, &rate, &outDepth) != 0 ? 1 : 0;
        p->maxRateHz = p->hasMaxRate != 0 ? rate : 0;
    } else {
        p->maxRateHz = 0;
    }
    p->hasMaxDepth = 1;
    p->maxDepthBits = quantap_pcm_width(depth);
    p->dspMultiplierModeCode = knownMultiplierMode(p->dspMultiplierModeCode);
    if (p->always32BitPipeFlag != 0) p->always24BitPipeFlag = 0;
    const int bits = p->dspOutputBitsValue;
    p->dspOutputBitsValue = quantap_dsp_is_follow(bits) != 0 ? 0 : quantap_dsp_output_clamp(bits, 32);
    p->dspLimitCeilingDbValue = quantap_dsp_limit_ceiling_db(quantap_dsp_limit_ceiling_clamp(p->dspLimitCeilingDbValue));
}

extern "C" int quantap_renderer_profile_equal(const QuantapRendererProfile* a, const QuantapRendererProfile* b) {
    if (a == nullptr || b == nullptr) return a == b ? 1 : 0;
    const bool rateSame = flag(a->hasMaxRate) == flag(b->hasMaxRate) && (!flag(a->hasMaxRate) || a->maxRateHz == b->maxRateHz);
    const bool depthSame =
        flag(a->hasMaxDepth) == flag(b->hasMaxDepth) && (!flag(a->hasMaxDepth) || a->maxDepthBits == b->maxDepthBits);
    const bool lpcmSame =
        (a->streamBodyCode == quantapHTTPStreamBodyLPCM) == (b->streamBodyCode == quantapHTTPStreamBodyLPCM);
    return std::strncmp(a->keyBuf, b->keyBuf, sizeof(a->keyBuf)) == 0 &&
                   std::strncmp(a->nameBuf, b->nameBuf, sizeof(a->nameBuf)) == 0 &&
                   std::strncmp(a->adapterBSDNameBuf, b->adapterBSDNameBuf, sizeof(a->adapterBSDNameBuf)) == 0 &&
                   rateSame && depthSame && lpcmSame &&
                   flag(a->wavUnknownLengthFlag) == flag(b->wavUnknownLengthFlag) &&
                   flag(a->dspEnabledFlag) == flag(b->dspEnabledFlag) &&
                   knownMultiplierMode(a->dspMultiplierModeCode) == knownMultiplierMode(b->dspMultiplierModeCode) &&
                   flag(a->always24BitPipeFlag) == flag(b->always24BitPipeFlag) &&
                   flag(a->always32BitPipeFlag) == flag(b->always32BitPipeFlag) &&
                   a->dspOutputBitsValue == b->dspOutputBitsValue &&
                   a->dspLimitCeilingDbValue == b->dspLimitCeilingDbValue &&
                   flag(a->lanMonitorEnabledFlag) == flag(b->lanMonitorEnabledFlag)
               ? 1
               : 0;
}
