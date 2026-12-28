#pragma once

#include "HALPropertyBridge.h"
#include "SerialQueueDispatch.hpp"

#include <Block.h>

#include <atomic>
#include <memory>
#include <utility>

namespace quantap {
namespace hal {

namespace detail {

inline int& listenerBlockDepth() {
    thread_local int depth = 0;
    return depth;
}

struct ListenerBlockDepth {
    ListenerBlockDepth() { ++listenerBlockDepth(); }
    ~ListenerBlockDepth() { --listenerBlockDepth(); }
};

} // namespace detail

struct HALScopedPropertyListenerHooks {
    void* ctx = nullptr;
    OSStatus (*add)(
        void* ctx,
        AudioObjectID object,
        const AudioObjectPropertyAddress* address,
        dispatch_queue_t queue,
        AudioObjectPropertyListenerBlock block) = nullptr;
    OSStatus (*remove)(
        void* ctx,
        AudioObjectID object,
        const AudioObjectPropertyAddress* address,
        dispatch_queue_t queue,
        AudioObjectPropertyListenerBlock block) = nullptr;
};

/// CoreAudio property listener: retains state until block release; Detach/Fire share a lock;
/// defers Block_release if reset() runs on the listener queue or inside the block.
class HALScopedPropertyListener {
  public:
    template <typename State>
    using FireFn = void (*)(const std::shared_ptr<State>&);
    template <typename State>
    using DetachFn = void (*)(State&);

    HALScopedPropertyListener() = default;
    ~HALScopedPropertyListener() { reset(); }

    HALScopedPropertyListener(const HALScopedPropertyListener&) = delete;
    HALScopedPropertyListener& operator=(const HALScopedPropertyListener&) = delete;

    template <typename State>
    OSStatus install(
        AudioObjectID object,
        AudioObjectPropertyAddress address,
        dispatch_queue_t queue,
        std::shared_ptr<State> state,
        FireFn<State> fire,
        DetachFn<State> detach) {
        return installWithHooks(
            object, address, queue, std::move(state), fire, detach, nullptr);
    }

    template <typename State>
    OSStatus installWithHooks(
        AudioObjectID object,
        AudioObjectPropertyAddress address,
        dispatch_queue_t queue,
        std::shared_ptr<State> state,
        FireFn<State> fire,
        DetachFn<State> detach,
        const HALScopedPropertyListenerHooks* hooks) {
        reset();
        const OSStatus illegal = static_cast<OSStatus>(kAudioHardwareIllegalOperationError);
        if (object == 0 || queue == nullptr || !state || fire == nullptr || detach == nullptr) {
            return illegal;
        }

        auto model = std::make_shared<ModelT<State>>();
        model->mState = std::move(state);
        model->mFire = fire;
        model->mDetach = detach;
        mBlockRetain = model;
        Model* const rawModel = model.get();

        AudioObjectPropertyListenerBlock stack = ^(UInt32, const AudioObjectPropertyAddress*) {
          const detail::ListenerBlockDepth depth;
          if (rawModel == nullptr) {
              return;
          }
          // `mBlockRetain` / `BlockRelease::mRetain` keeps `rawModel` alive until `Block_release`.
          rawModel->blockDepth.fetch_add(1, std::memory_order_relaxed);
          rawModel->fire();
          rawModel->blockDepth.fetch_sub(1, std::memory_order_relaxed);
        };
        void* copied = Block_copy(stack);
        if (copied == nullptr) {
            mBlockRetain.reset();
            return illegal;
        }

        const HALScopedPropertyListenerHooks resolved = resolveHooks(hooks);
        const OSStatus status = resolved.add(
            resolved.ctx,
            object,
            &address,
            queue,
            reinterpret_cast<AudioObjectPropertyListenerBlock>(copied));
        if (status != noErr) {
            Block_release(copied);
            mBlockRetain.reset();
            return status;
        }

        mModel = std::move(model);
        mBlock = copied;
        mObject = object;
        mAddress = address;
        quantap::support::detail::retainDispatchObject(queue);
        mQueue = queue;
        mHookCtx = resolved.ctx;
        mRemove = resolved.remove;
        return noErr;
    }

