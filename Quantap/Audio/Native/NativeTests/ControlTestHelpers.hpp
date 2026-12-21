#pragma once

#include "AudioDeadlineShared.h"
#include <CoreAudio/CoreAudio.h>
#include <cstdint>
#include <cstring>
#include <map>
#include <string>
#include <vector>

#include "ControlHALPort.hpp"
#include "MixClockControl.h"

namespace quantap::native_test {

enum class FakeHALCallKind {
    kNominalRate,
    kSetNominalRate,
    kDeviceIds,
    kTransportType,
    kSetDefaultDevice,
    kBufferFrameSize,
    kSetBufferFrameSize,
    kTapSourceSnapshot,
    kSetFloat,
    kSetU32
};

struct FakeHALCall {
    FakeHALCallKind kind;
    uint32_t device;
    double rate;
};

/// Records every HAL call and answers from fixed values. Not thread-safe:
/// use it with a manual-mode loop, or read it after the loop is gone.
class FakeHALPort final : public quantap::control::HALPort {
  public:
    int32_t nominalRate(uint32_t device, double* outRate) override {
        mCalls.push_back({FakeHALCallKind::kNominalRate, device, 0});
        if (mNominalGetStatus != 0) {
            return mNominalGetStatus;
        }
        if (mStatus == 0 && outRate != nullptr) {
            *outRate = mRate;
        }
        return mStatus;
    }

    int32_t setNominalRate(uint32_t device, double newRate) override {
        mCalls.push_back({FakeHALCallKind::kSetNominalRate, device, newRate});
        if (mStatus != 0) {
            return mStatus;
        }
        if (mFailSetDevice != 0 && device == mFailSetDevice) {
            return kAudioHardwareUnsupportedOperationError;
        }
        mRate = newRate;
        return 0;
    }

    int32_t deviceIds(uint32_t* out, uint32_t cap, uint32_t* outCount) override {
        mCalls.push_back({FakeHALCallKind::kDeviceIds, 0, 0});
        const auto count = static_cast<uint32_t>(mDevices.size());
        for (uint32_t i = 0; out != nullptr && i < cap && i < count; ++i) {
            out[i] = mDevices[i];
        }
        if (outCount != nullptr) {
            *outCount = count;
        }
        return mStatus;
    }

    int32_t transportType(uint32_t device, uint32_t* outTransport) override {
        mCalls.push_back({FakeHALCallKind::kTransportType, device, 0});
        if (outTransport != nullptr) {
            *outTransport = mTransport;
        }
        return mStatus;
    }

    int32_t defaultDevice(uint32_t selector, uint32_t* outDevice) override {
        if (mDefaultGetStatus != 0) {
            return mDefaultGetStatus;
        }
        auto it = mDefaults.find(selector);
        if (it == mDefaults.end() || outDevice == nullptr) return kFakeMissing;
        *outDevice = it->second;
        return 0;
    }

    int32_t setDefaultDevice(uint32_t selector, uint32_t device) override {
        mCalls.push_back({FakeHALCallKind::kSetDefaultDevice, device, static_cast<double>(selector)});
        if (mSetDefaultStatus != 0) {
            return mSetDefaultStatus;
        }
        mDefaults[selector] = device;
        return 0;
    }

    int32_t deviceUID(uint32_t device, char* out, uint32_t cap) override {
        auto it = mUIDs.find(device);
        if (it == mUIDs.end() || out == nullptr || cap <= it->second.size()) return kFakeMissing;
        std::memcpy(out, it->second.c_str(), it->second.size() + 1);
        return 0;
    }

    int32_t deviceForUID(const char* uid, uint32_t* outDevice) override {
        for (const auto& [device, name] : mUIDs) {
            if (uid != nullptr && name == uid && outDevice != nullptr) {
                *outDevice = device;
                return 0;
            }
        }
        return kFakeMissing;
    }

    static constexpr int32_t kFakeMissing = -1;
    int32_t mStatus = 0;
    int32_t mNominalGetStatus = 0;
    uint32_t mFailSetDevice = 0;
    double mRate = kPCMRate44100;
    std::map<uint32_t, uint32_t> mDefaults;
    std::map<uint32_t, std::string> mUIDs;
    uint32_t mTransport = 0;
    std::vector<uint32_t> mDevices;
    std::map<uint32_t, std::vector<double>> mDeviceRates;
    QuantapTapSourceSnapshot mTapSource{};
    std::vector<FakeHALCall> mCalls;
    QuantapVolumeTargets mVolumeTargets{};
    std::map<uint64_t, float> mFloatProps;
    std::map<uint64_t, uint32_t> mU32Props;
    std::atomic<int32_t> mControlListDirty{0};

    int32_t bufferFrameSize(uint32_t dev, uint32_t* out) override {
        mCalls.push_back({FakeHALCallKind::kBufferFrameSize, dev, 0});
        if (mBufferGetStatus != 0) {
            return mBufferGetStatus;
        }
        if (mStatus == 0 && out != nullptr) {
            *out = mBufferFrames;
        }
        return mStatus;
    }

