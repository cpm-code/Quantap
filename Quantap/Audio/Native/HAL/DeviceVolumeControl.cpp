#include "DeviceVolumeControl.hpp"

#include "DACAUHALBridge.h"
#include "PolicyTables.h"
#include "QuantapRTLog.h"

#include <CoreAudio/CoreAudio.h>
#include <algorithm>
#include <cmath>
#include <initializer_list>

namespace quantap {
namespace control {

constexpr float kDefaultDecibelResolution = 0.1f;

DeviceVolumeControl::DeviceVolumeControl(HALPort& hal) : mHAL(hal) {}

DeviceVolumeControl::~DeviceVolumeControl() {
    mHAL.watchControlList(0, nullptr);
}

void DeviceVolumeControl::setDevice(uint32_t dev) {
    mDev = dev;
    mValid = false;
    mDirty.store(1, std::memory_order_release);
    if (dev == 0) {
        mTargets = QuantapVolumeTargets{};
        mHAL.watchControlList(0, nullptr);
        return;
    }
    mHAL.watchControlList(dev, &mDirty);
}

int32_t DeviceVolumeControl::loadTargets() {
    if (mDev == 0) {
        mTargets = QuantapVolumeTargets{};
        mValid = false;
        return static_cast<int32_t>(kAudioHardwareBadObjectError);
    }
    // Clear dirty before reading HAL so a concurrent control-list change re-arms mDirty instead of being lost.
    if (mDirty.exchange(0, std::memory_order_acq_rel) == 0 && mValid) {
        return 0;
    }
    QuantapVolumeTargets next{};
    const int32_t status = mHAL.volumeTargets(mDev, &next);
    if (status != 0) {
        mValid = false;
        mDirty.store(1, std::memory_order_release);
        return status;
    }
    mTargets = next;
    mValid = true;
    return 0;
}

void DeviceVolumeControl::refreshTargets() {
    (void)loadTargets();
}

static inline uint32_t propElementOf(uint32_t scope, uint32_t element) {
    return scope == kAudioObjectPropertyScopeGlobal ? static_cast<uint32_t>(kAudioObjectPropertyElementMain) : element;
}

bool DeviceVolumeControl::anyMuted() const {
    if (mTargets.muteCount > 0) {
        for (int32_t i = 0; i < mTargets.muteCount; ++i) {
            const auto& t = mTargets.mute[i];
            uint32_t value = 0;
            if (mHAL.getU32(t.object, t.selector, t.scope, propElementOf(t.scope, t.element), &value) == 0 &&
                value == 1) {
                return true;
            }
        }
        return false;
    }
    for (uint32_t element : {static_cast<uint32_t>(kAudioObjectPropertyElementMain), 1u, 2u}) {
        uint32_t value = 0;
        if (mHAL.getU32(mDev, kAudioDevicePropertyMute, kAudioDevicePropertyScopeOutput, element, &value) ==
                0 &&
            value == 1) {
            return true;
        }
    }
    return false;
}

int32_t DeviceVolumeControl::setMuted(bool muted) {
    const uint32_t flag = muted ? 1u : 0u;
    for (int32_t i = 0; i < mTargets.muteCount; ++i) {
        const auto& t = mTargets.mute[i];
        const uint32_t propElem = propElementOf(t.scope, t.element);
        uint32_t current = 0;
        const int32_t has = mHAL.getU32(t.object, t.selector, t.scope, propElem, &current);
        if (quantap_dac_volume_mute_needs_write(has == 0 ? 1 : 0, current, muted ? 1 : 0) == 0) {
            continue;
        }
        const int32_t wrote = mHAL.setU32(t.object, t.selector, t.scope, propElem, flag);
        if (wrote != 0) {
            return wrote;
        }
        quantap_rt_log_notef_at(
            quantapLogAmountDebug,
            quantapLogComponentDAC,
            "dac-volume-write mute el=%u to=%u",
            (unsigned)t.element,
            (unsigned)flag);
    }
    if (mTargets.muteCount == 0) {
        int32_t lastGet = 0;
        int sawMute = 0;
        for (uint32_t element : {static_cast<uint32_t>(kAudioObjectPropertyElementMain), 1u, 2u}) {
            uint32_t current = 0;
            const int32_t has =
                mHAL.getU32(mDev, kAudioDevicePropertyMute, kAudioDevicePropertyScopeOutput, element, &current);
            if (has != 0) {
                if (has != static_cast<int32_t>(kAudioHardwareUnknownPropertyError)) {
                    lastGet = has;
                }
                continue;
            }
            sawMute = 1;
            if (quantap_dac_volume_mute_needs_write(1, current, muted ? 1 : 0) == 0) {
                continue;
            }
            const int32_t wrote =
                mHAL.setU32(mDev, kAudioDevicePropertyMute, kAudioDevicePropertyScopeOutput, element, flag);
            if (wrote != 0) {
                return wrote;
            }
        }
        if (sawMute == 0) {
            // Hardware-volume DACs without kAudioDevicePropertyMute still succeeded on volume write.
            if (lastGet != 0) {
                return lastGet;
            }
            if (mTargets.volumeCount == 0) {
                return static_cast<int32_t>(kAudioHardwareUnknownPropertyError);
            }
        }
    }
    return 0;
}

int32_t DeviceVolumeControl::writeVolumeScalar(double scalar, float loDb, float hiDb, float* outDb) {
    const double s = std::min(1.0, std::max(0.0, std::isfinite(scalar) ? scalar : 1.0));
    float db = quantap_volume_decibels(s, loDb, hiDb, kDefaultDecibelResolution);
    int hasMaster = 0;
    for (int32_t i = 0; i < mTargets.volumeCount; ++i) {
        if (mTargets.volume[i].element == 0) hasMaster = 1;
    }
    int32_t status = 0;
    int confirmed = 0;
    float confirmedDb = db;
    for (int32_t i = 0; i < mTargets.volumeCount; ++i) {
        const auto& t = mTargets.volume[i];
        const uint32_t propElem = propElementOf(t.scope, t.element);
        const float want = quantap_dac_volume_element_db(t.element, hasMaster, db);
        float current = 0;
        const int32_t has = mHAL.getFloat(t.object, t.dbSel, t.scope, propElem, &current);
        if (quantap_dac_volume_needs_write(has == 0 ? 1 : 0, current, want) == 0) {
            continue;
        }
        const int32_t st = mHAL.setFloat(t.object, t.dbSel, t.scope, propElem, want);
        if (st != 0 && status == 0) status = st;
        float after = 0;
        const int32_t readBack = mHAL.getFloat(t.object, t.dbSel, t.scope, propElem, &after);
        if (readBack == 0 && (hasMaster == 0 || t.element == 0)) {
            confirmedDb = after;
            confirmed = 1;
        }
        quantap_rt_log_notef_at(
            quantapLogAmountDebug,
            quantapLogComponentDAC,
            "dac-volume-write el=%u from=%.2f to=%.2f now=%.2f st=%d",
            (unsigned)t.element,
            has == 0 ? current : -999.f,
            want,
            readBack == 0 ? after : -999.f,
            (int)st);
    }
    // A failed set must not publish the requested dB as if the chip took it.
    if (outDb != nullptr && (status == 0 || confirmed != 0)) {
        *outDb = confirmed != 0 ? confirmedDb : db;
    }
    return status;
}

int32_t DeviceVolumeControl::applyVolume(double scalar, bool muted, float loDb, float hiDb, float* outDb) {
    if (mDev == 0) {
        return static_cast<int32_t>(kAudioHardwareBadObjectError);
    }
    const int32_t loaded = loadTargets();
    if (loaded != 0) {
        return loaded;
    }
    const int chipMuted = quantap_volume_slider_is_silent(scalar, muted ? 1 : 0);
    const int wasMuted = anyMuted() ? 1 : 0;
    const int plan = quantap_dac_volume_write_plan(chipMuted, wasMuted);
    float db = 0;
    int32_t status = 0;
    int32_t muteStatus = 0;
    switch (plan) {
    case quantapDACVolumeWritePlanVolumeMute:
        status = writeVolumeScalar(scalar, loDb, hiDb, &db);
        muteStatus = setMuted(true);
        break;
    case quantapDACVolumeWritePlanVolumeUnmute:
        status = writeVolumeScalar(scalar, loDb, hiDb, &db);
        muteStatus = setMuted(false);
        break;
    default:
        status = writeVolumeScalar(scalar, loDb, hiDb, &db);
        break;
    }
    if (status == 0) {
        status = muteStatus;
    }
    if (outDb != nullptr && status == 0) {
        *outDb = db;
    }
    return status;
}

int32_t DeviceVolumeControl::setUnity() { return applyVolume(1.0, false, -60.f, 0.f, nullptr); }

int32_t DeviceVolumeControl::setPan(int32_t balance) {
    if (mDev == 0) {
        return static_cast<int32_t>(kAudioHardwareBadObjectError);
    }
    const int32_t loaded = loadTargets();
    if (loaded != 0) {
        return loaded;
    }
    const float scalar = quantap_dac_balance_pan_scalar(balance);
    if (mTargets.panObject != 0) {
        return mHAL.setFloat(
            mTargets.panObject,
            kAudioStereoPanControlPropertyValue,
            kAudioObjectPropertyScopeGlobal,
            kAudioObjectPropertyElementMain,
            scalar);
    }
    if (mTargets.hasDevicePan != 0) {
        return mHAL.setFloat(
            mDev,
            kAudioDevicePropertyStereoPan,
            kAudioDevicePropertyScopeOutput,
            kAudioObjectPropertyElementMain,
            scalar);
    }
    return static_cast<int32_t>(kAudioHardwareUnknownPropertyError);
}

int32_t DeviceVolumeControl::loudestDb(float* out) {
    if (out == nullptr || mDev == 0) {
        return static_cast<int32_t>(kAudioHardwareIllegalOperationError);
    }
    const int32_t loaded = loadTargets();
    if (loaded != 0) {
        return loaded;
    }
    // Master and channel controls stack (non-master elements are parked at 0 dB).
    float master = 0.f;
    float channel = -120.f;
    int32_t haveMaster = 0;
    int32_t haveChannel = 0;
    for (int32_t i = 0; i < mTargets.volumeCount; ++i) {
        const auto& t = mTargets.volume[i];
        float value = 0;
        if (mHAL.getFloat(t.object, t.dbSel, t.scope, propElementOf(t.scope, t.element), &value) != 0) {
            continue;
        }
        if (t.element == 0) {
            master = value;
            haveMaster = 1;
        } else {
            channel = haveChannel != 0 ? std::max(channel, value) : value;
            haveChannel = 1;
        }
    }
    if (haveMaster == 0 && haveChannel == 0) {
        return static_cast<int32_t>(kAudioHardwareUnknownPropertyError);
    }
    *out = (haveMaster != 0 ? master : 0.f) + (haveChannel != 0 ? channel : 0.f);
    return 0;
}

static float releasePCMToleranceDb() {
    float tol = 1.5f;
    quantap_volume_chrome_defaults(
        nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, &tol, nullptr);
    return tol;
}

bool DeviceVolumeControl::safeToReleasePCM(double scalar, float loDb, float hiDb) {
    float loudest = 0;
    if (loudestDb(&loudest) != 0) {
        return false;
    }
    const float target = quantap_volume_decibels(scalar, loDb, hiDb, kDefaultDecibelResolution);
    return quantap_dac_volume_is_safe_to_release_pcm(1, loudest, target, releasePCMToleranceDb()) != 0;
}

bool DeviceVolumeControl::chipLouderThan(double scalar, float loDb, float hiDb) {
    float loudest = 0;
    if (loudestDb(&loudest) != 0) {
        return false;
    }
    const float target = quantap_volume_decibels(scalar, loDb, hiDb, kDefaultDecibelResolution);
    return loudest > target + releasePCMToleranceDb();
}

} // namespace control
} // namespace quantap
