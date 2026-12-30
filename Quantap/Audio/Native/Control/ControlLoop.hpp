#pragma once

#include <dispatch/dispatch.h>

#include <array>
#include <atomic>
#include <cstdint>
#include <deque>
#include <mutex>
#include <thread>

#include "Control.h"
#include "ControlClock.hpp"
#include "UnfairLock.hpp"
#include "ControlCommandQueue.hpp"
#include "ControlHALPort.hpp"
#include "ControlSnapshot.hpp"
#include "MixClockPlan.hpp"
#include "DACControl.hpp"

namespace quantap {
namespace control {

class ControlLoop {
  public:
    static constexpr std::size_t kQueueCapacity = 512;
    // Every pending wait must be able to post its completion at once.
    static_assert(quantapControlWaitSlots * 2 <= kQueueCapacity, "completions cover a full wait table");

    enum class Mode { kManual,
                      kThreaded };

    enum class ThreadPolicy { kSoftRT,
                              kUserInteractive };

    ControlLoop(Mode mode, HALPort& hal, Clock& clock, int32_t threadPolicy = quantapControlThreadUserInteractive);
    ~ControlLoop();

    void stopThread();

    ControlLoop(const ControlLoop&) = delete;
    ControlLoop& operator=(const ControlLoop&) = delete;

    bool post(const QuantapControlCommand& command);

    /// Manual mode only; threaded mode returns 0.
    uint32_t pump(uint32_t maxSteps);

    void wake();

    static dispatch_time_t wakeDispatchTime(uint64_t wakeDue, uint64_t now);

    void applySession(const QuantapControlCommand& command);
    void setSessionStreaming(int on);

    QuantapControlSnapshot snapshot() const { return mPublished.read(); }

    using CompletionWake = void (*)(void* ctx);

    /// Called on loop thread after completions until `takeCompletion` drains empty; set before first post.
    void setCompletionWake(CompletionWake wake, void* ctx);

    bool takeCompletion(QuantapControlCompletion& out);

    Mode mode() const { return mMode; }

    bool isLoopThread() const;

    using DrainEnd = void (*)(ControlLoop* loop);
    /// Called on the draining thread at the end of every drain; set before the first post.
    void setDrainEnd(DrainEnd fn);

    MixClockPlan& mixClock() { return mMixClock; }
    const MixClockPlan& mixClock() const { return mMixClock; }

    DACControl& dac() { return mDAC; }
    const DACControl& dac() const { return mDAC; }

  private:
    void run();
    void releaseQueuedCommands();
    uint32_t drain(uint32_t maxSteps);
    void apply(const QuantapControlCommand& command);
    void complete(const QuantapControlCommand& command, int32_t status, double rate, int32_t didSet);
    void complete(uint64_t token, int32_t kind, int32_t status, double rate, int32_t didSet);
    void holdCompletion(const QuantapControlCompletion& done);
    bool takeHeldCompletion(QuantapControlCompletion& out);
    void wakeForCompletions();
    void startWait(const QuantapControlCommand& command);
    void cancelWait(uint64_t token);
    void signalWait(uint64_t token);
    uint32_t serviceWaits();
    uint64_t nextWaitDueNs() const;

    struct PendingWait {
        bool mUsed = false;
        uint64_t mToken = 0;
        QuantapControlWaitPayload mPayload{};
        uint64_t mDueNs = 0;
        uint64_t mDeadlineNs = 0;
    };

    void finishWait(PendingWait& wait, int32_t status);

    Mode mMode = Mode::kManual;
    ThreadPolicy mThreadPolicy = ThreadPolicy::kUserInteractive;
    HALPort& mHAL;
    Clock& mClock;
    MixClockPlan mMixClock;
    DACControl mDAC;
    CommandQueue<QuantapControlCommand, kQueueCapacity> mQueue;
    PublishedSnapshot<QuantapControlSnapshot> mPublished;
    QuantapControlSnapshot mState{};
    CommandQueue<QuantapControlCompletion, kQueueCapacity> mCompletions;
    /// Non-zero-token completions that overflowed `mCompletions` (waiters may block on them).
    quantap::support::UnfairLock mHeldCompletionLock;
    std::deque<QuantapControlCompletion> mHeldCompletions;
    quantap::support::UnfairLock mCompletionWakeLock;
    CompletionWake mCompletionWake = nullptr;
    void* mCompletionWakeCtx = nullptr;
    std::atomic<bool> mCompletionWakePending{false};
    bool mCompletedInDrain = false;
    std::atomic<DrainEnd> mDrainEnd{nullptr};
    std::array<PendingWait, quantapControlWaitSlots> mWaits{};
    dispatch_semaphore_t mWake = nullptr;
    std::atomic<bool> mWakeNeeded{false};
    std::atomic<bool> mWakeAsleep{false};
    quantap::support::UnfairLock mPostLock;
    std::mutex mStopLock;
    std::atomic<bool> mStop{false};
    std::thread mThread;
};

template <typename T>
inline T commandPayload(const QuantapControlCommand& command) {
    T value{};
    static_assert(sizeof(T) <= sizeof(command.payload), "payload fits command");
    std::memcpy(static_cast<void*>(&value), command.payload, sizeof(T));
    return value;
}

} // namespace control
} // namespace quantap