    int32_t setBufferFrameSize(uint32_t dev, uint32_t frames) override {
        mCalls.push_back({FakeHALCallKind::kSetBufferFrameSize, dev, static_cast<double>(frames)});
        if (mBufferSetStatus != 0) {
            return mBufferSetStatus;
        }
        if (mStatus == 0) {
            mBufferFrames = frames;
        }
        return mStatus;
    }

    int32_t tapSourceSnapshot(
        uint32_t loopbackDevice,
        const QuantapMixClockRoute&,
        QuantapTapSourceSnapshot* out) override {
        mCalls.push_back({FakeHALCallKind::kTapSourceSnapshot, loopbackDevice, 0});
        if (out != nullptr) {
            *out = mTapSource;
        }
        return mStatus;
    }

    int32_t volumeTargets(uint32_t, QuantapVolumeTargets* out) override {
        if (mVolumeTargetsStatus != 0) {
            return mVolumeTargetsStatus;
        }
        if (out != nullptr) {
            *out = mVolumeTargets;
        }
        return 0;
    }

    int32_t getFloat(uint32_t obj, uint32_t sel, uint32_t scope, uint32_t elem, float* out) override {
        const uint64_t key = (static_cast<uint64_t>(obj) << 32) | sel | (static_cast<uint64_t>(scope) << 16) |
                             elem;
        auto it = mFloatProps.find(key);
        if (it == mFloatProps.end() || out == nullptr) {
            return kFakeMissing;
        }
        *out = it->second;
        return 0;
    }

    int32_t setFloat(uint32_t obj, uint32_t sel, uint32_t scope, uint32_t elem, float value) override {
        mCalls.push_back({FakeHALCallKind::kSetFloat, obj, value});
        if (mSetFloatStatus != 0) {
            return mSetFloatStatus;
        }
        if (mIgnoreFloatWrites) {
            return 0;
        }
        const uint64_t key = (static_cast<uint64_t>(obj) << 32) | sel | (static_cast<uint64_t>(scope) << 16) |
                             elem;
        mFloatProps[key] = value;
        return 0;
    }

    int32_t getU32(uint32_t obj, uint32_t sel, uint32_t scope, uint32_t elem, uint32_t* out) override {
        const uint64_t key = (static_cast<uint64_t>(obj) << 32) | sel | (static_cast<uint64_t>(scope) << 16) |
                             elem;
        auto it = mU32Props.find(key);
        if (it == mU32Props.end() || out == nullptr) {
            return kFakeMissing;
        }
        *out = it->second;
        return 0;
    }

    int32_t setU32(uint32_t obj, uint32_t sel, uint32_t scope, uint32_t elem, uint32_t value) override {
        mCalls.push_back({FakeHALCallKind::kSetU32, obj, static_cast<double>(value)});
        if (mSetU32Status != 0) {
            return mSetU32Status;
        }
        const uint64_t key = (static_cast<uint64_t>(obj) << 32) | sel | (static_cast<uint64_t>(scope) << 16) |
                             elem;
        mU32Props[key] = value;
        return 0;
    }

    void watchControlList(uint32_t, std::atomic<int32_t>* dirty) override {
        if (dirty != nullptr) {
            dirty->store(mControlListDirty.load(), std::memory_order_relaxed);
        }
    }

    void watchVolume(
        const QuantapVolumeTargets&,
        std::atomic<int32_t>* dirty,
        void (*wake)(void*),
        void* wakeCtx) override {
        mVolumeWatchDirty = dirty;
        mVolumeWatchWake = wake;
        mVolumeWatchWakeCtx = wakeCtx;
    }

    void unwatchVolume() override {
        mVolumeWatchDirty = nullptr;
        mVolumeWatchWake = nullptr;
        mVolumeWatchWakeCtx = nullptr;
    }

    void fireVolumeWatch() {
        if (mVolumeWatchDirty != nullptr) {
            mVolumeWatchDirty->store(1, std::memory_order_release);
        }
        if (mVolumeWatchWake != nullptr) {
            mVolumeWatchWake(mVolumeWatchWakeCtx);
        }
    }

    std::atomic<int32_t>* mVolumeWatchDirty = nullptr;
    void (*mVolumeWatchWake)(void*) = nullptr;
    void* mVolumeWatchWakeCtx = nullptr;

    int32_t deviceLatencyFrames(uint32_t, uint32_t* out) override {
        if (mStatus == 0 && out != nullptr) {
            *out = mDeviceLatencyFrames;
        }
        return mStatus;
    }

    uint32_t mDeviceLatencyFrames = 0;
    uint32_t mBufferFrames = 512;
    int32_t mBufferGetStatus = 0;
    int32_t mBufferSetStatus = 0;
    /// Accepts float writes but keeps the old value, like a chip slow to apply.
    bool mIgnoreFloatWrites = false;
    /// Non-zero setFloat status, returned without storing the value.
    int32_t mSetFloatStatus = 0;
    /// Non-zero setU32 status, returned without storing the value.
    int32_t mSetU32Status = 0;
    /// Non-zero volume-target read. The published list is left untouched.
    int32_t mVolumeTargetsStatus = 0;
    /// Non-zero setDefaultDevice status. The current default stays put.
    int32_t mSetDefaultStatus = 0;
    /// Non-zero defaultDevice status. The current default is left unread.
    int32_t mDefaultGetStatus = 0;
};

} // namespace quantap::native_test
