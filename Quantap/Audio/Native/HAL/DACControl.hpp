#pragma once

#include <atomic>
#include <cstdint>

#include "Control.h"
#include "ControlClock.hpp"
#include "ControlHALPort.hpp"
#include "DACControl.h"
#include "DeviceVolumeControl.hpp"
#include "RTHandoff.hpp"
#include "SystemOutputRoute.hpp"
#include "UnfairLock.hpp"

struct QuantapDACDeadline;

namespace quantap {
namespace control {

/// One handoff fade step.
inline constexpr double kHandoffStepSeconds = 0.01;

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

    struct HandoffState {
        HandoffKind kind = HandoffKind::kNone;
        QuantapDACVolumeRequest req{};
        int32_t step = 0;
        int32_t stepCount = 0;
        float targetLin = 1.f;
        float chipDbReadback = 0.f;
        int32_t chipDbValid = 0;
        /// To software the chip rises; it moves only after the PCM fade down lands.
        int32_t chipPending = 0;
        float chipPendingDb = 0.f;
        int32_t unityPending = 0;
        uint64_t waitTicket = 0;
        uint64_t mDueNs = 0;
    };

    void bind(uint32_t device);
    void syncReopenedOutput();
    void applyBoundDeviceVolume();
    void completeTicket(uint64_t ticket);
    void setVolume(const QuantapDACVolumeRequest& req, uint64_t ticket);
    void startHandoff(const QuantapDACVolumeRequest& req, uint64_t ticket);
    void abortHandoffAtBoundary();
    void serviceHandoff();
    void servicePCMRelease();
    void holdOrReleaseHardwarePCM(uint64_t ticket, float holdGain, int deferUnity);
    bool deferVolumeForFIRAlign(const QuantapDACVolumeRequest& req, uint64_t ticket);
    void serviceBumpAlign();
    void clearBumpAlign();
    void snapGain(float gain, uint64_t ticket);
    void fadeGain(float gain, double seconds, uint64_t ticket, int frames = 0);
    void enterSilent(double fadeSeconds, uint64_t ticket, int frames = 0);
    void resumeGain(float softwareGain, uint64_t ticket);
    void refreshAnalog(uint64_t ticket);
    void waitRendered(uint64_t ticket, double seconds);
    void postFadeAndWait(float gain, double seconds, uint64_t ticket);
    uint32_t bumpPostedSeq();
    bool renderedAcknowledged() const;
    void updateChipReadback(float* outDb);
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
    support::UnfairLock mPendingSlotLock;
    Seqlock<QuantapDACVolumeRequest> mPendingVolume;
    Seqlock<QuantapDACVolumeRequest> mPendingHandoff;
    Seqlock<QuantapDACControlSnapshot> mPublished;
    uint64_t mActiveTicket = 0;
    uint32_t mPendingRenderSeq = 0;

  public:
    int copyLastVolume(QuantapDACVolumeRequest* out) const {
        if (out == nullptr || mHaveVolumeRequest == 0) {
            return 0;
        }
        *out = mLastVolumeReq;
        return 1;
    }

    void writePendingVolume(const QuantapDACVolumeRequest& req) {
        support::UnfairLockGuard guard(mPendingSlotLock);
        mPendingVolume.write(req);
    }

    void writePendingHandoff(const QuantapDACVolumeRequest& req) {
        support::UnfairLockGuard guard(mPendingSlotLock);
        mPendingHandoff.write(req);
    }
};

} // namespace control
} // namespace quantap
