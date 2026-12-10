#include "SessionOrchestrationState.h"

#include "GridSessionDoor.h"
#include "HardLeaveDoor.h"
#include "LockedState.hpp"

#include "PlayPathFacts.h"
#include "PipeModeDoor.h"
#include "SessionExecutionRunContext.h"
#include "TrackRateNotify.h"
#include "UnfairLock.hpp"
#include "QuantapRTLog.h"

#include <algorithm>
#include <vector>

namespace {

struct SessionOrchestrationStore {
    int32_t holdCause = 0;
    int32_t reclockPhase = 0;
    int32_t sessionPhase = quantapMixFollowSessionIdle;
    int32_t proveState = 0;
    int32_t proveKind = 0;
    int gaplessPreFence = 0;
    int scrubFreshWindow = 0;
    int scrubSeekPending = 0;
    int32_t scrubFreshConfirmBaseline = 0;
    int hasSourceOrigin = 0;
    int32_t sourceOrigin = 0;
    // Reserved at init so bind does not allocate while lock is held.
    std::vector<QuantapPipeSourceSnapshot*> pipeSourceStack;
    QuantapPipeSourceSnapshot* pipeSource = nullptr;
    QuantapHardLeaveState hardLeave{};

    SessionOrchestrationStore() { pipeSourceStack.reserve(32); }

    void resetFieldsLocked() {
        holdCause = 0;
        reclockPhase = 0;
        sessionPhase = quantapMixFollowSessionIdle;
        proveState = 0;
        proveKind = 0;
        gaplessPreFence = 0;
        scrubFreshWindow = 0;
        scrubSeekPending = 0;
        scrubFreshConfirmBaseline = 0;
        quantap_hard_leave_state_zero(&hardLeave);
        hasSourceOrigin = 0;
        sourceOrigin = 0;
    }
};

quantap::support::LockedState<SessionOrchestrationStore> gStore;

} // namespace

extern "C" {

void quantap_session_orch_reset(void) {
    gStore.mutate([](SessionOrchestrationStore& s) { s.resetFieldsLocked(); });
}

void quantap_session_orch_read_snapshot(QuantapSessionExecutionSnapshot* out) {
    if (out == nullptr) {
        return;
    }
    gStore.read([out](const SessionOrchestrationStore& s) {
        out->hasOrchestration = 1;
        out->holdCause = s.holdCause;
        out->reclockPhase = s.reclockPhase;
        out->sessionPhase = s.sessionPhase;
        out->hasSourceRateOrigin = s.hasSourceOrigin;
        out->sourceRateOrigin = s.hasSourceOrigin != 0 ? s.sourceOrigin : 0;
        out->proveState = s.proveState;
        out->proveKind = s.proveKind;
        QuantapPipeSourceSnapshot* pipe = s.pipeSource;
        const int32_t phase = pipe != nullptr ? quantap_pipe_source_snapshot_phase(pipe) : 0;
        out->huntPhase = phase;
        out->lockedHz = pipe != nullptr ? quantap_pipe_source_snapshot_locked_hz(pipe) : 0.0;
        out->ownsLockRate = quantap_grid_session_owns_lock_rate(phase);
    });
}

void quantap_session_orch_set_hold_cause(int32_t code) {
    const int32_t prev = gStore.mutate([code](SessionOrchestrationStore& s) {
        const int32_t old = s.holdCause;
        s.holdCause = code;
        return old;
    });
    if (prev != code) {
        quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentHunt, "play hold cause=%d", (int)code);
    }
}

int32_t quantap_session_orch_hold_cause(void) {
    return gStore.readField(&SessionOrchestrationStore::holdCause);
}

void quantap_session_orch_set_reclock_phase(int32_t code) {
    gStore.writeField(&SessionOrchestrationStore::reclockPhase, code);
}

int32_t quantap_session_orch_reclock_phase(void) {
    return gStore.readField(&SessionOrchestrationStore::reclockPhase);
}

void quantap_session_orch_set_session_phase(int32_t code) {
    gStore.writeField(&SessionOrchestrationStore::sessionPhase, code);
}

int32_t quantap_session_orch_session_phase(void) {
    return gStore.readField(&SessionOrchestrationStore::sessionPhase);
}

void quantap_session_orch_set_source_rate_origin(int has, int32_t code) {
    gStore.mutate([has, code](SessionOrchestrationStore& s) {
        s.hasSourceOrigin = has != 0 ? 1 : 0;
        s.sourceOrigin = has != 0 ? code : 0;
    });
}

int quantap_session_orch_source_rate_origin(int32_t* out_code) {
    return gStore.read([out_code](const SessionOrchestrationStore& s) {
        if (out_code != nullptr) {
            *out_code = s.hasSourceOrigin != 0 ? s.sourceOrigin : 0;
        }
        return s.hasSourceOrigin;
    });
}

void quantap_session_orch_set_prove_state(int32_t code) {
    gStore.writeField(&SessionOrchestrationStore::proveState, code);
}

int32_t quantap_session_orch_prove_state(void) {
    return gStore.readField(&SessionOrchestrationStore::proveState);
}

void quantap_session_orch_set_prove_kind(int32_t code) {
    gStore.writeField(&SessionOrchestrationStore::proveKind, code);
}

