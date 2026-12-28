#include "HostPipeDSPChromeBridge.h"
#include "AudioDeadlinePolicy.h"
#include "FixedText.hpp"
#include "PresentationTable.hpp"
#include "PipeCommitSession.h"
#include "PipeModeBridge.h"
#include "PipeReadyHandoffSession.h"
#include "HostPostLockInternal.hpp"
#include "HostPostLockRuntime.hpp"
#include "PipeMuteSwitchSession.h"
#include "HostPipeCommitCallbacks.h"
#include "SourceToSink.h"
#include "PCMFanoutRT.h"
#include "PCMRingBridge.h"
#include "PolicyTables.h"

#include <array>
#include <atomic>
#include <span>

namespace {

constexpr auto kPipeReadyHandoffLog = std::to_array<PresentationLabelRow>({
    {quantapPipeReadyHandoffLogDeferred, "pipeMode Ready unmute deferred — post-lock owns handoff"},
    {quantapPipeReadyHandoffLogDACNotRendering, "pipeMode Ready unmute held — DAC not rendering committed pipe"},
    {quantapPipeReadyHandoffLogPlayZeroHeld, "pipeMode Play-0 held after await — hunt or post-lock owns handoff"},
    {quantapPipeReadyHandoffLogFlushIncomplete, "pipeMode Ready unmute held — Play-0 flush incomplete"},
    {quantapPipeReadyHandoffLogUnmuteHeld, "pipeMode Ready unmute held after await — hunt or post-lock owns handoff"},
});
constexpr auto kPipeCommitLogPrefix = std::to_array<PresentationLabelRow>({
    {quantapPipeCommitLogOff, "commitPipeReady"},
    {quantapPipeCommitLogOnEgress, "commitPipeReadyOn"},
    {quantapPipeCommitLogOnRebuild, "commitPipeReadyOn"},
});
constexpr auto kPipeModeApplyReason = std::to_array<PresentationLabelRow>({
    {quantapPipeModeApplyReasonRemoteMenuOff, "remote menu off"},
    {quantapPipeModeApplyReasonRemoteMenuOn, "remote menu on"},
    {quantapPipeModeApplyReasonDSPPreset, "DSP preset"},
    {quantapPipeModeApplyReasonClampNo24AtSource2, "clamp — no 24-bit at the source rate"},
    {quantapPipeModeApplyReasonRestoreOnFromStore, "restoreOnFromStore"},
    {quantapPipeModeApplyReasonRemoteProfileOn, "remote profile on"},
    {quantapPipeModeApplyReasonRemoteProfileOff, "remote profile off"},
});
constexpr auto kPipeCommitReenterGate = std::to_array<PresentationLabelRow>({
    {quantapPipeCommitReenterOn, "commitPipeReadyOn USB"},
});
constexpr auto kPipeReadyHandoffReenterGate = std::to_array<PresentationLabelRow>({
    {quantapPipeReadyHandoffReenterUnmute, "pipeMode Ready unmute after await"},
});

bool chromeBuf(char* buf, int32_t cap) { return buf != nullptr && cap > 0; }

} // namespace

