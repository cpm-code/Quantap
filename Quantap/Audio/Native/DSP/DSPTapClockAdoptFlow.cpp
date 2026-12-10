#include "AudioDeadlinePolicy.h"
#include "DSPMultiplierSession.h"
#include "GridHuntListen.h"
#include "DSPTapClockAdoptSession.h"
#include "HostPipeCommitCallbacks.h"
#include "HostPipeDSPChromeDoor.h"
#include "HostPostLockInternal.hpp"
#include "HostSessionFlow.hpp"
#include "PolicyTables.h"
#include "QuantapWake.hpp"
#include "UnfairLock.hpp"

#include <cmath>
#include <ctime>

namespace {

struct TapClockAdoptState {
    quantap::support::UnfairLock mu;
    double forcedIngressHz = 0.0;
    int forcedIngress = 0;
    double requestHz = 0.0;
    int requestHas = 0;
    int requestPending = 0;
    int inFlight = 0;
};

TapClockAdoptState gTapClockAdopt;

/// Signaled when an in-flight adopt clears, so a waiting flow resamples at once.
QuantapWake& adoptIdleWake() {
    static QuantapWake wake;
    static const bool opened = wake.open();
    (void)opened;
    return wake;
}

void setAdoptInFlight(int inFlight) {
    {
        quantap::support::UnfairLockGuard lock(gTapClockAdopt.mu);
        gTapClockAdopt.inFlight = inFlight != 0 ? 1 : 0;
    }
    if (inFlight == 0) adoptIdleWake().signal();
}

class AdoptInFlightScope {
  public:
    AdoptInFlightScope() = default;
    AdoptInFlightScope(const AdoptInFlightScope&) = delete;
    AdoptInFlightScope& operator=(const AdoptInFlightScope&) = delete;

    ~AdoptInFlightScope() {
        clear();
    }

    void mark() {
        mActive = true;
        setAdoptInFlight(1);
    }

    void clear() {
        if (!mActive) {
            return;
        }
        mActive = false;
        setAdoptInFlight(0);
    }

  private:
    bool mActive = false;
};

void emitTapClockAdoptLog(void* ctx, const QuantapDSPTapClockAdoptSession* session) {
    if (ctx == nullptr || session == nullptr) {
        return;
    }
    char rateBuf[32] = {};
    quantap_rate_label(
        session->tapHz,
        static_cast<int>(std::llround(session->tapHz)),
        rateBuf,
        static_cast<int>(sizeof(rateBuf)));
    char logBuf[128] = {};
    if (quantap_dsp_tap_clock_adopt_log_format(
            rateBuf,
            session->liveMultiplier,
            logBuf,
            static_cast<int32_t>(sizeof(logBuf))) == 0) {
        return;
    }
    if (quantap_host_session_bound(ctx) != 0) {
        hostPostLockLog(ctx, logBuf);
    } else {
        quantap_host_set_text(ctx, quantapHostTextFormatLog, logBuf);
    }
}

enum {
    kAdoptEntry = 0,
    kAdoptAfterSample = 1,
    kAdoptAfterWait = 2,
    kAdoptAfterResolve = 3,
    kAdoptAfterMultiplier = 4,
    kAdoptAfterAdoptSample = 5,
    kAdoptAfterMark = 6,
    kAdoptAfterLog = 7,
    kAdoptAfterReconfigure = 8,
    kAdoptAfterClear = 9,
    kAdoptDone = 10
};

constexpr auto kAdoptRows = std::to_array<quantap::hostSession::EmitRow>({
    {kAdoptEntry, quantapDSPTapClockAdoptHostSample, kAdoptAfterSample},
    {kAdoptAfterWait, quantapDSPTapClockAdoptHostSample, kAdoptAfterSample},
    {kAdoptAfterResolve, quantapDSPTapClockAdoptHostComputeMultiplier, kAdoptAfterMultiplier},
    {kAdoptAfterMultiplier, quantapDSPTapClockAdoptHostSampleAdopt, kAdoptAfterAdoptSample},
    {kAdoptAfterMark, quantapDSPTapClockAdoptHostLog, kAdoptAfterLog},
    {kAdoptAfterLog, quantapDSPTapClockAdoptHostReconfigure, kAdoptAfterReconfigure},
    {kAdoptAfterReconfigure, quantapDSPTapClockAdoptHostClearInFlight, kAdoptAfterClear},
});

} // namespace

int32_t quantap_dsp_tap_clock_adopt_session_step(
    QuantapDSPTapClockAdoptSession* session) {
    if (session == nullptr) {
        return quantapDSPTapClockAdoptHostDone;
    }
    if (const int32_t op = quantap::hostSession::tryEmitRow(session, kAdoptRows); op >= 0) {
        return op;
    }
    switch (session->phase) {
    case kAdoptAfterSample:
        if (session->sessionOn == 0 || session->cancelled != 0) {
            return quantap::hostSession::finish(session, quantapDSPTapClockAdoptHostDone, kAdoptDone);
        }
        if (session->inFlight != 0) {
            return quantap::hostSession::emit(session, quantapDSPTapClockAdoptHostWait, kAdoptAfterWait);
        }
        return quantap::hostSession::emit(session, quantapDSPTapClockAdoptHostResolveTap, kAdoptAfterResolve);
    case kAdoptAfterAdoptSample:
        if (session->mustAdopt == 0) {
            return quantap::hostSession::finish(session, quantapDSPTapClockAdoptHostDone, kAdoptDone);
        }
        return quantap::hostSession::emit(session, quantapDSPTapClockAdoptHostMarkInFlight, kAdoptAfterMark);
    default:
        return quantap::hostSession::finish(session, quantapDSPTapClockAdoptHostDone, kAdoptDone);
    }
}

