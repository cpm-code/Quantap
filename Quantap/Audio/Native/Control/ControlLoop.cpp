#include "ControlLoop.hpp"

#include <pthread.h>

#include <cstring>

struct QuantapTapPath;

#include "AudioDeadlinePolicy.h"
#include "DACDeadline.h"
#include "MixPlaybackDoor.h"
#include "QuantapThreadPolicy.hpp"
#include "QuantapWake.hpp"
#include "SessionExecutionRunnerRun.h"
#include "HTTPIdleRearm.h"

namespace quantap {
namespace control {

namespace {

thread_local ControlLoop* tApplyingLoop = nullptr;

template <typename T>
T commandPayload(const QuantapControlCommand& command) {
    T value{};
    static_assert(sizeof(T) <= sizeof(command.payload), "payload fits command");
    std::memcpy(static_cast<void*>(&value), command.payload, sizeof(T));
    return value;
}

} // namespace

ControlLoop* ControlLoop::applying() {
    return tApplyingLoop;
}

bool ControlLoop::isLoopThread() const {
    return tApplyingLoop == this;
}

ControlLoop::ControlLoop(Mode mode, HALPort& hal, Clock& clock, int32_t threadPolicy)
    : mMode(mode),
      mThreadPolicy(threadPolicy == quantapControlThreadUserInteractive ? ThreadPolicy::kUserInteractive
                                                                        : ThreadPolicy::kSoftRT),
      mHAL(hal),
      mClock(clock),
      mMixClock(hal, clock),
      mDAC(hal, clock) {
    mMixClock.setSystemOutputRoute(&mDAC.systemOutput());
    mDAC.setServiceWake([](void* ctx) { static_cast<ControlLoop*>(ctx)->wake(); }, this);
    mWake = dispatch_semaphore_create(0);
    mPublished.publish(mState);
    if (mMode == Mode::kThreaded) {
        mThread = std::thread([this] { run(); });
    }
}

void ControlLoop::stopThread() {
    mDAC.unwatchHAL();
    if (mThread.joinable()) {
        mStop.store(true, std::memory_order_release);
        mDAC.setServiceWake(nullptr, nullptr);
        dispatch_semaphore_signal(mWake);
        mThread.join();
    } else {
        mDAC.setServiceWake(nullptr, nullptr);
    }
}

ControlLoop::~ControlLoop() {
    stopThread();
    QuantapControlCommand unapplied{};
    while (mQueue.pop(unapplied)) {
        if (unapplied.kind == quantapControlCommandWait) {
            const auto wait = commandPayload<QuantapControlWaitPayload>(unapplied);
            if (wait.release != nullptr) {
                wait.release(wait.ctx);
            }
        } else if (unapplied.kind == quantapControlCommandRunDetached ||
                   unapplied.kind == quantapControlCommandRun) {
            const auto run = commandPayload<QuantapControlRunPayload>(unapplied);
            if (run.release != nullptr) {
                run.release(run.ctx);
            }
        } else if (unapplied.kind == quantapControlCommandDACBind) {
            QuantapDACDeadline* dl = nullptr;
            std::memcpy(&dl, unapplied.payload, sizeof(QuantapDACDeadline*));
            quantap_dac_deadline_release(dl);
        }
    }
    for (PendingWait& wait : mWaits) {
        if (wait.mUsed && wait.mPayload.release != nullptr) {
            wait.mPayload.release(wait.mPayload.ctx);
        }
        wait.mUsed = false;
    }
    dispatch_release(mWake);
}

void ControlLoop::wake() {
    if (mMode == Mode::kThreaded) {
        dispatch_semaphore_signal(mWake);
    }
}

bool ControlLoop::post(const QuantapControlCommand& command) {
    if (!mQueue.push(command)) {
        return false;
    }
    wake();
    return true;
}

uint32_t ControlLoop::pump(uint32_t maxSteps) {
    if (mMode != Mode::kManual) {
        return 0;
    }
    return drain(maxSteps);
}

void ControlLoop::run() {
#ifdef __APPLE__
    if (mThreadPolicy == ThreadPolicy::kUserInteractive) {
        quantap_prefer_interactive();
    } else {
        (void)quantap_prefer_soft_rt();
    }
#else
    (void)mThreadPolicy;
#endif
    while (!mStop.load(std::memory_order_acquire)) {
        drain(UINT32_MAX);
        const uint64_t due = nextWaitDueNs();
        const uint64_t dacDue = mDAC.nextDueNs();
        const uint64_t wakeDue = due < dacDue ? due : dacDue;
        dispatch_time_t until = DISPATCH_TIME_FOREVER;
        if (wakeDue != UINT64_MAX) {
            const uint64_t now = mClock.nowNs();
            until = wakeDue > now ? dispatch_time(DISPATCH_TIME_NOW, static_cast<int64_t>(wakeDue - now))
                                  : DISPATCH_TIME_NOW;
        }
        dispatch_semaphore_wait(mWake, until);
    }
    drain(UINT32_MAX);
}

uint32_t ControlLoop::drain(uint32_t maxSteps) {
    ControlLoop* const outer = tApplyingLoop;
    tApplyingLoop = this;
    uint32_t applied = 0;
    QuantapControlCommand command{};
    while (applied < maxSteps && mQueue.pop(command)) {
        apply(command);
        ++applied;
    }
    const uint32_t finished = serviceWaits();
    quantap_http_idle_rearm_service();
    mDAC.service();
    if (applied != 0 || finished != 0) {
        mState.sequence += 1;
        mState.nowNs = mClock.nowNs();
        mPublished.publish(mState);
    }
    tApplyingLoop = outer;
    if (mCompletedInDrain) {
        mCompletedInDrain = false;
        wakeForCompletions();
    }
    return applied;
}

void ControlLoop::setCompletionWake(CompletionWake wake, void* ctx) {
    quantap::support::UnfairLockGuard lock(mCompletionWakeLock);
    mCompletionWake = wake;
    mCompletionWakeCtx = ctx;
}

bool ControlLoop::takeHeldCompletion(QuantapControlCompletion& out) {
    quantap::support::UnfairLockGuard lock(mHeldCompletionLock);
    if (mHeldCompletions.empty()) {
        return false;
    }
    out = mHeldCompletions.front();
    mHeldCompletions.pop_front();
    return true;
}

bool ControlLoop::takeCompletion(QuantapControlCompletion& out) {
    if (mCompletions.pop(out) || takeHeldCompletion(out)) {
        return true;
    }
    // Re-arm then re-check so a concurrent push either appears here or sees the cleared flag.
    mCompletionWakePending.store(false, std::memory_order_seq_cst);
    return mCompletions.pop(out) || takeHeldCompletion(out);
}

void ControlLoop::complete(const QuantapControlCommand& command, int32_t status, double rate, int32_t didSet) {
    complete(command.token, command.kind, status, rate, didSet);
}

void ControlLoop::holdCompletion(const QuantapControlCompletion& done) {
    quantap::support::UnfairLockGuard lock(mHeldCompletionLock);
    for (QuantapControlCompletion& held : mHeldCompletions) {
        if (held.token == done.token) {
            held = done;
            return;
        }
    }
    mHeldCompletions.push_back(done);
}

void ControlLoop::complete(uint64_t token, int32_t kind, int32_t status, double rate, int32_t didSet) {
    const QuantapControlCompletion done{token, kind, status, rate, didSet};
    if (mCompletions.push(done)) {
        mCompletedInDrain = true;
        return;
    }
    if (token == 0) {
        mState.completionsDropped += 1;
        return;
    }
    holdCompletion(done);
    mCompletedInDrain = true;
}

void ControlLoop::wakeForCompletions() {
    if (mCompletionWakePending.exchange(true, std::memory_order_seq_cst)) {
        return;
    }
    CompletionWake wake = nullptr;
    void* ctx = nullptr;
    {
        quantap::support::UnfairLockGuard lock(mCompletionWakeLock);
        wake = mCompletionWake;
        ctx = mCompletionWakeCtx;
    }
    if (wake != nullptr) {
        wake(ctx);
    }
}

void ControlLoop::apply(const QuantapControlCommand& command) {
    switch (command.kind) {
    case quantapControlCommandPing:
        mState.pings += 1;
        break;
    case quantapControlCommandProbeNominalRate: {
        double rate = 0;
        mState.lastHALStatus = mHAL.nominalRate(command.device, &rate);
        mState.lastNominalRate = mState.lastHALStatus == 0 ? rate : 0;
        mState.lastDevice = command.device;
        break;
    }
    case quantapControlCommandSessionExecutionStep: {
        QuantapSessionExecutionRunHandle* handle = commandPayload<QuantapSessionExecutionRunHandle*>(command);
        const int32_t status = handle != nullptr ? quantap_session_execution_run_handle_step(handle)
                                                 : quantapSessionExecRunStopped;
        mState.sessionExecutionSteps += 1;
        mState.lastSessionExecutionStatus = status;
        complete(command, status, 0, 0);
        break;
    }
    case quantapControlCommandMixClockRequest: {
        const auto payload = commandPayload<QuantapControlMixClockRequestPayload>(command);
        const MixClockPlan::Result result = mMixClock.run(payload);
        mState.mixDumpRate = result.mix;
        mState.mixClockDidSet = result.mDidSet;
        mState.lastHALStatus = result.mStatus;
        complete(command, result.mStatus, result.mix, result.mDidSet);
        break;
    }
    case quantapControlCommandMixClockBindTap: {
        mMixClock.bindTap(commandPayload<QuantapTapPath*>(command));
        complete(command, 0, 0, 0);
        break;
    }
    case quantapControlCommandMixClockTapNativeHz: {
        struct Payload {
            double hz;
            double guardHz;
        };
        const auto payload = commandPayload<Payload>(command);
        mMixClock.setTapNativeHz(payload.hz, payload.guardHz);
        complete(command, 0, 0, 0);
        break;
    }
    case quantapControlCommandMixClockResetLedger:
        mMixClock.resetLedger();
        complete(command, 0, 0, 0);
        break;
    case quantapControlCommandRun: {
        const auto payload = commandPayload<QuantapControlRunPayload>(command);
        const int32_t status = payload.fn != nullptr ? payload.fn(payload.ctx) : quantapSessionExecRunStopped;
        if (payload.release != nullptr) {
            payload.release(payload.ctx);
        }
        complete(command, status, 0, 0);
        break;
    }
    case quantapControlCommandRunDetached: {
        const auto payload = commandPayload<QuantapControlRunPayload>(command);
        if (payload.fn != nullptr) {
            payload.fn(payload.ctx);
        }
        if (payload.release != nullptr) {
            payload.release(payload.ctx);
        }
        break;
    }
    case quantapControlCommandWait:
        startWait(command);
        break;
    case quantapControlCommandCancelWait:
        cancelWait(command.token);
        break;
    case quantapControlCommandSignalWait:
        signalWait(command.token);
        break;
    case quantapControlCommandSession:
        applySession(command);
        break;
    default:
        mDAC.apply(command);
        break;
    }
    mState.commandsApplied += 1;
    mState.lastCommandKind = command.kind;
    mState.lastToken = command.token;
}

} // namespace control
} // namespace quantap
