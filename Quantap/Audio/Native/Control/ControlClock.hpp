#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>

/// Time source for the control loop. Production reads the steady clock; tests
/// use the virtual clock and move it by hand.
namespace quantap {
namespace control {

class Clock {
  public:
    virtual ~Clock() = default;
    virtual uint64_t nowNs() const = 0;
};

class SteadyClock final : public Clock {
  public:
    uint64_t nowNs() const override {
        const auto now = std::chrono::steady_clock::now().time_since_epoch();
        return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(now).count());
    }
};

class VirtualClock final : public Clock {
  public:
    explicit VirtualClock(uint64_t startNs = 0) : now_(startNs) {}

    uint64_t nowNs() const override { return now_.load(std::memory_order_acquire); }

    void advance(uint64_t ns) { now_.fetch_add(ns, std::memory_order_acq_rel); }

  private:
    std::atomic<uint64_t> now_;
};

} // namespace control
} // namespace quantap
