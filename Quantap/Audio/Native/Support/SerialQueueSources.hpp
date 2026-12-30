#pragma once

#include "SerialQueueDispatch.hpp"

#include <dispatch/dispatch.h>
#include <os/lock.h>

#include <cstdint>
#include <memory>
#include <new>
#include <utility>

namespace quantap::support {

namespace detail {

struct OneShotBox {
    void (*run)(void*) = nullptr;
    void* ctx = nullptr;
    void (*destroy)(void*) = nullptr;
    std::atomic<int> reapOutside{0};
    std::atomic<int> settled{0};

    void destroyCtx() {
        if (destroy != nullptr && ctx != nullptr) {
            destroy(ctx);
        }
        ctx = nullptr;
        destroy = nullptr;
    }

    ~OneShotBox() { destroyCtx(); }
};

inline void oneShotFired(void* raw) {
    auto* box = static_cast<OneShotBox*>(raw);
    if (box != nullptr && box->run != nullptr && box->ctx != nullptr) {
        box->run(box->ctx);
    }
}

inline void oneShotCancelled(void* raw) {
    auto* box = static_cast<OneShotBox*>(raw);
    if (box == nullptr) {
        return;
    }
    box->destroyCtx();
    if (box->reapOutside.load(std::memory_order_acquire) != 0) {
        box->settled.store(1, std::memory_order_release);
        return;
    }
    auto owned = std::unique_ptr<OneShotBox>(box);
}

} // namespace detail

/// Serial queue created, tagged, drained, and released as one object.
/// `reset` drains only when the caller is off the queue, so a callback can
/// drop the owner without deadlocking. Destroy listeners and sources first.
class OwnedSerialQueue {
  public:
    OwnedSerialQueue() = default;
    explicit OwnedSerialQueue(const char* label) { create(label); }
    ~OwnedSerialQueue() { reset(); }

    OwnedSerialQueue(const OwnedSerialQueue&) = delete;
    OwnedSerialQueue& operator=(const OwnedSerialQueue&) = delete;

    bool create(const char* label) {
        reset();
        if (label == nullptr) {
            return false;
        }
        dispatch_queue_t created = dispatch_queue_create(label, DISPATCH_QUEUE_SERIAL);
        if (created == nullptr) {
            return false;
        }
        tagSerialQueue(created);
        mQueue = created;
        return true;
    }

    void retain(dispatch_queue_t queue) {
        reset();
        if (queue == nullptr) {
            return;
        }
        detail::retainDispatchObject(queue);
        if (queue != dispatch_get_main_queue()) {
            tagSerialQueue(queue);
        }
        mQueue = queue;
    }

    dispatch_queue_t get() const { return mQueue; }
    operator dispatch_queue_t() const { return mQueue; }

    void drain() const { drainSerialQueue(mQueue); }

    template <typename Fn>
    void runSync(Fn&& fn) const {
        runSyncOnSerialQueue(mQueue, std::forward<Fn>(fn));
    }

    void reset() {
        dispatch_queue_t queue = mQueue;
        mQueue = nullptr;
        if (queue == nullptr) {
            return;
        }
        if (queue != dispatch_get_main_queue()) {
            drainSerialQueue(queue);
        }
        detail::releaseDispatchObject(queue);
    }

  private:
    dispatch_queue_t mQueue = nullptr;
};

/// One-shot timer. The cancel handler deletes `ctx` after the fire callback
/// returns, including when that callback cancels the timer.
class SerialOneShotTimer {
  public:
    SerialOneShotTimer() = default;
    ~SerialOneShotTimer() { cancel(); }

    SerialOneShotTimer(const SerialOneShotTimer&) = delete;
    SerialOneShotTimer& operator=(const SerialOneShotTimer&) = delete;

    void cancel() {
        dispatch_source_t source = nullptr;
        detail::OneShotBox* box = nullptr;
        dispatch_queue_t queue = nullptr;
        {
            UnfairLockGuard guard(mLock);
            source = mSource;
            box = mBox;
            queue = mQueue;
            mSource = nullptr;
            mBox = nullptr;
            mQueue = nullptr;
        }
        finalizeDetached(source, box, queue);
    }

    template <typename Ctx, void (*Run)(Ctx*)>
    bool arm(dispatch_queue_t queue, int64_t delayNs, uint64_t leewayNs, std::unique_ptr<Ctx> ctx) {
        if (queue == nullptr || !ctx) {
            cancel();
            return false;
        }
        tagSerialQueue(queue);
        dispatch_source_t source = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0, queue);
        if (source == nullptr) {
            return false;
        }
        auto boxOwned = std::unique_ptr<detail::OneShotBox>(new (std::nothrow) detail::OneShotBox);
        if (boxOwned == nullptr) {
            dispatch_source_cancel(source);
            dispatch_resume(source);
            detail::releaseDispatchObject(source);
            return false;
        }
        detail::OneShotBox* box = boxOwned.release();
        box->run = [](void* raw) { Run(static_cast<Ctx*>(raw)); };
        box->ctx = ctx.release();
        box->destroy = [](void* raw) { auto owned = std::unique_ptr<Ctx>(static_cast<Ctx*>(raw)); };
        const int64_t delay = delayNs < 0 ? 0 : delayNs;
        dispatch_source_set_timer(
            source, dispatch_time(DISPATCH_TIME_NOW, delay), DISPATCH_TIME_FOREVER, leewayNs);
        dispatch_set_context(source, box);
        dispatch_source_set_event_handler_f(source, detail::oneShotFired);
        dispatch_source_set_cancel_handler_f(source, detail::oneShotCancelled);

        dispatch_source_t prevSource = nullptr;
        detail::OneShotBox* prevBox = nullptr;
        dispatch_queue_t prevQueue = nullptr;
        {
            UnfairLockGuard guard(mLock);
            prevSource = mSource;
            prevBox = mBox;
            prevQueue = mQueue;
            detail::retainDispatchObject(queue);
            mSource = source;
            mBox = box;
            mQueue = queue;
            dispatch_resume(source);
        }
        finalizeDetached(prevSource, prevBox, prevQueue);
        return true;
    }

  private:
    static void finalizeDetached(
        dispatch_source_t source, detail::OneShotBox* box, dispatch_queue_t queue) {
        if (source != nullptr) {
            const bool reap = queue != nullptr && !isOnSerialQueue(queue);
            if (box != nullptr) {
                box->reapOutside.store(reap ? 1 : 0, std::memory_order_release);
            }
            dispatch_source_cancel(source);
            detail::releaseDispatchObject(source);
            if (reap && box != nullptr) {
                while (box->settled.load(std::memory_order_acquire) == 0) {
                    drainSerialQueue(queue);
                }
                auto owned = std::unique_ptr<detail::OneShotBox>(box);
            }
        }
        detail::releaseDispatchObject(queue);
    }
    UnfairLock mLock;
    dispatch_source_t mSource = nullptr;
    detail::OneShotBox* mBox = nullptr;
    dispatch_queue_t mQueue = nullptr;
};

} // namespace quantap::support
