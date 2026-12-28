#include "DACControl.hpp"
#include "DACAUHALBridge.h"
#include "MixPlaybackBridge.h"
#include "PolicyTables.h"
#include "QuantapRTLog.h"
#include "ControlPrivate.hpp"
#include "DACControl.h"
#include "DACDeadline.h"
#include "DACDeadlineInternal.hpp"
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <sched.h>
#include <thread>

namespace quantap {
namespace control {

constexpr float kUnityGainEpsilon = 1e-4f;
constexpr uint64_t kSafePCMReleaseSettleNs = 15ull * 1000ull * 1000ull;

void DACControl::releasePCMToUnity(float unity, uint64_t ticket) {
    if (mGainTarget + kUnityGainEpsilon < unity) {
        fadeGain(unity, quantap_software_volume_ramp_seconds(), ticket);
    } else {
        snapGain(unity, ticket);
    }
}

void DACControl::holdOrReleaseHardwarePCM(uint64_t ticket, float holdGain, int deferUnity) {
    if (quantap::dac::isDoPPassthrough(mDeadline)) {
        QuantapDACVolumeRequest dopReq = mHaveVolumeRequest != 0 ? mLastVolumeReq : QuantapDACVolumeRequest{};
        dopReq.mode = quantapDACVolumeHardware;
        dopReq.scalar = mAnalogScalar;
        const bool dopMute = quantap::dac::dopShouldMute(dopReq, mAnalogMuted, mEgressAccepting);
        noteVolumeGain(dopMute ? 0.f : quantap_dac_volume_bit_perfect_pcm_gain());
        snapGain(dopMute ? 0.f : 1.f, ticket);
        mPCMReleaseAttempts = 0;
        mPCMReleaseDueNs = 0;
        return;
    }
    if (mEgressAccepting == 0 ||
        (mHaveVolumeRequest != 0 &&
         quantap_dac_volume_request_mutes_output(mLastVolumeReq.mutesDigitalGain, mEgressAccepting) != 0)) {
        mPCMReleaseAttempts = 0;
        snapGain(0.f, mDoneTicket);
        return;
    }
    if (quantap_volume_slider_is_silent(mAnalogScalar, mAnalogMuted != 0) != 0) {
        noteVolumeGain(0.f);
        snapGain(0.f, ticket);
        mPCMReleaseAttempts = 0;
        mPCMReleaseDueNs = 0;
        return;
    }
    const float hold = quantap_volume_clamp_unit_gain(holdGain);
    const float unity = quantap_dac_volume_bit_perfect_pcm_gain();
    const int muted = mAnalogMuted != 0;
    const int safe =
        (mDevice != 0 &&
         (muted != 0 ||
          mVolume.safeToReleasePCM(
              mAnalogScalar, mLastVolumeReq.rangeLoDb, mLastVolumeReq.rangeHiDb)))
            ? 1
            : 0;
    const int louder =
        (mDevice != 0 && muted == 0 &&
         mVolume.chipLouderThan(
             mAnalogScalar, mLastVolumeReq.rangeLoDb, mLastVolumeReq.rangeHiDb))
            ? 1
            : 0;
    const int quietHold = hold + kUnityGainEpsilon < unity ? 1 : 0;
    // USB intended level stays bit-perfect; deadline PCM may lag until FU is at slider.
    noteVolumeGain(unity);
    if (muted != 0) {
        snapGain(0.f, ticket);
        mPCMReleaseAttempts = 0;
        mPCMReleaseDueNs = 0;
        return;
    }
    if (safe != 0 && deferUnity == 0) {
        releasePCMToUnity(unity, ticket);
        mPCMReleaseAttempts = 0;
        mPCMReleaseDueNs = 0;
        return;
    }
    float pcm = unity;
    if (quietHold != 0) {
        pcm = hold;
    } else if (louder != 0) {
        pcm = 0.f;
    }
    snapGain(pcm, ticket);
    mPCMReleaseAttempts = 1;
    const uint64_t delayNs =
        safe != 0 ? kSafePCMReleaseSettleNs
                  : static_cast<uint64_t>(quantap_local_dac_pcm_release_retry_seconds() * 1e9);
    mPCMReleaseDueNs = mClock.nowNs() + delayNs;
}

void DACControl::setVolume(const QuantapDACVolumeRequest& req, uint64_t ticket) {
    if (deferVolumeForFIRAlign(req, ticket)) {
        return;
    }
    const int fromSoftware = mAnalogOwned == 0 ? 1 : 0;
    mLastVolumeReq = req;
    mHaveVolumeRequest = 1;
    publishLastVolume();
    mEffects = 0;
    const int muteNow =
        quantap_dac_volume_request_mutes_output(req.mutesDigitalGain, mEgressAccepting);
    if (req.mode != mLastLoggedVolumeMode) {
        quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentDAC,
                                "dac-volume mode=%s pcm=%.3f scalar=%.3f owned=%d parked=%d",
                                req.mode == quantapDACVolumeSoftware ? "software" : "usb",
                                req.pcmGain,
                                req.scalar,
                                mAnalogOwned,
                                mAnalogParkedAtUnity);
        mLastLoggedVolumeMode = req.mode;
    }
    if (req.mode == quantapDACVolumeSoftware) {
        mAnalogOwned = 0;
        mPCMReleaseAttempts = 0;
        mPCMReleaseDueNs = 0;
        mAnalogScalar = quantap_volume_clamp_unit_gain(req.scalar);
        mAnalogMuted = req.muted;
        const float heard =
            quantap_volume_slider_is_silent(mAnalogScalar, mAnalogMuted) != 0 ? 0.f : req.pcmGain;
        noteVolumeGain(heard);
        if (quantap::dac::isDoPPassthrough(mDeadline)) {
            if (mDeadline != nullptr) {
                mDeadline->softBalance.store(0, std::memory_order_release);
            }
            const bool dopMute = quantap::dac::dopShouldMute(req, mAnalogMuted, mEgressAccepting);
            publishSnapshot();
            snapGain(dopMute ? 0.f : 1.f, ticket);
            if (mDevice != 0 && mVolume.setUnity() == 0) {
                mAnalogParkedAtUnity = 1;
            }
            if (req.hasPan != 0) {
                mVolume.setPan(req.balance);
            }
            noteObservedChipDb();
            syncVolumeWatch();
            publishSnapshot();
            return;
        }
        if (mDeadline != nullptr) {
            const int32_t softBal = req.hasPan == 0 ? std::clamp(req.balance, -50, 50) : 0;
            mDeadline->softBalance.store(softBal, std::memory_order_release);
        }
        if (muteNow == 0 && mDevice != 0 && mAnalogParkedAtUnity == 0 &&
            mEgressAccepting != 0 && mGainTarget > 0.f) {
            // Handoff order prevents full-scale burst if chip is still attenuated.
            startHandoff(req, ticket);
            return;
        }
        publishSnapshot();
        if (muteNow != 0 || heard == 0.f) {
            snapGain(0.f, ticket);
        } else {
            fadeGain(heard, quantap_software_volume_ramp_seconds(), ticket);
        }
        if (mDevice != 0) {
            if (mVolume.setUnity() == 0) {
                mAnalogParkedAtUnity = 1;
            }
        }
        if (req.hasPan != 0) {
            mVolume.setPan(req.balance);
        }
        noteObservedChipDb();
        syncVolumeWatch();
        publishSnapshot();
        return;
    }
    mAnalogOwned = 1;
    if (mDeadline != nullptr) {
        mDeadline->softBalance.store(0, std::memory_order_release);
    }
    mAnalogScalar = quantap_volume_clamp_unit_gain(req.scalar);
    mAnalogMuted = req.muted;
    float db = 0;
    if (mVolume.applyVolume(mAnalogScalar, mAnalogMuted != 0, req.rangeLoDb, req.rangeHiDb, &db) == 0) {
        mHandoff.chipDbReadback = db;
        mHandoff.chipDbValid = 1;
    }
    mAnalogParkedAtUnity = 0;
    publishSnapshot();
    if (muteNow != 0) {
        noteVolumeGain(quantap_dac_volume_bit_perfect_pcm_gain());
        snapGain(0.f, ticket);
        if (req.hasPan != 0) {
            mVolume.setPan(req.balance);
        }
        const int safe = mVolume.safeToReleasePCM(mAnalogScalar, req.rangeLoDb, req.rangeHiDb) ? 1 : 0;
        if (!quantap::dac::isDoPPassthrough(mDeadline) && safe == 0 && mAnalogMuted == 0) {
            mPCMReleaseAttempts = 1;
            mPCMReleaseDueNs =
                mClock.nowNs() + static_cast<uint64_t>(quantap_local_dac_pcm_release_retry_seconds() * 1e9);
        }
        noteObservedChipDb();
        syncVolumeWatch();
        return;
    }
    holdOrReleaseHardwarePCM(ticket, req.pcmGain, fromSoftware);
    if (req.hasPan != 0) {
        mVolume.setPan(req.balance);
    }
    noteObservedChipDb();
    syncVolumeWatch();
}

void DACControl::servicePCMRelease() {
    if (mPCMReleaseDueNs == 0 || mClock.nowNs() < mPCMReleaseDueNs) {
        return;
    }
    mPCMReleaseDueNs = 0;
    if (mAnalogOwned == 0) {
        mPCMReleaseAttempts = 0;
        return;
    }
    if (quantap::dac::isDoPPassthrough(mDeadline)) {
        mPCMReleaseAttempts = 0;
        mPCMReleaseDueNs = 0;
        if (mEgressAccepting == 0) {
            return;
        }
        QuantapDACVolumeRequest dopReq = mHaveVolumeRequest != 0 ? mLastVolumeReq : QuantapDACVolumeRequest{};
        dopReq.mode = quantapDACVolumeHardware;
        dopReq.scalar = mAnalogScalar;
        const bool dopMute = quantap::dac::dopShouldMute(dopReq, mAnalogMuted, mEgressAccepting);
        snapGain(dopMute ? 0.f : 1.f, mDoneTicket);
        return;
    }
    if (mEgressAccepting == 0 ||
        (mHaveVolumeRequest != 0 &&
         quantap_dac_volume_request_mutes_output(mLastVolumeReq.mutesDigitalGain, mEgressAccepting) != 0)) {
        mPCMReleaseAttempts = 0;
        snapGain(0.f, mDoneTicket);
        return;
    }
    if (quantap_volume_slider_is_silent(mAnalogScalar, mAnalogMuted != 0) != 0) {
        mPCMReleaseAttempts = 0;
        snapGain(0.f, mDoneTicket);
        return;
    }
    if (mDevice == 0) {
        if (mPCMReleaseAttempts >= quantap_local_dac_pcm_release_max_attempts()) {
            mPCMReleaseAttempts = 0;
            return;
        }
        mPCMReleaseAttempts += 1;
        mPCMReleaseDueNs =
            mClock.nowNs() + static_cast<uint64_t>(quantap_local_dac_pcm_release_retry_seconds() * 1e9);
        return;
    }
    if (mVolume.applyVolume(
            mAnalogScalar, mAnalogMuted != 0, mLastVolumeReq.rangeLoDb, mLastVolumeReq.rangeHiDb, nullptr) != 0) {
        const int underBudget = mPCMReleaseAttempts < quantap_local_dac_pcm_release_max_attempts() ? 1 : 0;
        mPCMReleaseAttempts += 1;
        if (underBudget == 0) {
            mPCMReleaseAttempts = 0;
            return;
        }
        mPCMReleaseDueNs =
            mClock.nowNs() + static_cast<uint64_t>(quantap_local_dac_pcm_release_retry_seconds() * 1e9);
        return;
    }
    const int safe = mVolume.safeToReleasePCM(mAnalogScalar, mLastVolumeReq.rangeLoDb, mLastVolumeReq.rangeHiDb)
                         ? 1
                         : 0;
    const float unity = quantap_dac_volume_bit_perfect_pcm_gain();
    const float hold = quantap_volume_clamp_unit_gain(mLastVolumeReq.pcmGain);
    const int quietHold = hold + kUnityGainEpsilon < unity ? 1 : 0;
    const int louder =
        mVolume.chipLouderThan(mAnalogScalar, mLastVolumeReq.rangeLoDb, mLastVolumeReq.rangeHiDb) ? 1 : 0;
    noteVolumeGain(unity);
    if (mAnalogMuted != 0) {
        snapGain(0.f, mDoneTicket);
        mPCMReleaseAttempts = 0;
        return;
    }
    if (safe != 0) {
        quantap_rt_log_notef_at(
            quantapLogAmountGeneral,
            quantapLogComponentDAC,
            "play pcm-release unity=%.3f from=%.3f attempts=%d",
            unity,
            mGainTarget,
            mPCMReleaseAttempts);
        if (mPCMReleaseAttempts == 1 && mLastVolumeReq.clientIsInteger == 0) {
            mEffects |= quantapDACFxRestartClient;
        }
        releasePCMToUnity(unity, mDoneTicket);
        mPCMReleaseAttempts = 0;
        return;
    }
    const int underBudget = mPCMReleaseAttempts < quantap_local_dac_pcm_release_max_attempts() ? 1 : 0;
    const int silentHold =
        quietHold == 0 && louder != 0 && mGainTarget <= 0.f ? 1 : 0;
    float pcm = unity;
    if (quietHold != 0) {
        pcm = hold;
    } else if (silentHold != 0 || (underBudget == 0 && louder != 0)) {
        if (underBudget == 0 && louder != 0) {
            quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentDAC,
                                    "dac-volume safety-release retry budget exhausted; keeping safe hold");
        }
        pcm = 0.f;
    }
    snapGain(pcm, mDoneTicket);
    mPCMReleaseAttempts += 1;
    if (underBudget == 0) {
        mPCMReleaseAttempts = 0;
        return;
    }
    mPCMReleaseDueNs =
        mClock.nowNs() + static_cast<uint64_t>(quantap_local_dac_pcm_release_retry_seconds() * 1e9);
}

} // namespace control
} // namespace quantap

