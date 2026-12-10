#include "TapGridWindowVoterDoor.h"
#include "TapDepthDoor.h"
#include "TapHuntGridDoor.h"
#include "MixHALDoor.h"
#include "TapHALDoor.h"
#include "AudioDeadlinePolicy.h"
#include "GridHuntListen.h"
#include "MixPlaybackDoor.h"
#include "PolicyTables.h"
#include "FixedText.hpp"

#include <CoreAudio/AudioHardware.h>
#include <cmath>
#include <cstring>

namespace {

void silenceWindow(QuantapGridVerdict* w) {
    std::memset(w, 0, sizeof(*w));
    w->kind = quantapGridSilence;
    w->tapBitDepth = 24;
}

} // namespace

extern "C" {

void quantap_tap_grid_window_voter_clear(QuantapTapGridWindowVoter* v) {
    if (v == nullptr) return;
    std::memset(v, 0, sizeof(*v));
    silenceWindow(&v->window);
}

void quantap_tap_grid_window_voter_reset(QuantapTapGridWindowVoter* v) {
    if (v == nullptr) return;
    v->sampleAcc = 0;
    silenceWindow(&v->window);
    v->padZeros = 0;
    v->padConsidered = 0;
}

int quantap_tap_grid_window_voter_absorb(
    QuantapTapGridWindowVoter* voter,
    const QuantapGridVerdict* probe,
    int windowFrames,
    float minPadRateForScaled16,
    QuantapGridVerdict* outWindow,
    int* outPadZeros,
    int* outPadConsidered,
    int* outDepthKind) {
    if (voter == nullptr || probe == nullptr || outWindow == nullptr || outPadZeros == nullptr || outPadConsidered == nullptr || outDepthKind == nullptr) {
        return 0;
    }
    // silence / tooQuiet / samples<=0, not an empty kind alone.
    if (probe->kind == quantapGridSilence || probe->kind == quantapGridTooQuiet || probe->samples <= 0) {
        return 0;
    }
    quantap_grid_accumulate(&voter->window, probe);
    if (probe->kind == quantapGridOn) {
        voter->padZeros += probe->padZeros;
        voter->padConsidered += probe->padConsidered;
    }
    voter->sampleAcc += probe->samples;
    if (voter->sampleAcc < windowFrames) {
        return 0;
    }
    const int depth = quantap_tap_depth_verdict(
        voter->padZeros,
        voter->window.padMaterialStrays,
        voter->padConsidered,
        windowFrames,
        minPadRateForScaled16);
    *outWindow = voter->window;
    *outPadZeros = voter->padZeros;
    *outPadConsidered = voter->padConsidered;
    *outDepthKind = depth;
    voter->lastDepth = depth;
    voter->hasLastDepth = 1;
    voter->commits += 1;
    quantap_tap_grid_window_voter_reset(voter);
    return 1;
}

} // extern "C"

namespace {

int32_t fillBuffer(uint32_t device, QuantapTapBufferSnap* out) {
    *out = QuantapTapBufferSnap{};
    if (device == 0) {
        return -1;
    }
    UInt32 granted = 0;
    const OSStatus got = quantap_tap_get_buffer_frame_size(device, &granted);
    out->granted = granted;
    Float64 lo = 0;
    Float64 hi = 0;
    if (quantap_tap_get_buffer_frame_size_range(device, &lo, &hi) == noErr) {
        out->minimum = static_cast<uint32_t>(lo);
        out->maximum = static_cast<uint32_t>(hi);
    }
    return got;
}

} // namespace

extern "C" {

int32_t quantap_tap_buffer_read(uint32_t device, QuantapTapBufferSnap* out) {
    if (out == nullptr) {
        return -1;
    }
    return fillBuffer(device, out);
}

} // extern "C"

namespace {

// Must match cadenceRelativeTolerance / TapPath kPathCadenceTol.
constexpr double kCadenceTol = 0.02;

} // namespace

extern "C" {

double quantap_tap_pack_cadence_tol(void) { return kCadenceTol; }

double quantap_tap_pack_input_rate(double mix, double tapASBD, int ioStartArmed) {
    const double minR = quantap_pcm_min_rate();
    if (ioStartArmed != 0 && mix >= minR) return mix;
    if (mix >= minR && tapASBD >= minR && quantap_hal_rate_matches(mix, tapASBD) == 0) {
        return tapASBD;
    }
    if (mix >= minR) return mix;
    if (tapASBD >= minR) return tapASBD;
    return 0.0;
}

int quantap_tap_pack_cadence_allows(double measuredHz, double packHz, int lost) {
    const double minR = quantap_pcm_min_rate();
    if (!(packHz >= minR)) return 0;
    if (lost != 0) return 0;
    if (!std::isfinite(measuredHz) || measuredHz <= 0.0) return 1;
    return std::fabs(measuredHz - packHz) <= packHz * kCadenceTol ? 1 : 0;
}

int quantap_tap_pack_may_gapless_keep(double packHz, double trustedHz, int lost) {
    (void)lost; // A cadence-lost blip at a same-rate keep must still pack.
    const double minR = quantap_pcm_min_rate();
    if (!(trustedHz >= minR) || !(packHz >= minR)) return 0;
    return quantap_hal_rate_matches(packHz, trustedHz);
}

int quantap_tap_cadence_window_matches_wanted(double measuredHz, double wantHz, int lost) {
    const double minR = quantap_pcm_min_rate();
    if (!(wantHz >= minR) || lost != 0) return 0;
    // Unread / non-positive measure is not TAP IO for restamp/hunt match.
    if (!std::isfinite(measuredHz) || measuredHz <= 0.0) return 0;
    return quantap_tap_pack_cadence_allows(measuredHz, wantHz, 0);
}

} // extern "C"