int32_t quantap_session_orch_prove_kind(void) {
    return gStore.readField(&SessionOrchestrationStore::proveKind);
}

void quantap_session_orch_set_gapless_pre_fence(int on) {
    gStore.writeField(&SessionOrchestrationStore::gaplessPreFence, on != 0 ? 1 : 0);
}

int quantap_session_orch_gapless_pre_fence(void) {
    return gStore.readField(&SessionOrchestrationStore::gaplessPreFence);
}

void quantap_session_orch_set_scrub_fresh_window(int on) {
    gStore.writeField(&SessionOrchestrationStore::scrubFreshWindow, on != 0 ? 1 : 0);
}

int quantap_session_orch_scrub_fresh_window(void) {
    return gStore.readField(&SessionOrchestrationStore::scrubFreshWindow);
}

void quantap_session_orch_set_scrub_seek_pending(int on) {
    gStore.writeField(&SessionOrchestrationStore::scrubSeekPending, on != 0 ? 1 : 0);
}

int quantap_session_orch_scrub_seek_pending(void) {
    return gStore.readField(&SessionOrchestrationStore::scrubSeekPending);
}

void quantap_session_orch_set_scrub_fresh_confirm_baseline(int32_t baseline) {
    gStore.writeField(&SessionOrchestrationStore::scrubFreshConfirmBaseline, baseline);
}

int32_t quantap_session_orch_scrub_fresh_confirm_baseline(void) {
    return gStore.readField(&SessionOrchestrationStore::scrubFreshConfirmBaseline);
}

void quantap_session_orch_clear_source_rate_origin(void) {
    quantap_session_orch_set_source_rate_origin(0, 0);
}

void quantap_session_orch_hard_leave_store(const QuantapHardLeaveState* state) {
    gStore.mutate([state](SessionOrchestrationStore& s) {
        if (state == nullptr) {
            quantap_hard_leave_state_zero(&s.hardLeave);
            return;
        }
        s.hardLeave = *state;
    });
}

void quantap_session_orch_hard_leave_copy(QuantapHardLeaveState* out) {
    if (out == nullptr) {
        return;
    }
    *out = gStore.readField(&SessionOrchestrationStore::hardLeave);
}

void quantap_pipe_source_snapshot_bind(QuantapPipeSourceSnapshot* snapshot) {
    gStore.mutate([snapshot](SessionOrchestrationStore& s) {
        if (snapshot == nullptr) {
            s.pipeSourceStack.clear();
            s.pipeSource = nullptr;
            return;
        }
        s.pipeSourceStack.erase(
            std::remove(s.pipeSourceStack.begin(), s.pipeSourceStack.end(), snapshot),
            s.pipeSourceStack.end());
        s.pipeSourceStack.push_back(snapshot);
        s.pipeSource = snapshot;
    });
}

void quantap_pipe_source_snapshot_unbind(QuantapPipeSourceSnapshot* snapshot) {
    if (snapshot == nullptr) {
        return;
    }
    gStore.mutate([snapshot](SessionOrchestrationStore& s) {
        s.pipeSourceStack.erase(
            std::remove(s.pipeSourceStack.begin(), s.pipeSourceStack.end(), snapshot),
            s.pipeSourceStack.end());
        s.pipeSource = s.pipeSourceStack.empty() ? nullptr : s.pipeSourceStack.back();
    });
}

void quantap_pipe_source_snapshot_leave_lock_rate(void) {
    gStore.read([](const SessionOrchestrationStore& s) {
        if (s.pipeSource != nullptr) {
            quantap_pipe_source_snapshot_publish(s.pipeSource, quantapTrackRatePhaseHunting, 0);
        }
    });
}

void quantap_pipe_source_snapshot_publish_fields(
    int hasPhase, int32_t phase, int hasLocked, double lockedHz) {
    gStore.read([hasPhase, phase, hasLocked, lockedHz](const SessionOrchestrationStore& s) {
        QuantapPipeSourceSnapshot* pipe = s.pipeSource;
        if (pipe == nullptr) {
            return;
        }
        const int32_t nextPhase =
            hasPhase != 0 ? phase : quantap_pipe_source_snapshot_phase(pipe);
        const double nextHz =
            hasLocked != 0 ? lockedHz : quantap_pipe_source_snapshot_locked_hz(pipe);
        quantap_pipe_source_snapshot_publish(pipe, nextPhase, nextHz);
    });
}

int32_t quantap_pipe_source_bound_phase(void) {
    return gStore.read([](const SessionOrchestrationStore& s) -> int32_t {
        return s.pipeSource != nullptr ? quantap_pipe_source_snapshot_phase(s.pipeSource) : 0;
    });
}

double quantap_pipe_source_bound_locked_hz(void) {
    return gStore.read([](const SessionOrchestrationStore& s) -> double {
        return s.pipeSource != nullptr ? quantap_pipe_source_snapshot_locked_hz(s.pipeSource) : 0;
    });
}

int quantap_pipe_source_snapshot_is_bound(void) {
    return gStore.readField(&SessionOrchestrationStore::pipeSource) != nullptr ? 1 : 0;
}

} // extern "C"