namespace {

bool postThreadedWithBackoff(quantap::control::ControlLoop& loop, const QuantapControlCommand& command) {
    if (loop.mode() != quantap::control::ControlLoop::Mode::kThreaded || loop.isLoopThread()) {
        return false;
    }
    for (int attempt = 0; attempt < 32; ++attempt) {
        if (attempt < 16) {
            sched_yield();
        } else {
            std::this_thread::sleep_for(std::chrono::microseconds(250));
        }
        if (loop.post(command)) {
            return true;
        }
    }
    return false;
}

bool postControlCommandWithRetry(
    quantap::control::ControlLoop& loop, const QuantapControlCommand& command) {
    if (loop.post(command)) {
        return true;
    }
    if (loop.mode() == quantap::control::ControlLoop::Mode::kManual) {
        loop.pump(UINT32_MAX);
        return loop.post(command);
    }
    return postThreadedWithBackoff(loop, command);
}

uint64_t postDACCommand(quantap::control::ControlLoop& loop, QuantapControlCommand& command) {
    if (postControlCommandWithRetry(loop, command)) {
        return command.token;
    }
    quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentDAC,
                            "dac-control command dropped: kind=%d token=%llu",
                            static_cast<int>(command.kind),
                            static_cast<unsigned long long>(command.token));
    return 0;
}

} // namespace

