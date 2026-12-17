#pragma once

#include "UnfairLock.hpp"

#include <dispatch/dispatch.h>

#include <atomic>
#include <cstdint>
#include <memory>
#include <utility>

namespace quantap::support {

namespace detail {
inline const int kSerialQueueSpecificKey = 0;
inline void noopDrainWork(void*) {}

inline void* queueIdentityPtr(dispatch_queue_t queue) {
#ifdef __OBJC__
    return (__bridge void*)queue;
#else
    return static_cast<void*>(queue);
#endif
}

struct RepeatingTimerState {
    std::atomic<bool> alive{true};
    UnfairLock lock;
    void (*fn)(void*) = nullptr;
    void* ctx = nullptr;
};

inline void repeatingTimerCancelCleanup(void* raw) {
    auto owned = std::unique_ptr<std::shared_ptr<RepeatingTimerState>>(
        static_cast<std::shared_ptr<RepeatingTimerState>*>(raw));
}

inline void repeatingTimerFired(void* raw) {
    auto* holder = static_cast<std::shared_ptr<RepeatingTimerState>*>(raw);
    if (holder == nullptr || !*holder || !(*holder)->alive.load(std::memory_order_acquire)) return;
    RepeatingTimerState* const state = holder->get();
    void (*fn)(void*) = nullptr;
    void* ctx = nullptr;
    {
        UnfairLockGuard guard(state->lock);
        fn = state->alive.load(std::memory_order_relaxed) ? state->fn : nullptr;
        ctx = state->ctx;
    }
    if (fn != nullptr) fn(ctx);
}

struct ReadSourceState {
    std::atomic<bool> active{true};
    UnfairLock lock;
    void (*onReadable)(void*) = nullptr;
    void* ctx = nullptr;
    int fd = -1;
    void (*closeFd)(int) = nullptr;
    void (*onCancel)(void*) = nullptr;
    void* cancelCtx = nullptr;
};

inline void readSourceCancelCleanup(void* raw) {
    auto* state = static_cast<ReadSourceState*>(raw);
    if (state == nullptr) return;
    auto owned = std::unique_ptr<ReadSourceState>(state);
    if (owned->closeFd != nullptr && owned->fd >= 0) owned->closeFd(owned->fd);
    if (owned->onCancel != nullptr) owned->onCancel(owned->cancelCtx);
}

inline void readSourceFired(void* raw) {
    auto* state = static_cast<ReadSourceState*>(raw);
    if (state == nullptr || !state->active.load(std::memory_order_acquire)) return;
    void (*fn)(void*) = nullptr;
    void* ctx = nullptr;
    {
        UnfairLockGuard guard(state->lock);
        fn = state->active.load(std::memory_order_relaxed) ? state->onReadable : nullptr;
        ctx = state->ctx;
    }
    if (fn != nullptr) fn(ctx);
}

template <typename DispatchObj>
inline void retainDispatchObject(DispatchObj obj) {
#if !defined(OS_OBJECT_USE_OBJC) || !OS_OBJECT_USE_OBJC || \
    !defined(OS_OBJECT_USE_OBJC_RETAIN_RELEASE) || !OS_OBJECT_USE_OBJC_RETAIN_RELEASE
    if (obj != nullptr) {
        dispatch_retain(obj);
    }
#else
    (void)obj;
#endif
}

template <typename DispatchObj>
inline void releaseDispatchObject(DispatchObj obj) {
#if !defined(OS_OBJECT_USE_OBJC) || !OS_OBJECT_USE_OBJC || \
    !defined(OS_OBJECT_USE_OBJC_RETAIN_RELEASE) || !OS_OBJECT_USE_OBJC_RETAIN_RELEASE
    if (obj != nullptr) {
        dispatch_release(obj);
    }
#else
    (void)obj;
#endif
}
} // namespace detail

inline void tagSerialQueue(dispatch_queue_t queue) {
    if (queue != nullptr) {
        dispatch_queue_set_specific(
            queue, &detail::kSerialQueueSpecificKey, detail::queueIdentityPtr(queue), nullptr);
    }
}

inline bool isOnSerialQueue(dispatch_queue_t queue) {
    return queue != nullptr &&
           dispatch_get_specific(&detail::kSerialQueueSpecificKey) == detail::queueIdentityPtr(queue);
}

template <typename T, void (*Fn)(std::unique_ptr<T>)>
inline void dispatchAsyncOwned(dispatch_queue_t queue, std::unique_ptr<T> payload) {
    if (queue == nullptr || !payload) {
        return;
    }
    dispatch_async_f(queue, payload.release(), [](void* raw) {
        auto owned = std::unique_ptr<T>(static_cast<T*>(raw));
        Fn(std::move(owned));
    });
}

/// Runs inline if already on `queue` to prevent reentrant `dispatch_sync_f` deadlocks.
template <typename Fn>
inline void runSyncOnSerialQueue(dispatch_queue_t queue, Fn&& fn) {
    if (queue == nullptr || isOnSerialQueue(queue)) {
        fn();
        return;
    }
    auto* ptr = &fn;
    dispatch_sync_f(
        queue,
        ptr,
        [](void* raw) { (*static_cast<decltype(ptr)>(raw))(); });
}

inline void drainSerialQueue(dispatch_queue_t queue) {
    if (queue != nullptr && !isOnSerialQueue(queue)) {
        dispatch_sync_f(queue, nullptr, detail::noopDrainWork);
    }
}

/// Pure C `dispatch_async_f` avoids ObjC block stack-capture pitfalls.
template <typename Ctx, void (*Run)(Ctx*)>
inline void dispatchAsyncOwned(dispatch_queue_t queue, std::unique_ptr<Ctx> ctx) {
    if (queue == nullptr || !ctx) {
        return;
    }
    dispatch_async_f(
        queue,
        ctx.release(),
        [](void* raw) {
            auto owned = std::unique_ptr<Ctx>(static_cast<Ctx*>(raw));
            Run(owned.get());
        });
}

template <typename Ctx, void (*Run)(Ctx*)>
inline void dispatchAfterOwned(dispatch_time_t when, dispatch_queue_t queue, std::unique_ptr<Ctx> ctx) {
    if (queue == nullptr || !ctx) {
        return;
    }
    dispatch_after_f(
        when,
        queue,
        ctx.release(),
        [](void* raw) {
            auto owned = std::unique_ptr<Ctx>(static_cast<Ctx*>(raw));
            Run(owned.get());
        });
}

class SerialReadSource {
  public:
    using EventFn = void (*)(void*);
    using CloseFdFn = void (*)(int);
    using CancelFn = void (*)(void*);