    void reset() {
        std::shared_ptr<Model> model = std::move(mModel);
        const bool inBlock =
            (model && model->blockDepth.load(std::memory_order_relaxed) > 0) ||
            detail::listenerBlockDepth() > 0;
        if (model) {
            model->detach();
        }
        void* block = mBlock;
        mBlock = nullptr;
        const AudioObjectID object = mObject;
        mObject = 0;
        const AudioObjectPropertyAddress address = mAddress;
        mAddress = {};
        dispatch_queue_t queue = mQueue;
        mQueue = nullptr;
        void* const hookCtx = mHookCtx;
        mHookCtx = nullptr;
        RemoveFn remove = mRemove;
        mRemove = nullptr;
        const bool onCallbackThread =
            detail::listenerBlockDepth() > 0 ||
            (queue != nullptr && quantap::support::isOnSerialQueue(queue));

        if (block != nullptr && object != 0 && queue != nullptr && remove != nullptr) {
            (void)remove(
                hookCtx,
                object,
                &address,
                queue,
                reinterpret_cast<AudioObjectPropertyListenerBlock>(block));
            if (!onCallbackThread) {
                quantap::support::drainSerialQueue(queue);
            }
        }
        std::shared_ptr<Model> retained = std::move(mBlockRetain);
        if (block == nullptr) {
            if (queue != nullptr) {
                quantap::support::detail::releaseDispatchObject(queue);
            }
            return;
        }
        // Defer Block_release onto listener queue if running/queued on it.
        if (queue != nullptr && (inBlock || onCallbackThread)) {
            auto packOwned = std::make_unique<BlockRelease>();
            packOwned->block = block;
            packOwned->mRetain = std::move(retained);
            dispatch_async_f(queue, packOwned.release(), [](void* raw) {
                auto owned = std::unique_ptr<BlockRelease>(static_cast<BlockRelease*>(raw));
                if (owned->block != nullptr) {
                    Block_release(owned->block);
                }
            });
            quantap::support::detail::releaseDispatchObject(queue);
            return;
        }
        Block_release(block);
        if (queue != nullptr) {
            quantap::support::detail::releaseDispatchObject(queue);
        }
    }

    bool installed() const { return mBlock != nullptr; }

    void testInvoke() {
        if (mBlock == nullptr) {
            return;
        }
        std::shared_ptr<Model> keepModel = mBlockRetain;
        void* copied = Block_copy(mBlock);
        if (copied == nullptr) {
            return;
        }
        AudioObjectPropertyAddress address = mAddress;
        reinterpret_cast<AudioObjectPropertyListenerBlock>(copied)(1, &address);
        Block_release(copied);
    }

  private:
    using AddFn = OSStatus (*)(
        void*,
        AudioObjectID,
        const AudioObjectPropertyAddress*,
        dispatch_queue_t,
        AudioObjectPropertyListenerBlock);
    using RemoveFn = AddFn;

    struct Model {
        virtual ~Model() = default;
        virtual void fire() = 0;
        virtual void detach() = 0;
        std::atomic<int> blockDepth{0};
    };

    struct BlockRelease {
        void* block = nullptr;
        std::shared_ptr<Model> mRetain;
    };

    template <typename State>
    struct ModelT final : Model {
        std::shared_ptr<State> mState;
        FireFn<State> mFire = nullptr;
        DetachFn<State> mDetach = nullptr;

        void fire() override {
            if (mState && mFire != nullptr) {
                mFire(mState);
            }
        }
        void detach() override {
            if (mState && mDetach != nullptr) {
                mDetach(*mState);
            }
        }
    };

    static OSStatus realAdd(
        void*,
        AudioObjectID object,
        const AudioObjectPropertyAddress* address,
        dispatch_queue_t queue,
        AudioObjectPropertyListenerBlock block) {
        return quantap_hal_add_property_listener_block(object, address, queue, block);
    }

    static OSStatus realRemove(
        void*,
        AudioObjectID object,
        const AudioObjectPropertyAddress* address,
        dispatch_queue_t queue,
        AudioObjectPropertyListenerBlock block) {
        return quantap_hal_remove_property_listener_block(object, address, queue, block);
    }

    static HALScopedPropertyListenerHooks resolveHooks(const HALScopedPropertyListenerHooks* hooks) {
        HALScopedPropertyListenerHooks resolved{};
        if (hooks != nullptr) {
            resolved = *hooks;
        }
        if (resolved.add == nullptr) {
            resolved.add = &realAdd;
        }
        if (resolved.remove == nullptr) {
            resolved.remove = &realRemove;
        }
        return resolved;
    }

    std::shared_ptr<Model> mModel;
    std::shared_ptr<Model> mBlockRetain;
    void* mBlock = nullptr;
    AudioObjectID mObject = 0;
    AudioObjectPropertyAddress mAddress{};
    dispatch_queue_t mQueue = nullptr;
    void* mHookCtx = nullptr;
    RemoveFn mRemove = nullptr;
};

} // namespace hal
} // namespace quantap