void quantap_control_dac_bind(QuantapControl* control, QuantapDACDeadline* deadline, uint32_t device) {
    if (control == nullptr) {
        return;
    }
    if (deadline != nullptr) {
        quantap_dac_deadline_retain(deadline);
    }
    QuantapControlCommand command{};
    command.kind = quantapControlCommandDACBind;
    command.device = device;
    command.token = control->loop.dac().allocateTicket();
    std::memcpy(command.payload, &deadline, sizeof(QuantapDACDeadline*));
    if (postDACCommand(control->loop, command) == 0 && deadline != nullptr) {
        quantap_dac_deadline_release(deadline);
    }
}

static uint64_t postVolumeCommand(quantap::control::ControlLoop& loop, int32_t kind, const QuantapDACVolumeRequest& req) {
    QuantapControlCommand command{};
    command.kind = kind;
    command.token = loop.dac().allocateTicket();
    static_assert(sizeof(req) <= sizeof(command.payload), "volume request fits the command");
    std::memcpy(command.payload, &req, sizeof(req));
    // Manual queues fail closed (see testFullVolumeQueueReturnsZero); threaded loops retry with backoff.
    const bool posted = loop.post(command) ||
                        (loop.mode() == quantap::control::ControlLoop::Mode::kThreaded &&
                         postThreadedWithBackoff(loop, command));
    if (posted) {
        return command.token;
    }
    quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentDAC,
                            "dac-volume command dropped: kind=%d token=%llu",
                            static_cast<int>(command.kind),
                            static_cast<unsigned long long>(command.token));
    return 0;
}

