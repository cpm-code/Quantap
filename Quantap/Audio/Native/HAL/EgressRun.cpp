#include "EgressRateDoor.h"
#include "AudioDeadlinePolicy.h"
#include "GridSessionDoor.h"
#include "DACDeadline.h"
#include "HostPipeCommitCallbacks.h"
#include "HostPostLockInternal.hpp"
#include "SourceToSink.h"
#include "PCMRingDoor.h"
#include "SessionExecutionPlayPath.h"
#include "UPnPControlDoor.h"
#include "HALPressureDoor.h"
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
    session->holdsPipeReady = have != 0
                                  ? quantap_grid_session_holds_pipe_ready_usb(path.sessionHuntPhase, path.isStreaming)
                                  : 0;
    session->holdsUntilProven = have != 0
                                    ? quantap_grid_session_holds_egress_until_proven(path.sessionHuntPhase)
                                    : 0;
    session->offEpoch = offEpoch;
}

/// No local-DAC sensors: Source->Sink owns the device, so every local-DAC sensor reads as off.
void refresh(QuantapEgressSession* session) {
    session->sensorLive = 0;
    session->sensorExclusive = 0;
    session->sensorOutputDevice = 0;
    session->ioPhase = 0;
    session->ioPhaseTargetHz = 0;
    session->finalHz = 0;
    session->sensorRingAtWant = 0;
    session->sensorClientOK = 0;
    session->clockMatched = 0;
    session->sensorRenderingOK = 0;
    session->sensorPhysicalOK = 0;
}

} // namespace

int quantap_egress_host_op(void* ctx, QuantapEgressSession* session, int32_t op) {
    QuantapSessionExecutionPlayBindings path{};
    const int have = quantap_play_path_copy(&path);
    switch (op) {
    case quantapEgressHostLog: {
        if (quantap_host_session_bound(ctx) == 0) {
            return 0;
        }
        char buf[256];
        if (quantap_egress_format_session_log(session, buf, static_cast<int32_t>(sizeof(buf))) != 0) {
            hostPostLockLog(ctx, buf);
        }
        return 1;
    }
    case quantapEgressHostNoteFinal:
        return 1;
    case quantapEgressHostHold:
        (void)quantap_play_path_hold_downstream();
        if (have != 0) {
            if (auto* deadline = quantap_source_to_sink_deadline(); deadline != nullptr) {
                quantap_dac_deadline_set_egress_accepting(deadline, 0);
            }
        }
        return 1;
    case quantapEgressHostRefresh:
        if (have != 0) refresh(session);
        return 1;
    case quantapEgressHostHog:
        return 1;
    case quantapEgressHostGate:
        return quantap_host_session_bound(ctx) != 0 ? 1 : 0;
    case quantapEgressHostHint: {
        if (quantap_host_session_bound(ctx) == 0 || session == nullptr) {
            return 0;
        }
        if (have != 0 && path.dmrRenderer != nullptr) {
            auto* dmr = static_cast<QuantapDMRRenderer*>(path.dmrRenderer);
            quantap_dmr_renderer_set_format_hint(
                dmr, session->playHz, session->playBits, session->playChannels);
            quantap_dmr_renderer_set_output_device(dmr, session->device);
        }
        return 1;
    }
    default:
        (void)ctx;
        return 0;
    }
}

void quantap_egress_run(void* ctx, int reason, double hz, int bits, int channels, uint64_t offEpoch) {
    if (ctx == nullptr || !(hz >= quantap_pcm_min_rate())) return;
    const HostFlowScope hostFlow(ctx);
    QuantapEgressSession session{};
    fillSession(&session, reason, hz, bits, channels, offEpoch);
    quantap_host_sample(ctx, quantapHostSampleEgress, &session);
    quantap_egress_drive(ctx, &session);
}

