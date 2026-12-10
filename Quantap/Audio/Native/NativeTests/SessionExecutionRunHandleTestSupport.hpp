#pragma once

#include "NativeTestAssert.hpp"
#include "SourceToSink.h"
#include "SessionExecutionRunHandle.h"
#include "SessionExecutionRunnerRun.h"
#include "SessionOrchestrationState.h"
#include "GridHuntMixExecutionDoor.h"

struct HandleOwner {
    QuantapSessionExecutionRunHandle* handle = quantap_session_execution_run_handle_create();
    HandleOwner() = default;
    HandleOwner(const HandleOwner&) = delete;
    HandleOwner& operator=(const HandleOwner&) = delete;
    ~HandleOwner() { quantap_session_execution_run_handle_destroy(handle); }
    QuantapSessionExecutionRunShared* shared() const {
        return quantap_session_execution_run_handle_shared(handle);
    }
};

using BindHandleOwner = HandleOwner;

template <typename Plan>
int32_t begin(const HandleOwner& owner, int32_t kind, const Plan& plan, uint64_t epoch = 0) {
    return quantap_session_execution_run_handle_begin(
        owner.handle, kind, epoch, &plan, static_cast<uint32_t>(sizeof(Plan)));
}

inline void resetOrchAndSourceToSinkSlots() {
    quantap_source_to_sink_test_clear_slots();
    quantap_session_orch_reset();
}

inline int32_t gridHuntMixWriteOpIndex(const QuantapGridHuntMixExecutionPlan& plan) {
    for (int32_t index = 0; index < plan.count; ++index) {
        if (plan.ops[index] == quantapGridHuntMixOpWriteMixClock) {
            return index;
        }
    }
    return -1;
}

inline void expectHandleStepFinished(const HandleOwner& owner) {
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_session_execution_run_handle_step(owner.handle), quantapSessionExecRunFinished);
}

inline void bindPlayEpoch(HandleOwner& owner, uint64_t epoch) {
    owner.shared()->context.parkEpoch = epoch;
    owner.shared()->context.jobEpoch = epoch;
}
