#include "MusicRateSeedDoor.h"
#include "TextOps.hpp"

#include "TrackRateNotify.h"

#include "AudioDeadlinePolicy.h"
#include "AudioDeadlineShared.h"
#include "GridHuntListen.h"
#include "MixPlaybackDoor.h"
#include "USBPhysicalFormatDoor.h"

#include <cctype>
#include <cmath>
#include <cstring>
#include <string_view>

using quantap::textOps::asciiIcontains;

namespace {

constexpr double kFallbackHz = kPCMMinRate;
constexpr int kChannels = 2;

// Must match GridHuntRate.hzTable / kCanonicalHz.
constexpr double kHuntHz[] = {
    kPCMRate44100, kPCMRate48000, kPCMRate88200, kPCMRate96000, kPCMRate176400, kPCMRate192000};
constexpr int kHuntCount = kPCMHuntRateCount;

const char* kindOrEmpty(const char* kind) { return kind != nullptr ? kind : ""; }

int hasKind(const char* kind, const char* needle) {
    return ((kind != nullptr && asciiIcontains(std::string_view(kind), needle)) ? 1 : 0);
}

int isLossyKind(const char* kind) {
    return ((hasKind(kind, "aac") || hasKind(kind, "mp3") || hasKind(kind, "mpeg")) ? 1 : 0);
}

int isHiResKind(const char* kind) {
    return ((
                hasKind(kind, "hi-res") || hasKind(kind, "hi res") || hasKind(kind, "high-resolution") || hasKind(kind, "high resolution"))
                ? 1
                : 0);
}

int isLosslessKind(const char* kind) {
    return ((
                hasKind(kind, "lossless") || hasKind(kind, "alac") || hasKind(kind, "wav") || hasKind(kind, "aiff") || hasKind(kind, "aif ") || hasKind(kind, "flac") || hasKind(kind, "pcm"))
                ? 1
                : 0);
}

int isUncompressedKind(const char* kind) {
    return ((
                hasKind(kind, "wav") || hasKind(kind, "aiff") || hasKind(kind, "aif"))
                ? 1
                : 0);
}

int explicitDepth(const char* kind) {
    if (hasKind(kind, "24-bit") || hasKind(kind, "24 bit") || hasKind(kind, "24bit")) {
        return 24;
    }
    if (hasKind(kind, "32-bit") || hasKind(kind, "32 bit")) {
        return 24;
    }
    if (isHiResKind(kind)) return 24;
    if (hasKind(kind, "16-bit") || hasKind(kind, "16 bit")) {
        return 16;
    }
    return 0; // none
}

int depthFromKindAndRate(
    const char* kind, int hasBitRate, int bitRate, double sampleRate) {
    if (hasKind(kind, "24-bit") || hasKind(kind, "24 bit") || hasKind(kind, "24bit")) {
        return 24;
    }
    if (hasKind(kind, "32-bit") || hasKind(kind, "32 bit")) {
        return 24;
    }
    if (hasKind(kind, "16-bit") || hasKind(kind, "16 bit")) {
        return 16;
    }
    if (isHiResKind(kind)) return 24;
    if (isLossyKind(kind)) return 16;
    if (sampleRate >= 47900.0) return 24;
    if (!isLosslessKind(kind) || !hasBitRate || !(sampleRate > 0)) return 16;
    const double pcm16 = sampleRate * 16.0 * 2.0 / 1000.0;
    const double pcm24 = sampleRate * 24.0 * 2.0 / 1000.0;
    const double kbps = static_cast<double>(bitRate);
    if (isUncompressedKind(kind)) {
        return kbps >= pcm24 * 0.9 ? 24 : 16;
    }
    if (kbps >= pcm24 * 0.80) return 24;
    if (std::fabs(kbps - pcm16) <= pcm16 * 0.08) return 16;
    if (kbps <= pcm16 * 0.55) return 16;
    return 16;
}

int normalizeRate(int hasRate, double rate, double* outHz) {
    if (outHz == nullptr || !hasRate) return 0;
    if (!std::isfinite(rate) || !(rate > 0)) return 0;
    const double floorHz = quantap_pcm_min_rate();
    if (rate >= floorHz) {
        *outHz = rate;
        return 1;
    }
    const double hz = rate * 1000.0;
    if (rate <= 400.0 && hz >= floorHz) {
        *outHz = hz;
        return 1;
    }
    return 0;
}

int matchesRate(double a, double b) { return quantap_hal_rate_matches(a, b); }

int trustedWalk(int hasHz, double hz, double* outHz) {
    if (outHz == nullptr || !hasHz) return 0;
    const int bit = quantap_grid_hunt_rate_mask_bit(hz);
    if (bit < 0 || bit >= kHuntCount) return 0;
    *outHz = kHuntHz[bit];
    return 1;
}

int trustedFileWalk(int hasHz, double hz, double* outHz) {
    if (outHz == nullptr || !hasHz || !std::isfinite(hz)) return 0;
    double listed[16];
    const int32_t n = quantap_usb_pcm_rates(listed, 16);
    for (int32_t i = 0; i < n; ++i) {
        if (quantap_hal_rate_matches(listed[i], hz) != 0) {
            *outHz = listed[i];
            return 1;
        }
    }
    return 0;
}

} // namespace

