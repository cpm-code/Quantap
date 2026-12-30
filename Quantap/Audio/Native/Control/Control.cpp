#include "Control.h"
#include "PolicyTablesSourceToSink.h"
#include "DACQuitClose.h"
#include <dispatch/dispatch.h>
#include <memory>
#include <new>
#include "ControlPrivate.hpp"
#include "QuantapThreadPolicy.hpp"
#include "SerialQueueDispatch.hpp"
#include "SourceToSinkControl.hpp"
#include "ControlLoop.hpp"
#include "HTTPIdleRearm.h"
#include "QuantapRTLog.h"
#include <cstdint>
#include <cstring>

struct QuantapTapPath;

using quantap::control::ControlLoop;

namespace {

int32_t postI32(QuantapControl* control, const QuantapControlCommand& command) {
    return control != nullptr && control->loop.post(command) ? 1 : 0;
}

template <typename Payload>
int32_t postPayload(QuantapControl* control, int32_t kind, uint64_t token, const Payload& payload) {
    if (control == nullptr) {
        return 0;
    }
    QuantapControlCommand command{};
    command.kind = kind;
    command.token = token;
    static_assert(sizeof(Payload) <= sizeof(command.payload), "payload fits command");
    std::memcpy(command.payload, &payload, sizeof(Payload));
    return control->loop.post(command) ? 1 : 0;
}

int32_t postToken(QuantapControl* control, int32_t kind, uint64_t token) {
    QuantapControlCommand command{};
    command.kind = kind;
    command.token = token;
    return postI32(control, command);
}

} // namespace

QuantapControl::QuantapControl(ControlLoop::Mode mode, bool useVirtualClock, int32_t threadPolicy)
    : clock(useVirtualClock ? static_cast<quantap::control::Clock&>(virtualClock) : steadyClock),
      loop(mode, hal, clock, threadPolicy) {}

bool QuantapControl::isVirtual() const { return &clock == &virtualClock; }

namespace {

void deliverMainNotify(ControlMainNotifyState* state) {
    if (state == nullptr || !state->alive.load(std::memory_order_acquire)) {
        return;
    }
    QuantapControlNotify fn = nullptr;
    void* ctx = nullptr;
    {
        quantap::support::UnfairLockGuard guard(state->lock);
        fn = state->alive.load(std::memory_order_relaxed) ? state->notify : nullptr;
        ctx = state->notifyCtx;
    }
    if (fn != nullptr) {
        fn(ctx);
    }
}

void runMainCompletionWake(std::shared_ptr<ControlMainNotifyState>* holder) {
    if (holder && *holder) {
        deliverMainNotify(holder->get());
    }
}

/// Hands the nudge to Main and returns at once.
void notifyMain(void* raw) {
    auto* control = static_cast<QuantapControl*>(raw);
    if (control == nullptr || !control->mainNotify ||
        !control->mainNotify->alive.load(std::memory_order_acquire)) {
        return;
    }
    quantap::support::dispatchAsyncOwned<
        std::shared_ptr<ControlMainNotifyState>,
        runMainCompletionWake>(
        dispatch_get_main_queue(),
        std::make_unique<std::shared_ptr<ControlMainNotifyState>>(control->mainNotify));
}

void runCoalescedNudge(std::shared_ptr<ControlMainNotifyState>* holder) {
    if (!holder || !*holder) {
        return;
    }
    ControlMainNotifyState* state = holder->get();
    state->nudgePending.store(0, std::memory_order_release);
    deliverMainNotify(state);
}

} // namespace

QuantapControl* quantap_control_create(int32_t mode, int32_t clock) {
    return quantap_control_create_with_thread(mode, clock, quantapControlThreadUserInteractive);
}