    SerialReadSource() = default;
    SerialReadSource(const SerialReadSource&) = delete;
    SerialReadSource& operator=(const SerialReadSource&) = delete;
    ~SerialReadSource() { stop(); }

    bool isActive() const { return mSource != nullptr; }

    bool start(
        dispatch_queue_t queue,
        int fd,
        EventFn onReadable,
        void* ctx,
        CloseFdFn closeFd = nullptr,
        CancelFn onCancel = nullptr,
        void* cancelCtx = nullptr) {
        return startKind(DISPATCH_SOURCE_TYPE_READ, queue, fd, onReadable, ctx, closeFd, onCancel, cancelCtx);
    }

    bool startWrite(
        dispatch_queue_t queue,
        int fd,
        EventFn onWritable,
        void* ctx,
        CloseFdFn closeFd = nullptr,
        CancelFn onCancel = nullptr,
        void* cancelCtx = nullptr) {
        return startKind(DISPATCH_SOURCE_TYPE_WRITE, queue, fd, onWritable, ctx, closeFd, onCancel, cancelCtx);
    }

    void stop() {
        stopAndClose(nullptr);
    }

    void stopAndClose(CloseFdFn closeFd) {
        if (mState != nullptr) {
            mState->active.store(false, std::memory_order_release);
            {
                UnfairLockGuard guard(mState->lock);
                mState->onReadable = nullptr;
                mState->ctx = nullptr;
                if (closeFd != nullptr) mState->closeFd = closeFd;
            }
            mState = nullptr;
        }
        if (mSource != nullptr) {
            dispatch_source_cancel(mSource);
            detail::releaseDispatchObject(mSource);
            mSource = nullptr;
        }
    }

  private:
    bool startKind(
        dispatch_source_type_t kind,
        dispatch_queue_t queue,
        int fd,
        EventFn fn,
        void* ctx,
        CloseFdFn closeFd,
        CancelFn onCancel,
        void* cancelCtx) {
        stop();
        if (queue == nullptr || fd < 0 || fn == nullptr) {
            if (closeFd != nullptr && fd >= 0) closeFd(fd);
            if (onCancel != nullptr) onCancel(cancelCtx);
            return false;
        }
        dispatch_source_t created = dispatch_source_create(kind, static_cast<uintptr_t>(fd), 0, queue);
        if (created == nullptr) {
            if (closeFd != nullptr) closeFd(fd);
            if (onCancel != nullptr) onCancel(cancelCtx);
            return false;
        }
        auto stateOwned = std::make_unique<detail::ReadSourceState>();
        stateOwned->onReadable = fn;
        stateOwned->ctx = ctx;
        stateOwned->fd = fd;
        stateOwned->closeFd = closeFd;
        stateOwned->onCancel = onCancel;
        stateOwned->cancelCtx = cancelCtx;
        detail::ReadSourceState* state = stateOwned.release();
        dispatch_set_context(created, state);
        dispatch_source_set_event_handler_f(created, detail::readSourceFired);
        dispatch_source_set_cancel_handler_f(created, detail::readSourceCancelCleanup);
        mSource = created;
        mState = state;
        dispatch_resume(created);
        return true;
    }

