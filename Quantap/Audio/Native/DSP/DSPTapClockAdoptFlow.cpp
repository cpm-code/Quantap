#include "AudioDeadlinePolicy.h"
#include "DSPMultiplierSession.h"
#include "GridHuntListen.h"
#include "DSPTapClockAdoptSession.h"
#include "HostPipeCommitCallbacks.h"
#include "HostPipeDSPChromeBridge.h"
#include "HostPostLockInternal.hpp"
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

} // namespace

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
    if (ctx == nullptr) return;
    const HostFlowScope hostFlow(ctx);
    AdoptInFlightScope inFlightScope;
    QuantapDSPTapClockAdoptSession session{};
    auto sample = [&](int32_t op) {
        session.op = op;
        quantap_host_sample(ctx, quantapHostSampleDSPTapClockAdopt, &session);
    };
    auto finish = [&]() {
        session.op = quantapDSPTapClockAdoptHostDone;
        quantap_host_sample(ctx, quantapHostSampleDSPTapClockAdopt, &session);
    };
    quantap_host_sample(ctx, quantapHostSampleDSPTapClockAdopt, &session);
    sample(quantapDSPTapClockAdoptHostSample);
    while (session.sessionOn != 0 && session.cancelled == 0 && session.inFlight != 0) {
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
        sample(quantapDSPTapClockAdoptHostSample);
    }
    if (session.sessionOn == 0 || session.cancelled != 0) {
        finish();
        return;
    }
    const double minRate = quantap_pcm_min_rate();
    session.resolvedHz = session.tapHz >= minRate ? quantap_sanitized_rate(session.tapHz, minRate) : session.tapHz;
    double lockedHz = 0;
    int lockedBits = 0;
    quantap_audio_locked_format(&lockedHz, &lockedBits);
    (void)lockedHz;
    session.resolvedBits = (lockedBits == 16 || lockedBits == 24) ? lockedBits : 0;
    session.resolvedChannels = 2;
    if (session.resolvedBits == 0) {
        finish();
        return;
    }
    quantap_dsp_multiplier_apply(ctx, session.resolvedHz, session.resolvedBits, session.resolvedChannels, 0);
    sample(quantapDSPTapClockAdoptHostSampleAdopt);
    if (session.mustAdopt == 0) {
        finish();
        return;
    }
    const int bound = quantap_host_session_bound(ctx);
    inFlightScope.mark();
    if (bound == 0) quantap_host_perform(ctx, quantapDSPTapClockAdoptHostMarkInFlight);
    emitTapClockAdoptLog(ctx, &session);
    if (bound == 0) quantap_host_perform(ctx, quantapDSPTapClockAdoptHostLog);
    if (session.tapHz >= minRate) quantap_dsp_tap_clock_force_ingress(session.tapHz);
    if (bound == 0) quantap_host_perform(ctx, quantapDSPTapClockAdoptHostReconfigure);
    quantap_host_reconfigure_capture(ctx);
    inFlightScope.clear();
    if (bound == 0) quantap_host_perform(ctx, quantapDSPTapClockAdoptHostClearInFlight);
    finish();
}
