#include "AudioTimingBridge.h"
#include "Control.h"
#include "DACCardBridge.h"
#include "DSPPolicyBridge.h"
#include "FileDecoderBridge.h"
#include "FixedText.hpp"
#include "GridHuntOrderPresetBridge.h"
#include "HTTPServeBridge.h"
#include "HTTPStreamMath.h"
#include "HostPipeDSPChromeBridge.h"
#include "NativeTestAssert.hpp"
#include "OutputPolicyBridge.h"
#include "PipeModeBridge.h"
#include "SilenceKindBridge.h"
#include "SpectrumPolicyBridge.h"
#include "UPnPBridge.h"

#include <climits>
#include <cmath>
#include <cstdint>
#include <limits>

namespace {

constexpr int kBadCaps[] = {0, -1, INT_MIN};
constexpr double kBadFloats[] = {
    std::numeric_limits<double>::quiet_NaN(),
    std::numeric_limits<double>::infinity(),
    -std::numeric_limits<double>::infinity(),
    0.0,
    -0.0,
};

void fuzzSupportBridges() {
    char buf[32] = {};
    for (int cap : kBadCaps) {
        const FixedTextResult rNull = formatIntoSigned(nullptr, cap, "v={}", 7);
        QUANTAP_NATIVE_EXPECT_EQ(rNull.characters, std::size_t{0});
        QUANTAP_NATIVE_EXPECT(!rNull.truncated);
        const FixedTextResult rBuf = formatIntoSigned(buf, cap, "v={}", 7);
        QUANTAP_NATIVE_EXPECT_EQ(rBuf.characters, std::size_t{0});
        QUANTAP_NATIVE_EXPECT(!rBuf.truncated);
        QUANTAP_NATIVE_EXPECT_EQ(formatIntoCheckedSigned(nullptr, cap, "v={}", 7), 0);
        QUANTAP_NATIVE_EXPECT_EQ(formatIntoCheckedSigned(buf, cap, "v={}", 7), 0);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_timing_copy_text(nullptr, cap), 0);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_timing_copy_text(buf, cap), 0);
    }

    char small[4] = {};
    const FixedTextResult trunc = formatIntoSigned(small, 4, "abcdef");
    QUANTAP_NATIVE_EXPECT(trunc.truncated);
    QUANTAP_NATIVE_EXPECT_EQ(small[3], '\0');
    QUANTAP_NATIVE_EXPECT_EQ(formatIntoCheckedSigned(small, 4, "abcdef"), 0);
    QUANTAP_NATIVE_EXPECT_EQ(formatIntoCheckedSigned(buf, 32, "ok={}", 42), 1);

    quantap_timing_copy_health(nullptr);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_timing_copy_grid(nullptr), 0);
    QUANTAP_NATIVE_EXPECT(quantap_timing_stage_help(nullptr) != nullptr);
    QUANTAP_NATIVE_EXPECT(quantap_timing_grid_cell(nullptr, -1, -1) != nullptr);
}

