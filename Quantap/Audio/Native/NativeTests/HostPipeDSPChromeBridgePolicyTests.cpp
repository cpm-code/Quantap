#include "HostPipeDSPChromeBridge.h"
#include "AudioDeadlinePolicy.h"
#include "DSPPrepareCommitSession.h"
#include "DSPParameterSession.h"
#include "DSPMultiplierSession.h"
#include "DSPEndpointReconcileSession.h"
#include "NativeTestAssert.hpp"

#include <cstring>
#include "PipeCommitSession.h"
#include "PipeModeBridge.h"
#include "PipeReadyHandoffSession.h"
#include <array>

namespace sub_HostPipeFlowChromeBridgePolicyTests {
namespace sub_CaptureTCCBridgePolicyTests {
namespace {

struct DecideRow {
    int32_t permission;
    int32_t inFlight;
    int32_t allowPrompt;
    int32_t expect;
};

constexpr std::array kDecideRows{
    DecideRow{quantapCaptureRecordGranted, 0, 0, quantapCaptureTCCProceed},
    DecideRow{quantapCaptureRecordGranted, 1, 0, quantapCaptureTCCProceed},
    DecideRow{quantapCaptureRecordDenied, 0, 1, quantapCaptureTCCDenied},
    DecideRow{quantapCaptureRecordUndetermined, 1, 1, quantapCaptureTCCWaitInFlight},
    DecideRow{quantapCaptureRecordUndetermined, 0, 1, quantapCaptureTCCPrompt},
    DecideRow{quantapCaptureRecordUndetermined, 0, 0, quantapCaptureTCCSkipPrompt},
};

void testDecideEveryBranch() {
    for (const auto& row : kDecideRows) {
        const int32_t got = quantap_capture_tcc_decide(row.permission, row.inFlight, row.allowPrompt);
        QUANTAP_NATIVE_EXPECT_EQ(got, row.expect);
    }
}

} // namespace

int runCaptureTCCBridgePolicyTests() {
    const int start = quantap::native_test::failureCount();
    testDecideEveryBranch();
    return quantap::native_test::failureCount() - start;
}
} // namespace sub_CaptureTCCBridgePolicyTests

namespace {

void testPipeReadyHandoffChrome() {
    QUANTAP_NATIVE_EXPECT(
        std::strcmp(
            quantap_pipe_ready_handoff_reenter_gate_label(quantapPipeReadyHandoffReenterUnmute),
            "pipeMode Ready unmute after await") == 0);
    QUANTAP_NATIVE_EXPECT(
        std::strlen(quantap_pipe_ready_handoff_log_line(quantapPipeReadyHandoffLogDeferred)) > 0);
    QUANTAP_NATIVE_EXPECT(quantap_pipe_ready_handoff_log_line(0)[0] == '\0');
}

void testPipeCommitLabels() {
    QUANTAP_NATIVE_EXPECT(
        std::strcmp(quantap_pipe_commit_reenter_gate_label(quantapPipeCommitReenterOn), "commitPipeReadyOn USB") == 0);
}

void testPipeModeApplyReasonTokens() {
    QUANTAP_NATIVE_EXPECT(
        std::strcmp(
            quantap_pipe_mode_apply_reason_line(quantapPipeModeApplyReasonClampNo24AtSource2),
            "clamp — no 24-bit at the source rate") == 0);
    QUANTAP_NATIVE_EXPECT(
        std::strcmp(
            quantap_pipe_mode_apply_reason_line(quantapPipeModeApplyReasonRestoreOnFromStore),
            "restoreOnFromStore") == 0);
    QUANTAP_NATIVE_EXPECT(quantap_pipe_mode_apply_reason_line(0)[0] == '\0');
}

void testPipeModeHopAndExecChrome() {
    char buf[128];
    QUANTAP_NATIVE_EXPECT(
        quantap_pipe_mode_hop_log_transition_format(
            "mixReady", "On", "test", buf, static_cast<int32_t>(sizeof(buf))) != 0);
    QUANTAP_NATIVE_EXPECT(std::strstr(buf, "want=On") != nullptr);
    QUANTAP_NATIVE_EXPECT(
        quantap_pipe_mode_hop_log_ready_format("hunt", buf, static_cast<int32_t>(sizeof(buf))) != 0);
    QUANTAP_NATIVE_EXPECT(
        std::strcmp(quantap_pipe_mode_hop_log_enabled_line(1), "vDSP Upsampling Enabled") == 0);
    QUANTAP_NATIVE_EXPECT(
        quantap_pipe_mode_exec_commit_log_format(
            quantapPipeModeMixTimesLReady, "commit", buf, static_cast<int32_t>(sizeof(buf))) != 0);
    QUANTAP_NATIVE_EXPECT(std::strstr(buf, "mixTimesLReady") != nullptr);
}

} // namespace

static int runHostPipeFlowChromeBridgePolicyTestsBase() {
    const int start = quantap::native_test::failureCount();
    testPipeReadyHandoffChrome();
    testPipeCommitLabels();
    testPipeModeApplyReasonTokens();
    testPipeModeHopAndExecChrome();
    return quantap::native_test::failureCount() - start;
}

int runHostPipeFlowChromeBridgePolicyTests() {
    if (runHostPipeFlowChromeBridgePolicyTestsBase() != 0) return 1;
    if (sub_CaptureTCCBridgePolicyTests::runCaptureTCCBridgePolicyTests() != 0) return 1;
    return 0;
}
} // namespace sub_HostPipeFlowChromeBridgePolicyTests