    dispatch_source_t mSource = nullptr;
    detail::ReadSourceState* mState = nullptr;
};

class SerialRepeatingTimer {
  public:
    using TickFn = void (*)(void*);

    SerialRepeatingTimer() = default;
    SerialRepeatingTimer(const SerialRepeatingTimer&) = delete;
    SerialRepeatingTimer& operator=(const SerialRepeatingTimer&) = delete;
    ~SerialRepeatingTimer() { stop(); }

    void setCallback(TickFn fn, void* ctx) {
        UnfairLockGuard guard(mLock);
        mFn = fn;
        mCtx = ctx;
        setLaneCallback(mLane, fn, ctx);
    }

    void start(
        dispatch_queue_t queue,
        uint64_t initialDelayNs,
        uint64_t intervalNs,
        uint64_t leewayNs,
        bool requireCallback = false) {
        if (queue == nullptr) return;
        tagSerialQueue(queue);
        Detached previous{};
        {
            UnfairLockGuard guard(mLock);
            if (requireCallback && mFn == nullptr) return;
            if (mTimer != nullptr && mQueue == queue && mLane) {
                setLaneCallback(mLane, mFn, mCtx);
                return;
            }
            previous = detachLocked();
        }
        finalizeDetached(previous);

        dispatch_source_t created = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0, queue);
        if (created == nullptr) return;
        auto lane = std::make_shared<detail::RepeatingTimerState>();
        auto holderOwned = std::make_unique<std::shared_ptr<detail::RepeatingTimerState>>(lane);
        auto* holder = holderOwned.release();
        dispatch_set_context(created, holder);
        dispatch_source_set_timer(
            created,
            dispatch_time(DISPATCH_TIME_NOW, static_cast<int64_t>(initialDelayNs)),
            intervalNs,
            leewayNs);
        dispatch_source_set_event_handler_f(created, detail::repeatingTimerFired);
        dispatch_source_set_cancel_handler_f(created, detail::repeatingTimerCancelCleanup);

        Detached superseded{};
        {
            UnfairLockGuard guard(mLock);
            {
                UnfairLockGuard laneGuard(lane->lock);
                lane->fn = mFn;
                lane->ctx = mCtx;
            }
            superseded = detachLocked();
            detail::retainDispatchObject(queue);
            mTimer = created;
            mQueue = queue;
            mLane = std::move(lane);
            dispatch_resume(created);
        }

        finalizeDetached(superseded);
    }

    void stop() {
        Detached detached = takeDetached();
        finalizeDetached(detached);
    }

  private:
    struct Detached {
        dispatch_source_t timer = nullptr;
        dispatch_queue_t queue = nullptr;
        std::shared_ptr<detail::RepeatingTimerState> lane;
    };

    static void setLaneCallback(
        const std::shared_ptr<detail::RepeatingTimerState>& lane, TickFn fn, void* ctx) {
        if (!lane) return;
        UnfairLockGuard laneGuard(lane->lock);
        lane->fn = fn;
        lane->ctx = ctx;
    }

    Detached takeDetached() {
        UnfairLockGuard guard(mLock);
        return detachLocked();
    }

    Detached detachLocked() {
        Detached out{mTimer, mQueue, std::move(mLane)};
        mTimer = nullptr;
        mQueue = nullptr;
        if (out.lane) {
            out.lane->alive.store(false, std::memory_order_release);
            UnfairLockGuard laneGuard(out.lane->lock);
            out.lane->fn = nullptr;
            out.lane->ctx = nullptr;
        }
        return out;
    }

    static void finalizeDetached(Detached& detached) {
        if (detached.timer != nullptr) {
            dispatch_source_cancel(detached.timer);
            detail::releaseDispatchObject(detached.timer);
            detached.timer = nullptr;
        }
        if (detached.queue != nullptr) {
            drainSerialQueue(detached.queue);
            detail::releaseDispatchObject(detached.queue);
            detached.queue = nullptr;
        }
        detached.lane.reset();
    }

    UnfairLock mLock;
    dispatch_source_t mTimer = nullptr;
    dispatch_queue_t mQueue = nullptr;
    std::shared_ptr<detail::RepeatingTimerState> mLane;
    TickFn mFn = nullptr;
    void* mCtx = nullptr;
};

} // namespace quantap::support
