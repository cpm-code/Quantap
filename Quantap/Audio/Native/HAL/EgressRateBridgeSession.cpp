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

int quantap_egress_forces_program_when_ring_miss(int ringAtWant) {
    return ringAtWant != 0 ? 0 : 1;
}

int quantap_egress_pending_os_final(double wantHz, double mixHz, double finalHz) {
    if (!liveRate(finalHz) || !liveRate(mixHz)) return 0;
    if (!ratesMatch(wantHz, mixHz)) return 0;
    if (ratesMatch(finalHz, mixHz)) return 0;
    return 1;
}

int quantap_egress_may_program_egress_session(
    int ringAtWant,
    int phase,
    double targetHz,
    double wantHz,
    int clockMatched,
    int clientRateMatched,
    int downstream,
    double mixHz,
    double finalHz) {
    if (quantap_egress_forces_program_when_ring_miss(ringAtWant) != 0) return 1;
    return quantap_dacio_may_program_egress(
        phase,
        targetHz,
        wantHz,
        clockMatched,
        clientRateMatched,
        downstream,
        mixHz,
        finalHz);
}

int quantap_egress_session_play_when_may_program_denied(
    double wantHz,
    double mixHz,
    double finalHz,
    int clientOk,
    int renderingOk,
    int physicalOk,
    int* outCoalesceKind,
    int* outForceReason) {
    if (quantap_egress_pending_os_final(wantHz, mixHz, finalHz) != 0) {
        if (outCoalesceKind) *outCoalesceKind = quantapEgressCoalescePendingOS;
        if (outForceReason) *outForceReason = quantapEgressForceReasonNone;
        return quantapEgressSessionCoalesce;
    }
    if (clientOk == 0) {
        if (outForceReason) *outForceReason = quantapEgressForceReasonClient;
        return quantapEgressSessionPlay;
    }
    if (renderingOk == 0) {
        if (outForceReason) *outForceReason = quantapEgressForceReasonRendering;
        return quantapEgressSessionPlay;
    }
    if (physicalOk == 0) {
        if (outForceReason) *outForceReason = quantapEgressForceReasonPhysical;
        return quantapEgressSessionPlay;
    }
    if (outCoalesceKind) *outCoalesceKind = quantapEgressCoalesceOwnedR;
    if (outForceReason) *outForceReason = quantapEgressForceReasonNone;
    return quantapEgressSessionCoalesce;
}

void quantap_egress_session_play_or_coalesce(
    int ringAtWant,
    int phase,
    double targetHz,
    double wantHz,
    int clockMatched,
    int clientRateMatched,
    int downstream,
    double mixHz,
    double finalHz,
    int clientOk,
    int renderingOk,
    int physicalOk,
    int* outShouldPlay,
    int* outCoalescePendingOS,
    int* outForceReason) {
    const int may = quantap_egress_may_program_egress_session(
        ringAtWant,
        phase,
        targetHz,
        wantHz,
        clockMatched,
        clientRateMatched,
        downstream,
        mixHz,
        finalHz);
    if (may != 0) {
        if (outShouldPlay) *outShouldPlay = 1;
        if (outCoalescePendingOS) *outCoalescePendingOS = 0;
        if (outForceReason) {
            if (quantap_egress_forces_program_when_ring_miss(ringAtWant) != 0) {
                *outForceReason = quantapEgressForceReasonNone;
            } else if (clientOk == 0) {
                *outForceReason = quantapEgressForceReasonClient;
            } else {
                *outForceReason = quantapEgressForceReasonNone;
            }
        }
        return;
    }
    int coalesceKind = quantapEgressCoalesceOwnedR;
    int forceReason = quantapEgressForceReasonNone;
    const int action = quantap_egress_session_play_when_may_program_denied(
        wantHz,
        mixHz,
        finalHz,
        clientOk,
        renderingOk,
        physicalOk,
        &coalesceKind,
        &forceReason);
    if (outShouldPlay) {
        *outShouldPlay = action == quantapEgressSessionPlay ? 1 : 0;
    }
    if (outCoalescePendingOS) {
        *outCoalescePendingOS =
            action == quantapEgressSessionCoalesce && coalesceKind == quantapEgressCoalescePendingOS
                ? 1
                : 0;
    }
    if (outForceReason) *outForceReason = forceReason;
}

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

int quantap_egress_want_already_matches_resolve(
    double wantHz,
    double mixHz,
    int dspOn,
    int multiplier,
    int followed,
    double gatedRate,
    int gatedBlocked,
    int clockDecision) {
    if (liveRate(wantHz)) {
        double resolved = 0.0;
        int bitDepth = 24;
        int channels = 2;
        int snapped = 0;
        quantap_egress_resolve(wantHz, 24, 2, mixHz, dspOn, multiplier, &resolved, &bitDepth, &channels, &snapped);
        if (quantap_hal_rate_matches(wantHz, resolved) == 0) return 0;
    }
    if (clockDecision != quantapDACClockProgram) return 1;
    if (followed != 0) return 0;
    if (quantap_hal_rate_matches(gatedRate, wantHz) == 0) return 0;
    if (gatedBlocked != 0) return 0;
    return 1;
}

