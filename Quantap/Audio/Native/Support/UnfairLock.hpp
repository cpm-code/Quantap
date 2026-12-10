#pragma once

#include <os/lock.h>

namespace quantap::support {

/// In-memory critical section. Do not hold it across a wait, a syscall, or
/// another lock that can block (`std::mutex`, SQLite, a file, or a socket).
class UnfairLock {
  public:
    UnfairLock() = default;
    UnfairLock(const UnfairLock&) = delete;
    UnfairLock& operator=(const UnfairLock&) = delete;

    void lock() noexcept { os_unfair_lock_lock(&mLock); }
    void unlock() noexcept { os_unfair_lock_unlock(&mLock); }
    bool tryLock() noexcept { return os_unfair_lock_trylock(&mLock); }

  private:
    os_unfair_lock mLock = OS_UNFAIR_LOCK_INIT;
};

/// Releases on destruction. `unlock()` drops the lock early so a later call
/// can take a blocking lock.
class UnfairLockGuard {
  public:
    explicit UnfairLockGuard(UnfairLock& lock) noexcept : mLock(&lock) { mLock->lock(); }
    ~UnfairLockGuard() { unlock(); }

    UnfairLockGuard(const UnfairLockGuard&) = delete;
    UnfairLockGuard& operator=(const UnfairLockGuard&) = delete;

    void unlock() noexcept {
        if (mLock != nullptr) {
            mLock->unlock();
            mLock = nullptr;
        }
    }

  private:
    UnfairLock* mLock = nullptr;
};

} // namespace quantap::support
