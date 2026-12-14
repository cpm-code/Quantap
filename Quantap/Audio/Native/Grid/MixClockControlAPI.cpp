#include "ControlPrivate.hpp"
#include "ControlLoop.hpp"
#include "MixClockControl.h"
#include "QuantapRTLog.h"
#include <atomic>
#include <cstring>
#include "MixClockWriteExecutionDoor.h"
#include "GridHuntMixExecutionDoor.h"
#include "SessionExecutionHostRunDoor.h"
#include "SessionExecutionPlayPath.h"
#include "AudioDeadlinePolicy.h"
#include "MixHALDoor.h"
#include "MixPlaybackDoor.h"
#include "PolicyTables.h"
#include <algorithm>
#include <vector>
#include "FixedText.hpp"
#include "UnfairLock.hpp"

struct QuantapTapPath;

void quantap_control_mix_clock_set_route(QuantapControl* loop, const QuantapMixClockRoute* route) {
    if (loop == nullptr || route == nullptr) return;
    loop->loop.mixClock().setRoute(*route);
}

void quantap_control_mix_clock_note_loopback_hz(QuantapControl* loop, double hz) {
    if (loop == nullptr) return;
    loop->loop.mixClock().noteLoopbackHz(hz);
}

double quantap_control_mix_clock_loopback_hz(QuantapControl* loop) {
    if (loop == nullptr) return 0;
    return loop->loop.mixClock().loopbackHz();
}

uint64_t quantap_control_mix_clock_mint_hunt_epoch(QuantapControl* loop) {
    if (loop == nullptr) return 0;
    return loop->loop.mixClock().mintHuntEpoch();
}

uint64_t quantap_control_mix_clock_hunt_epoch(QuantapControl* loop) {
    if (loop == nullptr) return 0;
    return loop->loop.mixClock().huntEpoch();
}

int32_t quantap_control_post_mix_clock_request(
    QuantapControl* loop,
    const QuantapControlMixClockRequestPayload* payload,
    uint64_t token) {
    if (loop == nullptr || payload == nullptr) return 0;
    QuantapControlCommand command{};
    command.kind = quantapControlCommandMixClockRequest;
    command.token = token;
    static_assert(sizeof(*payload) <= sizeof(command.payload), "mix-clock request fits");
    std::memcpy(command.payload, payload, sizeof(*payload));
    return loop->loop.post(command) ? 1 : 0;
}

int32_t quantap_control_post_mix_clock_bind_tap(
    QuantapControl* loop, uint64_t tapPath, uint64_t token) {
    if (loop == nullptr) return 0;
    QuantapControlCommand command{};
    command.kind = quantapControlCommandMixClockBindTap;
    command.token = token;
    auto* path = reinterpret_cast<QuantapTapPath*>(tapPath);
    std::memcpy(command.payload, &path, sizeof(QuantapTapPath*));
    return loop->loop.post(command) ? 1 : 0;
}

int32_t quantap_control_post_mix_clock_tap_native_hz(
    QuantapControl* loop, double hz, double guardHz, uint64_t token) {
    if (loop == nullptr) return 0;
    QuantapControlCommand command{};
    command.kind = quantapControlCommandMixClockTapNativeHz;
    command.token = token;
    struct Payload {
        double hz;
        double guardHz;
    } payload{hz, guardHz};
    static_assert(sizeof(payload) <= sizeof(command.payload), "tap-native fits");
    std::memcpy(command.payload, &payload, sizeof(payload));
    return loop->loop.post(command) ? 1 : 0;
}

int32_t quantap_control_post_mix_clock_reset_ledger(QuantapControl* loop, uint64_t token) {
    if (loop == nullptr) return 0;
    QuantapControlCommand command{};
    command.kind = quantapControlCommandMixClockResetLedger;
    command.token = token;
    return loop->loop.post(command) ? 1 : 0;
}

void pushMixClockNote(const char* text) {
    if (text == nullptr || text[0] == '\0') {
        return;
    }
    if (!quantap_rt_log_allows(quantapLogAmountGeneral)) {
        return;
    }
    QuantapRTLogRecord record = quantap_rt_log_record_zero();
    record.amount = (uint8_t)quantapLogAmountGeneral;
    record.kind = (uint8_t)quantapRTLogKindNote;
    record.component = (uint32_t)quantapLogComponentMixClock;
    quantap_rt_log_record_set_text(&record, text);
    (void)quantap_rt_log_push(&record);
}

