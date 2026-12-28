#include "HostPipeDSPChromeBridge.h"

#include "AudioDeadlinePolicy.h"
#include "DSPParameterSession.h"
#include "DSPMultiplierSession.h"
#include "DSPEndpointReconcileSession.h"
#include "FixedText.hpp"
#include "PresentationTable.hpp"
#include "PolicyTables.h"

#include <array>
#include <span>

namespace {

constexpr auto kAlways24Formats = std::to_array<const char*>({
    "Handoff follows native 16/24 — idle Stop / rate hop rebuild; same-rate streaming holds depth",
    "Always-24 — Source stays native on the int32 pipe; renderer/DAC egress widens 16 to 24 so "
    "same-rate 16/24 skips do not rebuild",
    "Handoff will follow native 16/24 when DSP is off — parked while DSP is on",
    "Always-24 stored — parked while DSP is on (DSP emits 24|32); applies when DSP is off",
});

constexpr auto kAlways32Formats = std::to_array<const char*>({
    "Handoff follows native 16/24 — idle Stop / rate hop rebuild; same-rate streaming holds depth",
    "Always-32 — Source stays native on the int32 pipe; renderer/DAC egress widens to 32 when the "
    "lowest fanout ceiling allows 32",
    "Handoff will follow native 16/24 when DSP is off — parked while DSP is on",
    "Always-32 stored — parked while DSP is on (DSP emits 24|32); applies when DSP is off",
});

constexpr auto kEndpointReconcileLog = std::to_array<PresentationLabelRow>({
    {quantapDSPEndpointReconcileLogHeal, "DSP reconcile heal UID — user/global off clears stale dspEnabled"},
    {quantapDSPEndpointReconcileLogAbort, "DSP restore aborted — user/global off"},
    {quantapDSPEndpointReconcileLogRestored, "DSP restored — endpoint allows stored enable"},
});

constexpr auto kEnableBlockReason = std::to_array<PresentationLabelRow>({
    {0, "Needs 24-bit at the source rate."},
    {1, "1× — the upsampler is bypassed. PEQ, Equal-Loudness, crossfeed and the limiter still run."},
});

int32_t alwaysBitLog(int32_t on, int32_t dspOn, std::span<const char* const, 4> formats, char* buf, int32_t cap) {
    if (buf == nullptr || cap <= 0) {
        return 0;
    }
    const std::size_t idx = (dspOn != 0 ? 2u : 0u) + (on != 0 ? 1u : 0u);
    return formatIntoChecked(buf, static_cast<size_t>(cap), "{}", formats[idx]);
}

} // namespace

