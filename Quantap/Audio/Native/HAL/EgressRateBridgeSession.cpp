#include "EgressRateBridge.h"
#include "AudioDeadlinePolicy.h"
#include "MixPlaybackBridge.h"
#include <cstdio>
#include <cmath>

namespace {

const char* egressReasonName(int reason) {
    switch (reason) {
    case quantapEgressReasonPipeReadyOff:
        return "pipeReadyOff";
    case quantapEgressReasonPipeReadyOn:
        return "pipeReadyOn";
    case quantapEgressReasonVolumeWire:
        return "volumeWire";
    case quantapEgressReasonReadyOutput:
        return "readyOutput";
    case quantapEgressReasonHuntPlay:
        return "huntPlay";
    case quantapEgressReasonColdStart:
        return "coldStart";
    default:
        return "egress";
    }
}

const char* egressForceWhy(int reason) {
    switch (reason) {
    case quantapEgressForceReasonClient:
        return "client cleared/mismatched (DSP-off adopt)";
    case quantapEgressForceReasonRendering:
        return "not rendering want (AUHAL live/ring)";
    case quantapEgressForceReasonPhysical:
        return "physical clock miss at want";
    default:
        return "";
    }
}

} // namespace

extern "C" {

void quantap_egress_format_snap_line(
    double wantHz,
    int wantBits,
    int wantChannels,
    double wroteHz,
    int wroteBits,
    int wroteChannels,
    int reasonCode,
    char* buf,
    int32_t cap) {
    if (buf == nullptr || cap <= 0) return;
    const char* reason = egressReasonName(reasonCode);
    if (quantap_egress_snap_is_coalesce(wroteHz, wantHz) != 0) {
        std::snprintf(
            buf,
            std::size_t(cap),
            "EgressClock %s coalesce Mix %.0f/%d/ch%d → Mix×L %.0f/%d/ch%d",
            reason,
            wantHz,
            wantBits,
            wantChannels,
            wroteHz,
            wroteBits,
            wroteChannels);
        return;
    }
    std::snprintf(
        buf,
        std::size_t(cap),
        "EgressClock %s reject Mix %.0f/%d/ch%d → Mix %.0f/%d/ch%d",
        reason,
        wantHz,
        wantBits,
        wantChannels,
        wroteHz,
        wroteBits,
        wroteChannels);
}

void quantap_egress_format_commit_line(
    double rateHz, int reasonCode, int silent, char* buf, int32_t cap) {
    if (buf == nullptr || cap <= 0) return;
    std::snprintf(
        buf,
        std::size_t(cap),
        "EgressClock request R=%.0f reason=%s silent=%d",
        rateHz,
        egressReasonName(reasonCode),
        silent);
}

int32_t quantap_egress_format_session_log(
    const QuantapEgressSession* session, char* buf, int32_t cap) {
    if (buf == nullptr || cap <= 0) return 0;
    buf[0] = '\0';
    if (session == nullptr) return 0;
    const auto capSize = static_cast<std::size_t>(cap);
    switch (session->logKind) {
    case quantapEgressLogSnap:
        quantap_egress_format_snap_line(
            session->wantHz,
            session->wantBits,
            session->wantChannels,
            session->playHz,
            session->playBits,
            session->playChannels,
            session->reason,
            buf,
            cap);
        break;
    case quantapEgressLogCommit:
        quantap_egress_format_commit_line(
            session->playHz, session->reason, session->logSilent != 0 ? 1 : 0, buf, cap);
        break;
    case quantapEgressLogPipeReadyOffHold:
        std::snprintf(
            buf, capSize, "pipeReadyOff hunt hold — no USB program candidate=%.0f", session->playHz);
        break;
    case quantapEgressLogPipeReadyOnHold:
        std::snprintf(
            buf, capSize, "pipeReadyOn hunt hold — no USB program candidate=%.0f", session->playHz);
        break;
    case quantapEgressLogVolumeWireHold:
        std::snprintf(buf, capSize, "volumeWire hunt hold — no USB program");
        break;
    case quantapEgressLogReadyOutputHold:
        std::snprintf(
            buf, capSize, "readyOutput hunt hold — no USB program candidate=%.0f", session->playHz);
        break;
    case quantapEgressLogReasonHold:
        std::snprintf(
            buf, capSize, "%s hold — no USB program", egressReasonName(session->reason));
        break;
    case quantapEgressLogForce:
        std::snprintf(
            buf,
            capSize,
            "DACIOPhase force egress R=%.0f — %s",
            session->playHz,
            egressForceWhy(session->forceReason));
        break;
    case quantapEgressLogCoalesce:
        if (session->coalescePendingOS != 0) {
            std::snprintf(
                buf,
                capSize,
                "DACIOPhase skip Mix R=%.0f — dest Mix×L final=%.0f",
                session->playHz,
                session->finalHz);
        } else {
            std::snprintf(
                buf, capSize, "DACIOPhase coalesce egress R=%.0f (skip USB+AUHAL)", session->playHz);
        }
        break;
    default:
        return 0;
    }
    return buf[0] != '\0' ? 1 : 0;
}

} // extern "C"