QuantapControl* quantap_control_create_with_thread(int32_t mode, int32_t clock, int32_t threadPolicy) {
    if (mode != quantapControlModeManual && mode != quantapControlModeThreaded) {
        return nullptr;
    }
    if (clock != quantapControlClockSteady && clock != quantapControlClockVirtual) {
        return nullptr;
    }
    if (threadPolicy != quantapControlThreadSoftRT && threadPolicy != quantapControlThreadUserInteractive) {
        return nullptr;
    }
    const ControlLoop::Mode loopMode =
        mode == quantapControlModeThreaded ? ControlLoop::Mode::kThreaded : ControlLoop::Mode::kManual;
    auto created = std::unique_ptr<QuantapControl>(
        new (std::nothrow) QuantapControl(loopMode, clock == quantapControlClockVirtual, threadPolicy));
    if (created != nullptr) {
        quantap_sourcesink_install_system_power_notify();
        quantap_dac_quit_hooks_install(nullptr);
    }
    return created.release();
}

void quantap_control_stop(QuantapControl* control) {
    if (control == nullptr) {
        return;
    }
    control->loop.stopThread();
}

void quantap_control_destroy(QuantapControl* control) {
    if (control == nullptr) {
        return;
    }
    std::lock_guard<std::mutex> quitGuard(quantap::sourcesink::quitCloseMutex());
    if (control->mainNotify) {
        control->mainNotify->alive.store(false, std::memory_order_release);
        quantap::support::UnfairLockGuard guard(control->mainNotify->lock);
        control->mainNotify->notify = nullptr;
        control->mainNotify->notifyCtx = nullptr;
    }
    control->loop.setCompletionWake(nullptr, nullptr);
    control->loop.stopThread();
    quantap::sourcesink::unbind(control);
    auto owned = std::unique_ptr<QuantapControl>(control);
}

int32_t quantap_control_post_session(
    QuantapControl* control, const QuantapControlSessionPayload* payload) {
    if (control == nullptr || payload == nullptr) {
        return 0;
    }
    QuantapControlCommand command{};
    command.kind = quantapControlCommandSession;
    static_assert(sizeof(*payload) <= sizeof(command.payload), "session payload fits");
    std::memcpy(command.payload, static_cast<const void*>(payload), sizeof(*payload));
    quantap::sourcesink::armStart(control, *payload);
    if (control->loop.post(command)) {
        return 1;
    }
    quantap::sourcesink::dropArm(control);
    return 0;
}

namespace quantap {
namespace control {

void ControlLoop::applySession(const QuantapControlCommand& command) {
    QuantapControlSessionPayload payload{};
    static_assert(sizeof(payload) <= sizeof(command.payload), "session payload fits");
    std::memcpy(static_cast<void*>(&payload), command.payload, sizeof(payload));
    switch (payload.op) {
    case quantapControlSessionStart:
        mState.sessionStreaming = 1;
        mState.sessionDSPOn = payload.dspOn;
        mState.sessionRevision += 1;
        break;
    case quantapControlSessionStop:
        mState.sessionStreaming = 0;
        mState.sessionRevision += 1;
        break;
    case quantapControlSessionSettings:
        mState.sessionDSPOn = payload.dspOn;
        mState.sessionRevision += 1;
        break;
    default:
        break;
    }
    quantap::sourcesink::onSession(this, payload);
}

} // namespace control
} // namespace quantap

int32_t quantap_control_post(QuantapControl* control, const QuantapControlCommand* command) {
    if (command == nullptr) {
        return 0;
    }
    return postI32(control, *command);
}

int32_t quantap_control_post_session_execution_step(
    QuantapControl* control, QuantapSessionExecutionRunHandle* handle, uint64_t token) {
    if (handle == nullptr) return 0;
    return postPayload(control, quantapControlCommandSessionExecutionStep, token, handle);
}

int32_t quantap_control_post_run_detached(QuantapControl* control, QuantapControlRunFn fn, void* ctx) {
    return quantap_control_post_run_detached_owned(control, fn, nullptr, ctx);
}

int32_t quantap_control_post_run_detached_owned(
    QuantapControl* control,
    QuantapControlRunFn fn,
    QuantapControlReleaseFn release,
    void* ctx) {
    if (fn == nullptr) {
        return 0;
    }
    return postPayload(
        control, quantapControlCommandRunDetached, 0, QuantapControlRunPayload{fn, ctx, release});
}

int32_t quantap_control_is_loop_thread(const QuantapControl* control) {
    return control != nullptr && control->loop.isLoopThread() ? 1 : 0;
}

