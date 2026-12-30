#include "HostCopyHelpers.hpp"
#include "HostTimingBridge.h"
#include "CaptureChromeStatusBridge.h"
#include "CaptureChromePresentationBridge.h"
#include "MixPlaybackBridge.h"
#include "PresentationTable.hpp"
#include "PipeModePlanApply.h"
#include "PipeModePlanApplyInternal.hpp"
#include "GridSessionBridge.h"
#include "SessionExecutionPlayPath.h"
#include "UnfairLock.hpp"
#include <cstring>

namespace quantap {
namespace host_timing {

uint64_t delayNs(int32_t kind) {
    switch (kind) {
    case quantapHostWaitMusicLaunch:
        return 600000000ull;
    case quantapHostWaitDeviceRefresh:
        return 150000000ull;
    case quantapHostWaitLiveScrollTrackChange:
        return 220000000ull;
    case quantapHostWaitLiveScrollIdle:
        return 120000000ull;
    case quantapHostWaitLiveScrollWatchdog:
        return 450000000ull;
    default:
        return 0;
    }
}

static int knownKind(int32_t kind) {
    switch (kind) {
    case quantapHostWaitMusicLaunch:
    case quantapHostWaitDeviceRefresh:
    case quantapHostWaitLiveScrollTrackChange:
    case quantapHostWaitLiveScrollIdle:
    case quantapHostWaitLiveScrollWatchdog:
        return 1;
    default:
        return 0;
    }
}

} // namespace host_timing
} // namespace quantap

QuantapHostWaitState quantap_host_wait_state(int32_t kind, uint64_t startNs, uint64_t nowNs) {
    QuantapHostWaitState out = {};
    if (quantap::host_timing::knownKind(kind) == 0) {
        return out;
    }
    out.delayNs = quantap::host_timing::delayNs(kind);
    if (nowNs < startNs) {
        out.remainingNs = out.delayNs;
        return out;
    }
    const uint64_t elapsed = nowNs - startNs;
    if (elapsed >= out.delayNs) {
        out.isOver = 1;
        return out;
    }
    out.remainingNs = out.delayNs - elapsed;
    return out;
}

extern "C" {

void quantap_capture_quality_tail_help(
    int32_t silent,
    int32_t musicPlaying,
    int32_t slidingOff,
    int32_t slidingOn,
    int32_t mayPaintSliding,
    int32_t isInt16,
    int32_t handoff24,
    int32_t floatPCMUnitDyadic,
    char* buf,
    int32_t cap) {
    if (buf == nullptr || cap <= 0) {
        return;
    }
    buf[0] = '\0';
    if (silent != 0) {
        quantap_capture_quality_silent_help(buf, cap);
        return;
    }
    if (musicPlaying == 0) {
        quantap_capture_quality_music_paused(buf, cap);
        return;
    }
    if (slidingOff != 0) {
        quantap_capture_quality_sliding_off_help(buf, cap);
        return;
    }
    if (slidingOn != 0 && mayPaintSliding != 0) {
        if (isInt16 != 0) {
            presentationCopy(
                buf,
                std::size_t(cap),
                handoff24 != 0 ? "Bit-perfect 16-bit PCM, padded to 24-bit at output."
                               : "Bit-perfect 16-bit PCM.");
            return;
        }
        if (floatPCMUnitDyadic != 0) {
            presentationCopy(buf, std::size_t(cap), "Float PCM Hi-Res · bit-perfect on sliding grid.");
            return;
        }
        presentationCopy(buf, std::size_t(cap), "Bit-perfect 24-bit PCM.");
        return;
    }
    presentationCopy(buf, std::size_t(cap), "Verifying bit-perfect audio…");
}

void quantap_capture_status_line(
    int32_t stateKind,
    int32_t halPressure,
    int32_t streaming,
    int32_t tapAllowed,
    char* buf,
    int32_t cap) {
    if (buf == nullptr || cap <= 0) {
        return;
    }
    const char* line = "Failed";
    switch (stateKind) {
    case quantapCaptureStateIdle:
        line = "Waiting for Music";
        break;
    case quantapCaptureStateRunning:
        if (halPressure != 0) {
            line = "Audio overload";
        } else if (streaming != 0) {
            line = "Ingest on";
        } else if (tapAllowed != 0) {
            line = "Monitoring";
        } else {
            line = "Idle";
        }
        break;
    case quantapCaptureStateSwitching:
        line = "Rebuilding";
        break;
    case quantapCaptureStateFailed:
    default:
        line = "Failed";
        break;
    }
    presentationCopy(buf, std::size_t(cap), line);
}

int32_t quantap_capture_status_tone(
    int32_t forcesYellow,
    int32_t forcesOrange,
    int32_t stateKind,
    int32_t halPressure,
    int32_t streaming,
    int32_t tapAllowed,
    int32_t pipeBitPerfect) {
    if (forcesYellow != 0) {
        return quantapCaptureToneYellow;
    }
    if (forcesOrange != 0) {
        return quantapCaptureToneOrange;
    }
    switch (stateKind) {
    case quantapCaptureStateIdle:
        return quantapCaptureToneGray;
    case quantapCaptureStateRunning:
        if (halPressure != 0) {
            return quantapCaptureToneOrange;
        }
        if (streaming == 0 && tapAllowed != 0) {
            return quantapCaptureToneBlue;
        }
        if (streaming == 0) {
            return quantapCaptureToneGray;
        }
        if (pipeBitPerfect != 0) {
            return quantapCaptureToneGreen;
        }
        return quantapCaptureToneBlue;
    case quantapCaptureStateSwitching:
        return quantapCaptureToneOrange;
    case quantapCaptureStateFailed:
        return quantapCaptureToneRed;
    default:
        return quantapCaptureToneSecondary;
    }
}

int32_t quantap_capture_rate_match(double musicHz, double tapHz, double minRate) {
    if (quantap_hal_rate_matches(musicHz, tapHz) != 0) {
        return quantapCaptureMatchEqual;
    }
    if (musicHz >= minRate && tapHz >= minRate) {
        return quantapCaptureMatchSrc;
    }
    return quantapCaptureMatchMismatch;
}

} // extern "C"