void quantap_dsp_tap_clock_force_ingress(double hz) {
    quantap::support::UnfairLockGuard lock(gTapClockAdopt.mu);
    gTapClockAdopt.forcedIngressHz = hz;
    gTapClockAdopt.forcedIngress = 1;
}

int quantap_dsp_tap_clock_take_ingress(double* hz) {
    quantap::support::UnfairLockGuard lock(gTapClockAdopt.mu);
    if (gTapClockAdopt.forcedIngress == 0) return 0;
    gTapClockAdopt.forcedIngress = 0;
    if (hz != nullptr) *hz = gTapClockAdopt.forcedIngressHz;
    return 1;
}

int quantap_dsp_tap_clock_is_in_flight(void) {
    quantap::support::UnfairLockGuard lock(gTapClockAdopt.mu);
    return gTapClockAdopt.inFlight;
}

void quantap_dsp_tap_clock_adopt_at(void* ctx, double hz, int hasHz) {
    {
        quantap::support::UnfairLockGuard lock(gTapClockAdopt.mu);
        gTapClockAdopt.requestHz = hz;
        gTapClockAdopt.requestHas = hasHz;
        gTapClockAdopt.requestPending = 1;
    }
    quantap_dsp_tap_clock_adopt_flow(ctx);
}

int quantap_dsp_tap_clock_take_request(double* hz, int* hasHz) {
    quantap::support::UnfairLockGuard lock(gTapClockAdopt.mu);
    if (gTapClockAdopt.requestPending == 0) return 0;
    gTapClockAdopt.requestPending = 0;
    if (hz != nullptr) *hz = gTapClockAdopt.requestHz;
    if (hasHz != nullptr) *hasHz = gTapClockAdopt.requestHas;
    return 1;
}

void quantap_dsp_tap_clock_adopt_flow(void* ctx) {
    if (ctx == nullptr) {
        return;
    }
    const HostFlowScope hostFlow(ctx);
    AdoptInFlightScope inFlightScope;
    QuantapDSPTapClockAdoptSession session = {};
    quantap_host_sample(ctx, quantapHostSampleDSPTapClockAdopt, &session);
    for (;;) {
        const int32_t op = quantap_dsp_tap_clock_adopt_session_step(&session);
        if (op == quantapDSPTapClockAdoptHostDone) {
            quantap_host_sample(ctx, quantapHostSampleDSPTapClockAdopt, &session);
            return;
        }
        switch (op) {
        case quantapDSPTapClockAdoptHostSample:
        case quantapDSPTapClockAdoptHostSampleAdopt:
            quantap_host_sample(ctx, quantapHostSampleDSPTapClockAdopt, &session);
            break;
        case quantapDSPTapClockAdoptHostResolveTap: {
            const double minRate = quantap_pcm_min_rate();
            if (session.tapHz >= minRate) {
                session.resolvedHz = quantap_sanitized_rate(session.tapHz, minRate);
            } else {
                session.resolvedHz = session.tapHz;
            }
            double lockedHz = 0;
            int lockedBits = 0;
            quantap_audio_locked_format(&lockedHz, &lockedBits);
            (void)lockedHz;
            if (lockedBits == 16 || lockedBits == 24) {
                session.resolvedBits = lockedBits;
            } else {
                session.resolvedBits = 0;
            }
            session.resolvedChannels = 2;
            if (session.resolvedBits != 16 && session.resolvedBits != 24) {
                session.phase = kAdoptDone;
            }
            break;
        }
        case quantapDSPTapClockAdoptHostComputeMultiplier:
            quantap_dsp_multiplier_apply(
                ctx,
                session.resolvedHz,
                session.resolvedBits,
                session.resolvedChannels,
                0);
            break;
        case quantapDSPTapClockAdoptHostMarkInFlight:
            inFlightScope.mark();
            if (quantap_host_session_bound(ctx) == 0) {
                quantap_host_perform(ctx, op);
            }
            break;
        case quantapDSPTapClockAdoptHostLog:
            emitTapClockAdoptLog(ctx, &session);
            if (quantap_host_session_bound(ctx) == 0) {
                quantap_host_perform(ctx, op);
            }
            break;
        case quantapDSPTapClockAdoptHostReconfigure:
            if (session.tapHz >= quantap_pcm_min_rate()) {
                quantap_dsp_tap_clock_force_ingress(session.tapHz);
            }
            if (quantap_host_session_bound(ctx) == 0) {
                quantap_host_perform(ctx, op);
            }
            quantap_host_reconfigure_capture(ctx);
            break;
        case quantapDSPTapClockAdoptHostClearInFlight:
            inFlightScope.clear();
            if (quantap_host_session_bound(ctx) == 0) {
                quantap_host_perform(ctx, op);
            }
            break;
        case quantapDSPTapClockAdoptHostWait: {
            // Wakes when the other adopt clears; the 20 ms bound keeps the cancel resample cadence.
            if (quantap_dsp_tap_clock_is_in_flight() != 0) {
                if (adoptIdleWake()) {
                    (void)adoptIdleWake().waitFor(20LL * 1000LL * 1000LL);
                } else {
                    timespec ts{};
                    ts.tv_nsec = 20L * 1000L * 1000L;
                    nanosleep(&ts, nullptr);
                }
            }
            quantap_host_sample(ctx, quantapHostSampleDSPTapClockAdopt, &session);
            break;
        }
        default:
            quantap_host_perform(ctx, op);
            break;
        }
    }
}
