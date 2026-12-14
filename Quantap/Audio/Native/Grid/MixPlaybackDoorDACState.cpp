#include "SharedBufferTryLock.hpp"
#include <memory>
#include "UnfairLock.hpp"
#include "MixPlaybackDoor.h"

#include "AudioDeadlinePolicy.h"
#include "EgressRateDoor.h"
#include "GridHuntListen.h"

#include <atomic>
#include <cstring>
#include <new>
#include <unordered_map>

namespace {

constexpr int c(bool v) { return v ? 1 : 0; }

void writeGatedOut(double* outRate, int* blocked, double rate, int blockedVal) {
    if (outRate) *outRate = rate;
    if (blocked) *blocked = blockedVal;
}

} // namespace

namespace {

quantap::support::UnfairLock gMu;
std::unordered_map<void*, QuantapDACState*> gByCtx;
std::unordered_map<QuantapDACState*, void*> gByState;

} // namespace

extern "C" {

void quantap_local_dac_dsp_off_gated_rate(
    double wantHz, int dspOn, double mixHz, double* outRate, int* outBlockedOversampled) {
    const double minR = quantap_pcm_min_rate();
    if (!(wantHz >= minR)) {
        writeGatedOut(outRate, outBlockedOversampled, wantHz, 0);
        return;
    }
    if (dspOn != 0 || isHuntRate(wantHz) != 0) {
        writeGatedOut(outRate, outBlockedOversampled, wantHz, 0);
        return;
    }
    const double mix = mixHz >= minR ? quantap_sanitized_rate(mixHz, minR) : 0.0;
    if (mix >= minR && isHuntRate(mix) != 0) {
        writeGatedOut(outRate, outBlockedOversampled, mix, 1);
        return;
    }
    writeGatedOut(outRate, outBlockedOversampled, wantHz, 1);
}

void quantap_local_dac_dsp_off_follow_pack_rate(
    double wantHz, double packHz, int dspOn, double* outRate, int* outFollowed) {
    const double minR = quantap_pcm_min_rate();
    if (!(wantHz >= minR) || dspOn != 0 || !(packHz >= minR) || isHuntRate(packHz) == 0 || isHuntRate(wantHz) != 0) {
        writeGatedOut(outRate, outFollowed, wantHz, 0);
        return;
    }
    writeGatedOut(outRate, outFollowed, quantap_sanitized_rate(packHz, minR), 1);
}

void quantap_local_dac_dsp_off_refuse_plan(
    int followed, int changes, int blockedOversampled, int* outMayEmit, int* outEmitBlockLine) {
    const int emit = (followed != 0 || changes != 0 || blockedOversampled != 0) ? 1 : 0;
    if (outMayEmit) *outMayEmit = emit;
    if (outEmitBlockLine) *outEmitBlockLine = (changes != 0 || blockedOversampled != 0) ? 1 : 0;
}

int quantap_idle_local_dac_arm_should_claim(int usesLocalDAC, int isExclusive, int isLive) {
    return (usesLocalDAC != 0 || isExclusive != 0 || isLive != 0) ? 1 : 0;
}

int quantap_idle_local_dac_arm_may_write_clock(int holdsUnproven) {
    return holdsUnproven == 0 ? 1 : 0;
}

int quantap_dsp_pipe_may_commit_prepare(uint64_t jobGeneration, uint64_t currentGeneration, int sessionDSPOn) {
    return c(sessionDSPOn == 0 && jobGeneration == currentGeneration);
}

int quantap_dsp_pipe_may_commit_on(uint64_t jobGeneration, uint64_t currentGeneration, int sessionDSPOn) {
    return c(sessionDSPOn != 0 && jobGeneration == currentGeneration);
}

int quantap_dsp_toggle_live_buffer_should_defer_shrink(int streaming, int togglingOff, int willRebuild) {
    return (streaming != 0 && togglingOff != 0 && willRebuild != 0) ? 1 : 0;
}

struct QuantapDACState {
    quantap::support::UnfairLock mWriter;
    quantapSharedBuffer::AtomicSeqlockSlot<QuantapDACStateFields> mSlot;
};

QuantapDACState* quantap_dac_state_create(void) {
    return std::unique_ptr<QuantapDACState>(new (std::nothrow) QuantapDACState()).release();
}

void quantap_dac_state_destroy(QuantapDACState* state) {
    quantap_dac_state_unbind_state(state);
    auto owned = std::unique_ptr<QuantapDACState>(state);
}

void quantap_dac_state_publish(QuantapDACState* state, const QuantapDACStateFields* fields) {
    if (state == nullptr || fields == nullptr) return;
    quantap::support::UnfairLockGuard lock(state->mWriter);
    state->mSlot.store(*fields);
}

void quantap_dac_state_read(QuantapDACState* state, QuantapDACStateFields* out) {
    if (state == nullptr || out == nullptr) return;
    while (!state->mSlot.load(*out)) {
        sched_yield();
    }
}

void quantap_dac_state_egress_sensors(
    QuantapDACState* state,
    double wantRate,
    int wantDepth,
    int wantChannels,
    int wantFloat,
    QuantapDACEgressSensors* out) {
    QuantapDACStateFields f{};
    quantap_dac_state_read(state, &f);
    const double minR = quantap_pcm_min_rate();
    *out = QuantapDACEgressSensors{};
    out->live = c(f.live != 0);
    out->exclusive = c(f.exclusive != 0);
    out->outputDeviceID = f.outputDeviceID;
    out->ringAtWant = c(f.live != 0 && f.ringRate >= minR && quantap_dacio_rates_match(f.ringRate, wantRate) != 0);
    out->renderingOK = c(
        f.live != 0 &&
        quantap_local_dac_format_matches(
            f.ringRate, f.ringDepth, f.ringChannels, f.ringFloat, wantRate, wantDepth, wantChannels, wantFloat) != 0);
    const int settled = c(f.programInFlight == 0);
    out->clientOK = c(settled != 0 && quantap_local_dac_rate_matches_pipe(f.clientRate, wantRate) != 0);
    out->physicalOK = c(settled != 0 && quantap_local_dac_rate_matches_pipe(f.physicalRate, wantRate) != 0);
}

void quantap_dac_state_bind_ctx(void* ctx, QuantapDACState* state) {
    if (ctx == nullptr || state == nullptr) {
        return;
    }
    quantap::support::UnfairLockGuard lock(gMu);
    if (auto it = gByCtx.find(ctx); it != gByCtx.end() && it->second != state) {
        gByState.erase(it->second);
    }
    if (auto it = gByState.find(state); it != gByState.end() && it->second != ctx) {
        gByCtx.erase(it->second);
    }
    gByCtx[ctx] = state;
    gByState[state] = ctx;
}

void quantap_dac_state_unbind_state(QuantapDACState* state) {
    if (state == nullptr) {
        return;
    }
    quantap::support::UnfairLockGuard lock(gMu);
    if (auto it = gByState.find(state); it != gByState.end()) {
        gByCtx.erase(it->second);
        gByState.erase(it);
    }
}

QuantapDACState* quantap_dac_state_for_ctx(void* ctx) {
    if (ctx == nullptr) {
        return nullptr;
    }
    quantap::support::UnfairLockGuard lock(gMu);
    auto it = gByCtx.find(ctx);
    return it == gByCtx.end() ? nullptr : it->second;
}

void quantap_dac_state_apply_local(
    QuantapDACState* state,
    int32_t op,
    int32_t i0,
    int32_t status,
    double rateHz,
    float gapRestoreGain) {
    if (state == nullptr) {
        return;
    }
    quantap::support::UnfairLockGuard lock(state->mWriter);
    QuantapDACStateFields fields{};
    quantap_dac_state_read(state, &fields);
    switch (op) {
    case quantapDACStateOpResetPrerollFields:
        fields.preRollMet = 0;
        fields.underrunStreak = 0;
        fields.gapFading = 0;
        fields.gapRestoreGain = 0;
        fields.gapFullFrames = 0;
        fields.gapDroppedAfterResumeFrames = 0;
        break;
    case quantapDACStateOpSetPreRollMet:
        fields.preRollMet = i0 != 0 ? 1 : 0;
        break;
    case quantapDACStateOpSetIntegerDecline:
        fields.integerDeclined = 1;
        fields.integerDeclineStatus = status;
        fields.integerDeclineRateHz = rateHz;
        break;
    case quantapDACStateOpClearIntegerDecline:
        fields.integerDeclined = 0;
        fields.integerDeclineStatus = 0;
        fields.integerDeclineRateHz = 0;
        break;
    case quantapDACStateOpSetGapFading:
        fields.gapFading = i0 != 0 ? 1 : 0;
        fields.gapRestoreGain = gapRestoreGain;
        break;
    default:
        return;
    }
    state->mSlot.store(fields);
}

} // extern "C"
