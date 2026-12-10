#pragma once

#include "ControlLoop.hpp"
#include "UnfairLock.hpp"

#include <atomic>
#include <memory>

struct ControlMainNotifyState {
    std::atomic<bool> alive{true};
    quantap::support::UnfairLock lock;
    QuantapControlNotify notify = nullptr;
    void* notifyCtx = nullptr;
    std::atomic<int> nudgePending{0};
};

struct QuantapControl {
    QuantapControl(quantap::control::ControlLoop::Mode mode, bool useVirtualClock, int32_t threadPolicy);

    bool isVirtual() const;

    quantap::control::CoreAudioHALPort hal;
    quantap::control::SteadyClock steadyClock;
    quantap::control::VirtualClock virtualClock;
    quantap::control::Clock& clock;
    quantap::control::ControlLoop loop;
    std::shared_ptr<ControlMainNotifyState> mainNotify = std::make_shared<ControlMainNotifyState>();
};