namespace {

void testDSPEnableGateSampleFill() {
    QuantapDSPEnableGateSampleIn in{};
    QuantapDSPEnableGateSampleOut out{};
    in.pointless = 1;
    in.capsUnresolved = 0;
    quantap_dsp_enable_gate_sample_fill(&in, &out);
    QUANTAP_NATIVE_EXPECT_EQ(out.blocked, 1);
    QUANTAP_NATIVE_EXPECT_EQ(out.blockCode, 0);
    in.pointless = 0;
    quantap_dsp_enable_gate_sample_fill(&in, &out);
    QUANTAP_NATIVE_EXPECT_EQ(out.blocked, 0);
    QUANTAP_NATIVE_EXPECT_EQ(out.mayEnable, 1);
}

void testDSPEnableAndUserConfigChrome() {
    QUANTAP_NATIVE_EXPECT(
        std::strcmp(quantap_dsp_enable_block_reason_line(0), "Needs 24-bit at the source rate.") == 0);
    char buf[96];
    QUANTAP_NATIVE_EXPECT(
        quantap_dsp_enable_block_reason_format(1, 0, buf, static_cast<int32_t>(sizeof(buf))) != 0);
    QUANTAP_NATIVE_EXPECT(
        quantap_dsp_user_config_saved_log_format("Live", buf, static_cast<int32_t>(sizeof(buf))) != 0);
    QUANTAP_NATIVE_EXPECT(
        quantap_source_to_sink_reconcile_skip_log_format(3, 1, buf, static_cast<int32_t>(sizeof(buf))) != 0);
    QUANTAP_NATIVE_EXPECT(
        std::strcmp(quantap_source_to_sink_reconcile_skip_log_site(), "reconcile-skip") == 0);
}

void testDSPEndpointAndStoredOSChrome() {
    QUANTAP_NATIVE_EXPECT(
        std::strlen(quantap_dsp_endpoint_reconcile_log_line(quantapDSPEndpointReconcileLogHeal)) > 0);
}

void testDSPOutputBitsPickAndRebuild() {
    QUANTAP_NATIVE_EXPECT(
        std::strcmp(quantap_dsp_output_bits_card_hop_label(), "Handoff") == 0);
    char buf[96];
    QUANTAP_NATIVE_EXPECT(
        quantap_dsp_output_bits_pick_label(1, 24, buf, static_cast<int32_t>(sizeof(buf))) != 0);
    QUANTAP_NATIVE_EXPECT(std::strstr(buf, "Auto") != nullptr);
    QUANTAP_NATIVE_EXPECT(quantap_dsp_output_bits_rebuild_reason("Emit", 0, 16, buf, static_cast<int32_t>(sizeof(buf))) != 0);
}

void testDSPMultiplierAndTapClockLogs() {
    char buf[128];
    QUANTAP_NATIVE_EXPECT(
        quantap_dsp_multiplier_log_format(
            quantapDSPMultiplierLogAuto, 4, 192000, buf, static_cast<int32_t>(sizeof(buf))) != 0);
    QUANTAP_NATIVE_EXPECT(
        quantap_dsp_tap_clock_adopt_log_format("48 kHz", 2, buf, static_cast<int32_t>(sizeof(buf))) != 0);
}

void testPackedPipeAndCommitDeferLogs() {
    char buf[160];
    QUANTAP_NATIVE_EXPECT(
        quantap_packed_pipe_rebuild_log_format("hop", "44.1k", buf, static_cast<int32_t>(sizeof(buf))) != 0);
    QUANTAP_NATIVE_EXPECT(
        quantap_pipe_commit_defer_usb_log_format(
            "defer", kPCMRate44100, 9, buf, static_cast<int32_t>(sizeof(buf))) != 0);
}

void testDSPPrepareAbortLogs() {
    char buf[96];
    QUANTAP_NATIVE_EXPECT(
        quantap_dsp_prepare_commit_off_abort_log_format(3, 4, 0, buf, static_cast<int32_t>(sizeof(buf))) != 0);
    QUANTAP_NATIVE_EXPECT(
        quantap_dsp_prepare_commit_restore_after_abort_log_format(7, buf, static_cast<int32_t>(sizeof(buf))) != 0);
}

void testAlwaysBitLogLines() {
    char buf[280];
    QUANTAP_NATIVE_EXPECT(quantap_always24_log_format(1, 0, buf, static_cast<int32_t>(sizeof(buf))) != 0);
    QUANTAP_NATIVE_EXPECT(quantap_always32_log_format(0, 1, buf, static_cast<int32_t>(sizeof(buf))) != 0);
}

void testDSPParameterLogFormats() {
    char buf[160];
    QUANTAP_NATIVE_EXPECT(
        quantap_dsp_parameter_log_format(
            quantapDSPParameterKindFilterLength, 128, 0, nullptr, buf, static_cast<int32_t>(sizeof(buf))) != 0);
    QUANTAP_NATIVE_EXPECT(
        quantap_dsp_parameter_log_format(
            quantapDSPParameterKindAllowImaging, 0, 1, nullptr, buf, static_cast<int32_t>(sizeof(buf))) != 0);
    QUANTAP_NATIVE_EXPECT(
        quantap_dsp_parameter_log_format(
            quantapDSPParameterKindPassband, 0, 0, "44.1 kHz", buf, static_cast<int32_t>(sizeof(buf))) != 0);
    QUANTAP_NATIVE_EXPECT(quantap_dsp_parameter_log_format(99, 0, 0, "", buf, static_cast<int32_t>(sizeof(buf))) == 0);
}

void testDSPEngineControlChainArmedLog() {
    char buf[192];
    QUANTAP_NATIVE_EXPECT(
        quantap_dsp_engine_control_chain_armed_log_format(
            "44.1k/24", "88.2k/24", "32-bit", buf, static_cast<int32_t>(sizeof(buf))) != 0);
    QUANTAP_NATIVE_EXPECT(std::strstr(buf, "Chain armed Music") != nullptr);
}

} // namespace

int runHostPipeDSPChromeBridgePolicyTestsBase() {
    const int start = quantap::native_test::failureCount();
    testDSPEnableGateSampleFill();
    testDSPEnableAndUserConfigChrome();
    testDSPEndpointAndStoredOSChrome();
    testDSPOutputBitsPickAndRebuild();
    testDSPMultiplierAndTapClockLogs();
    testPackedPipeAndCommitDeferLogs();
    testDSPPrepareAbortLogs();
    testAlwaysBitLogLines();
    testDSPParameterLogFormats();
    testDSPEngineControlChainArmedLog();
    return quantap::native_test::failureCount() - start;
}

QUANTAP_NATIVE_TEST(HostPipeDSPChromeBridgePolicyTests) {
    if (runHostPipeDSPChromeBridgePolicyTestsBase() != 0) return 1;
    if (sub_HostPipeFlowChromeBridgePolicyTests::runHostPipeFlowChromeBridgePolicyTests() != 0) return 1;
    return 0;
}