void fuzzNetworkBridges() {
    char text[64] = {};
    uint8_t bytes[64] = {};
    for (int cap : kBadCaps) {
        QUANTAP_NATIVE_EXPECT_EQ(
            quantap_wav_header_write(nullptr, cap, 2, 48000, 4, 16, 0), 0);
        QUANTAP_NATIVE_EXPECT_EQ(
            quantap_wav_header_write(bytes, cap, 2, 48000, 4, 16, 0), 0);
        QUANTAP_NATIVE_EXPECT_EQ(
            quantap_wav_header_write_ieee_float(nullptr, cap, 2, 48000, 8, 32, 1), 0);
        QUANTAP_NATIVE_EXPECT_EQ(
            quantap_wav_header_write_ieee_float(bytes, cap, 2, 48000, 8, 32, 1), 0);
        QUANTAP_NATIVE_EXPECT_EQ(
            quantap_http_serve_header_write(nullptr, cap, 200, "OK", "text/plain", 0, 1, nullptr), -1);
        QUANTAP_NATIVE_EXPECT_EQ(
            quantap_http_serve_header_write(text, cap, 200, "OK", "text/plain", 0, 1, nullptr), -1);
        QUANTAP_NATIVE_EXPECT_EQ(
            quantap_http_serve_stream_prelude_write(nullptr, cap, "audio/wav"), -1);
        QUANTAP_NATIVE_EXPECT_EQ(
            quantap_http_serve_stream_prelude_write(text, cap, "audio/wav"), -1);
        QUANTAP_NATIVE_EXPECT_EQ(
            quantap_http_serve_stream_prelude_write_chunked(nullptr, cap, "audio/wav"), -1);
        QUANTAP_NATIVE_EXPECT_EQ(
            quantap_http_serve_stream_prelude_write_chunked(text, cap, "audio/wav"), -1);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_http_chunk_header_write(nullptr, cap, 16), -1);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_http_chunk_header_write(text, cap, 16), -1);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_pcmhttp_server_url(nullptr, nullptr, 0, nullptr, cap), -1);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_pcmhttp_server_url(nullptr, "127.0.0.1", 1, text, cap), -1);
        (void)quantap_http_stream_body_stream_path(quantapHTTPStreamBodyWAV, nullptr, cap);
        (void)quantap_http_stream_body_content_type(quantapHTTPStreamBodyLPCM, nullptr, nullptr, cap);
        (void)quantap_http_stream_body_protocol_info(quantapHTTPStreamBodyLPCM, nullptr, nullptr, cap);
        (void)quantap_http_stream_body_didl_lite(
            quantapHTTPStreamBodyWAV, nullptr, nullptr, nullptr, nullptr, nullptr, cap);
        (void)quantap_ssdp_target_parse(nullptr, nullptr, cap);
        (void)quantap_ssdp_target_parse("ssdp:all", text, cap);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_upnp_xml_escape(nullptr, cap, nullptr, cap), 0);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_upnp_xml_unescape(nullptr, cap, nullptr, cap), 0);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_upnp_xml_element(nullptr, cap, nullptr, nullptr, cap), -1);
        (void)quantap_upnp_xml_soap_response(nullptr, nullptr, nullptr, nullptr, cap);
        (void)quantap_upnp_xml_soap_fault(quantapUPnPErrorInvalidAction, nullptr, cap);
    }

    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_http_serve_header_write(text, 64, 200, "OK", "text/plain", -1, 0, nullptr), -1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_chunk_header_write(text, 64, -1), -1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_upnp_soap_body_is_fault(nullptr, -1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_upnp_soap_fault_error_code(nullptr, -1), 0);
    (void)quantap_dmr_instance_id_error(nullptr, -1);
    (void)quantap_dmr_connection_id_error(nullptr, -1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_pull_content_type_allows_audio(nullptr), 1);

    int bps = 0;
    double rate = 0.0;
    int ch = 0;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_lpcm_content_type_parse(nullptr, &bps, &rate, &ch), 0);

    int consumed = -1;
    int hasFmt = -1;
    int wavCh = -1;
    uint32_t wavRate = 0;
    int depth = -1;
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_wav_consume_header(nullptr, -1, &consumed, &hasFmt, &wavCh, &wavRate, &depth), 0);

    for (double x : kBadFloats) {
        (void)quantap_http_pace_allowed_bytes(x, x, 0, x);
    }
}

