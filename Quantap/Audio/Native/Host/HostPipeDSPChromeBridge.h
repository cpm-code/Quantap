#pragma once

#include <stdint.h>

#include "AudioDeadlinePolicy.h"
#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

#if defined(__cplusplus) || !defined(__OBJC__)
const char* quantap_dsp_endpoint_reconcile_log_line(int32_t logKind);
#endif
const char* quantap_pipe_mode_exec_source_volume_gate_label(void);

#if defined(__cplusplus) || !defined(__OBJC__)
int32_t quantap_dsp_multiplier_log_format(
    int32_t logKind,
    int32_t liveMultiplier,
    int32_t maxRendererRate,
    char* buf,
    int32_t cap);

int32_t quantap_dsp_tap_clock_adopt_log_format(
    const char* rateLabel,
    int32_t multiplier,
    char* buf,
    int32_t cap);

const char* quantap_dsp_output_bits_card_hop_label(void);

int32_t quantap_dsp_output_bits_log_format(
    const char* hop,
    const char* label,
    char* buf,
    int32_t cap);

int32_t quantap_dsp_output_bits_pick_label(int32_t isFollow, int32_t liveBits, char* buf, int32_t cap);

int32_t quantap_dsp_output_bits_rebuild_reason(
    const char* hop,
    int32_t isFollow,
    int32_t liveBits,
    char* buf,
    int32_t cap);

int32_t quantap_dsp_engine_control_ceiling_log_format(
    const char* pickerLabel,
    char* buf,
    int32_t cap);

int32_t quantap_dsp_engine_control_chain_armed_log_format(
    const char* musicLabel,
    const char* coreLabel,
    const char* dacSummary,
    char* buf,
    int32_t cap);

int32_t quantap_dsp_user_config_preset_log_format(const char* name, char* buf, int32_t cap);

int32_t quantap_dsp_clamp_off_log_format(const char* suffix, char* buf, int32_t cap);
#endif

const char* quantap_dsp_enable_block_reason_line(int32_t blockCode);

int32_t quantap_dsp_enable_block_reason_format(
    int32_t pointless,
    int32_t capsUnresolved,
    char* buf,
    int32_t cap);

const char* quantap_dsp_engine_control_waiting_music_tap_line(void);

int32_t quantap_dsp_user_config_saved_log_format(const char* name, char* buf, int32_t cap);

int32_t quantap_dsp_user_config_deleted_log_format(const char* name, char* buf, int32_t cap);

#if defined(__cplusplus) || !defined(__OBJC__)
int32_t quantap_source_to_sink_reconcile_skip_log_format(
    int32_t storedMode,
    int32_t preview,
    char* buf,
    int32_t cap);

const char* quantap_source_to_sink_reconcile_skip_log_site(void);
#endif

typedef struct QuantapDSPEnableGateSampleIn {
    int32_t pointless;
    int32_t capsUnresolved;
} QuantapDSPEnableGateSampleIn;

typedef struct QuantapDSPEnableGateSampleOut {
    int32_t blocked;
    int32_t mayEnable;
    int32_t blockCode;
} QuantapDSPEnableGateSampleOut;

void quantap_dsp_enable_gate_sample_fill(
    const QuantapDSPEnableGateSampleIn* _Nonnull in,
    QuantapDSPEnableGateSampleOut* _Nonnull out);

#if defined(__cplusplus) || !defined(__OBJC__)
int32_t quantap_dsp_parameter_log_format(
    int32_t kind,
    int32_t taps,
    int32_t flagOn,
    const char* label,
    char* buf,
    int32_t cap);

int32_t quantap_packed_pipe_rebuild_log_format(
    const char* reason,
    const char* shortLabel,
    char* buf,
    int32_t cap);

int32_t quantap_packed_pipe_rebuild_mix_live_log_format(
    const char* reason,
    const char* shortLabel,
    char* buf,
    int32_t cap);

int32_t quantap_pipe_commit_defer_usb_log_format(
    const char* base,
    int32_t rateHz,
    uint64_t jobGeneration,
    char* buf,
    int32_t cap);

const char* quantap_pipe_ready_handoff_reenter_gate_label(int32_t reenterKind);
const char* quantap_pipe_ready_handoff_log_line(int32_t logKind);
const char* quantap_pipe_commit_reenter_gate_label(int32_t reenterKind);
#endif
enum {
    quantapReadyOutputChromeGateMarkReady = 1,
    quantapReadyOutputChromeGateOpen = 2
};
enum {
    quantapReadyOutputChromeLogHuntHold = 1,
    quantapReadyOutputChromeLogPipeClock = 2,
    quantapReadyOutputChromeLogPipeHold = 3,
    quantapReadyOutputChromeLogFormat = 4,
    quantapReadyOutputChromeLogAbort = 5
};
#if defined(__cplusplus) || !defined(__OBJC__)
const char* quantap_pipe_commit_defer_usb_log_line(void);
int32_t quantap_pipe_commit_log_format(
    int32_t logKind,
    double stampedHz,
    double packHz,
    uint64_t jobGeneration,
    char* buf,
    int32_t cap);
int32_t quantap_pipe_mode_hop_log_transition_format(
    const char* pipeLogName,
    const char* wantRaw,
    const char* reason,
    char* buf,
    int32_t cap);
int32_t quantap_pipe_mode_hop_log_ready_format(const char* reason, char* buf, int32_t cap);
const char* quantap_pipe_mode_hop_log_enabled_line(int32_t wantOn);
int32_t quantap_pipe_mode_exec_commit_log_format(
    int32_t pipeModeCode,
    const char* reason,
    char* buf,
    int32_t cap);
#endif
enum {
    quantapPipeModeApplyReasonRemoteMenuOff = 1,
    quantapPipeModeApplyReasonRemoteMenuOn = 2,
    quantapPipeModeApplyReasonDSPPreset = 3,
    quantapPipeModeApplyReasonClampNo24AtSource2 = 4,
    quantapPipeModeApplyReasonRestoreOnFromStore = 5,
    quantapPipeModeApplyReasonRemoteProfileOn = 6,
    quantapPipeModeApplyReasonRemoteProfileOff = 7
};
const char* quantap_pipe_mode_apply_reason_line(int32_t reasonKind);

/// `CaptureRecordPermission` CaseIterable order.
enum {
    quantapCaptureRecordGranted = 0,
    quantapCaptureRecordDenied = 1,
    quantapCaptureRecordUndetermined = 2
};

enum {
    quantapCaptureTCCProceed = 0,
    quantapCaptureTCCDenied = 1,
    quantapCaptureTCCWaitInFlight = 2,
    quantapCaptureTCCPrompt = 3,
    quantapCaptureTCCSkipPrompt = 4
};

int32_t quantap_capture_tcc_decide(int32_t permission, int32_t requestInFlight, int32_t allowPrompt);

QUANTAP_C_BRIDGE_END
