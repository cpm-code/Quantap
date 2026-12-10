#pragma once

#include <cstdint>

#include "MixClockControl.h"
#include "DACControl.h"

#include <atomic>
#include "SerialQueueSources.hpp"

#include <dispatch/dispatch.h>
#include <memory>
#include <string>
#include <vector>

namespace quantap {
namespace control {

class HALPort {
  public:
    virtual ~HALPort() = default;

    virtual int32_t nominalRate(uint32_t device, double* outRate) = 0;

    virtual int32_t setNominalRate(uint32_t device, double rate) = 0;

    virtual int32_t deviceIds(uint32_t* out, uint32_t cap, uint32_t* outCount) = 0;

    virtual int32_t transportType(uint32_t device, uint32_t* outTransport) = 0;

    virtual int32_t defaultDevice(uint32_t selector, uint32_t* outDevice) = 0;

    virtual int32_t setDefaultDevice(uint32_t selector, uint32_t device) = 0;

    virtual int32_t deviceUID(uint32_t device, char* out, uint32_t cap) = 0;

    virtual int32_t deviceForUID(const char* uid, uint32_t* outDevice) = 0;

    virtual int32_t bufferFrameSize(uint32_t dev, uint32_t* out) = 0;
    virtual int32_t setBufferFrameSize(uint32_t dev, uint32_t frames) = 0;

    virtual int32_t tapSourceSnapshot(
        uint32_t loopbackDevice,
        const QuantapMixClockRoute& route,
        QuantapTapSourceSnapshot* out) = 0;

    virtual int32_t volumeTargets(uint32_t device, QuantapVolumeTargets* out) = 0;
    virtual int32_t getFloat(uint32_t obj, uint32_t sel, uint32_t scope, uint32_t elem, float* out) = 0;
    virtual int32_t setFloat(uint32_t obj, uint32_t sel, uint32_t scope, uint32_t elem, float value) = 0;
    virtual int32_t getU32(uint32_t obj, uint32_t sel, uint32_t scope, uint32_t elem, uint32_t* out) = 0;
    virtual int32_t setU32(uint32_t obj, uint32_t sel, uint32_t scope, uint32_t elem, uint32_t value) = 0;
    virtual void watchControlList(uint32_t device, std::atomic<int32_t>* dirty) = 0;
    /// `wake` optional; null `dirty` detaches. Replaces previous volume watch.
    virtual void watchVolume(
        const QuantapVolumeTargets& targets,
        std::atomic<int32_t>* dirty,
        void (*wake)(void*),
        void* wakeCtx) = 0;
    virtual void unwatchVolume() = 0;

    /// Device + safety-offset + first output stream latency, in frames.
    virtual int32_t deviceLatencyFrames(uint32_t dev, uint32_t* out) = 0;
};

struct ControlListListener;
struct VolumeListeners;

class CoreAudioHALPort final : public HALPort {
  public:
    CoreAudioHALPort();
    ~CoreAudioHALPort() override;
    CoreAudioHALPort(const CoreAudioHALPort&) = delete;
    CoreAudioHALPort& operator=(const CoreAudioHALPort&) = delete;

    int32_t nominalRate(uint32_t device, double* outRate) override;
    int32_t setNominalRate(uint32_t device, double rate) override;
    int32_t deviceIds(uint32_t* out, uint32_t cap, uint32_t* outCount) override;
    int32_t transportType(uint32_t device, uint32_t* outTransport) override;
    int32_t defaultDevice(uint32_t selector, uint32_t* outDevice) override;
    int32_t setDefaultDevice(uint32_t selector, uint32_t device) override;
    int32_t deviceUID(uint32_t device, char* out, uint32_t cap) override;
    int32_t deviceForUID(const char* uid, uint32_t* outDevice) override;
    int32_t bufferFrameSize(uint32_t dev, uint32_t* out) override;
    int32_t setBufferFrameSize(uint32_t dev, uint32_t frames) override;
    int32_t tapSourceSnapshot(
        uint32_t loopbackDevice,
        const QuantapMixClockRoute& route,
        QuantapTapSourceSnapshot* out) override;
    int32_t volumeTargets(uint32_t device, QuantapVolumeTargets* out) override;
    int32_t getFloat(uint32_t obj, uint32_t sel, uint32_t scope, uint32_t elem, float* out) override;
    int32_t setFloat(uint32_t obj, uint32_t sel, uint32_t scope, uint32_t elem, float value) override;
    int32_t getU32(uint32_t obj, uint32_t sel, uint32_t scope, uint32_t elem, uint32_t* out) override;
    int32_t setU32(uint32_t obj, uint32_t sel, uint32_t scope, uint32_t elem, uint32_t value) override;
    void watchControlList(uint32_t device, std::atomic<int32_t>* dirty) override;
    void watchVolume(
        const QuantapVolumeTargets& targets,
        std::atomic<int32_t>* dirty,
        void (*wake)(void*),
        void* wakeCtx) override;
    void unwatchVolume() override;
    int32_t deviceLatencyFrames(uint32_t dev, uint32_t* out) override;

  private:
    void unwatchControlList();

    uint32_t mWatchDevice = 0;
    std::atomic<int32_t>* mWatchDirty = nullptr;
    quantap::support::OwnedSerialQueue mWatchQueue;
    std::unique_ptr<ControlListListener> mListListener;
    std::unique_ptr<VolumeListeners> mVolumeListeners;
};

} // namespace control

namespace output_restore {

struct Entry {
    uint32_t selector = 0;
    std::string savedUID;
    std::string routedUID;
};

std::vector<Entry> load(const char* path);
bool store(const char* path, const std::vector<Entry>& entries);

int32_t note(control::HALPort& hal, const char* path, uint32_t selector, uint32_t saved, uint32_t routed);
int32_t restoreAtLaunch(control::HALPort& hal, const char* path);

} // namespace output_restore
} // namespace quantap

/// Device + safety-offset + first output stream latency, in frames.
int32_t quantap_hal_device_latency_frames(uint32_t dev, uint32_t* out);
