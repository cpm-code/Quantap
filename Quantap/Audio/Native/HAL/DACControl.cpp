#include "DACControl.hpp"

#include "DACAUHALBridge.h"
#include "ControlLoop.hpp"
#include "DACDeadline.h"
#include "DACDeadlineInternal.hpp"
#include "MixPlaybackBridge.h"
#include "PolicyTables.h"
#include "QuantapRTLog.h"
#include "SourceToSink.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include "AudioDeadlineShared.h"

namespace quantap {
namespace control {

namespace {

constexpr double kFadeWaitSlackSeconds = 0.05;

} // namespace

DACControl::DACControl(HALPort& hal, Clock& clock)
    : mHAL(hal), mClock(clock), mVolume(hal), mSystemOutput(hal) {
    QuantapDACControlSnapshot initial{};
    initial.egressAccepting = 1;
    mPublished.write(initial);
}

DACControl::~DACControl() {
    mServiceWake = nullptr;
    mServiceWakeCtx = nullptr;
    unwatchHAL();
    quantap_dac_deadline_release(mDeadline);
    mDeadline = nullptr;
}

uint64_t DACControl::allocateTicket() {
    uint64_t t = mNextTicket.fetch_add(1, std::memory_order_relaxed) + 1;
    return t == 0 ? allocateTicket() : t;
}

void DACControl::publishSnapshot() {
    QuantapDACControlSnapshot snap{};
    snap.doneTicket = mDoneTicket;
    snap.egressAccepting = mEgressAccepting;
    snap.gainTarget = mGainTarget;
    snap.volumeGain = mVolumeGain;
    snap.volumeGainValid = mVolumeGainValid;
    snap.analogOwned = mAnalogOwned;
    snap.analogScalar = mAnalogScalar;
    snap.analogQueuedScalar =
        mBumpAlignDueNs != 0 ? mAnalogQueuedScalar : mAnalogScalar;
    snap.analogMuted = mAnalogMuted;
    snap.analogParkedAtUnity = mAnalogParkedAtUnity;
    snap.handoffPhase =
        mHandoff.kind == HandoffKind::kNone ? quantapDACHandoffPhaseIdle : quantapDACHandoffPhaseRunning;
    snap.chipDb = mHandoff.chipDbReadback;
    snap.chipDbValid = mHandoff.chipDbValid;
    snap.pcmReleaseAttempts = mPCMReleaseAttempts;
    snap.effects = mEffects;
    snap.device = mDevice;
    snap.externalVolumeSeq = mExternalVolumeSeq;
    snap.externalVolumeScalar = mExternalVolumeScalar;
    snap.externalVolumeValid = mExternalVolumeValid;
    mPublished.write(snap);
}

QuantapDACControlSnapshot DACControl::readSnapshot() const {
    return mPublished.read();
}

void DACControl::cancelPendingTicketsOnRebind() {
    const uint64_t pendingActive = mActiveTicket;
    const uint64_t pendingHandoff =
        (mHandoff.kind != HandoffKind::kNone || mHandoff.phase != HandoffPhase::kIdle) ? mHandoff.waitTicket : 0;
    const uint64_t pendingAlign = mBumpAlignDueNs != 0 ? mBumpAlignTicket : 0;
    mHandoff = HandoffState{};
    clearBumpAlign();
    mActiveTicket = 0;
    const uint64_t highest = std::max({pendingActive, pendingHandoff, pendingAlign});
    if (highest > mDoneTicket) {
        mDoneTicket = highest;
    }
}

void DACControl::bind(uint32_t device) {
    const bool sameDevice = mDevice != 0 && mDevice == device;
    mDevice = device;
    mVolume.setDevice(device);
    // Re-binding the same device on volume posts must not clear park/handoff state.
    if (!sameDevice) {
        cancelPendingTicketsOnRebind();
        mAnalogParkedAtUnity = 0;
        mPCMReleaseAttempts = 0;
        mPCMReleaseDueNs = 0;
        mLastObservedChipValid = 0;
        mExternalVolumeDirty.store(0, std::memory_order_relaxed);
        if (mDevice != 0 && mHaveVolumeRequest != 0) {
            applyBoundDeviceVolume();
        }
    }
    syncVolumeWatch();
    publishSnapshot();
}

float DACControl::resolvedSoftwareGain(const QuantapDACVolumeRequest& req) const {
    return quantap::dac::resolvedSoftwareGain(req);
}

void DACControl::syncSoftBalance(const QuantapDACVolumeRequest& req) {
    if (mDeadline == nullptr) {
        return;
    }
    const bool allowSoftBal =
        req.mode == quantapDACVolumeSoftware &&
        !quantap::dac::isDoPPassthrough(mDeadline) &&
        req.hasPan == 0;
    mDeadline->softBalance.store(allowSoftBal ? std::clamp(req.balance, -50, 50) : 0, std::memory_order_release);
}

void DACControl::applyHardwarePan(const QuantapDACVolumeRequest& req) {
    if (req.hasPan != 0 && mDevice != 0) {
        mVolume.setPan(req.balance);
    }
}

void DACControl::applyDoPVolume(const QuantapDACVolumeRequest& req, uint64_t ticket, bool completeTicketNow) {
    syncSoftBalance(req);
    clearHandoffState();
    mPCMReleaseAttempts = 0;
    mPCMReleaseDueNs = 0;
    mAnalogScalar = quantap_volume_clamp_unit_gain(req.scalar);
    mAnalogMuted = req.muted;
    const bool isHardware = req.mode == quantapDACVolumeHardware;
    const bool dopMute = quantap::dac::dopShouldMute(req, mAnalogMuted, mEgressAccepting);
    if (isHardware) {
        mAnalogOwned = 1;
        mAnalogParkedAtUnity = 0;
        if (mDevice != 0) {
            float db = 0;
            if (mVolume.applyVolume(mAnalogScalar, mAnalogMuted != 0, req.rangeLoDb, req.rangeHiDb, &db) == 0) {
                mHandoff.chipDbReadback = db;
                mHandoff.chipDbValid = 1;
            }
        }
        noteVolumeGain(dopMute ? 0.f : quantap_dac_volume_bit_perfect_pcm_gain());
    } else {
        mAnalogOwned = 0;
        noteVolumeGain(dopMute ? 0.f : quantap_volume_clamp_unit_gain(req.pcmGain));
    }
    const float dopGain = dopMute ? 0.f : 1.f;
    if (completeTicketNow) {
        publishSnapshot();
        snapGain(dopGain, ticket);
    } else if (mEgressAccepting != 0) {
        mGainTarget = dopGain;
        if (mDeadline != nullptr) {
            quantap_dac_deadline_snap_gain(mDeadline, mGainTarget);
        }
    }
    if (!isHardware && mDevice != 0 && mVolume.setUnity() == 0) {
        mAnalogParkedAtUnity = 1;
    }
    applyHardwarePan(req);
    noteObservedChipDb();
    syncVolumeWatch();
    publishSnapshot();
}

// Keep mEgressAccepting and mGainTarget synchronized with external deadline open/close changes.
void DACControl::syncReopenedOutput() {
    if (mDeadline == nullptr) {
        return;
    }
    int accepting = 0;
    float gain = 0;
    quantap_dac_deadline_posted_output(mDeadline, &accepting, &gain);
    const float clamped = quantap_volume_clamp_unit_gain(gain);
    if (accepting == 0) {
        if (mEgressAccepting != 0) {
            mEgressAccepting = 0;
            mGainTarget = clamped;
            publishSnapshot();
        }
        return;
    }
    if (mEgressAccepting != 0 && (clamped <= 0.f || mGainTarget > 0.f)) {
        return;
    }
    mEgressAccepting = 1;
    mGainTarget = clamped;
    quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentDAC, "dac-control output reopened gain=%.3f", mGainTarget);
    publishSnapshot();
}

void DACControl::applyBoundDeviceVolume() {
    const auto& req = mLastVolumeReq;
    if (quantap::dac::isDoPPassthrough(mDeadline)) {
        applyDoPVolume(req, 0, false);
        return;
    }
    syncSoftBalance(req);
    mAnalogScalar = quantap_volume_clamp_unit_gain(req.scalar);
    mAnalogMuted = req.muted;
    if (req.mode == quantapDACVolumeHardware) {
        mAnalogOwned = 1;
        float db = 0;
        if (mVolume.applyVolume(
                mAnalogScalar, mAnalogMuted != 0, req.rangeLoDb, req.rangeHiDb, &db) == 0) {
            mHandoff.chipDbReadback = db;
            mHandoff.chipDbValid = 1;
        }
        mAnalogParkedAtUnity = 0;
        if (mEgressAccepting != 0) {
            holdOrReleaseHardwarePCM(0, req.pcmGain, 1);
        } else {
            noteVolumeGain(quantap_volume_clamp_unit_gain(req.pcmGain));
        }
        applyHardwarePan(req);
        noteObservedChipDb();
        return;
    }
    mAnalogOwned = 0;
    const float heard = resolvedSoftwareGain(req);
    noteVolumeGain(heard);
    if (mEgressAccepting != 0) {
        mGainTarget = heard;
        if (mDeadline != nullptr) {
            quantap_dac_deadline_snap_gain(mDeadline, mGainTarget);
        }
    }
    if (mVolume.setUnity() == 0) mAnalogParkedAtUnity = 1;
    applyHardwarePan(req);
    noteObservedChipDb();
}

void DACControl::noteVolumeGain(float gain) {
    mVolumeGain = quantap_volume_clamp_unit_gain(gain);
    mVolumeGainValid = 1;
}

void DACControl::completeTicket(uint64_t ticket) {
    if (ticket > mDoneTicket) {
        mDoneTicket = ticket;
    }
    mActiveTicket = 0;
    // Clear due time so completed ticket does not keep waking the control loop.
    mHandoff.mDueNs = 0;
    mHandoff.fadeDeadlineNs = 0;
    publishSnapshot();
}

bool DACControl::renderedAcknowledged() const {
    if (mDeadline == nullptr) {
        return true;
    }
    if (quantap_dac_deadline_hal_live(mDeadline) == 0) {
        return true;
    }
    uint32_t posted = 0;
    uint32_t rendered = 0;
    quantap_dac_deadline_rendered_seq(mDeadline, &posted, &rendered);
    return static_cast<int32_t>(rendered - mPendingRenderSeq) >= 0;
}

void DACControl::snapGain(float gain, uint64_t ticket) {
    mGainTarget = quantap_volume_clamp_unit_gain(gain);
    if (mDeadline != nullptr) {
        quantap_dac_deadline_snap_gain(mDeadline, mGainTarget);
        uint32_t posted = 0;
        quantap_dac_deadline_rendered_seq(mDeadline, &posted, nullptr);
        mPendingRenderSeq = posted;
    }
    completeTicket(ticket);
}

void DACControl::fadeGain(float gain, double seconds, uint64_t ticket, int frames) {
    mGainTarget = quantap_volume_clamp_unit_gain(gain);
    if (mDeadline != nullptr) {
        const double rate = quantap_dac_deadline_transport_rate(mDeadline);
        const int count = frames > 0 ? frames : quantap_clock_domain_fade_frames(seconds, rate);
        const double hz = std::max(rate, kPCMMinRate);
        const double wait = frames > 0 ? static_cast<double>(count) / hz : seconds;
        quantap_dac_deadline_fade(mDeadline, mGainTarget, count);
        uint32_t posted = 0;
        quantap_dac_deadline_rendered_seq(mDeadline, &posted, nullptr);
        mPendingRenderSeq = posted;
        mActiveTicket = ticket;
        mHandoff.waitTicket = ticket;
        mHandoff.fadeDeadlineNs = 0;
        mHandoff.mDueNs = mClock.nowNs() + static_cast<uint64_t>((wait + kFadeWaitSlackSeconds) * 1e9);
        return;
    }
    completeTicket(ticket);
}

void DACControl::enterSilent(double fadeSeconds, uint64_t ticket, int frames) {
    const int bits = quantap_dac_silent_switch_enter_plan(mEgressAccepting ? 0 : 1, mGainTarget);
    quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentDAC, "play mute fade=%d", (bits & quantapDACSilentEnterFadeOut) != 0 ? 1 : 0);
    if (bits & quantapDACSilentEnterFadeOut) {
        if (quantap::dac::isDoPPassthrough(mDeadline)) {
            mEgressAccepting = 0;
            mGainTarget = 0.f;
            if (mDeadline != nullptr) {
                quantap_dac_deadline_snap_gain(mDeadline, 0.f);
                quantap_dac_deadline_set_egress_accepting(mDeadline, 0);
                quantap_dac_deadline_reset_preroll(mDeadline);
            }
            completeTicket(ticket);
            return;
        }
        fadeGain(
            0.f,
            frames > 0 ? 0 : (fadeSeconds > 0 ? fadeSeconds : quantap_local_dac_fade_default_seconds()),
            ticket,
            frames);
        return;
    }
    if (bits & quantapDACSilentEnterHold) {
        mEgressAccepting = 0;
        mGainTarget = 0;
        if (mDeadline != nullptr) {
            quantap_dac_deadline_snap_gain(mDeadline, 0.f);
            quantap_dac_deadline_set_egress_accepting(mDeadline, 0);
            quantap_dac_deadline_reset_preroll(mDeadline);
        }
    }
    completeTicket(ticket);
}