int32_t quantap_control_post_wait(
    QuantapControl* control,
    QuantapControlRunFn poll,
    QuantapControlReleaseFn release,
    void* ctx,
    uint64_t period_ns,
    uint64_t timeout_ns,
    uint64_t token) {
    return postPayload(
        control,
        quantapControlCommandWait,
        token,
        QuantapControlWaitPayload{poll, release, ctx, period_ns, timeout_ns});
}

int32_t quantap_control_cancel_wait(QuantapControl* control, uint64_t token) {
    return postToken(control, quantapControlCommandCancelWait, token);
}

int32_t quantap_control_signal_wait(QuantapControl* control, uint64_t token) {
    return postToken(control, quantapControlCommandSignalWait, token);
}

int32_t quantap_control_take_completion(QuantapControl* control, QuantapControlCompletion* out) {
    if (control == nullptr || out == nullptr) {
        return 0;
    }
    return control->loop.takeCompletion(*out) ? 1 : 0;
}

void quantap_control_set_main_notify(QuantapControl* control, QuantapControlNotify notify, void* ctx) {
    if (control == nullptr || !control->mainNotify) {
        return;
    }
    {
        quantap::support::UnfairLockGuard guard(control->mainNotify->lock);
        control->mainNotify->notify = notify;
        control->mainNotify->notifyCtx = ctx;
    }
    control->loop.setCompletionWake(notify != nullptr ? notifyMain : nullptr, control);
}

void quantap_control_nudge_main(QuantapControl* control) {
    if (control == nullptr || control->isVirtual() || !control->mainNotify ||
        !control->mainNotify->alive.load(std::memory_order_acquire)) {
        return;
    }
    bool hasNotify = false;
    {
        quantap::support::UnfairLockGuard guard(control->mainNotify->lock);
        hasNotify = control->mainNotify->notify != nullptr;
    }
    if (!hasNotify) {
        return;
    }
    if (control->mainNotify->nudgePending.exchange(1, std::memory_order_acq_rel) != 0) {
        return;
    }
    quantap::support::dispatchAsyncOwned<
        std::shared_ptr<ControlMainNotifyState>,
        runCoalescedNudge>(
        dispatch_get_main_queue(),
        std::make_unique<std::shared_ptr<ControlMainNotifyState>>(control->mainNotify));
}

void quantap_control_set_loop_notify(QuantapControl* control, QuantapControlNotify notify, void* ctx) {
    if (control == nullptr) {
        return;
    }
    control->loop.setCompletionWake(notify, ctx);
}

uint32_t quantap_control_pump(QuantapControl* control, uint32_t max_steps) {
    if (control == nullptr) {
        return 0;
    }
    return control->loop.pump(max_steps);
}

int32_t quantap_control_advance(QuantapControl* control, uint64_t ns) {
    if (control == nullptr || !control->isVirtual()) {
        return 0;
    }
    control->virtualClock.advance(ns);
    control->loop.wake();
    return 1;
}

uint64_t quantap_control_manual_advance_ns(void) { return 50000000ull; }

uint64_t quantap_control_manual_idle_sleep_ns(void) { return 1000000ull; }

uint64_t quantap_control_manual_sleep_ns(uint64_t stepNs) {
    const uint64_t cap = 10000000ull;
    const uint64_t ns = stepNs == 0 ? quantap_control_manual_idle_sleep_ns() : stepNs;
    if (ns > cap) return cap;
    return ns < 1ull ? 1ull : ns;
}

void quantap_control_read_snapshot(const QuantapControl* control, QuantapControlSnapshot* out) {
    if (out == nullptr) {
        return;
    }
    if (control == nullptr) {
        *out = QuantapControlSnapshot{};
        return;
    }
    *out = control->loop.snapshot();
}

void quantap_capture_hal_worker_prepare_job(void) {
    quantap_prefer_interactive();
}