uint64_t quantap_control_dac_set_volume(QuantapControl* control, const QuantapDACVolumeRequest* req) {
    if (control == nullptr || req == nullptr) {
        return 0;
    }
    return postVolumeCommand(control->loop, quantapControlCommandDACSetVolume, *req);
}

int quantap_control_dac_copy_last_volume(QuantapControl* control, QuantapDACVolumeRequest* out) {
    if (control == nullptr) {
        return 0;
    }
    return control->loop.dac().copyLastVolume(out);
}

uint64_t quantap_control_dac_handoff(QuantapControl* control, const QuantapDACVolumeRequest* req) {
    if (control == nullptr || req == nullptr) {
        return 0;
    }
    return postVolumeCommand(control->loop, quantapControlCommandDACHandoff, *req);
}

uint64_t quantap_control_dac_snap_gain(QuantapControl* control, float gain) {
    if (control == nullptr) {
        return 0;
    }
    QuantapControlCommand command{};
    command.kind = quantapControlCommandDACSnapGain;
    command.token = control->loop.dac().allocateTicket();
    std::memcpy(command.payload, &gain, sizeof(gain));
    return postDACCommand(control->loop, command);
}

static uint64_t postFade(QuantapControl* control, float gain, double seconds, int frames) {
    if (control == nullptr) {
        return 0;
    }
    QuantapControlCommand command{};
    command.kind = quantapControlCommandDACFade;
    command.token = control->loop.dac().allocateTicket();
    struct Payload {
        float gain;
        double seconds;
        int frames;
    } payload{gain, seconds, frames};
    static_assert(sizeof(payload) <= sizeof(command.payload), "fade payload fits");
    std::memcpy(command.payload, &payload, sizeof(payload));
    return postDACCommand(control->loop, command);
}