extern "C" {

int quantap_tap_depth_verdict(
    int padZeros,
    int padMaterialStrays,
    int padConsidered,
    int windowFrames,
    float minPadRateForScaled16) {
    // Mirrors AudioFormatAnalyzer.depthVerdict, not the sliding-grid fold.
    if (padConsidered <= 16) return quantapTapDepthModified24;
    if (padMaterialStrays == 0) {
        return padConsidered >= windowFrames ? quantapTapDepthPerfect16
                                             : quantapTapDepthModified24;
    }
    const float padRate = (float)padZeros / (float)padConsidered;
    if (padRate >= minPadRateForScaled16) return quantapTapDepthModified24;
    return quantapTapDepthPerfect24;
}

void quantap_tap_depth_paint(int32_t code, QuantapTapDepthPaint* out) {
    if (out == nullptr) return;
    *out = QuantapTapDepthPaint{};
    switch (code) {
    case quantapTapDepthPerfect16:
        copyCStr(out->confirmTokenBuf, sizeof(out->confirmTokenBuf), "int16");
        copyCStr(out->windowNameBuf, sizeof(out->windowNameBuf), "16-bit bit-perfect");
        out->isBitPerfect = 1;
        break;
    case quantapTapDepthPerfect24:
        copyCStr(out->confirmTokenBuf, sizeof(out->confirmTokenBuf), "int24");
        copyCStr(out->windowNameBuf, sizeof(out->windowNameBuf), "24-bit bit-direct");
        out->isBitPerfect = 1;
        break;
    case quantapTapDepthModified24:
        copyCStr(out->confirmTokenBuf, sizeof(out->confirmTokenBuf), "modified24");
        copyCStr(out->windowNameBuf, sizeof(out->windowNameBuf), "modified");
        out->isBitPerfect = 0;
        break;
    default:
        break;
    }
}

int32_t quantap_tap_depth_parse_confirm(const char* name) {
    if (name == nullptr) return quantapTapDepthPerfect24;
    if (std::strcmp(name, "modified") == 0 || std::strcmp(name, "modified24") == 0 || std::strcmp(name, "24-bit modified") == 0) {
        return quantapTapDepthModified24;
    }
    if (std::strcmp(name, "int16") == 0 || std::strcmp(name, "16-bit bit-perfect") == 0) {
        return quantapTapDepthPerfect16;
    }
    if (std::strcmp(name, "24-bit bit-direct") == 0 || std::strcmp(name, "24-bit bit-perfect") == 0 || std::strcmp(name, "int24") == 0) {
        return quantapTapDepthPerfect24;
    }
    return quantapTapDepthPerfect24;
}

int quantap_tap_hunt_pack_disagrees_mix(double packHz, double mixHz) {
    const double minR = quantap_pcm_min_rate();
    const double pack = packHz >= minR ? quantap_sanitized_rate(packHz, minR) : 0.0;
    const double mix = mixHz >= minR ? quantap_sanitized_rate(mixHz, minR) : 0.0;
    if (!(pack >= minR) || !(mix >= minR)) return 0;
    return quantap_hal_rate_matches(pack, mix) == 0 ? 1 : 0;
}

int quantap_tap_hunt_grid_path(
    double packHz, double mixHz, double measuredHz, int lost) {
    const int hunting = quantap_tap_hunt_pack_disagrees_mix(packHz, mixHz);
    const int packOK = quantap_tap_pack_cadence_allows(measuredHz, packHz, lost);
    if (quantap_tap_grid_may_absorb(packOK, measuredHz) != 0) {
        return hunting != 0 ? quantapTapHuntPathSkip : quantapTapHuntPathPackAndVote;
    }
    const int mixOK = quantap_tap_pack_cadence_allows(measuredHz, mixHz, lost);
    if (quantap_tap_grid_may_absorb(mixOK, measuredHz) != 0) {
        return quantapTapHuntPathHuntVoteOnly;
    }
    if (quantap_grid_hunt_may_absorb(measuredHz, lost, mixHz, packHz) != 0) {
        return quantapTapHuntPathHuntVoteOnly;
    }
    return quantapTapHuntPathSkip;
}

int quantap_tap_hunt_off_rate_action(
    double packHz, double mixHz, double measuredHz, int lost) {
    switch (quantap_tap_hunt_grid_path(packHz, mixHz, measuredHz, lost)) {
    case quantapTapHuntPathPackAndVote:
        return quantapHuntOffRatePackSteady;
    case quantapTapHuntPathHuntVoteOnly:
        return quantapHuntOffRateHuntVoteOnly;
    default:
        return quantapHuntOffRateMuteDrop;
    }
}

int quantap_tap_hunt_should_pack(int path) {
    return path == quantapTapHuntPathPackAndVote ? 1 : 0;
}

int quantap_tap_hunt_should_reset_confirm(int previous, int next) {
    return (previous != next && next == quantapTapHuntPathHuntVoteOnly) ? 1 : 0;
}

int quantap_tap_hunt_sticky_modified(int path) {
    switch (path) {
    case quantapTapHuntPathPackAndVote:
    case quantapTapHuntPathHuntVoteOnly:
        return 1;
    default:
        return 0;
    }
}

int quantap_tap_hunt_should_clear_sticky_modified(int previous, int next) {
    return quantap_tap_hunt_should_reset_confirm(previous, next);
}

int quantap_tap_hunt_should_clear_sticky_modified_on_hunt_arm(void) {
    return 1;
}

int quantap_tap_hunt_shape_off_grid_counts_as_modified(
    int modified24, int floatPCMUnitDyadic) {
    return (modified24 != 0 && floatPCMUnitDyadic == 0) ? 1 : 0;
}

} // extern "C"