void fuzzHALBridges() {
    char buf[64] = {};
    QuantapUSBAudioInterface row{};
    int outClass = -1;
    int outSync = -1;
    quantap_usb_audio_inspect(nullptr, -1, &outClass, &outSync);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_config_parse(nullptr, -1, &row, 1), 0);
    for (int cap : kBadCaps) {
        QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_config_parse(nullptr, 16, &row, cap), 0);
        QuantapDACCardHistory hist{};
        quantap_dac_card_history_spark(&hist, buf, cap);
        quantap_dac_card_history_spark(nullptr, nullptr, cap);
        quantap_remote_http_idle_chrome(quantapRemoteHTTPIdleRateNotAdvertised, nullptr, nullptr, cap);
        quantap_remote_http_idle_chrome(quantapRemoteHTTPIdleRateNotAdvertised, "24/96", buf, cap);
        quantap_chain_depth_story_line(quantapChainDepthAlways24, nullptr, cap);
        quantap_chain_depth_story_line(quantapChainDepthAlways24, buf, cap);
        quantap_chain_depth_story_help(quantapChainDepthAlways24, nullptr, nullptr, cap);
        quantap_chain_depth_story_help(quantapChainDepthAlways24, "detail", buf, cap);
    }

    QuantapDACCardHistory hist{};
    quantap_dac_card_history_clear(&hist);
    for (double x : kBadFloats) {
        (void)quantap_dac_card_drift_ppm(x, x);
        quantap_dac_card_history_push(&hist, x);
        QuantapDACCardLines lines{};
        quantap_dac_card_format(
            quantapUSBAudioClass2, quantapUSBAudioSyncAsynchronous, 1, x, x, 1, x, x, &hist, &lines);
        QuantapEgressHonestyPlan plan{};
        quantap_egress_honesty_plan(1, x, 1, x, 0, x, x, &plan);
    }
    double outMin = 0.0;
    double outMax = 0.0;
    quantap_dac_card_history_range(&hist, &outMin, &outMax);
    quantap_output_mode_presentation(-1, nullptr);
    quantap_local_monitor_mode_presentation(-1, nullptr);
    (void)quantap_output_mode_parse(nullptr);
    (void)quantap_local_monitor_mode_parse(nullptr);
}

void fuzzGridBridges() {
    char buf[64] = {};
    double rates[8] = {};
    for (int cap : kBadCaps) {
        quantap_grid_hunt_order_preset_title(quantapGridHuntOrderProduction, nullptr, cap);
        quantap_grid_hunt_order_preset_title(quantapGridHuntOrderProduction, buf, cap);
        quantap_grid_hunt_order_preset_help(quantapGridHuntOrderProduction, nullptr, cap);
        quantap_grid_hunt_order_preset_help(quantapGridHuntOrderProduction, buf, cap);
        QUANTAP_NATIVE_EXPECT_EQ(
            quantap_grid_hunt_order_preset_rates(quantapGridHuntOrderProduction, nullptr, cap), 0);
        QUANTAP_NATIVE_EXPECT_EQ(
            quantap_grid_hunt_order_preset_rates(quantapGridHuntOrderProduction, rates, cap), 0);
    }
    for (double x : kBadFloats) {
        double snapped = 0.0;
        int32_t key = 0;
        (void)quantap_mix_hop_snapped_hz(x, &snapped);
        (void)quantap_mix_hop_rate_key(x, &key);
        (void)quantap_mix_hop_target_word(x);
    }
}

void fuzzHostBridges() {
    char buf[64] = {};
    for (int cap : kBadCaps) {
        QUANTAP_NATIVE_EXPECT_EQ(
            quantap_pipe_mode_hop_log_transition_format(nullptr, nullptr, nullptr, nullptr, cap), 0);
        QUANTAP_NATIVE_EXPECT_EQ(
            quantap_pipe_mode_hop_log_transition_format("a", "b", "c", buf, cap), 0);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_pipe_mode_hop_log_ready_format(nullptr, nullptr, cap), 0);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_pipe_mode_hop_log_ready_format("r", buf, cap), 0);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_pipe_mode_exec_commit_log_format(0, nullptr, nullptr, cap), 0);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_pipe_mode_exec_commit_log_format(0, "r", buf, cap), 0);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_pipe_commit_log_format(0, 48000.0, 48000.0, 1, nullptr, cap), 0);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_pipe_commit_log_format(0, 48000.0, 48000.0, 1, buf, cap), 0);
    }
    for (double x : kBadFloats) {
        (void)quantap_pipe_mode_egress_rate(x, 2, 1);
        (void)quantap_pipe_mode_rates_match(x, x);
        (void)quantap_pipe_mode_all_match(x, x, x, x);
        (void)quantap_pipe_mode_is_dsp_rate_hop(x, x, x, x);
        (void)quantap_pipe_ready_dac_fail_leaves_live(1, 1, x, x);
    }
}