namespace quantap {
namespace control {

void ControlLoop::startWait(const QuantapControlCommand& command) {
    PendingWait wait{};
    wait.mUsed = true;
    wait.mToken = command.token;
    wait.mPayload = commandPayload<QuantapControlWaitPayload>(command);
    if (wait.mPayload.poll != nullptr && wait.mPayload.poll(wait.mPayload.ctx) != 0) {
        finishWait(wait, quantapControlWaitReady);
        return;
    }
    if (wait.mPayload.timeoutNs == 0) {
        finishWait(wait, quantapControlWaitTimedOut);
        return;
    }
    for (PendingWait& slot : mWaits) {
        if (!slot.mUsed) {
            const uint64_t now = mClock.nowNs();
            const uint64_t timeout = wait.mPayload.timeoutNs;
            wait.mDeadlineNs = timeout > UINT64_MAX - now ? UINT64_MAX - 1 : now + timeout;
            const uint64_t period = wait.mPayload.poll != nullptr ? wait.mPayload.periodNs : 0;
            const uint64_t remaining = wait.mDeadlineNs > now ? wait.mDeadlineNs - now : 0;
            wait.mDueNs = period != 0 && period < remaining ? now + period : wait.mDeadlineNs;
            slot = wait;
            mState.waitsPending += 1;
            return;
        }
    }
    quantap_rt_log_notef("control wait-refused token=%llu pending=%llu",
                         static_cast<unsigned long long>(wait.mToken),
                         static_cast<unsigned long long>(mState.waitsPending));
    finishWait(wait, quantapControlWaitRefused);
}

void ControlLoop::cancelWait(uint64_t token) {
    for (PendingWait& slot : mWaits) {
        if (slot.mUsed && slot.mToken == token) {
            finishWait(slot, quantapControlWaitCancelled);
            return;
        }
    }
}

void ControlLoop::signalWait(uint64_t token) {
    const uint64_t now = mClock.nowNs();
    for (PendingWait& slot : mWaits) {
        if (slot.mUsed && slot.mToken == token) {
            slot.mDueNs = now;
            return;
        }
    }
}

void ControlLoop::finishWait(PendingWait& wait, int32_t status) {
    if (wait.mPayload.release != nullptr) {
        wait.mPayload.release(wait.mPayload.ctx);
    }
    if (&wait >= mWaits.data() && &wait < mWaits.data() + mWaits.size()) {
        mState.waitsPending -= 1;
    }
    wait.mUsed = false;
    complete(wait.mToken, quantapControlCommandWait, status, 0, 0);
}

uint32_t ControlLoop::serviceWaits() {
    if (mState.waitsPending == 0) {
        return 0;
    }
    uint32_t finished = 0;
    uint64_t left = mState.waitsPending;
    const uint64_t now = mClock.nowNs();
    for (PendingWait& slot : mWaits) {
        if (left == 0) {
            break;
        }
        if (!slot.mUsed) {
            continue;
        }
        --left;
        if (now < slot.mDueNs) {
            continue;
        }
        if (slot.mPayload.poll != nullptr && slot.mPayload.poll(slot.mPayload.ctx) != 0) {
            finishWait(slot, quantapControlWaitReady);
            ++finished;
        } else if (now >= slot.mDeadlineNs) {
            finishWait(slot, quantapControlWaitTimedOut);
            ++finished;
        } else {
            const uint64_t period = slot.mPayload.poll != nullptr ? slot.mPayload.periodNs : 0;
            slot.mDueNs = (period != 0 && period < slot.mDeadlineNs - now) ? (now + period) : slot.mDeadlineNs;
        }
    }
    return finished;
}

uint64_t ControlLoop::nextWaitDueNs() const {
    uint64_t due = UINT64_MAX;
    uint64_t left = mState.waitsPending;
    for (const PendingWait& slot : mWaits) {
        if (left == 0) {
            break;
        }
        if (slot.mUsed) {
            --left;
            due = slot.mDueNs < due ? slot.mDueNs : due;
        }
    }
    const uint64_t httpDelay = quantap_http_idle_rearm_delay_ns();
    if (httpDelay != UINT64_MAX) {
        const uint64_t now = mClock.nowNs();
        const uint64_t httpDue = httpDelay > UINT64_MAX - now ? UINT64_MAX : now + httpDelay;
        if (httpDue < due) {
            due = httpDue;
        }
    }
    return due;
}
} // namespace control
} // namespace quantap