extern "C" {

const char* quantap_pipe_ready_handoff_reenter_gate_label(int32_t reenterKind) {
    const char* text = presentationTextByCode(std::span{kPipeReadyHandoffReenterGate}, reenterKind);
    return text[0] != '\0' ? text : "pipeMode Play-0 after DAC await";
}
const char* quantap_pipe_ready_handoff_log_line(int32_t logKind) {
    return presentationTextByCode(std::span{kPipeReadyHandoffLog}, logKind);
}
const char* quantap_pipe_commit_reenter_gate_label(int32_t reenterKind) {
    const char* text = presentationTextByCode(std::span{kPipeCommitReenterGate}, reenterKind);
    return text[0] != '\0' ? text : "commitPipeReady USB";
}
const char* quantap_pipe_commit_defer_usb_log_line(void) {
    return "Design A defer pipeReadyOff USB — OS store On pending post-lock";
}

int32_t quantap_pipe_mode_hop_log_transition_format(
    const char* pipeLogName, const char* wantRaw, const char* reason, char* buf, int32_t cap) {
    if (!chromeBuf(buf, cap) || pipeLogName == nullptr || wantRaw == nullptr || reason == nullptr) return 0;
    return formatIntoCheckedSigned(
        buf, cap, "pipeMode → {} want={} reason={}", pipeLogName, wantRaw, reason);
}
int32_t quantap_pipe_mode_hop_log_ready_format(const char* reason, char* buf, int32_t cap) {
    if (!chromeBuf(buf, cap) || reason == nullptr) return 0;
    return formatIntoCheckedSigned(buf, cap, "pipeMode → mixTimesLReady reason={}", reason);
}
const char* quantap_pipe_mode_hop_log_enabled_line(int32_t wantOn) {
    return wantOn != 0 ? "vDSP Upsampling Enabled" : "vDSP Upsampling Disabled";
}
int32_t quantap_pipe_mode_exec_commit_log_format(int32_t pipeModeCode, const char* reason, char* buf, int32_t cap) {
    if (!chromeBuf(buf, cap) || reason == nullptr) return 0;
    const char* name = pipeModeCode == quantapPipeModeMixTimesLReady ? "mixTimesLReady" : "mixReady";
    return formatIntoCheckedSigned(buf, cap, "pipeMode → {} reason={}", name, reason);
}
int32_t quantap_pipe_commit_log_format(
    int32_t logKind, double stampedHz, double packHz, uint64_t jobGeneration, char* buf, int32_t cap) {
    if (!chromeBuf(buf, cap)) return 0;
    buf[0] = '\0';
    const char* prefix = presentationTextByCode(std::span{kPipeCommitLogPrefix}, logKind);
    if (prefix[0] == '\0') return 0;
    return formatIntoCheckedSigned(
        buf,
        cap,
        "{} R={:.0f} pack={:.0f} gen={}",
        prefix,
        stampedHz,
        packHz,
        static_cast<unsigned long long>(jobGeneration));
}
const char* quantap_pipe_mode_apply_reason_line(int32_t reasonKind) {
    return presentationTextByCode(std::span{kPipeModeApplyReason}, reasonKind);
}

} // extern "C"

int32_t quantap_capture_tcc_decide(int32_t permission, int32_t requestInFlight, int32_t allowPrompt) {
    switch (permission) {
    case quantapCaptureRecordGranted:
        return quantapCaptureTCCProceed;
    case quantapCaptureRecordDenied:
        return quantapCaptureTCCDenied;
    case quantapCaptureRecordUndetermined:
        if (requestInFlight != 0) {
            return quantapCaptureTCCWaitInFlight;
        }
        return allowPrompt != 0 ? quantapCaptureTCCPrompt : quantapCaptureTCCSkipPrompt;
    default:
        return quantapCaptureTCCDenied;
    }
}

using namespace host_post_lock_detail;

