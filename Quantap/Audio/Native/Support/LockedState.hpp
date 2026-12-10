#pragma once

#include "UnfairLock.hpp"
#include <type_traits>
#include <utility>

namespace quantap::support {

template <typename T, typename Lock = UnfairLock>
class LockedState {
  public:
    template <typename Fn>
    decltype(auto) read(Fn&& fn) const {
        UnfairLockGuard lock(mLock);
        return std::forward<Fn>(fn)(mValue);
    }

    template <typename Fn>
    decltype(auto) mutate(Fn&& fn) {
        UnfairLockGuard lock(mLock);
        return std::forward<Fn>(fn)(mValue);
    }

    T copy() const {
        UnfairLockGuard lock(mLock);
        return mValue;
    }

    template <typename Member>
    Member readField(Member T::* member) const {
        UnfairLockGuard lock(mLock);
        return mValue.*member;
    }

    template <typename Member, typename Value>
    void writeField(Member T::* member, Value&& value) {
        UnfairLockGuard lock(mLock);
        mValue.*member = std::forward<Value>(value);
    }

    T& unsafeRef() { return mValue; }
    const T& unsafeRef() const { return mValue; }

  private:
    mutable Lock mLock;
    T mValue{};
};

template <typename State, auto CopyFn, typename Fn>
inline decltype(auto) withLiveCopy(Fn&& fn) {
    State state{};
    CopyFn(&state);
    return std::forward<Fn>(fn)(state);
}

template <typename State, auto CopyFn, auto Member>
inline auto liveField(void*) -> std::remove_cvref_t<decltype(std::declval<const State&>().*Member)> {
    State state{};
    CopyFn(&state);
    return state.*Member;
}

template <typename State, auto BeginFn, auto CommitFn, typename Fn>
inline void withLiveMutation(Fn&& fn) {
    State state{};
    BeginFn(&state);
    std::forward<Fn>(fn)(state);
    CommitFn(&state);
}

} // namespace quantap::support