int quantap_egress_must_forbid_cold_start(
    int ownsLockRate, double finalEgressHz, double playHz) {
    if (ownsLockRate == 0 || !liveRate(finalEgressHz) || !liveRate(playHz)) {
        return 0;
    }
    return on(quantap_hal_rate_matches(finalEgressHz, playHz) != 0);
}

int quantap_dacio_rates_match(double a, double b) { return ratesMatch(a, b); }

int quantap_dacio_already_settled(double targetHz, double wantHz, int downstream) {
    if (downstream != quantapDACDownstreamPresent || !liveRate(wantHz)) return 0;
    return ratesMatch(targetHz, wantHz);
}

int quantap_dacio_should_park_silent_keep_auhal(
    int phase, double targetHz, int downstream, int hasUnit) {
    if (hasUnit == 0 || phase != quantapDACIOPhaseReady) return 0;
    return quantap_dacio_already_settled(targetHz, targetHz, downstream);
}

int quantap_dacio_should_skip_mix_pending_final(
    double wantHz, double mixHz, double finalHz) {
    if (!liveRate(finalHz) || !liveRate(wantHz) || !liveRate(mixHz)) return 0;
    if (!ratesMatch(wantHz, mixHz)) return 0;
    if (ratesMatch(finalHz, mixHz)) return 0;
    return on(!ratesMatch(wantHz, finalHz));
}

int quantap_dacio_clock_decision(
    int phase,
    double targetHz,
    double wantHz,
    int alreadyMatched,
    int downstream,
    double mixHz,
    double finalHz) {
    if (!liveRate(wantHz)) return quantapDACClockSkipReadyMatched;
    if (quantap_dacio_should_skip_mix_pending_final(
            wantHz, mixHz, finalHz) != 0) {
        return quantapDACClockSkipMixPendingFinal;
    }
    if (downstream == quantapDACDownstreamAbsent) {
        return alreadyMatched != 0 ? quantapDACClockSkipReadyMatched
                                   : quantapDACClockProgram;
    }
    if (quantap_dacio_already_settled(targetHz, wantHz, downstream) != 0) {
        return phase == quantapDACIOPhaseSettling
                   ? quantapDACClockSkipSettlingSame
                   : quantapDACClockSkipReadyMatched;
    }
    if (alreadyMatched != 0) {
        if (phase == quantapDACIOPhaseSettling && ratesMatch(targetHz, wantHz)) {
            return quantapDACClockSkipSettlingSame;
        }
        return quantapDACClockSkipReadyMatched;
    }
    if (phase == quantapDACIOPhaseSettling && ratesMatch(targetHz, wantHz)) {
        return quantapDACClockSkipSettlingSame;
    }
    return quantapDACClockProgram;
}

int quantap_dacio_may_restart_auhal(
    int phase,
    double targetHz,
    double wantHz,
    int clientRateMatched,
    int clockMatched,
    int downstream,
    double mixHz,
    double finalHz) {
    if (quantap_dacio_should_skip_mix_pending_final(
            wantHz, mixHz, finalHz) != 0) {
        return 0;
    }
    if (downstream != quantapDACDownstreamPresent) return 1;
    if (!liveRate(wantHz)) return 0;
    if (quantap_dacio_already_settled(targetHz, wantHz, downstream) != 0) {
        if (phase == quantapDACIOPhaseSettling) return 0;
        return on(clockMatched == 0 || clientRateMatched == 0);
    }
    if (phase == quantapDACIOPhaseReopening || phase == quantapDACIOPhaseSettling) {
        return 1;
    }
    if (clockMatched != 0 && clientRateMatched != 0) return 0;
    return 1;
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

int quantap_dacio_should_mute_fade_on_pipe_adopt(
    int rateOwned, int digitallySilent) {
    return on(rateOwned == 0 || digitallySilent != 0);
}

int quantap_dacio_should_fade_out_before_silent_hold(
    int egressAccepting, float gain) {
    return on(egressAccepting != 0 && gain > 0.0005f);
}

int quantap_dacio_may_program_egress(
    int phase,
    double targetHz,
    double wantHz,
    int clockMatched,
    int clientRateMatched,
    int downstream,
    double mixHz,
    double finalHz) {
    if (!liveRate(wantHz)) return 0;
    if (quantap_dacio_should_skip_mix_pending_final(
            wantHz, mixHz, finalHz) != 0) {
        return 0;
    }
    if (downstream == quantapDACDownstreamAbsent) return 1;
    if (clockMatched != 0 && clientRateMatched != 0) return 0;
    if (quantap_dacio_already_settled(targetHz, wantHz, downstream) != 0) {
        if (phase == quantapDACIOPhaseSettling) return 0;
        return on(clockMatched == 0 || clientRateMatched == 0);
    }
    if (phase == quantapDACIOPhaseSettling || phase == quantapDACIOPhaseReopening) {
        if (!liveRate(targetHz)) {
            return on(phase == quantapDACIOPhaseReopening);
        }
        if (ratesMatch(targetHz, wantHz)) return 0;
    }
    if (phase == quantapDACIOPhaseReady && ratesMatch(targetHz, wantHz) && clockMatched != 0) {
        return on(clientRateMatched == 0);
    }
    return 1;
}

int quantap_egress_snap_is_coalesce(double wroteHz, double wantHz) {
    return (wroteHz > wantHz + 0.5) ? 1 : 0;
}

} // extern "C"
