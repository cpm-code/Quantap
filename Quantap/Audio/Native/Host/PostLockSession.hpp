#pragma once

#include "EgressRateDoor.h"
#include "HostHuntPackCallbacks.h"
#include "HostPipeCommitCallbacks.h"
#include "HostPostLockCallbacks.h"
#include "HostSessionFlow.hpp"
#include "MusicPostLockDoor.h"
#include "PipeReadyHandoffSession.h"
#include "QuantapNow.h"
#include <cstdint>
#include <utility>

namespace quantap::hostSession {

inline QuantapHostPostLockPipe postLockPipe(double hz, int bits, int channels) {
    QuantapHostPostLockPipe pipe{};
    pipe.sampleRate = hz;
    pipe.bitDepth = bits;
    pipe.channels = channels > 0 ? channels : 2;
    return pipe;
}

template <typename Session, int32_t SampleKind, int32_t DoneOp, int32_t (*Step)(Session*), typename Hook>
inline void runHookedFlow(void* ctx, Hook&& hook) {
    if (ctx == nullptr) {
        return;
    }
    const HostFlowScope hostFlow(ctx);
    Session session = {};
    quantap_host_sample(ctx, SampleKind, &session);
    for (;;) {
        const int32_t op = Step(&session);
        if (op == DoneOp) {
            quantap_host_sample(ctx, SampleKind, &session);
            return;
        }
        if (!hook(ctx, &session, op)) {
            quantap_host_perform(ctx, op);
        }
    }
}

} // namespace quantap::hostSession

namespace quantap::postLockHost {

inline int waitDACReady(void* ctx, double hz, int bits, int channels) {
    const QuantapHostPostLockPipe pipe = hostSession::postLockPipe(hz, bits, channels);
    return quantap_host_post_lock_wait_dac_ready(ctx, &pipe);
}

inline int restorePlayback(void* ctx, int32_t op, int& restored, int32_t held = 0) {
    const int finished = quantap_restore_run_held(ctx, op, held);
    if (finished >= 0) {
        restored = finished;
    }
    return finished;
}

inline double monotonicSeconds() {
    return quantap_now_sec();
}

inline void pollSleepMs(long ms) {
    quantap_host_post_lock_hold(static_cast<uint64_t>(ms) * 1'000'000ull);
}

} // namespace quantap::postLockHost
