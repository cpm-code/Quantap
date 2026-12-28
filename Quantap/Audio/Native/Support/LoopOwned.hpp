#pragma once

#include <cassert>
#include <utility>

#include "ControlLoop.hpp"

namespace quantap {
namespace support {

/// Confines `T` to its owning `ControlLoop` thread in debug builds; zero overhead in release.
template <typename T>
class LoopOwned {
  public:
    LoopOwned() = default;
    explicit LoopOwned(T value) : mValue(std::move(value)) {}

    T& get(const quantap::control::ControlLoop* loop) {
        assertOwner(loop);
        return mValue;
    }

    const T& get(const quantap::control::ControlLoop* loop) const {
        assertOwner(loop);
        return mValue;
    }

    T& getUnchecked() { return mValue; }
    const T& getUnchecked() const { return mValue; }

  private:
    static void assertOwner(const quantap::control::ControlLoop* loop) {
#if defined(DEBUG) && DEBUG
        assert(loop == nullptr ||
               loop->mode() != quantap::control::ControlLoop::Mode::kThreaded ||
               loop->isLoopThread());
#else
        (void)loop;
#endif
    }

    T mValue{};
};

} // namespace support
} // namespace quantap