uint64_t quantap_control_dac_fade(QuantapControl* control, float gain, double seconds) {
    return postFade(control, gain, seconds, 0);
}

uint64_t quantap_control_dac_fade_frames(QuantapControl* control, float gain, int frames) {
    return postFade(control, gain, 0, frames);
}

static uint64_t postEnterSilent(QuantapControl* control, double fadeSeconds, int frames) {
    if (control == nullptr) {
        return 0;
    }
    QuantapControlCommand command{};
    command.kind = quantapControlCommandDACEnterSilent;
    command.token = control->loop.dac().allocateTicket();
    struct Payload {
        double seconds;
        int frames;
    } payload{fadeSeconds, frames};
    static_assert(sizeof(payload) <= sizeof(command.payload), "silent payload fits");
    std::memcpy(command.payload, &payload, sizeof(payload));
    return postDACCommand(control->loop, command);
}

uint64_t quantap_control_dac_enter_silent(QuantapControl* control, double fadeSeconds) {
    return postEnterSilent(control, fadeSeconds, 0);
}

uint64_t quantap_control_dac_enter_silent_frames(QuantapControl* control, int frames) {
    return postEnterSilent(control, 0, frames);
}

uint64_t quantap_control_dac_resume(QuantapControl* control, float softwareGain) {
    if (control == nullptr) {
        return 0;
    }
    QuantapControlCommand command{};
    command.kind = quantapControlCommandDACResume;
    command.token = control->loop.dac().allocateTicket();
    std::memcpy(command.payload, &softwareGain, sizeof(softwareGain));
    return postDACCommand(control->loop, command);
}

void quantap_control_dac_snapshot(QuantapControl* control, QuantapDACControlSnapshot* out) {
    if (out == nullptr) {
        return;
    }
    if (control == nullptr) {
        *out = QuantapDACControlSnapshot{};
        return;
    }
    *out = control->loop.dac().readSnapshot();
}

uint64_t quantap_control_system_output_route(QuantapControl* control, uint32_t device) {
    if (control == nullptr) {
        return 0;
    }
    QuantapControlCommand command{};
    command.kind = quantapControlCommandSystemOutputRoute;
    command.device = device;
    command.token = control->loop.dac().allocateTicket();
    return postDACCommand(control->loop, command);
}