extern "C" {

int32_t quantap_always24_log_format(int32_t on, int32_t dspOn, char* buf, int32_t cap) {
    return alwaysBitLog(on, dspOn, std::span{kAlways24Formats}, buf, cap);
}

int32_t quantap_always32_log_format(int32_t on, int32_t dspOn, char* buf, int32_t cap) {
    return alwaysBitLog(on, dspOn, std::span{kAlways32Formats}, buf, cap);
}

const char* quantap_dsp_endpoint_reconcile_log_line(int32_t logKind) {
    return presentationTextByCode(std::span{kEndpointReconcileLog}, logKind);
}

const char* quantap_pipe_mode_exec_source_volume_gate_label(void) {
    return "On Source-confirmed volume";
}

int32_t quantap_dsp_multiplier_log_format(
    int32_t logKind,
    int32_t liveMultiplier,
    int32_t maxRendererRate,
    char* buf,
    int32_t cap) {
    if (buf == nullptr || cap <= 0) {
        return 0;
    }
    if (logKind == quantapDSPMultiplierLogAuto) {
        return formatIntoChecked(
            buf,
            static_cast<size_t>(cap),
            "vDSP Auto-Upsample Multiplier set to {}x (pipe max: {} Hz)",
            liveMultiplier,
            maxRendererRate);
    }
    if (logKind == quantapDSPMultiplierLogManual) {
        return formatIntoChecked(
            buf,
            static_cast<size_t>(cap),
            "vDSP Manual-Upsample Multiplier clamped to {}x (pipe max: {} Hz)",
            liveMultiplier,
            maxRendererRate);
    }
    return 0;
}

int32_t quantap_dsp_tap_clock_adopt_log_format(
    const char* rateLabel,
    int32_t multiplier,
    char* buf,
    int32_t cap) {
    if (buf == nullptr || cap <= 0 || rateLabel == nullptr) {
        return 0;
    }
    return formatIntoChecked(
        buf,
        static_cast<size_t>(cap),
        "DSP Source {} L={} — packed pipe held",
        rateLabel,
        multiplier);
}

const char* quantap_dsp_output_bits_card_hop_label(void) {
    return "Handoff";
}

int32_t quantap_dsp_output_bits_log_format(
    const char* hop,
    const char* label,
    char* buf,
    int32_t cap) {
    if (buf == nullptr || cap <= 0 || hop == nullptr || label == nullptr) {
        return 0;
    }
    return formatIntoChecked(
        buf,
        static_cast<size_t>(cap),
        "DSP {} {} — packed pipe rebuild, mix stays put",
        hop,
        label);
}

int32_t quantap_dsp_output_bits_pick_label(int32_t isFollow, int32_t liveBits, char* buf, int32_t cap) {
    if (buf == nullptr || cap <= 0) {
        return 0;
    }
    if (isFollow != 0) {
        return formatIntoChecked(buf, static_cast<size_t>(cap), "Auto ({}-bit)", liveBits);
    }
    return formatIntoChecked(buf, static_cast<size_t>(cap), "{}-bit", liveBits);
}

int32_t quantap_dsp_output_bits_rebuild_reason(
    const char* hop,
    int32_t isFollow,
    int32_t liveBits,
    char* buf,
    int32_t cap) {
    if (buf == nullptr || cap <= 0 || hop == nullptr) {
        return 0;
    }
    char label[48];
    if (quantap_dsp_output_bits_pick_label(isFollow, liveBits, label, static_cast<int32_t>(sizeof(label))) == 0) {
        return 0;
    }
    return formatIntoChecked(buf, static_cast<size_t>(cap), "DSP {} {}", hop, label);
}

int32_t quantap_dsp_engine_control_ceiling_log_format(
    const char* pickerLabel,
    char* buf,
    int32_t cap) {
    if (buf == nullptr || cap <= 0 || pickerLabel == nullptr) {
        return 0;
    }
    return formatIntoChecked(buf, static_cast<size_t>(cap), "DSP true-peak ceiling {} — mix stays put", pickerLabel);
}

int32_t quantap_dsp_engine_control_chain_armed_log_format(
    const char* musicLabel,
    const char* coreLabel,
    const char* dacSummary,
    char* buf,
    int32_t cap) {
    if (buf == nullptr || cap <= 0 || musicLabel == nullptr || coreLabel == nullptr || dacSummary == nullptr) {
        return 0;
    }
    return formatIntoChecked(
        buf,
        static_cast<size_t>(cap),
        "Chain armed Music {} → HAL {} (DAC {})",
        musicLabel,
        coreLabel,
        dacSummary);
}

int32_t quantap_dsp_user_config_preset_log_format(const char* name, char* buf, int32_t cap) {
    if (buf == nullptr || cap <= 0 || name == nullptr) {
        return 0;
    }
    return formatIntoChecked(buf, static_cast<size_t>(cap), "DSP preset “{}”", name);
}

int32_t quantap_dsp_clamp_off_log_format(const char* suffix, char* buf, int32_t cap) {
    if (buf == nullptr || cap <= 0 || suffix == nullptr) {
        return 0;
    }
    return formatIntoChecked(buf, static_cast<size_t>(cap), "DSP off — {}", suffix);
}

const char* quantap_dsp_enable_block_reason_line(int32_t blockCode) {
    return presentationTextByCode(std::span{kEnableBlockReason}, blockCode);
}

int32_t quantap_dsp_enable_block_reason_format(
    int32_t pointless,
    int32_t capsUnresolved,
    char* buf,
    int32_t cap) {
    if (buf == nullptr || cap <= 0) {
        return 0;
    }
    const int block = quantap_dsp_enable_block(pointless, capsUnresolved);
    if (block < 0) {
        buf[0] = '\0';
        return 0;
    }
    const char* line = quantap_dsp_enable_block_reason_line(block);
    if (line[0] == '\0') {
        return 0;
    }
    return formatIntoChecked(buf, static_cast<size_t>(cap), "{}", line);
}

const char* quantap_dsp_engine_control_waiting_music_tap_line(void) {
    return "Waiting for Music";
}

int32_t quantap_dsp_user_config_saved_log_format(const char* name, char* buf, int32_t cap) {
    if (buf == nullptr || cap <= 0 || name == nullptr) {
        return 0;
    }
    return formatIntoChecked(buf, static_cast<size_t>(cap), "Saved DSP preset “{}”", name);
}

int32_t quantap_dsp_user_config_deleted_log_format(const char* name, char* buf, int32_t cap) {
    if (buf == nullptr || cap <= 0 || name == nullptr) {
        return 0;
    }
    return formatIntoChecked(buf, static_cast<size_t>(cap), "Deleted DSP preset “{}”", name);
}

const char* quantap_source_to_sink_reconcile_skip_log_site(void) {
    return "reconcile-skip";
}

void quantap_dsp_enable_gate_sample_fill(
    const QuantapDSPEnableGateSampleIn* in,
    QuantapDSPEnableGateSampleOut* out) {
    if (in == nullptr || out == nullptr) {
        return;
    }
    const int block = quantap_dsp_enable_block(in->pointless, in->capsUnresolved);
    out->blockCode = block;
    out->blocked = block >= 0 ? 1 : 0;
    out->mayEnable = block < 0 ? 1 : 0;
}

int32_t quantap_source_to_sink_reconcile_skip_log_format(
    int32_t storedMode,
    int32_t preview,
    char* buf,
    int32_t cap) {
    if (buf == nullptr || cap <= 0) {
        return 0;
    }
    return formatIntoChecked(
        buf,
        static_cast<size_t>(cap),
        "field=mode storedMode={} preview={}",
        storedMode,
        preview);
}

int32_t quantap_dsp_parameter_log_format(
    int32_t kind,
    int32_t taps,
    int32_t flagOn,
    const char* label,
    char* buf,
    int32_t cap) {
    if (buf == nullptr || cap <= 0) {
        return 0;
    }
    const char* safeLabel = label != nullptr ? label : "";
    switch (kind) {
    case quantapDSPParameterKindFilterLength:
        return formatIntoChecked(buf, static_cast<size_t>(cap), "vDSP Upsample Filter Length set to {} taps", taps);
    case quantapDSPParameterKindPassband:
        return formatIntoChecked(buf, static_cast<size_t>(cap), "vDSP passband set to {}", safeLabel);
    case quantapDSPParameterKindAllowImaging:
        return formatIntoChecked(buf, static_cast<size_t>(cap), "vDSP allow imaging {}", flagOn != 0 ? "on" : "off");
    case quantapDSPParameterKindSoloDelta:
        return formatIntoChecked(buf, static_cast<size_t>(cap), "DSP solo delta {}", flagOn != 0 ? "on" : "off");
    case quantapDSPParameterKindPhase:
        return formatIntoChecked(buf, static_cast<size_t>(cap), "vDSP kernel phase set to {}", safeLabel);
    case quantapDSPParameterKindPrototype:
        return formatIntoChecked(buf, static_cast<size_t>(cap), "vDSP prototype set to {}", safeLabel);
    case quantapDSPParameterKindPhaseMath:
        return formatIntoChecked(buf, static_cast<size_t>(cap), "vDSP phase math set to {}", safeLabel);
    case quantapDSPParameterKindHybridSplit:
        return formatIntoChecked(buf, static_cast<size_t>(cap), "vDSP hybrid split set to {}", safeLabel);
    case quantapDSPParameterKindConvolve:
        return formatIntoChecked(buf, static_cast<size_t>(cap), "vDSP convolve set to {}", safeLabel);
    default:
        return 0;
    }
}

int32_t quantap_packed_pipe_rebuild_log_format(
    const char* reason,
    const char* shortLabel,
    char* buf,
    int32_t cap) {
    if (buf == nullptr || cap <= 0 || reason == nullptr || shortLabel == nullptr) {
        return 0;
    }
    return formatIntoChecked(buf, static_cast<size_t>(cap), "{}: pipe {}", reason, shortLabel);
}

int32_t quantap_packed_pipe_rebuild_mix_live_log_format(
    const char* reason,
    const char* shortLabel,
    char* buf,
    int32_t cap) {
    if (buf == nullptr || cap <= 0 || reason == nullptr || shortLabel == nullptr) {
        return 0;
    }
    return formatIntoChecked(
        buf,
        static_cast<size_t>(cap),
        "{}: pipe {} (Mix live — no DAC restamp)",
        reason,
        shortLabel);
}

int32_t quantap_pipe_commit_defer_usb_log_format(
    const char* base,
    int32_t rateHz,
    uint64_t jobGeneration,
    char* buf,
    int32_t cap) {
    if (buf == nullptr || cap <= 0 || base == nullptr) {
        return 0;
    }
    return formatIntoChecked(
        buf,
        static_cast<size_t>(cap),
        "{} R={} gen={}",
        base,
        rateHz,
        static_cast<unsigned long long>(jobGeneration));
}

} // extern "C"
