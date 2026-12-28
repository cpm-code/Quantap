#include "EgressRateBridge.h"
#include "AudioDeadlinePolicy.h"
#include "GridSessionBridge.h"
#include "DACDeadline.h"
#include "HostPipeCommitCallbacks.h"
#include "HostPostLockInternal.hpp"
#include "PipeModeBridge.h"
#include "SourceToSink.h"
#include "FilePlaybackBridge.h"
#include "PCMRingBridge.h"
#include "SessionExecutionPlayPath.h"
#include "UPnPControlBridge.h"
#include "HALPressureBridge.h"
#include <algorithm>
#include <cmath>
#include "AudioDeadlineShared.h"

namespace {

void fillSession(QuantapEgressSession* session, int reason, double hz, int bits, int channels, uint64_t offEpoch) {
    *session = {};
    QuantapSessionExecutionPlayBindings path{};
    const int have = quantap_play_path_copy(&path);
    const double minRate = quantap_pcm_min_rate();
    double mix = 0;
    if (have != 0 && path.lockedHz >= minRate) mix = path.lockedHz;
    if (!(mix >= minRate) && have != 0 && path.packRing != nullptr) {
        mix = quantap_pcm_ring_load_format(path.packRing).sampleRate;
    }
    session->reason = reason;
    session->staySilent = quantap_egress_clock_stays_silent(reason);
    session->clockOnly = quantap_egress_clock_clock_only(reason);
    session->wantHz = hz;
    session->wantBits = bits > 0 ? bits : 24;
    session->wantChannels = channels > 0 ? channels : 2;
    session->mixHz = mix;
    session->dspOn = have != 0 ? path.dspUpsampling : 0;
    session->multiplier = 1;
    const bool isMusicTap = quantap_source_to_sink_upstream_source() == quantapUpstreamSourceMusicTap;
    session->holdsPipeReady = (have != 0 && isMusicTap)
                                  ? quantap_grid_session_holds_pipe_ready_usb(path.sessionHuntPhase, path.isStreaming)
                                  : 0;
    session->holdsUntilProven = (have != 0 && isMusicTap)
                                    ? quantap_grid_session_holds_egress_until_proven(path.sessionHuntPhase)
                                    : 0;
    session->offEpoch = offEpoch;
}

void logEgress(void* ctx, const QuantapEgressSession* session) {
    if (quantap_host_session_bound(ctx) == 0) return;
    char buf[256];
    if (quantap_egress_format_session_log(session, buf, static_cast<int32_t>(sizeof(buf))) != 0) {
        hostPostLockLog(ctx, buf);
    }
}

void holdDownstream(int have) {
    (void)quantap_play_path_hold_downstream();
    if (have != 0) {
        if (auto* deadline = quantap_source_to_sink_copy_deadline(); deadline != nullptr) {
            quantap_dac_deadline_set_egress_accepting(deadline, 0);
            quantap_dac_deadline_release(deadline);
        }
    }
}

void applyDMRHint(
    void* ctx,
    const QuantapEgressSession* session,
    int have,
    const QuantapSessionExecutionPlayBindings& path) {
    if (quantap_host_session_bound(ctx) == 0 || session == nullptr || have == 0 || path.dmrRenderer == nullptr) return;
    auto* dmr = static_cast<QuantapDMRRenderer*>(path.dmrRenderer);
    quantap_dmr_renderer_set_format_hint(dmr, session->playHz, session->playBits, session->playChannels);
    quantap_dmr_renderer_set_output_device(dmr, session->device);
}

void runEgressDirect(void* ctx, QuantapEgressSession* session, bool resampleAtEnd) {
    QuantapSessionExecutionPlayBindings path{};
    const int have = quantap_play_path_copy(&path);
    const int mayUSB = quantap_pipe_mode_may_program_pipe_ready_usb(session->holdsPipeReady);
    const int mayProven = quantap_pipe_mode_may_program_pipe_ready_usb(session->holdsUntilProven);
    if (session->clockOnly != 0 && mayUSB == 0) {
        session->logKind = quantapEgressLogVolumeWireHold;
        logEgress(ctx, session);
    } else {
        quantap_egress_resolve_ready(
            session->wantHz, session->wantBits, session->wantChannels,
            session->readyR, session->mixHz, session->dspOn, session->pipeReady, session->multiplier,
            &session->playHz, &session->playBits, &session->playChannels, &session->snapped);
        if (session->snapped != 0) {
            session->logKind = quantapEgressLogSnap;
            logEgress(ctx, session);
        }
        if (session->playHz >= quantap_pcm_min_rate() && (session->clockOnly == 0 || session->device != 0)) {
            session->logKind = quantapEgressLogCommit;
            session->logSilent = session->clockOnly != 0 ? 0 : session->staySilent;
            logEgress(ctx, session);
            if (session->clockOnly != 0) {
                session->wireRetry = session->reason == quantapEgressReasonVolumeWire ? 1 : 0;
            } else {
                switch (session->reason) {
                case quantapEgressReasonPipeReadyOff:
                    if (mayUSB == 0) {
                        session->logKind = quantapEgressLogPipeReadyOffHold;
                        logEgress(ctx, session);
                    } else if (session->gateOpen == 0) {
                        holdDownstream(have);
                    }
                    break;
                case quantapEgressReasonPipeReadyOn:
                    if (mayUSB == 0) {
                        session->logKind = quantapEgressLogPipeReadyOnHold;
                        logEgress(ctx, session);
                    } else if (session->monitorLive != 0 && session->gateOpen == 0) {
                        holdDownstream(have);
                    }
                    break;
                case quantapEgressReasonVolumeWire:
                    if (session->device != 0) {
                        if (mayUSB == 0) {
                            session->logKind = quantapEgressLogVolumeWireHold;
                            logEgress(ctx, session);
                        } else {
                            session->wireRetry = 1;
                        }
                    }
                    break;
                case quantapEgressReasonReadyOutput: {
                    const int live = session->monitorLive != 0 ? 1 : 0;
                    const int action = quantap_egress_ready_output_action(session->isLocalDACMode, live, 0);
                    if (action == quantapReadyOutputIdleHint) {
                        applyDMRHint(ctx, session, have, path);
                    } else if (mayUSB == 0) {
                        session->logKind = quantapEgressLogReadyOutputHold;
                        logEgress(ctx, session);
                    } else if ((action == quantapReadyOutputPlayForce || live != 0) && session->gateOpen == 0) {
                        holdDownstream(have);
                    }
                    break;
                }
                case quantapEgressReasonHuntPlay:
                case quantapEgressReasonColdStart:
                    if (mayProven == 0) {
                        session->logKind = quantapEgressLogReasonHold;
                        logEgress(ctx, session);
                    } else if (session->gateOpen == 0) {
                        holdDownstream(have);
                    }
                    break;
                default:
                    break;
                }
            }
        }
    }
    if (resampleAtEnd) {
        quantap_host_sample(ctx, quantapHostSampleEgress, session);
    }
}

} // namespace

