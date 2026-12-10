#include "OutputPolicyDoor.h"

#include "AudioDeadlinePolicy.h"
#include "EgressRateDoor.h"
#include "MixPlaybackDoor.h"

#include "FixedText.hpp"
#include "PaintTable.hpp"
#include <array>
#include <cstring>

namespace {

void setStr(char* dst, int cap, const char* src) {
    if (dst == nullptr || cap <= 0) {
        return;
    }
    if (src == nullptr) {
        dst[0] = '\0';
        return;
    }
    copyCStr(dst, size_t(cap), src);
}

int hogExclusive(int localMode) {
    return (localMode == quantapLocalMonitorLocalDAC || localMode == quantapLocalMonitorLocalRenderer)
               ? 1
               : 0;
}

int needsFanout(int localMode, int remoteSelected) {
    return (remoteSelected != 0 && localMode == quantapLocalMonitorLocalDAC) ? 1 : 0;
}

} // namespace

namespace egressHonesty {

int programInFlight(int phase, double targetHz) {
    return (phase != quantapDACIOPhaseReady || liveRate(targetHz) == 0) ? 1 : 0;
}

int detailKind(
    int hunting,
    double logicalHz,
    int hasPhysical,
    double physicalHz,
    int phase,
    double targetHz,
    double fallbackFormatHz) {
    const int inFlight = programInFlight(phase, targetHz);
    // A ready device rate is the egress. No latched program target is not a clock write.
    if (phase == quantapDACIOPhaseReady && hasPhysical != 0 && liveRate(physicalHz) != 0) {
        return quantapEgressHonestyPhysical;
    }
    if (hunting != 0) {
        return quantapEgressHonestyUnknown;
    }
    if (hasPhysical != 0 && liveRate(physicalHz) != 0 && liveRate(logicalHz) != 0 && ratesMatch(physicalHz, logicalHz) == 0) {
        return quantapEgressHonestyUnknown;
    }
    const int physKnown = (hasPhysical != 0 && liveRate(physicalHz) != 0) ? 1 : 0;
    if (physKnown == 0 && inFlight != 0) {
        return quantapEgressHonestyUnknown;
    }
    if (liveRate(logicalHz) != 0 && (physKnown != 0 || inFlight == 0)) {
        return quantapEgressHonestyLogical;
    }
    if (inFlight != 0) {
        return quantapEgressHonestyUnknown;
    }
    if (liveRate(fallbackFormatHz) != 0) {
        return quantapEgressHonestyFallback;
    }
    return quantapEgressHonestyUnknown;
}

} // namespace egressHonesty