namespace {

struct HopBinding {
    QuantapPipeModeHostWork* work = nullptr;
    QuantapPipeModePlanResult* result = nullptr;
};

quantap::support::UnfairLock gHopLock;
HopBinding gHopBinding;

using quantap::host::copyDoubles;
using quantap::host::copyInts;

} // namespace

void quantap_pipe_mode_host_work_copy_caps(
    QuantapPipeModeHostWork* work,
    const double* rates,
    int32_t rateCount,
    const double* modeRates,
    const int32_t* modeDepths,
    int32_t modeCount,
    const int32_t* bitDepths,
    int32_t depthCount,
    const int32_t* allowed,
    int32_t allowedCount) {
    if (work == nullptr) {
        return;
    }
    work->rateCount = copyDoubles(work->rates, quantapPipeModePlanRateCap, rates, rateCount);
    work->modeCount = copyDoubles(work->modeRates, quantapPipeModePlanModeCap, modeRates, modeCount);
    if (work->modeCount > 0) {
        const int depths = copyInts(work->modeDepths, quantapPipeModePlanModeCap, modeDepths, modeCount);
        if (depths < work->modeCount) {
            work->modeCount = depths;
        }
    }
    work->depthCount = copyInts(work->bitDepths, quantapPipeModePlanDepthCap, bitDepths, depthCount);
    work->allowedCount = copyInts(work->allowed, quantapPipeModePlanAllowedCap, allowed, allowedCount);
}

void quantap_pipe_mode_plan_bind_hop(QuantapPipeModeHostWork* work, QuantapPipeModePlanResult* result) {
    quantap::support::UnfairLockGuard guard(gHopLock);
    gHopBinding = HopBinding{work, result};
}

void quantap_pipe_mode_plan_apply_exec(
    QuantapPipeModeExecStepSession* session,
    const QuantapPipeModeActionPlan* plan,
    QuantapPipeModeHostWork* work,
    QuantapPipeModePlanResult* result) {
    if (session == nullptr || plan == nullptr || result == nullptr) {
        return;
    }
    *result = {};
    if (work == nullptr) {
        if ((plan->duties & quantapPipeModeActionDutyHoldDownstream) != 0) {
            (void)quantap_play_path_hold_downstream();
        }
        return;
    }
    quantap_pipe_mode_plan_exec_duties(session, plan, work, result);
}

void quantap_pipe_mode_plan_apply_hop(
    const QuantapPipeModeHopEffect* effect,
    QuantapPipeModeHostWork* work,
    QuantapPipeModePlanResult* result) {
    if (effect == nullptr || work == nullptr || result == nullptr) {
        return;
    }
    *result = {};
    quantap_pipe_mode_plan_hop_duties(effect, work, result);
}

int32_t quantap_pipe_mode_plan_apply_bound_hop(const QuantapPipeModeHopEffect* effect) {
    HopBinding binding{};
    {
        quantap::support::UnfairLockGuard guard(gHopLock);
        binding = gHopBinding;
    }
    if (binding.work == nullptr || binding.result == nullptr || effect == nullptr) {
        return 0;
    }
    quantap_pipe_mode_plan_apply_hop(effect, binding.work, binding.result);
    return 1;
}

void quantap_pipe_mode_plan_commit_posts(
    const QuantapPipeModeHostWork* work, QuantapPipeModePlanResult* result) {
    if (work == nullptr || result == nullptr) {
        return;
    }
    auto* control = static_cast<QuantapControl*>(work->control);
    result->volumePosted = 0;
    auto postVolume = [&]() {
        if (result->volumePending == 0 || control == nullptr) {
            return;
        }
        if (result->volumeNeedsUSBGate != 0 && quantap_grid_session_may_program_pipe_ready_usb_now() == 0) {
            return;
        }
        (void)quantap_source_to_sink_bind_dac_control(control);
        if (quantap_control_dac_set_volume(control, &result->volume) == 0) {
            return;
        }
        result->volumePosted = 1;
    };
    // Lower DAC gain before post_session clears DSP attenuation when leaving DSP.
    const bool lowerBeforeDisable =
        result->volumePending != 0 &&
        result->settingsCount > 0 &&
        result->settings[result->settingsCount - 1].dspOn == 0;
    if (lowerBeforeDisable) {
        postVolume();
    }
    for (int32_t i = 0; i < result->settingsCount; ++i) {
        const QuantapControlSessionPayload* payload = &result->settings[i];
        if (payload->dspOn != 0) {
            quantap_source_to_sink_stage_dsp_kernel(&work->kernel, work->liveRunOn);
        } else {
            quantap_source_to_sink_stage_dsp_kernel(nullptr, work->liveRun);
        }
        if (control != nullptr) {
            quantap_control_post_session(control, payload);
        }
    }
    if (!lowerBeforeDisable) {
        postVolume();
    }
}