void quantap_egress_run(void* ctx, int reason, double hz, int bits, int channels, uint64_t offEpoch) {
    if (ctx == nullptr || !(hz >= quantap_pcm_min_rate())) return;
    const HostFlowScope hostFlow(ctx);
    QuantapEgressSession session{};
    fillSession(&session, reason, hz, bits, channels, offEpoch);
    quantap_host_sample(ctx, quantapHostSampleEgress, &session);
    runEgressDirect(ctx, &session, true);
}

void quantap_egress_run_presampled(void* ctx, int reason, double hz, int bits, int channels, uint64_t offEpoch) {
    if (ctx == nullptr || !(hz >= quantap_pcm_min_rate())) return;
    QuantapEgressSession session{};
    fillSession(&session, reason, hz, bits, channels, offEpoch);
    runEgressDirect(ctx, &session, false);
}

void quantap_egress_flow(void* ctx) {
    if (ctx == nullptr) return;
    const HostFlowScope hostFlow(ctx);
    QuantapEgressSession session{};
    quantap_host_sample(ctx, quantapHostSampleEgress, &session);
    runEgressDirect(ctx, &session, true);
}

namespace {

// Pressure floors differ from DSPLoopPressureBridge, so this stays a separate table.
constexpr double kUsageFloor = 0.55;
constexpr uint64_t kQuietCallbacks = 16;
constexpr int kTapOverloadCount = 2;
constexpr double kOverloadWindow = 2.0;

} // namespace

extern "C" {

double quantap_hal_pressure_usage_floor(void) { return kUsageFloor; }

uint64_t quantap_hal_pressure_quiet_callbacks(void) { return kQuietCallbacks; }

int quantap_hal_pressure_tap_overload_count(void) { return kTapOverloadCount; }

double quantap_hal_pressure_overload_window(void) { return kOverloadWindow; }

int quantap_hal_pressure_is_pressed(
    double usage,
    uint64_t callbacks,
    int tapOverloads,
    int hasLastEventAge,
    double lastEventAge) {
    if (callbacks < kQuietCallbacks) return 0;
    if (usage >= kUsageFloor) return 1;
    if (tapOverloads < kTapOverloadCount) return 0;
    if (hasLastEventAge == 0) return 0;
    return lastEventAge < kOverloadWindow ? 1 : 0;
}

double quantap_hal_stage_ema_seconds(void) { return 2.0; }

double quantap_hal_io_usage_cap(void) { return 8.0; }

double quantap_hal_io_usage_clamped(double raw) {
    if (!std::isfinite(raw) || raw < 0.0) return 0.0;
    const double cap = quantap_hal_io_usage_cap();
    return raw > cap ? cap : raw;
}

double quantap_hal_stage_ema_alpha(double dt) {
    const double tau = quantap_hal_stage_ema_seconds();
    if (!std::isfinite(dt) || dt <= 0.0 || !(tau > 0.0)) return 1.0;
    const double a = dt / tau;
    return a < 1.0 ? a : 1.0;
}

void quantap_stage_ema_bank(
    double* values,
    const double* samples,
    int count,
    double dtSeconds,
    int* primed) {
    if (values == nullptr || samples == nullptr || primed == nullptr || count <= 0) return;
    if (*primed == 0) {
        for (int i = 0; i < count; ++i) values[i] = samples[i];
        *primed = 1;
        return;
    }
    const double alpha = quantap_hal_stage_ema_alpha(dtSeconds);
    const double keep = 1.0 - alpha;
    for (int i = 0; i < count; ++i) {
        values[i] = values[i] * keep + samples[i] * alpha;
    }
}

uint64_t quantap_hal_rt_log_min_interval_ns(void) { return 750000000ull; }

} // extern "C"