void DACControl::resumeGain(float softwareGain, uint64_t ticket) {
    quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentDAC, "play unmute gain=%.3f", softwareGain);
    if (quantap_source_to_sink_may_accept_egress() == 0) {
        mEgressAccepting = 0;
        if (mDeadline != nullptr) {
            quantap_dac_deadline_set_egress_accepting(mDeadline, 0);
        }
        completeTicket(ticket);
        return;
    }
    mEgressAccepting = 1;
    if (mDeadline != nullptr) {
        quantap_dac_deadline_set_egress_accepting(mDeadline, 1);
    }
    if (mAnalogOwned != 0) {
        if (mDevice != 0) {
            float db = 0;
            if (mVolume.applyVolume(
                    mAnalogScalar,
                    mAnalogMuted != 0,
                    mLastVolumeReq.rangeLoDb,
                    mLastVolumeReq.rangeHiDb,
                    &db) == 0) {
                mHandoff.chipDbReadback = db;
                mHandoff.chipDbValid = 1;
            }
        }
        const float hold = softwareGain > 0.f
                               ? softwareGain
                               : (mHaveVolumeRequest != 0 ? mLastVolumeReq.pcmGain : 1.f);
        holdOrReleaseHardwarePCM(ticket, hold, 1);
        return;
    }
    const float gain = softwareGain <= 0.f ? mGainTarget : quantap_volume_clamp_unit_gain(softwareGain);
    if (quantap::dac::isDoPPassthrough(mDeadline)) {
        const bool dopMute = mHaveVolumeRequest != 0
                                 ? quantap::dac::dopShouldMute(mLastVolumeReq, mAnalogMuted, mEgressAccepting)
                                 : (mAnalogMuted != 0 || mEgressAccepting == 0);
        snapGain(dopMute ? 0.f : 1.f, ticket);
        return;
    }
    switch (quantap_dac_silent_switch_resume_gain_plan(mAnalogOwned, gain)) {
    case quantapDACSilentResumeBitPerfect:
        snapGain(1.f, ticket);
        return;
    case quantapDACSilentResumeFade:
        fadeGain(gain, quantap_software_volume_ramp_seconds(), ticket);
        return;
    case quantapDACSilentResumeSnap:
        snapGain(gain, ticket);
        return;
    default:
        completeTicket(ticket);
    }
}

