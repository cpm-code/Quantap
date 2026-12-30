#include "DACControl.hpp"

#include "DACAUHALBridge.h"
#include "DACDeadline.h"
#include "DACDeadlineInternal.hpp"
#include "MixPlaybackBridge.h"
#include "SourceToSink.h"
#include "PolicyTables.h"
#include "QuantapRTLog.h"

#include <algorithm>
#include <cmath>

namespace quantap {
namespace control {

namespace {

float stepDb(float fromDb, float toDb, int step, int stepCount) {
    if (stepCount <= 1) {
        return toDb;
    }
    const float t = static_cast<float>(step + 1) / static_cast<float>(stepCount);
    return fromDb + (toDb - fromDb) * t;
}

// Software handoff parks chip at unity; pcmGain is already linear, not a 0-1 slider.
float softwareHandoffTargetDb() { return 0.f; }

float handoffTargetDb(const QuantapDACVolumeRequest& req, bool toSoftware) {
    if (toSoftware) {
        return softwareHandoffTargetDb();
    }
    return quantap_volume_decibels(req.scalar, req.rangeLoDb, req.rangeHiDb, 0.1f);
}

} // namespace

constexpr uint64_t kRenderAckPollNs = 2ull * kNsPerMs;
constexpr uint64_t kUnityPendingTimeoutNs = 100ull * kNsPerMs;
constexpr uint64_t kHALRetryBackoffNs = 10ull * kNsPerMs;
constexpr int32_t kMaxHALRetries = 5;
constexpr float kHandoffGainEpsilon = 1e-4f;

void DACControl::clearHandoffState() {
    mHandoff.kind = HandoffKind::kNone;
    mHandoff.phase = HandoffPhase::kIdle;
    mHandoff.step = 0;
    mHandoff.mDueNs = 0;
    mHandoff.fadeDeadlineNs = 0;
    mHandoff.unityDeadlineNs = 0;
    mHandoff.mHALRetryCount = 0;
}

void DACControl::failOrBackoffHandoff() {
    mHandoff.mHALRetryCount += 1;
    if (mHandoff.mHALRetryCount >= kMaxHALRetries) {
        quantap_rt_log_notef_at(
            quantapLogAmountGeneral,
            quantapLogComponentDAC,
            "dac-control handoff aborted after HAL write errors");
        completeTicket(mHandoff.waitTicket);
        clearHandoffState();
        publishSnapshot();
        return;
    }
    mHandoff.mDueNs = mClock.nowNs() + kHALRetryBackoffNs;
}

void DACControl::serviceHandoffUnityPending(uint64_t now) {
    const auto& req = mHandoff.req;
    if (!renderedAcknowledged()) {
        if (mHandoff.unityDeadlineNs == 0) {
            mHandoff.unityDeadlineNs = now + kUnityPendingTimeoutNs;
        }
        if (now >= mHandoff.unityDeadlineNs) {
            quantap_rt_log_notef_at(
                quantapLogAmountGeneral,
                quantapLogComponentDAC,
                "dac-control unity handoff timeout");
            completeTicket(mHandoff.waitTicket);
            clearHandoffState();
            publishSnapshot();
            return;
        }
        mHandoff.mDueNs = now + kRenderAckPollNs;
        return;
    }
    if (mHandoff.mHALRetryCount != 0 && mHandoff.mDueNs != 0 && now < mHandoff.mDueNs) {
        return;
    }
    if (mVolume.setUnity() != 0) {
        failOrBackoffHandoff();
        return;
    }
    mAnalogParkedAtUnity = 1;
    clearHandoffState();
    applyHardwarePan(req);
    publishSnapshot();
}

void DACControl::finishHandoffSteps() {
    if (quantap::dac::isDoPPassthrough(mDeadline)) {
        const QuantapDACVolumeRequest req = mHandoff.req;
        const uint64_t waitTicket = mHandoff.waitTicket;
        applyDoPVolume(req, waitTicket, true);
        return;
    }
    const auto& req = mHandoff.req;
    if (mHandoff.kind == HandoffKind::kToSoftware) {
        const float heard = resolvedSoftwareGain(req);
        fadeGain(heard, kHandoffStepSeconds, mHandoff.waitTicket);
        mHandoff.phase = HandoffPhase::kAwaitingUnityAck;
        return;
    }
    const int safe =
        mVolume.safeToReleasePCM(req.scalar, req.rangeLoDb, req.rangeHiDb) ? 1 : 0;
    if (quantap_volume_slider_is_silent(req.scalar, req.muted) != 0) {
        snapGain(0.f, mHandoff.waitTicket);
    } else if (safe) {
        releasePCMToUnity(quantap_dac_volume_bit_perfect_pcm_gain(), mHandoff.waitTicket);
    } else {
        mPCMReleaseAttempts = 1;
        mPCMReleaseDueNs =
            mClock.nowNs() + static_cast<uint64_t>(quantap_local_dac_pcm_release_retry_seconds() * 1e9);
        completeTicket(mHandoff.waitTicket);
    }
    mHandoff.kind = HandoffKind::kNone;
    mHandoff.phase = HandoffPhase::kIdle;
    applyHardwarePan(req);
}

void DACControl::serviceHandoff() {
    if (mHandoff.phase == HandoffPhase::kIdle || mActiveTicket != 0) {
        return;
    }
    if (quantap::dac::isDoPPassthrough(mDeadline)) {
        const QuantapDACVolumeRequest req = mHandoff.req;
        const uint64_t waitTicket = mHandoff.waitTicket;
        applyDoPVolume(req, waitTicket, true);
        return;
    }
    const uint64_t now = mClock.nowNs();
    const auto& req = mHandoff.req;
    // PCM fade lands before chip rises so software handoff never runs louder than target.
    if (mHandoff.phase == HandoffPhase::kAwaitingUnityAck) {
        serviceHandoffUnityPending(now);
        return;
    }
    if (mHandoff.mDueNs != 0 && now < mHandoff.mDueNs) {
        return;
    }
    if (mHandoff.phase == HandoffPhase::kAwaitingChipAfterFade) {
        float db = 0;
        if (mVolume.applyVolume(
                quantap_volume_scalar_from_decibels(mHandoff.chipPendingDb, req.rangeLoDb, req.rangeHiDb),
                false,
                req.rangeLoDb,
                req.rangeHiDb,
                &db) != 0) {
            failOrBackoffHandoff();
            return;
        }
        mHandoff.mHALRetryCount = 0;
        mHandoff.chipDbReadback = db;
        mHandoff.chipDbValid = 1;
        mHandoff.phase = HandoffPhase::kStepping;
        mHandoff.step += 1;
    }
    const float targetDb =
        handoffTargetDb(req, mHandoff.kind == HandoffKind::kToSoftware);
    const float startDb = mHandoff.chipDbValid ? mHandoff.chipDbReadback : targetDb;
    if (mHandoff.step >= mHandoff.stepCount) {
        finishHandoffSteps();
        return;
    }
    const float db = stepDb(startDb, targetDb, mHandoff.step, mHandoff.stepCount);
    if (mHandoff.kind == HandoffKind::kToHardware) {
        float written = 0;
        if (mVolume.applyVolume(
                quantap_volume_scalar_from_decibels(db, req.rangeLoDb, req.rangeHiDb),
                req.muted != 0,
                req.rangeLoDb,
                req.rangeHiDb,
                &written) != 0) {
            failOrBackoffHandoff();
            return;
        }
        mHandoff.mHALRetryCount = 0;
        mHandoff.chipDbReadback = written;
        mHandoff.chipDbValid = 1;
        const float chipLin = quantap_volume_linear_gain_db(mHandoff.chipDbReadback, req.muted, req.stages);
        const float pcm = std::min(1.f, mHandoff.targetLin / std::max(chipLin, 1e-6f));
        fadeGain(pcm, kHandoffStepSeconds, mHandoff.waitTicket);
        if (mActiveTicket != 0) {
            mHandoff.step += 1;
        }
        return;
    }
    const float chipLin = quantap_volume_linear_gain_db(db, 0, req.stages);
    const float pcm = mHandoff.targetLin / std::max(chipLin, 1e-6f);
    fadeGain(std::min(1.f, pcm), kHandoffStepSeconds, mHandoff.waitTicket);
    if (mActiveTicket != 0) {
        mHandoff.chipPendingDb = db;
        mHandoff.phase = HandoffPhase::kAwaitingChipAfterFade;
    }
}

void DACControl::startHandoff(const QuantapDACVolumeRequest& req, uint64_t ticket) {
    abortHandoffAtBoundary();
    if (mBumpAlignDueNs != 0) {
        completeTicket(mBumpAlignTicket);
        clearBumpAlign();
    }
    mLastVolumeReq = req;
    mHaveVolumeRequest = 1;
    publishLastVolume();
    mEffects = 0;
    mHandoff.req = req;
    mHandoff.waitTicket = ticket;
    mHandoff.kind = HandoffKind::kNone;
    mHandoff.phase = HandoffPhase::kIdle;
    mHandoff.step = 0;
    mHandoff.stepCount = 0;
    mHandoff.fadeDeadlineNs = 0;
    mHandoff.unityDeadlineNs = 0;
    mHandoff.mHALRetryCount = 0;
    if (quantap::dac::isDoPPassthrough(mDeadline)) {
        applyDoPVolume(req, ticket, true);
        return;
    }
    const bool toSoftware = req.mode == quantapDACVolumeSoftware;
    const int silent =
        (mEgressAccepting == 0 || (!(mGainTarget > 0.f) && renderedAcknowledged())) ? 1 : 0;
    if (toSoftware) {
        mAnalogOwned = 0;
        mAnalogScalar = quantap_volume_clamp_unit_gain(req.scalar);
        mAnalogMuted = req.muted;
        syncSoftBalance(req);
        const float pcm = resolvedSoftwareGain(req);
        noteVolumeGain(pcm);
        publishSnapshot();
        // Snap PCM to the slider first so parking the chip at unity cannot pop.
        if (silent == 0) {
            snapGain(pcm, ticket);
        } else {
            mGainTarget = pcm;
            if (mDeadline != nullptr && !(pcm > 0.f)) {
                quantap_dac_deadline_snap_gain(mDeadline, 0.f);
            }
            completeTicket(ticket);
        }
        if (mDevice == 0) {
            applyHardwarePan(req);
            publishSnapshot();
            return;
        }
        if (mAnalogParkedAtUnity != 0 || silent != 0) {
            if (mVolume.setUnity() != 0) {
                mAnalogParkedAtUnity = 0;
            } else {
                mAnalogParkedAtUnity = 1;
                applyHardwarePan(req);
                publishSnapshot();
                return;
            }
        }
        // Defer unity park until snap lands; raising chip this turn plays old unity PCM at 0 dB.
        mHandoff.req = req;
        mHandoff.waitTicket = ticket;
        mHandoff.kind = HandoffKind::kToSoftware;
        mHandoff.phase = HandoffPhase::kAwaitingUnityAck;
        const uint64_t now = mClock.nowNs();
        mHandoff.unityDeadlineNs = now + kUnityPendingTimeoutNs;
        mHandoff.mDueNs = now;
        publishSnapshot();
        return;
    }
    mAnalogOwned = 1;
    syncSoftBalance(req);
    mAnalogScalar = quantap_volume_clamp_unit_gain(req.scalar);
    mAnalogMuted = req.muted;
    mAnalogParkedAtUnity = 0;
    publishSnapshot();
    if (mDevice != 0) {
        float db = 0;
        if (mVolume.applyVolume(mAnalogScalar, mAnalogMuted != 0, req.rangeLoDb, req.rangeHiDb, &db) == 0) {
            mHandoff.chipDbReadback = db;
            mHandoff.chipDbValid = 1;
        }
    }
    holdOrReleaseHardwarePCM(ticket, req.pcmGain, 1);
    applyHardwarePan(req);
}

void DACControl::abortHandoffAtBoundary() {
    if (mHandoff.phase == HandoffPhase::kIdle) {
        return;
    }
    float db = 0;
    if (mVolume.loudestDb(&db) == 0) {
        mHandoff.chipDbReadback = db;
        mHandoff.chipDbValid = 1;
    }
    clearHandoffState();
}

void DACControl::clearBumpAlign() {
    mBumpAlignDueNs = 0;
    mBumpAlignTicket = 0;
    mPendingAlignReq = {};
}

bool DACControl::deferVolumeForFIRAlign(const QuantapDACVolumeRequest& req, uint64_t ticket) {
    if (req.alignHoldDelay == 0) {
        if (mBumpAlignDueNs != 0) {
            const float reqScalar = quantap_volume_clamp_unit_gain(req.scalar);
            const float reqHeard = resolvedSoftwareGain(req);
            const bool preserveSoftwareRaiseHold =
                mPendingAlignReq.mode == quantapDACVolumeSoftware &&
                req.mode == quantapDACVolumeSoftware &&
                !quantap::dac::isDoPPassthrough(mDeadline) &&
                reqHeard > mGainTarget + kHandoffGainEpsilon;
            if (preserveSoftwareRaiseHold) {
                // Keep delaying a pending DSP-aligned software gain raise across slider/unmute edits.
                completeTicket(mBumpAlignTicket);
                mPendingAlignReq = req;
                mPendingAlignReq.alignHoldDelay = 0;
                mAnalogQueuedScalar = reqScalar;
                mBumpAlignTicket = ticket;
                mHaveVolumeRequest = 1;
                mLastVolumeReq = mPendingAlignReq;
                publishLastVolume();
                publishSnapshot();
                return true;
            }
            completeTicket(mBumpAlignTicket);
            clearBumpAlign();
        }
        return false;
    }
    int hold = req.holdDelayFrames;
    double rate = static_cast<double>(req.sampleRateHz);
    const bool softwarePostFIR = (req.mode == quantapDACVolumeSoftware && req.holdDelayFrames <= 0);
    if (hold <= 0 || !(rate > 0.0)) {
        QuantapSourceToSinkDSPChrome chrome{};
        if (quantap_source_to_sink_copy_dsp_chrome(&chrome) != 0) {
            if (hold <= 0) {
                if (softwarePostFIR) {
                    // dspBlockApplyOutGainRT runs post-FIR/limiter; only the in-flight block + IO + egress ring must drain.
                    hold = chrome.blockFrames > 0 ? chrome.blockFrames : 0;
                } else {
                    hold = quantap_dac_volume_bump_hold_delay_frames(
                        chrome.peakIndex, chrome.multiplier, chrome.limiterTapFrames);
                }
            }
            if (!(rate > 0.0)) {
                rate = chrome.tapRate > 0.0 ? chrome.tapRate : chrome.pipeRate;
            }
        }
    }
    const int io = quantap_dac_volume_bump_selected_io_frames(rate);
    const uint64_t firNs = quantap_dac_volume_bump_align_delay_ns(1, hold, io, rate);
    uint64_t ringNs = 0;
    if (mDeadline != nullptr) {
        QuantapDACStatus st{};
        if (quantap_dac_deadline_status(mDeadline, &st) != 0 && st.halLive != 0) {
            ringNs = quantap_dac_volume_bump_ring_delay_ns(st.availFrames, st.sampleRate);
        }
    }
    uint64_t delayNs = (firNs > UINT64_MAX - ringNs) ? UINT64_MAX : (firNs + ringNs);
    if (mHandoff.phase != HandoffPhase::kIdle && delayNs < kRenderAckPollNs) {
        delayNs = kRenderAckPollNs;
    }
    if (delayNs == 0) {
        if (mBumpAlignDueNs != 0) {
            completeTicket(mBumpAlignTicket);
            clearBumpAlign();
        }
        return false;
    }
    const float want = quantap_volume_clamp_unit_gain(req.scalar);
    const bool samePending =
        mBumpAlignDueNs != 0 &&
        mPendingAlignReq.mode == req.mode &&
        mPendingAlignReq.muted == req.muted &&
        mPendingAlignReq.balance == req.balance &&
        std::fabs(mPendingAlignReq.pcmGain - req.pcmGain) < kHandoffGainEpsilon &&
        std::fabs(mAnalogQueuedScalar - want) < 0.0005f;
    if (samePending) {
        completeTicket(ticket);
        return true;
    }
    if (mBumpAlignDueNs != 0) {
        completeTicket(mBumpAlignTicket);
    }
    mPendingAlignReq = req;
    mAnalogQueuedScalar = want;
    mBumpAlignDueNs = mClock.nowNs() + delayNs;
    mBumpAlignTicket = ticket;
    mHaveVolumeRequest = 1;
    mLastVolumeReq = req;
    mLastVolumeReq.alignHoldDelay = 0;
    publishLastVolume();
    publishSnapshot();
    return true;
}

void DACControl::serviceBumpAlign() {
    if (mBumpAlignDueNs == 0 || mClock.nowNs() < mBumpAlignDueNs) {
        return;
    }
    if (mHandoff.phase != HandoffPhase::kIdle) {
        mBumpAlignDueNs = mClock.nowNs() + kRenderAckPollNs;
        return;
    }
    QuantapDACVolumeRequest pending = mPendingAlignReq;
    const uint64_t ticket = mBumpAlignTicket;
    clearBumpAlign();
    pending.alignHoldDelay = 0;
    setVolume(pending, ticket);
}

uint64_t DACControl::nextDueNs() const {
    uint64_t due = UINT64_MAX;
    if (mHandoff.mDueNs != 0 && mHandoff.mDueNs < due) {
        due = mHandoff.mDueNs;
    }
    if (mPCMReleaseDueNs != 0 && mPCMReleaseDueNs < due) {
        due = mPCMReleaseDueNs;
    }
    if (mBumpAlignDueNs != 0 && mBumpAlignDueNs < due) {
        due = mBumpAlignDueNs;
    }
    return due;
}

} // namespace control
} // namespace quantap