void fuzzDSPBridges() {
    int out[8] = {-99};
    for (int cap : kBadCaps) {
        QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_allowed_convolves(0, nullptr, cap), 3);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_allowed_convolves(0, out, cap), 3);
        QUANTAP_NATIVE_EXPECT_EQ(out[0], -99);
    }
    for (double x : kBadFloats) {
        (void)quantap_dsp_pointless(0, 0, 0, 0, x, nullptr, -1, nullptr, -1, nullptr, nullptr, -1, nullptr, -1);
    }
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_accepts24_any(0, 0, nullptr, -1, nullptr, -1), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_accepts24_any(0, 0, nullptr, 1, nullptr, 0), 0);
    QuantapDSPRenderMode mode{};
    quantap_dsp_render_mode(-1, -1, -1, &mode);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_opra_kind(nullptr), -1);
}

void fuzzControlBridges() {
    quantap_control_stop(nullptr);
    quantap_control_destroy(nullptr);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_control_post(nullptr, nullptr), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_control_post_session_execution_step(nullptr, nullptr, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_control_post_run_detached(nullptr, nullptr, nullptr), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_control_post_wait(nullptr, nullptr, nullptr, nullptr, 0, 0, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_control_cancel_wait(nullptr, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_control_signal_wait(nullptr, 0), 0);
    QuantapControlCompletion comp{};
    QUANTAP_NATIVE_EXPECT_EQ(quantap_control_take_completion(nullptr, &comp), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_control_pump(nullptr, 0), 0u);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_control_advance(nullptr, 0), 0);
    QuantapControlSnapshot snap{};
    quantap_control_read_snapshot(nullptr, &snap);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_control_post_session(nullptr, nullptr), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_control_is_loop_thread(nullptr), 0);
}

void fuzzSourceToSinkBridges() {
    char label[64] = {};
    char help[64] = {};
    for (int cap : kBadCaps) {
        (void)quantap_silence_label(quantapSilenceKindMuted, quantapSilenceSubNone, nullptr, cap);
        (void)quantap_silence_label(quantapSilenceKindMuted, quantapSilenceSubNone, label, cap);
        (void)quantap_silence_help(quantapSilenceKindMuted, quantapSilenceSubNone, 0, nullptr, cap);
        (void)quantap_silence_help(quantapSilenceKindMuted, quantapSilenceSubNone, 0, help, cap);
        (void)quantap_silence_presentation(0, quantapSilenceCardSource, nullptr, cap, nullptr, cap);
        (void)quantap_silence_presentation(0, quantapSilenceCardSource, label, cap, help, cap);
    }
    QuantapSilenceFacts facts{};
    QuantapSilenceBridgeState state{};
    for (double x : kBadFloats) {
        facts.parkHz = x;
        facts.egressHz = x;
        facts.tapHz = x;
        (void)quantap_silence_decide(&facts, &state, 0);
    }
    (void)quantap_silence_decide(nullptr, nullptr, 0);
}

void fuzzFileBridges() {
    QuantapAudioFileInfo info{};
    QuantapAudioFileMetadata meta{};
    QUANTAP_NATIVE_EXPECT_EQ(quantap_file_supports_path(nullptr), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_file_probe(nullptr, &info), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_file_probe(nullptr, nullptr), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_file_probe_metadata(nullptr, &info, &meta, nullptr, 0, 1), 0);
}

void fuzzSpectrumBridges() {
    for (double x : kBadFloats) {
        (void)quantap_spectrum_hold_zoh_rate(x, -1);
        const QuantapSpectrumUsagePlan plan = quantap_spectrum_usage_resolve(x);
        QUANTAP_NATIVE_EXPECT(plan.fftSize >= 0);
        (void)quantap_spectrum_usage_nearest_fft(x);
        (void)quantap_spectrum_usage_hop_frames(0, x);
        (void)quantap_spectrum_lrebin_stride_rates(x, x, -1);
    }
    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_usage_choose_nearest(nullptr, nullptr, -1), 2048);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_usage_choose_nearest(nullptr, nullptr, 0), 2048);
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(CBridgeBoundaryFuzzTests) {
    fuzzSupportBridges();
    fuzzNetworkBridges();
    fuzzHALBridges();
    fuzzGridBridges();
    fuzzHostBridges();
    fuzzDSPBridges();
    fuzzControlBridges();
    fuzzSourceToSinkBridges();
    fuzzFileBridges();
    fuzzSpectrumBridges();
}
