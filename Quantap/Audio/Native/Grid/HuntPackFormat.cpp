#include "HuntPackFormat.h"

#include "AudioDeadlinePolicy.h"
#include "RendererCapabilitiesBridge.h"
#include "UnfairLock.hpp"

#include <algorithm>
#include <cstring>

namespace {

quantap::support::UnfairLock gMu;
QuantapHuntPackFormatFactsLive gFacts{};
int gHave = 0;

const int kAllowed[] = {2, 4, 8, 16};
const int kAllowedCount = 4;
const int kMinLive = 2;

void capFormat(
    const QuantapHuntPackCaps* caps,
    const QuantapHuntPackFormat* src,
    QuantapHuntPackFormat* out) {
    *out = *src;
    if (caps == nullptr || caps->isUnknown != 0) {
        return;
    }
    double rate = 0;
    int depth = 0;
    int channels = 0;
    quantap_renderer_cap(
        src->sampleRate,
        src->bitDepth,
        src->channels,
        caps->pcmRateOpen,
        caps->channels,
        caps->rateCount > 0 ? caps->rates : nullptr,
        caps->rateCount,
        caps->depthCount > 0 ? caps->depths : nullptr,
        caps->depthCount,
        caps->modeCount > 0 ? caps->modeRates : nullptr,
        caps->modeCount > 0 ? caps->modeDepths : nullptr,
        caps->modeCount,
        &rate,
        &depth,
        &channels);
    out->sampleRate = rate;
    out->bitDepth = depth;
    out->channels = channels;
}

int maxDepthAt(const QuantapHuntPackCaps* caps, double rate) {
    const int depth = quantap_renderer_max_bit_depth(
        rate,
        caps->modeCount > 0 ? caps->modeRates : nullptr,
        caps->modeCount > 0 ? caps->modeDepths : nullptr,
        caps->modeCount,
        caps->depthCount > 0 ? caps->depths : nullptr,
        caps->depthCount);
    return depth > 0 ? depth : 24;
}

int remoteIdle(const QuantapHuntPackRemoteHTTPIdleFacts* idle) {
    return idle->usesRemoteHTTP != 0 && idle->remoteCapsUnknown == 0 && idle->acceptsPacked == 0;
}

void loadCaps(QuantapHuntPackCaps* out, const QuantapHuntPackCapsArgs* in) {
    if (out == nullptr) {
        return;
    }
    if (in == nullptr) {
        *out = QuantapHuntPackCaps{};
        return;
    }
    quantap_hunt_pack_caps_load(
        out,
        in->isUnknown,
        in->pcmRateOpen,
        in->noSharedModes,
        in->channels,
        in->rates,
        in->rateCount,
        in->depths,
        in->depthCount,
        in->modeRates,
        in->modeDepths,
        in->modeCount);
}

void bindFacts(
    QuantapHuntPackFormatFactsLive* facts,
    const QuantapHuntPackFormatFactsLive* flags,
    const QuantapHuntPackCapsArgs* endpoint,
    const QuantapHuntPackCapsArgs* dacPipe,
    const QuantapHuntPackCapsArgs* remote) {
    if (facts == nullptr) {
        return;
    }
    if (flags != nullptr) {
        *facts = *flags;
    } else {
        *facts = QuantapHuntPackFormatFactsLive{};
    }
    loadCaps(&facts->endpoint, endpoint);
    loadCaps(&facts->dacPipe, dacPipe);
    loadCaps(&facts->remote, remote);
}

} // namespace