void DACControl::refreshAnalog(uint64_t ticket) {
    if (mAnalogOwned != 0 && mDevice != 0) {
        float db = 0;
        if (mVolume.applyVolume(
                mAnalogScalar, mAnalogMuted != 0, mLastVolumeReq.rangeLoDb, mLastVolumeReq.rangeHiDb, &db) ==
            0) {
            mHandoff.chipDbReadback = db;
            mHandoff.chipDbValid = 1;
        }
    } else if (mDevice != 0) {
        if (mVolume.setUnity() == 0) mAnalogParkedAtUnity = 1;
    }
    completeTicket(ticket);
}

void DACControl::service() {
    syncReopenedOutput();
    if (mActiveTicket != 0 && mHandoff.mDueNs != 0) {
        const uint64_t now = mClock.nowNs();
        if (now >= mHandoff.mDueNs) {
            if (renderedAcknowledged()) {
                completeTicket(mActiveTicket);
                mHandoff.mDueNs = 0;
                mHandoff.fadeDeadlineNs = 0;
            } else {
                if (mHandoff.fadeDeadlineNs == 0) {
                    mHandoff.fadeDeadlineNs = mHandoff.mDueNs + 50 * kNsPerMs;
                }
                if (now > mHandoff.fadeDeadlineNs) {
                    quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentDAC, "dac-control fade wait timeout");
                    completeTicket(mActiveTicket);
                    mHandoff.mDueNs = 0;
                    mHandoff.fadeDeadlineNs = 0;
                } else {
                    mHandoff.mDueNs = now + 2 * kNsPerMs;
                }
            }
        }
    }
    serviceHandoff();
    servicePCMRelease();
    serviceBumpAlign();
    serviceExternalVolume();
}