uint64_t quantap_control_system_output_restore(QuantapControl* control) {
    if (control == nullptr) {
        return 0;
    }
    QuantapControlCommand command{};
    command.kind = quantapControlCommandSystemOutputRestore;
    command.token = control->loop.dac().allocateTicket();
    return postDACCommand(control->loop, command);
}

void quantap_control_system_output_restore_now(QuantapControl* control) {
    if (control == nullptr) {
        return;
    }
    control->loop.dac().systemOutput().restore();
}

void quantap_control_system_output_set_record_path(QuantapControl* control, const char* path) {
    if (control == nullptr) {
        return;
    }
    char* copy = nullptr;
    if (path != nullptr) {
        const size_t len = std::strlen(path) + 1;
        copy = static_cast<char*>(std::malloc(len));
        if (copy == nullptr) {
            return;
        }
        std::memcpy(copy, path, len);
    }
    QuantapControlCommand command{};
    command.kind = quantapControlCommandSystemOutputRecordPath;
    command.token = control->loop.dac().allocateTicket();
    std::memcpy(command.payload, &copy, sizeof(copy));
    if (postDACCommand(control->loop, command) == 0) {
        std::free(copy);
    }
}

namespace quantap {
namespace control {

void DACControl::apply(const QuantapControlCommand& command) {
    if (command.kind != quantapControlCommandDACBind) {
        syncReopenedOutput();
    }
    switch (command.kind) {
    case quantapControlCommandDACBind: {
        QuantapDACDeadline* deadline = nullptr;
        std::memcpy(&deadline, command.payload, sizeof(QuantapDACDeadline*));
        if (mDeadline != deadline) {
            quantap_dac_deadline_release(mDeadline);
            mDeadline = deadline;
        } else {
            quantap_dac_deadline_release(deadline);
        }
        bind(command.device);
        syncReopenedOutput();
        completeTicket(command.token);
        break;
    }
    case quantapControlCommandDACSetVolume: {
        QuantapDACVolumeRequest req{};
        static_assert(sizeof(req) <= sizeof(command.payload), "volume request fits the command");
        std::memcpy(&req, command.payload, sizeof(req));
        setVolume(req, command.token);
        break;
    }
    case quantapControlCommandDACHandoff: {
        QuantapDACVolumeRequest req{};
        std::memcpy(&req, command.payload, sizeof(req));
        startHandoff(req, command.token);
        break;
    }
    case quantapControlCommandDACSnapGain: {
        float gain = 0;
        std::memcpy(&gain, command.payload, sizeof(gain));
        snapGain(gain, command.token);
        break;
    }
    case quantapControlCommandDACFade: {
        struct Payload {
            float gain;
            double seconds;
            int frames;
        } payload{};
        std::memcpy(&payload, command.payload, sizeof(payload));
        fadeGain(payload.gain, payload.seconds, command.token, payload.frames);
        break;
    }
    case quantapControlCommandDACEnterSilent: {
        struct Payload {
            double seconds;
            int frames;
        } payload{};
        std::memcpy(&payload, command.payload, sizeof(payload));
        enterSilent(payload.seconds, command.token, payload.frames);
        break;
    }
    case quantapControlCommandDACResume: {
        float gain = 0;
        std::memcpy(&gain, command.payload, sizeof(gain));
        resumeGain(gain, command.token);
        break;
    }
    case quantapControlCommandDACResetPreroll:
        if (mDeadline != nullptr) {
            quantap_dac_deadline_reset_preroll(mDeadline);
        }
        completeTicket(command.token);
        break;
    case quantapControlCommandDACRefreshAnalog:
        refreshAnalog(command.token);
        break;
    case quantapControlCommandSystemOutputRoute:
        mSystemOutput.route(command.device);
        completeTicket(command.token);
        break;
    case quantapControlCommandSystemOutputRestore:
        mSystemOutput.restore();
        completeTicket(command.token);
        break;
    case quantapControlCommandSystemOutputRecordPath: {
        char* path = nullptr;
        std::memcpy(&path, command.payload, sizeof(path));
        mSystemOutput.setRecordPath(path);
        std::free(path);
        completeTicket(command.token);
        break;
    }
    default:
        break;
    }
}

} // namespace control
} // namespace quantap
