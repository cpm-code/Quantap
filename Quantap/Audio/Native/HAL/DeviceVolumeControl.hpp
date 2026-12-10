#pragma once

#include <atomic>
#include <cstdint>

#include "DACControl.h"
#include "ControlHALPort.hpp"

namespace quantap {
namespace control {

class DeviceVolumeControl {
  public:
    explicit DeviceVolumeControl(HALPort& hal);
    ~DeviceVolumeControl();

    void setDevice(uint32_t dev);
    int32_t applyVolume(double scalar, bool muted, float loDb, float hiDb, float* outDb);
    int32_t setUnity();
    int32_t setPan(int32_t balance);
    int32_t loudestDb(float* out);
    bool safeToReleasePCM(double scalar, float loDb, float hiDb);
    bool chipLouderThan(double scalar, float loDb, float hiDb);
    void refreshTargets();
    const QuantapVolumeTargets& targets() const { return mTargets; }

  private:
    bool anyMuted() const;
    int32_t loadTargets();
    int32_t setMuted(bool muted);
    int32_t writeVolumeScalar(double scalar, float loDb, float hiDb, float* outDb);

    HALPort& mHAL;
    QuantapVolumeTargets mTargets{};
    bool mValid = false;
    std::atomic<int32_t> mDirty{1};
    uint32_t mDev = 0;
};

} // namespace control
} // namespace quantap