void DACControl::noteObservedChipDb() {
    float chip = 0;
    if (mDevice == 0 || mVolume.loudestDb(&chip) != 0) {
        return;
    }
    mLastObservedChipDb = chip;
    mLastObservedChipValid = 1;
}

void DACControl::syncVolumeWatch() {
    if (mAnalogOwned == 0 || mDevice == 0) {
        mHAL.unwatchVolume();
        return;
    }
    mVolume.refreshTargets();
    mHAL.watchVolume(mVolume.targets(), &mExternalVolumeDirty, mServiceWake, mServiceWakeCtx);
}

void DACControl::adoptExternalVolume(double scalar, float chipDb) {
    mAnalogScalar = quantap_volume_clamp_unit_gain(static_cast<float>(scalar));
    mAnalogQueuedScalar = mAnalogScalar;
    if (mHaveVolumeRequest != 0) {
        mLastVolumeReq.scalar = mAnalogScalar;
        if (mAnalogScalar > 0.f && mAnalogMuted == 0) {
            mLastVolumeReq.muted = 0;
            mLastVolumeReq.pcmGain = quantap_dac_volume_bit_perfect_pcm_gain();
        }
        publishLastVolume();
    }
    mHandoff.chipDbReadback = chipDb;
    mHandoff.chipDbValid = 1;
    mLastObservedChipDb = chipDb;
    mLastObservedChipValid = 1;
    mExternalVolumeScalar = mAnalogScalar;
    mExternalVolumeValid = 1;
    mExternalVolumeSeq += 1;
    if (mExternalVolumeSeq == 0) {
        mExternalVolumeSeq = 1;
    }
    if (mAnalogOwned != 0 && mHaveVolumeRequest != 0 &&
        quantap_dac_volume_request_mutes_output(mLastVolumeReq.mutesDigitalGain, mEgressAccepting) == 0) {
        holdOrReleaseHardwarePCM(mDoneTicket, mLastVolumeReq.pcmGain, 0);
    }
    publishSnapshot();
    quantap_rt_log_notef_at(
        quantapLogAmountGeneral,
        quantapLogComponentDAC,
        "dac-volume external adopt scalar=%.3f chip=%.2f",
        mAnalogScalar,
        chipDb);
}

