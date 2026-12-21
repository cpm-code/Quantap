#include "HostTimingDoor.h"
#include "CaptureChromeStatusDoor.h"
#include "CaptureChromePaintDoor.h"
#include "MixPlaybackDoor.h"
#include "PaintTable.hpp"
#include "PipeModePlanApply.h"
#include "PipeModePlanApplyInternal.hpp"
#include "GridSessionDoor.h"
#include "SessionExecutionPlayPath.h"
#include <atomic>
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

int knownKind(int32_t kind) {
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
            paintCopy(
                buf,
                std::size_t(cap),
                handoff24 != 0 ? "Bit-perfect 16-bit. Always-24 widens at renderer egress."
                               : "Bit-perfect 16-bit. Pack L16.");
            return;
        }
        if (floatPCMUnitDyadic != 0) {
            paintCopy(buf, std::size_t(cap), "Float PCM Hi-Res · bit-perfect on sliding grid.");
            return;
        }
        paintCopy(buf, std::size_t(cap), "Bit-perfect on-grid. Pack raw i24.");
        return;
    }
    paintCopy(buf, std::size_t(cap), "Proving sliding grid for bit-perfect.");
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
    paintCopy(buf, std::size_t(cap), line);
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

std::atomic<QuantapPipeModeHostWork*> gHopWork{nullptr};
std::atomic<QuantapPipeModePlanResult*> gHopResult{nullptr};

int copyDoubles(double* dst, int cap, const double* src, int32_t count) {
    if (src == nullptr || count <= 0) {
        return 0;
    }
    const int n = count < cap ? static_cast<int>(count) : cap;
    std::memcpy(dst, src, sizeof(double) * static_cast<size_t>(n));
    return n;
}

int copyInts(int* dst, int cap, const int32_t* src, int32_t count) {
    if (src == nullptr || count <= 0) {
        return 0;
    }
    const int n = count < cap ? static_cast<int>(count) : cap;
    for (int i = 0; i < n; ++i) {
        dst[i] = static_cast<int>(src[i]);
    }
    return n;
}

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
    gHopWork.store(work, std::memory_order_release);
    gHopResult.store(result, std::memory_order_release);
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
    QuantapPipeModeHostWork* work = gHopWork.load(std::memory_order_acquire);
    QuantapPipeModePlanResult* result = gHopResult.load(std::memory_order_acquire);
    if (work == nullptr || result == nullptr || effect == nullptr) {
        return 0;
    }
    quantap_pipe_mode_plan_apply_hop(effect, work, result);
    return 1;
}

void quantap_pipe_mode_plan_commit_posts(
    const QuantapPipeModeHostWork* work, QuantapPipeModePlanResult* result) {
    if (work == nullptr || result == nullptr) {
        return;
    }
    auto* control = static_cast<QuantapControl*>(work->control);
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
    result->volumePosted = 0;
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
}
