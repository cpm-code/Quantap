#pragma once

#include "LockFreeMPSC.hpp"

#include <cstddef>

namespace quantap {
namespace control {

template <typename T, std::size_t Capacity>
class CommandQueue {
  public:
    bool push(const T& value) { return mRing.tryPush(value); }

    /// Single consumer only.
    bool pop(T& out) { return mRing.tryPop(out); }

    static constexpr std::size_t capacity() { return Capacity; }

  private:
    LockFreeMPSC<T, Capacity> mRing;
};

} // namespace control
} // namespace quantap