extern "C" {

int quantap_output_policy_hog_exclusive(int localMode) {
    return hogExclusive(localMode);
}

int quantap_output_policy_may_combine_local_dac_and_local_renderer(void) {
    return 0;
}

int quantap_output_policy_can_start_tap(
    int rendererReady,
    int selectedMonitor,
    int serverReady,
    int rendererConnected,
    int usesLocalRenderer,
    int usesRemoteHTTP,
    int selectedIsRemoteRenderer,
    int isLocalDACMode,
    int outputIsUnsafe) {
    if (outputIsUnsafe != 0 && (isLocalDACMode != 0 || usesLocalRenderer != 0)) return 0;
    const int dacReady = (rendererReady != 0 && selectedMonitor != 0) ? 1 : 0;
    if (usesLocalRenderer != 0) {
        return (serverReady != 0 && rendererConnected != 0 && dacReady != 0) ? 1 : 0;
    }
    if (usesRemoteHTTP != 0) {
        const int httpReady = (serverReady != 0 && rendererReady != 0 && selectedIsRemoteRenderer != 0) ? 1 : 0;
        if (isLocalDACMode != 0) return (httpReady != 0 && dacReady != 0) ? 1 : 0;
        return httpReady;
    }
    if (isLocalDACMode != 0) return dacReady;
    return 0;
}

int quantap_output_policy_needs_fanout(int localMode, int remoteSelected) {
    return needsFanout(localMode, remoteSelected);
}

int quantap_output_policy_hog_released(int fromMode, int toMode) {
    return (hogExclusive(fromMode) != 0 && hogExclusive(toMode) == 0) ? 1 : 0;
}

int quantap_output_policy_fanout_starts(
    int fromLocalMode, int fromRemote, int toLocalMode, int toRemote) {
    return (needsFanout(fromLocalMode, fromRemote) == 0 && needsFanout(toLocalMode, toRemote) != 0)
               ? 1
               : 0;
}

int quantap_output_policy_fanout_stops(
    int fromLocalMode, int fromRemote, int toLocalMode, int toRemote) {
    return (needsFanout(fromLocalMode, fromRemote) != 0 && needsFanout(toLocalMode, toRemote) == 0)
               ? 1
               : 0;
}

int quantap_output_policy_default_volume_is_software(void) {
    return 1;
}

QuantapOutputRouterPlan quantap_output_policy_router(
    int outputMode, int lanMonitorEnabled, int remoteSelected) {
    QuantapOutputRouterPlan out{};
    switch (outputMode) {
    case quantapOutputModeLocalRenderer:
        out.localMode = quantapLocalMonitorLocalRenderer;
        out.remoteSelected = 0;
        break;
    case quantapOutputModeRemoteRenderer:
        out.localMode = lanMonitorEnabled != 0 ? quantapLocalMonitorLocalDAC
                                               : quantapLocalMonitorOff;
        out.remoteSelected = remoteSelected != 0 ? 1 : 0;
        break;
    default:
        out.localMode = quantapLocalMonitorLocalDAC;
        out.remoteSelected = 0;
        break;
    }
    return out;
}

int quantap_remote_http_idle_cause(
    int usesRemoteHTTP, int remoteCapsUnknown, int acceptsPacked) {
    if (usesRemoteHTTP != 0 && remoteCapsUnknown == 0 && acceptsPacked == 0) {
        return quantapRemoteHTTPIdleRateNotAdvertised;
    }
    return quantapRemoteHTTPIdleNone;
}

void quantap_remote_http_idle_chrome(
    int cause, const char* packedLabel, char* out, int cap) {
    if (out == nullptr || cap <= 0) {
        return;
    }
    out[0] = '\0';
    if (cause != quantapRemoteHTTPIdleRateNotAdvertised) {
        return;
    }
    const char* trimmed = packedLabel != nullptr ? packedLabel : "";
    while (*trimmed == ' ' || *trimmed == '\t' || *trimmed == '\n') {
        ++trimmed;
    }
    const char* mode = (*trimmed == '\0') ? "this mode" : trimmed;
    (void)formatInto(std::span<char>(out, size_t(cap)), "HTTP idle — {} not advertised (no SRC). Lower Max PCM, turn DSP off, or use WAV.", mode);
}

void quantap_chain_depth_story_line(int role, char* out, int cap) {
    const char* line = "";
    switch (role) {
    case quantapChainDepthAlways24:
        line = "Always-24 keeps Source native on the int32 pipe when DSP is off; renderer/DAC egress widens 16 to 24 so same-rate 16/24 skips do not rebuild.";
        break;
    case quantapChainDepthHandoff:
        line = "Handoff is what this stage gives the next — DSP emit 24|32, not the USB Device width.";
        break;
    case quantapChainDepthWire:
        line = "Wire is the USB Device hop width on the Local DAC. Auto follows the DAC input; a numbered pick stays put.";
        break;
    case quantapChainDepthVolume:
        line = "Volume is USB Feature Unit or software gain. It shares Wire; software is not bit-perfect.";
        break;
    default:
        break;
    }
    setStr(out, cap, line);
}

void quantap_chain_depth_story_help(int role, const char* detail, char* out, int cap) {
    char line[512];
    quantap_chain_depth_story_line(role, line, int(sizeof(line)));
    if (detail == nullptr) {
        setStr(out, cap, line);
        return;
    }
    const char* t = detail;
    while (*t == ' ' || *t == '\t' || *t == '\n') {
        ++t;
    }
    if (*t == '\0') {
        setStr(out, cap, line);
        return;
    }
    if (out != nullptr && cap > 0) {
        (void)formatInto(std::span<char>(out, size_t(cap)), "{} {}", line, t);
    }
}

void quantap_egress_honesty_plan(
    int hunting,
    double logicalHz,
    int hasPhysical,
    double physicalHz,
    int phase,
    double targetHz,
    double fallbackFormatHz,
    QuantapEgressHonestyPlan* out) {
    if (out == nullptr) {
        return;
    }
    *out = QuantapEgressHonestyPlan{};
    out->programInFlight = egressHonesty::programInFlight(phase, targetHz);
    out->detailKind = egressHonesty::detailKind(
        hunting, logicalHz, hasPhysical, physicalHz, phase, targetHz, fallbackFormatHz);
    // The DAC card clock is the programmed device rate. The packed pipe is not a stand-in.
    if (liveRate(physicalHz) != 0) {
        out->hasHeroHz = 1;
        out->heroHz = physicalHz;
    }
}

struct OutputModePaintRow {
    int32_t code{};
    const char* persist{};
    const char* alias{};
    const char* title{};
    const char* systemImage{};
    const char* caption{};

    void fill(QuantapOutputModePaint* out) const {
        paintCopy(out->persistBuf, sizeof(out->persistBuf), persist);
        paintCopy(out->titleBuf, sizeof(out->titleBuf), title);
        paintCopy(out->systemImageBuf, sizeof(out->systemImageBuf), systemImage);
        paintCopy(out->captionBuf, sizeof(out->captionBuf), caption);
    }
};

constexpr auto kOutputModeRows = std::to_array<OutputModePaintRow>({
    {.code = quantapOutputModeLocalDAC, .persist = "localDAC", .alias = "directDAC", .title = "Local DAC", .systemImage = "memorychip", .caption = "Packed PCM straight to the Local DAC. No HTTP hop."},
    {.code = quantapOutputModeLocalRenderer, .persist = "localRenderer", .alias = "testDLNA", .title = "Local renderer", .systemImage = "dot.radiowaves.left.and.right", .caption = "This Mac GETs Quantap\xe2\x80\x99s stream, then drives the same DAC."},
    {.code = quantapOutputModeRemoteRenderer, .persist = "remoteRenderer", .alias = "lan", .title = "Remote renderer", .systemImage = "dot.radiowaves.up.forward", .caption = "HTTP to a box on this network. The Local DAC can monitor locally."},
});

constexpr auto kLocalMonitorRows = std::to_array<OutputModePaintRow>({
    {.code = quantapLocalMonitorOff, .persist = "off", .title = "Off"},
    {.code = quantapLocalMonitorLocalDAC, .persist = "localDAC", .alias = "directDAC", .title = "Local DAC"},
    {.code = quantapLocalMonitorLocalRenderer, .persist = "localRenderer", .alias = "testDLNA", .title = "Local renderer"},
});

QUANTAP_PAINT_PARSE_TABLE_DOOR(quantap_output_mode, QuantapOutputModePaint, kOutputModeRows)
QUANTAP_PAINT_PARSE_TABLE_DOOR(quantap_local_monitor_mode, QuantapOutputModePaint, kLocalMonitorRows)

} // extern "C"