void DACControl::serviceExternalVolume() {
    if (mExternalVolumeDirty.exchange(0, std::memory_order_acq_rel) == 0) {
        return;
    }
    const int owned = mAnalogOwned != 0 && mDevice != 0 ? 1 : 0;
    const int handoffRunning = mHandoff.kind != HandoffKind::kNone ? 1 : 0;
    float chip = 0;
    const int hasChip = (owned != 0 && mVolume.loudestDb(&chip) == 0) ? 1 : 0;
    const auto& req = mLastVolumeReq;
    const float written = mHandoff.chipDbValid
                              ? mHandoff.chipDbReadback
                              : quantap_volume_decibels(
                                    mAnalogScalar, req.rangeLoDb, req.rangeHiDb, 0.1f);
    double scalar = 0;
    const int adopt = quantap_dac_volume_external_change_plan(
        owned,
        handoffRunning,
        hasChip,
        chip,
        written,
        mLastObservedChipValid,
        mLastObservedChipDb,
        req.rangeLoDb,
        req.rangeHiDb,
        req.stages,
        &scalar);
    if (hasChip != 0 && adopt == 0) {
        mLastObservedChipDb = chip;
        mLastObservedChipValid = 1;
    }
    if (adopt == 0) {
        return;
    }
    adoptExternalVolume(scalar, chip);
}

} // namespace control
} // namespace quantap