extern "C" {

int32_t quantap_host_post_lock_wait_dac_ready(void* session, const QuantapHostPostLockPipe* pipe) {
    if (!hostPostLockReady() || session == nullptr || pipe == nullptr) return 0;
    return hostPostLockWaitDAC(session, pipe, nullptr);
}

void quantap_host_post_lock_cancel_set(int on) {
    gPostLockCancel.store(on != 0 ? 1 : 0, std::memory_order_release);
    if (on != 0) cancelWake().signal();
}

void quantap_host_post_lock_hold(uint64_t ns) {
#if QUANTAP_TEST_HOOKS
    if (void (*sleepFn)(uint64_t) = gTestSleep.load(std::memory_order_acquire)) {
        sleepFn(ns);
        return;
    }
#endif
    sleepSlice(ns);
}

int quantap_host_post_lock_cancel_get(void) {
    return gPostLockCancel.load(std::memory_order_acquire);
}

void quantap_host_post_lock_register(const QuantapHostPostLock* callbacks) {
    quantap::support::UnfairLockGuard lock(gPostLockMu);
    if (callbacks == nullptr) {
        gReady = 0;
        std::memset(&gTable, 0, sizeof(gTable));
        return;
    }
    gTable = *callbacks;
    gReady = 1;
}

void quantap_host_post_lock_set_sleep(void (*sleepNs)(uint64_t ns)) {
#if QUANTAP_TEST_HOOKS
    gTestSleep.store(sleepNs, std::memory_order_release);
#else
    (void)sleepNs;
#endif
}

void quantap_host_post_lock_publish_mode(int32_t localDACMode, int32_t monitorLive) {
    gPostLockLocalDACMode.store(localDACMode != 0 ? 1 : 0, std::memory_order_release);
    gPostLockMonitorLive.store(monitorLive != 0 ? 1 : 0, std::memory_order_release);
}

void quantap_host_post_lock_sense_dac(
    void* session,
    const QuantapHostPostLockPipe* pipe,
    QuantapHostPostLockDACSense* out) {
    if (out == nullptr) return;
    std::memset(out, 0, sizeof(*out));
    const QuantapHostPostLock* cb = hostPostLockCallbacks();
    if (cb != nullptr && cb->dacSense != nullptr && session != nullptr && pipe != nullptr) {
        cb->dacSense(session, pipe, out);
        return;
    }
    QuantapSourceToSinkDACChrome chrome{};
    quantap_source_to_sink_copy_dac_chrome(&chrome);
    out->localDACMode = gPostLockLocalDACMode.load(std::memory_order_acquire);
    out->monitorLive = gPostLockMonitorLive.load(std::memory_order_acquire);
    out->localDACLive = chrome.live != 0 ? 1 : 0;
    const double wantHz = pipe != nullptr ? pipe->sampleRate : 0.0;
    out->renderingTarget =
        (chrome.live != 0 && wantHz >= quantap_pcm_min_rate() && quantap_hal_rate_matches(chrome.clientHz, wantHz) != 0)
            ? 1
            : 0;
    out->clockAtLockedRate =
        (wantHz >= quantap_pcm_min_rate() && quantap_hal_rate_matches(chrome.physicalHz, wantHz) != 0) ? 1 : 0;
    out->idle = chrome.halBusy == 0 ? 1 : 0;
}

} // extern "C"

namespace {

void wipePlayPath(const QuantapPipeMuteSwitchSession* facts) {
    QuantapPlayPathWipe wipe{};
    wipe.fanout = static_cast<QuantapFanout*>(facts->fanout);
    wipe.packRing = static_cast<QuantapPCMRing*>(facts->packRing);
    wipe.httpRing = static_cast<QuantapPCMRing*>(facts->httpRing);
    wipe.rendererRing = static_cast<QuantapPCMRing*>(facts->rendererRing);
    quantap_source_to_sink_wipe_play_path(&wipe, "mute-switch wipe");
}

} // namespace

static std::atomic<int32_t> gMuteKind{0};
static std::atomic<int32_t> gMuteIsStreaming{0};

int32_t quantap_pipe_mute_switch_kind(void) {
    return gMuteKind.load(std::memory_order_acquire);
}

int32_t quantap_pipe_mute_switch_is_streaming(void) {
    return gMuteIsStreaming.load(std::memory_order_acquire);
}

void quantap_pipe_mute_switch_flow(void* ctx) {
    if (ctx == nullptr) {
        return;
    }
    const HostFlowScope hostFlow(ctx);
    gMuteKind.store(0, std::memory_order_release);
    QuantapPipeMuteSwitchSession facts = {};
    quantap_host_sample(ctx, quantapHostSampleMuteSwitch, &facts);
    gMuteIsStreaming.store(facts.isStreaming != 0 ? 1 : 0, std::memory_order_release);
    if (facts.dacEngaged == 0) {
        gMuteKind.store(quantapPipeMuteSwitchHostHoldSilent, std::memory_order_release);
        return;
    }
    if (facts.isStreaming != 0) {
        if (facts.fadeThenWipe != 0) {
            gMuteKind.store(quantapPipeMuteSwitchHostFadeThenWipe, std::memory_order_release);
            wipePlayPath(&facts);
        } else {
            gMuteKind.store(quantapPipeMuteSwitchHostHoldSilent, std::memory_order_release);
        }
        return;
    }
    if (facts.digitallySilent == 0) {
        gMuteKind.store(quantapPipeMuteSwitchHostFadeOutThenHold, std::memory_order_release);
        return;
    }
    gMuteKind.store(quantapPipeMuteSwitchHostHoldSilent, std::memory_order_release);
}
