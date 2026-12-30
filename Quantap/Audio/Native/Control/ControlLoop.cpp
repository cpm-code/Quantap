#include "ControlLoop.hpp"

#include <pthread.h>

#include <cstdlib>
#include <cstring>

struct QuantapTapPath;

#include "AudioDeadlinePolicy.h"
#include "DACDeadline.h"
#include "MixPlaybackBridge.h"
#include "QuantapThreadPolicy.hpp"
#include "QuantapWake.hpp"
#include "SessionExecutionRunnerRun.h"
#include "HTTPIdleRearm.h"

namespace quantap {
namespace control {

namespace {

thread_local ControlLoop* tApplyingLoop = nullptr;

} // namespace

void ControlLoop::setDrainEnd(DrainEnd fn) {
    mDrainEnd.store(fn, std::memory_order_release);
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

void ControlLoop::releaseQueuedCommands() {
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
        } else if (unapplied.kind == quantapControlCommandSystemOutputRecordPath) {
            char* path = nullptr;
            std::memcpy(&path, unapplied.payload, sizeof(path));
            std::free(path);
        }
    }
}

void ControlLoop::stopThread() {
    std::lock_guard<std::mutex> stopGuard(mStopLock);
    if (mMode == Mode::kThreaded) {
        {
            quantap::support::UnfairLockGuard lock(mPostLock);
            mStop.store(true, std::memory_order_seq_cst);
        }
        if (mThread.joinable() && mThread.get_id() != std::this_thread::get_id()) {
            wake();
            mThread.join();
        }
        releaseQueuedCommands();
    }
    mDAC.unwatchHAL();
    mDAC.setServiceWake(nullptr, nullptr);
}

ControlLoop::~ControlLoop() {
    stopThread();
    releaseQueuedCommands();
    for (PendingWait& wait : mWaits) {
        if (wait.mUsed && wait.mPayload.release != nullptr) {
            wait.mPayload.release(wait.mPayload.ctx);
        }
        wait.mUsed = false;
    }
    dispatch_release(mWake);
}

void ControlLoop::wake() {
    if (mMode != Mode::kThreaded) return;
    // Dekker pair with run(): either run sees mWakeNeeded before sleeping, or we see mWakeAsleep and signal once.
    mWakeNeeded.store(true, std::memory_order_seq_cst);
    if (mWakeAsleep.load(std::memory_order_seq_cst) &&
        mWakeAsleep.exchange(false, std::memory_order_seq_cst)) {
        dispatch_semaphore_signal(mWake);
    }
}

bool ControlLoop::post(const QuantapControlCommand& command) {
    {
        quantap::support::UnfairLockGuard lock(mPostLock);
        if (mMode == Mode::kThreaded && mStop.load(std::memory_order_acquire)) {
            return false;
        }
        if (!mQueue.push(command)) {
            return false;
        }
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

dispatch_time_t ControlLoop::wakeDispatchTime(uint64_t wakeDue, uint64_t now) {
    if (wakeDue >= UINT64_MAX - 1) {
        return DISPATCH_TIME_FOREVER;
    }
    if (wakeDue <= now) {
        return DISPATCH_TIME_NOW;
    }
    const uint64_t delta = wakeDue - now;
    const int64_t clamped =
        delta > static_cast<uint64_t>(INT64_MAX) ? INT64_MAX : static_cast<int64_t>(delta);
    return dispatch_time(DISPATCH_TIME_NOW, clamped);
}

void ControlLoop::run() {
    if (mThreadPolicy == ThreadPolicy::kUserInteractive) {
        quantap_prefer_interactive();
    } else {
        (void)quantap_prefer_soft_rt();
    }
    while (!mStop.load(std::memory_order_acquire)) {
        drain(UINT32_MAX);
        mWakeAsleep.store(true, std::memory_order_seq_cst);
        if (mStop.load(std::memory_order_seq_cst) || mWakeNeeded.exchange(false, std::memory_order_seq_cst)) {
            mWakeAsleep.store(false, std::memory_order_release);
            continue;
        }
        const uint64_t due = nextWaitDueNs();
        const uint64_t dacDue = mDAC.nextDueNs();
        const uint64_t wakeDue = due < dacDue ? due : dacDue;
        const dispatch_time_t until =
            wakeDue >= UINT64_MAX - 1 ? DISPATCH_TIME_FOREVER : wakeDispatchTime(wakeDue, mClock.nowNs());
        dispatch_semaphore_wait(mWake, until);
        mWakeAsleep.store(false, std::memory_order_release);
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
    if (DrainEnd drainEnd = mDrainEnd.load(std::memory_order_acquire)) {
        drainEnd(this);
    }
    tApplyingLoop = outer;
    if (mCompletedInDrain) {
        mCompletedInDrain = false;
        wakeForCompletions();
    }
    return applied;
}

void ControlLoop::setSessionStreaming(int on) {
    mState.sessionStreaming = on != 0 ? 1 : 0;
    mPublished.publish(mState);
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
