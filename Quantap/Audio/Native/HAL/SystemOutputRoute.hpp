#pragma once

#include <cstdint>

#include "ControlHALPort.hpp"
#include "MixClockControl.h"

namespace quantap {
namespace control {

class SystemOutputRoute {
  public:
    explicit SystemOutputRoute(HALPort& hal);

    void setRecordPath(const char* path);
    void setRouteFacts(const QuantapMixClockRoute& route) { mRoute = route; }

    int32_t route(uint32_t device);
    int32_t restore();

    uint32_t pickAlertDevice(uint32_t captureDevice, uint32_t localDAC) const;

  private:
    void noteRestore(uint32_t selector, uint32_t saved, uint32_t routed);
    int32_t moveDefault(uint32_t selector, uint32_t device, uint32_t* saved, int32_t* didSteal);
    int32_t parkAlertSounds(uint32_t captureDevice);

    HALPort& mHAL;
    QuantapMixClockRoute mRoute{};
    char mRecordPath[512]{};
    uint32_t mSavedDefaultOutput = 0;
    uint32_t mSavedDefaultSystemOutput = 0;
    int32_t mDidStealDefaultOutput = 0;
    int32_t mDidStealSystemOutput = 0;
};

} // namespace control
} // namespace quantap