namespace {

void push(QuantapMixClockWriteExecutionPlan* plan, int op) {
    if (plan == nullptr || plan->count >= quantapMixClockWriteExecMaxOps) {
        return;
    }
    plan->ops[plan->count++] = op;
}

} // namespace

extern "C" {

void quantap_write_mix_clock_execution_plan(
    int authorityCode,
    QuantapMixClockWriteExecutionPlan* outPlan) {
    std::memset(outPlan, 0, sizeof(*outPlan));
    const int maySet = quantap_mix_clock_authority_may_set(authorityCode);
    outPlan->maySetAuthority = maySet;
    push(outPlan, quantapMixClockWriteOpWriteMixClock);
}

void quantap_write_mix_clock_execution_plan_for_playback(
    int authorityCode,
    QuantapMixClockWriteExecutionPlan* outPlan) {
    if (outPlan == nullptr) {
        return;
    }
    quantap_write_mix_clock_execution_plan(
        authorityCode, outPlan);
}

void quantap_mix_clock_write_execution_plan_push_finish_case(void) {
}

int quantap_mix_clock_log_due(
    QuantapMixClockLogState* state,
    int maySetAuthority,
    int didSet,
    double want,
    double mix,
    int authorityCode) {
    const int interesting = (maySetAuthority != 0 || didSet != 0 || quantap_hal_rate_matches(want, state->lastWant) == 0 || quantap_hal_rate_matches(mix, state->lastMix) == 0 || authorityCode != state->lastAuthority || (didSet != 0) != (state->lastDidSet != 0))
                                ? 1
                                : 0;
    if (interesting == 0) return 0;
    state->lastWant = want;
    state->lastMix = mix;
    state->lastAuthority = authorityCode;
    state->lastDidSet = didSet != 0 ? 1 : 0;
    return 1;
}

void quantap_mix_nominal_write_plan(
    int hasCurrent,
    double currentRate,
    double requested,
    const double* available,
    int availableCount,
    QuantapMixNominalWritePlan* outPlan) {
    std::memset(outPlan, 0, sizeof(*outPlan));
    outPlan->requested = requested;
    const double target = quantap_stream_cap_rate(requested, available, availableCount);
    outPlan->target = target;
    if (hasCurrent != 0 && quantap_hal_rate_matches(currentRate, target) != 0) {
        outPlan->kind = quantapMixNominalWriteAlreadyMatches;
        return;
    }
    if (available != nullptr && availableCount > 0 && quantap_hal_rate_matches(target, requested) == 0) {
        outPlan->kind = quantapMixNominalWriteRefusedUnavailable;
        return;
    }
    outPlan->kind = quantapMixNominalWriteWrite;
}

void quantap_mix_clock_follow_publish(QuantapMixClockFollowState* state, int followsMusic) {
    __atomic_store_n(&state->followsMusic, followsMusic != 0 ? 1 : 0, __ATOMIC_RELEASE);
}

int quantap_mix_clock_follow_reads(const QuantapMixClockFollowState* state) {
    return __atomic_load_n(&state->followsMusic, __ATOMIC_ACQUIRE) != 0 ? 1 : 0;
}

} // extern "C"

namespace {
std::vector<QuantapMixClockFollowState*> gFollowStack;
QuantapMixClockFollowState* gFollowBound = nullptr;
quantap::support::UnfairLock gFollowMu;
} // namespace

extern "C" {

void quantap_mix_clock_follow_bind(QuantapMixClockFollowState* state) {
    quantap::support::UnfairLockGuard lock(gFollowMu);
    if (state == nullptr) {
        gFollowStack.clear();
        gFollowBound = nullptr;
        return;
    }
    gFollowStack.erase(std::remove(gFollowStack.begin(), gFollowStack.end(), state), gFollowStack.end());
    gFollowStack.push_back(state);
    gFollowBound = state;
}

void quantap_mix_clock_follow_unbind(QuantapMixClockFollowState* state) {
    quantap::support::UnfairLockGuard lock(gFollowMu);
    if (state == nullptr) {
        return;
    }
    gFollowStack.erase(std::remove(gFollowStack.begin(), gFollowStack.end(), state), gFollowStack.end());
    gFollowBound = gFollowStack.empty() ? nullptr : gFollowStack.back();
}

int quantap_mix_clock_follow_bound_reads(void) {
    quantap::support::UnfairLockGuard lock(gFollowMu);
    if (gFollowBound == nullptr) {
        return 1;
    }
    return quantap_mix_clock_follow_reads(gFollowBound);
}

} // extern "C"