extern "C" {

void quantap_egress_resolve(
    double wantHz,
    int bitDepth,
    int channels,
    double mixHz,
    int dspOn,
    int multiplier,
    double* outHz,
    int* outBitDepth,
    int* outChannels,
    int* outSnapped) {
    if (!liveRate(wantHz)) {
        writeResolve(
            wantHz, bitDepth, channels, 0, outHz, outBitDepth, outChannels, outSnapped);
        return;
    }
    if (dspOn != 0) {
        const int L = multiplier < 1 ? 1 : multiplier;
        const double mix =
            liveRate(mixHz) ? quantap_sanitized_rate(mixHz, mixHz) : 0.0;
        if (L > 1 && liveRate(mix) && ratesMatch(wantHz, mix)) {
            const double os = quantap_sanitized_rate(mix * static_cast<double>(L), mix);
            if (quantap_hal_rate_matches(os, wantHz) == 0) {
                writeResolve(
                    os,
                    clampBitDepth(bitDepth),
                    clampChannels(channels),
                    1,
                    outHz,
                    outBitDepth,
                    outChannels,
                    outSnapped);
                return;
            }
        }
        writeResolve(
            wantHz, bitDepth, channels, 0, outHz, outBitDepth, outChannels, outSnapped);
        return;
    }
    if (isHuntRate(wantHz)) {
        writeResolve(
            wantHz, bitDepth, channels, 0, outHz, outBitDepth, outChannels, outSnapped);
        return;
    }
    const double mix =
        liveRate(mixHz) ? quantap_sanitized_rate(mixHz, mixHz) : 0.0;
    if (!liveRate(mix) || !isHuntRate(mix)) {
        writeResolve(
            wantHz, bitDepth, channels, 0, outHz, outBitDepth, outChannels, outSnapped);
        return;
    }
    writeResolve(
        mix,
        clampBitDepth(bitDepth),
        clampChannels(channels),
        1,
        outHz,
        outBitDepth,
        outChannels,
        outSnapped);
}

void quantap_egress_resolve_ready(
    double wantHz,
    int bitDepth,
    int channels,
    double readyR,
    double mixHz,
    int dspOn,
    int pipeReady,
    int multiplier,
    double* outHz,
    int* outBitDepth,
    int* outChannels,
    int* outSnapped) {
    if (pipeReady != 0 && liveRate(readyR)) {
        quantap_egress_resolve(
            readyR,
            clampBitDepth(bitDepth),
            clampChannels(channels),
            mixHz,
            dspOn,
            multiplier,
            outHz,
            outBitDepth,
            outChannels,
            outSnapped);
        return;
    }
    quantap_egress_resolve(
        wantHz,
        bitDepth,
        channels,
        mixHz,
        dspOn,
        multiplier,
        outHz,
        outBitDepth,
        outChannels,
        outSnapped);
}

int quantap_egress_ready_output_action(
    int isLocalDACMode, int ioLive, int isExclusive) {
    if (isLocalDACMode != 0 && ioLive == 0 && isExclusive == 0) {
        return quantapReadyOutputIdleHint;
    }
    if (ioLive == 0 && isExclusive != 0) {
        return quantapReadyOutputPlayForce;
    }
    return quantapReadyOutputPlaySoft;
}

int quantap_dacio_after_mute_stop(void) { return quantapDACIOPhaseReopening; }

void quantap_dacio_after_clock_program_began(
    double wantHz, int* outPhase, double* outTargetHz) {
    if (outPhase) *outPhase = quantapDACIOPhaseSettling;
    if (outTargetHz) *outTargetHz = wantHz;
}

void quantap_dacio_after_settled(
    double rateHz, int* outPhase, double* outTargetHz) {
    if (outPhase) *outPhase = quantapDACIOPhaseReady;
    if (outTargetHz) *outTargetHz = liveRate(rateHz) ? rateHz : 0.0;
}

void quantap_dacio_after_physical_settle(
    double wantHz, double physicalHz, int hasPhysical,
    int* outPhase, double* outTargetHz) {
    if (hasPhysical != 0 && ratesMatch(physicalHz, wantHz)) {
        quantap_dacio_after_settled(wantHz, outPhase, outTargetHz);
        return;
    }
    quantap_dacio_after_clock_program_began(wantHz, outPhase, outTargetHz);
}

void quantap_dacio_after_downstream_lost(int* outPhase, double* outTargetHz) {
    if (outPhase) *outPhase = quantapDACIOPhaseReady;
    if (outTargetHz) *outTargetHz = 0.0;
}

int quantap_dacio_should_fade_out_before_silent_hold(
    int egressAccepting, float gain) {
    return on(egressAccepting != 0 && gain > 0.0005f);
}

int quantap_egress_snap_is_coalesce(double wroteHz, double wantHz) {
    return (wroteHz > wantHz + 0.5) ? 1 : 0;
}

} // extern "C"
