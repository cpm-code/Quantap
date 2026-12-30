#pragma once

#include <atomic>
#include <cstdint>

#include "Control.h"
#include "ControlClock.hpp"
#include "ControlHALPort.hpp"
#include "DACControl.h"
#include "DeviceVolumeControl.hpp"
#include "PolicyTables.h"
#include "RTHandoff.hpp"
#include "SystemOutputRoute.hpp"
#include "UnfairLock.hpp"

struct QuantapDACDeadline;

namespace quantap::dac {

inline float resolvedSoftwareGain(const QuantapDACVolumeRequest& req) {
    const float scalar = quantap_volume_clamp_unit_gain(req.scalar);
    if (req.muted != 0 || quantap_volume_slider_is_silent(scalar, req.muted) != 0) {
        return 0.f;
    }
    return quantap_volume_clamp_unit_gain(req.pcmGain);
}

inline bool dopShouldMute(const QuantapDACVolumeRequest& req, int32_t analogMuted, int32_t egressAccepting) {
    if (egressAccepting == 0 || analogMuted != 0 || req.muted != 0) {
        return true;
    }
    if (req.mode == quantapDACVolumeHardware) {
        return quantap_volume_slider_is_silent(req.scalar, req.muted) != 0;
    }
    return !(quantap_volume_clamp_unit_gain(req.pcmGain) > 0.f);
}

} // namespace quantap::dac

namespace quantap {
namespace control {

/// One handoff fade step.
inline constexpr double kHandoffStepSeconds = 0.01;
inline constexpr uint64_t kNsPerMs = 1000000ull;

class DACControl {
  public:
    DACControl(HALPort& hal, Clock& clock);
    ~DACControl();

    void apply(const QuantapControlCommand& command);
    uint64_t nextDueNs() const;
    void service();

    SystemOutputRoute& systemOutput() { return mSystemOutput; }
    const SystemOutputRoute& systemOutput() const { return mSystemOutput; }

    uint64_t allocateTicket();
    void publishSnapshot();

    QuantapDACControlSnapshot readSnapshot() const;

    void unwatchHAL() {
        mHAL.unwatchVolume();
        mHAL.watchControlList(0, nullptr);
    }

    void setServiceWake(void (*wake)(void*), void* ctx) {
        mServiceWake = wake;
        mServiceWakeCtx = ctx;
    }

  private:
    enum class HandoffKind { kNone,
                             kToSoftware,
                             kToHardware };

    enum class HandoffPhase { kIdle,
                              kStepping,
                              kAwaitingChipAfterFade,
                              kAwaitingUnityAck };

    struct HandoffState {
        HandoffKind kind = HandoffKind::kNone;
        HandoffPhase phase = HandoffPhase::kIdle;
        QuantapDACVolumeRequest req{};
        int32_t step = 0;
        int32_t stepCount = 0;
        float targetLin = 1.f;
        float chipDbReadback = 0.f;
        int32_t chipDbValid = 0;
        float chipPendingDb = 0.f;
        uint64_t waitTicket = 0;
        uint64_t mDueNs = 0;
        uint64_t fadeDeadlineNs = 0;
        uint64_t unityDeadlineNs = 0;
        int32_t mHALRetryCount = 0;
    };

    void bind(uint32_t device);
    void syncReopenedOutput();
    void applyBoundDeviceVolume();
    float resolvedSoftwareGain(const QuantapDACVolumeRequest& req) const;
    void syncSoftBalance(const QuantapDACVolumeRequest& req);
    void applyHardwarePan(const QuantapDACVolumeRequest& req);
    void applyDoPVolume(const QuantapDACVolumeRequest& req, uint64_t ticket, bool completeTicketNow);
    void cancelPendingTicketsOnRebind();
    void completeTicket(uint64_t ticket);
    void setVolume(const QuantapDACVolumeRequest& req, uint64_t ticket);
    void startHandoff(const QuantapDACVolumeRequest& req, uint64_t ticket);
    void abortHandoffAtBoundary();
    void clearHandoffState();
    void failOrBackoffHandoff();
    void serviceHandoffUnityPending(uint64_t now);
    void finishHandoffSteps();
    void serviceHandoff();
    void servicePCMRelease();
    void holdOrReleaseHardwarePCM(uint64_t ticket, float holdGain, int deferUnity);
    void releasePCMToUnity(float unity, uint64_t ticket);
    bool deferVolumeForFIRAlign(const QuantapDACVolumeRequest& req, uint64_t ticket);
    void serviceBumpAlign();
    void clearBumpAlign();
    void snapGain(float gain, uint64_t ticket);
    void fadeGain(float gain, double seconds, uint64_t ticket, int frames = 0);
    void enterSilent(double fadeSeconds, uint64_t ticket, int frames = 0);
    void resumeGain(float softwareGain, uint64_t ticket);
    void refreshAnalog(uint64_t ticket);
    bool renderedAcknowledged() const;
    void noteVolumeGain(float gain);
    void serviceExternalVolume();
    void syncVolumeWatch();
    void noteObservedChipDb();
    void adoptExternalVolume(double scalar, float chipDb);

    HALPort& mHAL;
    Clock& mClock;
    DeviceVolumeControl mVolume;
    SystemOutputRoute mSystemOutput;
    QuantapDACDeadline* mDeadline = nullptr;
    uint32_t mDevice = 0;
    std::atomic<uint64_t> mNextTicket{0};
    uint64_t mDoneTicket = 0;
    int32_t mEffects = 0;
    int32_t mEgressAccepting = 1;
    float mGainTarget = 0.f;
    float mVolumeGain = 1.f;
    int32_t mVolumeGainValid = 0;
    int32_t mAnalogOwned = 0;
    float mAnalogScalar = 1.f;
    float mAnalogQueuedScalar = 1.f;
    int32_t mAnalogMuted = 0;
    int32_t mAnalogParkedAtUnity = 0;
    int32_t mLastLoggedVolumeMode = -1;
    HandoffState mHandoff{};
    int32_t mPCMReleaseAttempts = 0;
    uint64_t mPCMReleaseDueNs = 0;
    QuantapDACVolumeRequest mLastVolumeReq{};
    QuantapDACVolumeRequest mPendingAlignReq{};
    uint64_t mBumpAlignDueNs = 0;
    uint64_t mBumpAlignTicket = 0;
    int32_t mHaveVolumeRequest = 0;
    std::atomic<int32_t> mExternalVolumeDirty{0};
    float mLastObservedChipDb = 0.f;
    int32_t mLastObservedChipValid = 0;
    uint64_t mExternalVolumeSeq = 0;
    float mExternalVolumeScalar = 0.f;
    int32_t mExternalVolumeValid = 0;
    void (*mServiceWake)(void*) = nullptr;
    void* mServiceWakeCtx = nullptr;
    struct VolumeReqSnap {
        int32_t hasReq = 0;
        QuantapDACVolumeRequest mReq{};
    };

    void publishLastVolume() {
        mLastVolumePub.write(VolumeReqSnap{mHaveVolumeRequest, mLastVolumeReq});
    }

    Seqlock<VolumeReqSnap> mLastVolumePub;
    Seqlock<QuantapDACControlSnapshot> mPublished;
    uint64_t mActiveTicket = 0;
    uint32_t mPendingRenderSeq = 0;

  public:
    int copyLastVolume(QuantapDACVolumeRequest* out) const {
        if (out == nullptr) {
            return 0;
        }
        const VolumeReqSnap snap = mLastVolumePub.read();
        if (snap.hasReq == 0) {
            return 0;
        }
        *out = snap.mReq;
        return 1;
    }
};

} // namespace control
} // namespace quantap