extern "C" {

void quantap_hunt_pack_caps_load(
    QuantapHuntPackCaps* out,
    int32_t isUnknown,
    int32_t pcmRateOpen,
    int32_t noSharedModes,
    int32_t channels,
    const double* rates,
    int32_t rateCount,
    const int32_t* depths,
    int32_t depthCount,
    const double* modeRates,
    const int32_t* modeDepths,
    int32_t modeCount) {
    if (out == nullptr) {
        return;
    }
    *out = QuantapHuntPackCaps{};
    out->isUnknown = isUnknown;
    out->pcmRateOpen = pcmRateOpen;
    out->noSharedModes = noSharedModes;
    out->channels = channels;
    const int nRates = std::max(0, std::min((int)rateCount, (int)quantapHuntPackCapRates));
    out->rateCount = nRates;
    if (rates != nullptr && nRates > 0) {
        std::memcpy(out->rates, rates, (size_t)nRates * sizeof(double));
    }
    const int nDepths = std::max(0, std::min((int)depthCount, (int)quantapHuntPackCapDepths));
    out->depthCount = nDepths;
    if (depths != nullptr && nDepths > 0) {
        std::memcpy(out->depths, depths, (size_t)nDepths * sizeof(int32_t));
    }
    const int nModes = std::max(0, std::min((int)modeCount, (int)quantapHuntPackCapModes));
    out->modeCount = nModes;
    if (modeRates != nullptr && nModes > 0) {
        std::memcpy(out->modeRates, modeRates, (size_t)nModes * sizeof(double));
    }
    if (modeDepths != nullptr && nModes > 0) {
        std::memcpy(out->modeDepths, modeDepths, (size_t)nModes * sizeof(int32_t));
    }
}

void quantap_hunt_pack_format_facts_publish(const QuantapHuntPackFormatFactsLive* facts) {
    quantap::support::UnfairLockGuard lock(gMu);
    if (facts == nullptr) {
        gHave = 0;
        gFacts = QuantapHuntPackFormatFactsLive{};
        return;
    }
    gFacts = *facts;
    gHave = 1;
}

int quantap_hunt_pack_format_facts_copy(QuantapHuntPackFormatFactsLive* out) {
    quantap::support::UnfairLockGuard lock(gMu);
    if (out == nullptr) {
        return gHave;
    }
    if (gHave == 0) {
        *out = QuantapHuntPackFormatFactsLive{};
        return 0;
    }
    *out = gFacts;
    return 1;
}

void quantap_hunt_pack_native_format(
    const QuantapHuntPackFormatFactsLive* facts,
    const QuantapHuntPackFormat* music,
    QuantapHuntPackFormat* out) {
    if (facts == nullptr || music == nullptr || out == nullptr) {
        return;
    }
    quantap_hunt_pack_format_facts_publish(facts);
    QuantapHuntPackFormat raw = *music;
    raw.bitDepth = std::min(24, music->bitDepth);
    capFormat(&facts->endpoint, &raw, out);
}

void quantap_hunt_pack_packed_pipe(
    const QuantapHuntPackFormatFactsLive* facts,
    const QuantapHuntPackCaps* caps,
    const QuantapHuntPackFormat* music,
    QuantapHuntPackFormat* out) {
    if (facts == nullptr || caps == nullptr || music == nullptr || out == nullptr) {
        return;
    }
    const int sourceBits = quantap_packed_native_bits(
        std::min(24, music->bitDepth), facts->tapNativeBits);
    double baseRate = music->sampleRate;
    int baseDepth = sourceBits;
    if (facts->isUpsampling != 0) {
        const int applied = std::max(facts->upsampleMultiplier, 1);
        int best = applied;
        if (applied < kMinLive) {
            best = quantap_resolved_multiplier(
                facts->upsampleTyped,
                facts->upsampleFactorOrZero,
                facts->upsampleRawMode,
                caps->isUnknown,
                caps->rateCount == 0 ? 1 : 0,
                caps->pcmRateOpen,
                caps->noSharedModes,
                baseRate,
                kAllowed,
                kAllowedCount,
                kMinLive,
                caps->rateCount > 0 ? caps->rates : nullptr,
                caps->rateCount,
                caps->modeCount > 0 ? caps->modeRates : nullptr,
                caps->modeCount > 0 ? caps->modeDepths : nullptr,
                caps->modeCount,
                caps->depthCount > 0 ? caps->depths : nullptr,
                caps->depthCount);
        }
        baseDepth = facts->liveDSPOutputBits;
        if (best > 1) {
            baseRate = baseRate * (double)best;
        }
    }
    QuantapHuntPackFormat raw{};
    raw.sampleRate = baseRate;
    raw.bitDepth = baseDepth;
    raw.channels = music->channels;
    raw.isFloat = 0;
    QuantapHuntPackFormat native{};
    capFormat(caps, &raw, &native);
    const int rendererMax = std::min(32, maxDepthAt(caps, native.sampleRate));
    const int depth = quantap_packed_depth(
        sourceBits,
        facts->isUpsampling,
        facts->always24,
        rendererMax,
        facts->liveDSPOutputBits);
    if (depth == native.bitDepth) {
        *out = native;
        return;
    }
    QuantapHuntPackFormat next = native;
    next.bitDepth = depth;
    if (depth < native.bitDepth || depth >= 32) {
        *out = next;
        return;
    }
    capFormat(caps, &next, out);
}

static int remoteWireContentBits(
    const QuantapHuntPackFormatFactsLive* facts,
    const QuantapHuntPackFormat* music,
    double rate) {
    const int sourceBits = quantap_packed_native_bits(
        std::min(24, music->bitDepth), facts->tapNativeBits);
    const int rendererMax = std::min(32, maxDepthAt(&facts->endpoint, rate));
    return quantap_packed_content_depth(
        sourceBits,
        facts->isUpsampling,
        facts->always24,
        rendererMax,
        facts->liveDSPOutputBits);
}

static void computeRemoteHTTPIdle(
    const QuantapHuntPackFormatFactsLive* facts,
    const QuantapHuntPackFormat* music,
    QuantapHuntPackRemoteHTTPIdleFacts* out) {
    QuantapHuntPackFormat formatted{};
    quantap_hunt_pack_packed_pipe(facts, &facts->endpoint, music, &formatted);
    const int wireBits = remoteWireContentBits(facts, music, formatted.sampleRate);
    out->usesRemoteHTTP = facts->usesRemoteHTTP;
    out->remoteCapsUnknown = facts->remote.isUnknown;
    out->acceptsPacked = quantap_renderer_accepts(
        formatted.sampleRate,
        wireBits,
        formatted.channels,
        formatted.isFloat,
        facts->remote.isUnknown,
        facts->remote.pcmRateOpen,
        facts->remote.noSharedModes,
        facts->remote.rateCount > 0 ? facts->remote.rates : nullptr,
        facts->remote.rateCount,
        facts->remote.depthCount > 0 ? facts->remote.depths : nullptr,
        facts->remote.depthCount,
        facts->remote.modeCount > 0 ? facts->remote.modeRates : nullptr,
        facts->remote.modeCount > 0 ? facts->remote.modeDepths : nullptr,
        facts->remote.modeCount);
    out->packed = formatted;
}

void quantap_hunt_pack_pipe_format(
    const QuantapHuntPackFormatFactsLive* facts,
    const QuantapHuntPackFormat* music,
    int32_t holdLiveContainer,
    QuantapHuntPackFormat* out) {
    if (facts == nullptr || music == nullptr || out == nullptr) {
        return;
    }
    quantap_hunt_pack_format_facts_publish(facts);

    QuantapHuntPackRemoteHTTPIdleFacts idle{};
    computeRemoteHTTPIdle(facts, music, &idle);
    QuantapHuntPackFormat next = idle.packed;
    if (facts->isLocalDACMode != 0 && remoteIdle(&idle) != 0) {
        quantap_hunt_pack_packed_pipe(facts, &facts->dacPipe, music, &next);
    }
    if (holdLiveContainer == 0 || quantap_held_same_rate_keep_live(
                                      facts->liveFormat.sampleRate,
                                      next.sampleRate,
                                      facts->isStreaming) == 0) {
        *out = next;
        return;
    }
    *out = facts->liveFormat;
}

void quantap_hunt_pack_remote_http_idle(
    const QuantapHuntPackFormatFactsLive* facts,
    const QuantapHuntPackFormat* music,
    QuantapHuntPackRemoteHTTPIdleFacts* out) {
    if (facts == nullptr || music == nullptr || out == nullptr) {
        return;
    }
    quantap_hunt_pack_format_facts_publish(facts);
    computeRemoteHTTPIdle(facts, music, out);
    out->packed.bitDepth = remoteWireContentBits(facts, music, out->packed.sampleRate);
}

void quantap_hunt_pack_native_format_bind(
    const QuantapHuntPackFormatFactsLive* flags,
    const QuantapHuntPackCapsArgs* endpoint,
    const QuantapHuntPackCapsArgs* dacPipe,
    const QuantapHuntPackCapsArgs* remote,
    const QuantapHuntPackFormat* music,
    QuantapHuntPackFormat* out) {
    QuantapHuntPackFormatFactsLive facts{};
    bindFacts(&facts, flags, endpoint, dacPipe, remote);
    quantap_hunt_pack_native_format(&facts, music, out);
}

void quantap_hunt_pack_pipe_format_bind(
    const QuantapHuntPackFormatFactsLive* flags,
    const QuantapHuntPackCapsArgs* endpoint,
    const QuantapHuntPackCapsArgs* dacPipe,
    const QuantapHuntPackCapsArgs* remote,
    const QuantapHuntPackFormat* music,
    int32_t holdLiveContainer,
    QuantapHuntPackFormat* out) {
    QuantapHuntPackFormatFactsLive facts{};
    bindFacts(&facts, flags, endpoint, dacPipe, remote);
    quantap_hunt_pack_pipe_format(&facts, music, holdLiveContainer, out);
}

void quantap_hunt_pack_remote_http_idle_bind(
    const QuantapHuntPackFormatFactsLive* flags,
    const QuantapHuntPackCapsArgs* endpoint,
    const QuantapHuntPackCapsArgs* dacPipe,
    const QuantapHuntPackCapsArgs* remote,
    const QuantapHuntPackFormat* music,
    QuantapHuntPackRemoteHTTPIdleFacts* out) {
    QuantapHuntPackFormatFactsLive facts{};
    bindFacts(&facts, flags, endpoint, dacPipe, remote);
    quantap_hunt_pack_remote_http_idle(&facts, music, out);
}

} // extern "C"