extern "C" {

int quantap_music_normalize_rate(int hasRate, double rate, double* outHz) {
    return normalizeRate(hasRate, rate, outHz);
}

double quantap_music_resolved_sample_rate(
    int hasFile, double fileHz,
    int hasScript, double scriptHz,
    int hasDecoder, double decoderHz,
    int hasBitDepth, int bitDepth,
    const char* kind) {
    const char* k = kindOrEmpty(kind);
    double fileN = 0.0;
    double scriptN = 0.0;
    double decoderN = 0.0;
    const int hasFileN = normalizeRate(hasFile, fileHz, &fileN);
    const int hasScriptN = normalizeRate(hasScript, scriptHz, &scriptN);
    const int hasDecoderN = normalizeRate(hasDecoder, decoderHz, &decoderN);
    const int depth = hasBitDepth ? bitDepth : 0;

    if (hasFileN) {
        if (fileN < 45000.0 && depth >= 24 && hasDecoderN && decoderN >= 47900.0) {
            return decoderN;
        }
        return fileN;
    }
    if (hasDecoderN && decoderN >= 47900.0 && (!hasScriptN || scriptN < 45000.0)) {
        return decoderN;
    }
    if (hasScriptN && scriptN >= 47900.0) return scriptN;
    const int hiRes24 = ((depth >= 24 || isHiResKind(k)) ? 1 : 0);
    if (hiRes24 && (!hasScriptN || scriptN < 45000.0)) {
        return hasDecoderN ? decoderN : kPCMRate48000;
    }
    if (hasScriptN) return scriptN;
    if (hasDecoderN) return decoderN;
    return kFallbackHz;
}

void quantap_music_inferred_format(
    const char* kind,
    int hasSampleRate, double sampleRate,
    int hasBitRate, int bitRate,
    int hasProbedDepth, int probedDepth,
    int hasProbedRate, double probedRate,
    QuantapInferredFormat* out) {
    if (out == nullptr) return;
    const char* k = kindOrEmpty(kind);
    out->channels = kChannels;

    if (isLossyKind(k)) {
        double rate = kFallbackHz;
        double tmp = 0.0;
        if (normalizeRate(hasProbedRate, probedRate, &tmp))
            rate = tmp;
        else if (normalizeRate(hasSampleRate, sampleRate, &tmp))
            rate = tmp;
        out->sampleRate = rate;
        out->bitDepth = 16;
        return;
    }

    const int depthHint = hasProbedDepth ? probedDepth : explicitDepth(k);
    const int hasDepthHint = hasProbedDepth || depthHint != 0;
    const int depthHintVal = hasProbedDepth ? probedDepth : depthHint;

    const double rate = quantap_music_resolved_sample_rate(
        hasProbedRate, probedRate,
        hasSampleRate, sampleRate,
        0, 0.0,
        hasDepthHint, depthHintVal,
        k);
    const int depth = hasDepthHint
                          ? depthHintVal
                          : depthFromKindAndRate(k, hasBitRate, bitRate, rate);
    out->sampleRate = rate;
    out->bitDepth = depth;
}

int quantap_music_loopback_drive_rate(
    const char* kind,
    int hasSampleRate, double sampleRate,
    int hasBitRate, int bitRate,
    int hasProbedDepth, int probedDepth,
    int hasProbedRate, double probedRate,
    double* outHz) {
    if (outHz == nullptr) return 0;
    double file = 0.0;
    if (normalizeRate(hasProbedRate, probedRate, &file)) {
        *outHz = file;
        return 1;
    }
    QuantapInferredFormat inferred;
    quantap_music_inferred_format(
        kind, hasSampleRate, sampleRate, hasBitRate, bitRate,
        hasProbedDepth, probedDepth, hasProbedRate, probedRate, &inferred);
    if (inferred.bitDepth >= 24 && inferred.sampleRate >= 47900.0) {
        *outHz = inferred.sampleRate;
        return 1;
    }
    const char* k = kindOrEmpty(kind);
    if (isLossyKind(k)) {
        double tmp = 0.0;
        if (normalizeRate(hasSampleRate, sampleRate, &tmp)) {
            *outHz = tmp;
            return 1;
        }
        *outHz = inferred.sampleRate;
        return 1;
    }
    if (inferred.bitDepth == 16 && matchesRate(inferred.sampleRate, kPCMRate44100)) {
        *outHz = kPCMRate44100;
        return 1;
    }
    return 0;
}

int quantap_music_may_use_store(int historyEnabled) { return ((historyEnabled != 0) ? 1 : 0); }

int quantap_music_may_seed_from_store(
    int historyEnabled, int hasIdentity, int identityTrusted) {
    return ((
                quantap_music_may_use_store(historyEnabled) && hasIdentity != 0 && identityTrusted != 0)
                ? 1
                : 0);
}

int quantap_music_trusted_walk_seed_hz(int hasHz, double hz, double* outHz) {
    return trustedWalk(hasHz, hz, outHz);
}

double quantap_play_rate_keep_hz(double hz) {
    return quantap_file_play_rate_hz(hz);
}

double quantap_file_play_rate_hz(double hz) {
    double out = 0;
    return trustedFileWalk(1, hz, &out) != 0 ? out : 0;
}

int quantap_music_file_play_seed_hz(int hasHz, double hz, double* outHz) {
    return trustedFileWalk(hasHz, hz, outHz);
}

int quantap_music_notify_seed_hz(
    int hasStored, double storedHz,
    int hasMusicFile, double musicFileHz,
    int ownsLockRate,
    int hasContent, double contentHz,
    double* outHz) {
    if (outHz == nullptr) return 0;
    if (ownsLockRate) {
        // An owned lock seeds from the file ladder. The 44.1–192 walk drops
        // 352.8–768, and a missing seed is treated as not a rate change.
        return trustedFileWalk(hasContent, contentHz, outHz);
    }
    if (trustedFileWalk(hasMusicFile, musicFileHz, outHz)) return 1;
    return trustedWalk(hasStored, storedHz, outHz);
}

int quantap_music_file_seed_hz(
    const char* kind,
    int hasSampleRate, double sampleRate,
    int hasBitRate, int bitRate,
    int hasProbedDepth, int probedDepth,
    int hasProbedRate, double probedRate,
    double* outHz) {
    if (outHz == nullptr) return 0;
    double drive = 0.0;
    if (quantap_music_loopback_drive_rate(
            kind, hasSampleRate, sampleRate, hasBitRate, bitRate,
            hasProbedDepth, probedDepth, hasProbedRate, probedRate, &drive)) {
        if (trustedFileWalk(1, drive, outHz)) return 1;
    }
    QuantapInferredFormat inferred;
    quantap_music_inferred_format(
        kind, hasSampleRate, sampleRate, hasBitRate, bitRate,
        hasProbedDepth, probedDepth, hasProbedRate, probedRate, &inferred);
    return trustedFileWalk(1, inferred.sampleRate, outHz);
}

int quantap_music_park_seed_hz(
    int historyEnabled,
    int hasExplicit, double explicitHz,
    int hasIdentity, int identityTrusted,
    int hasLookup, double lookupHz,
    double* outHz) {
    if (outHz == nullptr) return 0;
    if (!quantap_music_may_use_store(historyEnabled)) return 0;
    if (hasExplicit) {
        *outHz = explicitHz;
        return 1;
    }
    if (!quantap_music_may_seed_from_store(
            historyEnabled, hasIdentity, identityTrusted)) {
        return 0;
    }
    if (!hasLookup) return 0;
    *outHz = lookupHz;
    return 1;
}

int quantap_music_lock_action(
    int historyEnabled, int hasIdentity, int identityTrusted, double rateHz, int hasMusicFile) {
    if (hasMusicFile) return quantapMusicLockIgnore;
    double walk = 0.0;
    if (!quantap_music_may_use_store(historyEnabled) || !trustedWalk(1, rateHz, &walk)) {
        return quantapMusicLockIgnore;
    }
    if (hasIdentity && identityTrusted) return quantapMusicLockRemember;
    return quantapMusicLockBuffer;
}

int quantap_music_may_write_store(int historyEnabled, int hasMusicFile) {
    if (hasMusicFile) return 0;
    return quantap_music_may_use_store(historyEnabled);
}

int quantap_music_trust_after_drop_rehunt(void) { return 0; }

int quantap_music_trust_after_notify_bind(void) { return 1; }

int quantap_music_should_write_store_rate(
    int historyEnabled,
    int hasIdentity,
    int identityTrusted,
    double rateHz,
    int hasMusicFile,
    int confirm16,
    int confirm24,
    int modified24,
    int requirePlaying,
    int sessionPlaying,
    int isNewTrack) {
    if (isNewTrack != 0) return 0;
    if (requirePlaying != 0 && sessionPlaying == 0) return 0;
    if (quantap_music_lock_action(
            historyEnabled, hasIdentity, identityTrusted, rateHz, hasMusicFile) != quantapMusicLockRemember) {
        return 0;
    }
    return quantap_track_rate_grid_bit_perfect_for_store(confirm16, confirm24, modified24);
}

int quantap_music_should_lookup_store(int hasFile, int historyEnabled, int hasIdentity) {
    if (hasFile != 0) return 0;
    if (hasIdentity == 0) return 0;
    return quantap_music_may_use_store(historyEnabled);
}

} // extern "C"