void quantap_egress_run_presampled(void* ctx, int reason, double hz, int bits, int channels, uint64_t offEpoch) {
    if (ctx == nullptr || !(hz >= quantap_pcm_min_rate())) return;
    QuantapEgressSession session{};
    fillSession(&session, reason, hz, bits, channels, offEpoch);
    for (;;) {
        const int32_t op = quantap_egress_session_step(&session);
        if (op == quantapEgressHostDone) return;
        if (quantap_egress_host_op(ctx, &session, op) == 0) quantap_host_perform(ctx, op);
    }
}

void quantap_egress_drive(void* ctx, QuantapEgressSession* session) {
    if (ctx == nullptr || session == nullptr) return;
    for (;;) {
        const int32_t op = quantap_egress_session_step(session);
        if (op == quantapEgressHostDone) {
            quantap_host_sample(ctx, quantapHostSampleEgress, session);
            return;
        }
        if (quantap_egress_host_op(ctx, session, op) == 0) quantap_host_perform(ctx, op);
    }
}

void quantap_egress_flow(void* ctx) {
    if (ctx == nullptr) {
        return;
    }
    const HostFlowScope hostFlow(ctx);
    QuantapEgressSession session = {};
    quantap_host_sample(ctx, quantapHostSampleEgress, &session);
    quantap_egress_drive(ctx, &session);
}

namespace {

// Pressure floors differ from DSPLoopPressureDoor, so this stays a separate table.
constexpr double kUsageFloor = 0.55;
constexpr uint64_t kQuietCallbacks = 16;
constexpr int kTapOverloadCount = 2;
constexpr double kOverloadWindow = 2.0;

constexpr double kFireAt = 0.70;
constexpr double kClearAt = 0.45;
constexpr uint64_t kMinCallbacks = 16;
constexpr double kColdStartCap = 0.35;
constexpr double kEmaKeep = 0.85;
constexpr double kEmaBlend = 0.15;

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

double quantap_hal_io_load_warn_fire_at(void) { return kFireAt; }

double quantap_hal_io_load_warn_clear_at(void) { return kClearAt; }

uint64_t quantap_hal_io_load_warn_min_callbacks(void) { return kMinCallbacks; }

double quantap_hal_io_load_warn_cold_start_cap(void) { return kColdStartCap; }

double quantap_hal_io_load_warn_ema_keep(void) { return kEmaKeep; }

double quantap_hal_io_load_warn_ema_blend(void) { return kEmaBlend; }

double quantap_hal_io_load_warn_next_ema(double previous, double sample) {
    if (previous == 0) return std::min(sample, kColdStartCap);
    return previous * kEmaKeep + sample * kEmaBlend;
}

void quantap_hal_io_load_warn_next_state(
    double usageEMA,
    uint64_t callbacks,
    int warned,
    int* out_fire,
    int* out_warned) {
    int w = warned != 0 ? 1 : 0;
    if (usageEMA < kClearAt) w = 0;
    const int fire =
        (usageEMA >= kFireAt && w == 0 && callbacks >= kMinCallbacks) ? 1 : 0;
    if (fire) w = 1;
    if (out_fire) *out_fire = fire;
    if (out_warned) *out_warned = w;
}

double quantap_hal_io_budget_sample_rate(double sampleRate) {
    return sampleRate >= quantap_pcm_min_rate() ? sampleRate : kPCMRate48000;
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

void quantap_hal_io_cycle_metrics(
    double totalNanoseconds,
    double budgetNanoseconds,
    double dtSeconds,
    double* outUsage,
    double* outAlpha) {
    const double denom = budgetNanoseconds > 1.0 ? budgetNanoseconds : 1.0;
    const double raw = totalNanoseconds / denom;
    if (outUsage) *outUsage = quantap_hal_io_usage_clamped(raw);
    if (outAlpha) *outAlpha = quantap_hal_stage_ema_alpha(dtSeconds);
}

uint64_t quantap_hal_rt_log_min_interval_ns(void) { return 750000000ull; }

int quantap_hal_rt_log_may_emit(uint64_t nowNs, uint64_t lastNs) {
    if (lastNs == 0) return 1;
    return (nowNs - lastNs) >= quantap_hal_rt_log_min_interval_ns() ? 1 : 0;
}

} // extern "C"
