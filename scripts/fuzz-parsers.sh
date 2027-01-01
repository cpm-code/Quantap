#!/usr/bin/env bash
set -euo pipefail

cd "$(dirname "$0")/.."

SECONDS_TO_RUN="${1:-15}"
LLVM_PREFIX="$(brew --prefix llvm 2>/dev/null || true)"
FUZZ_CLANGXX="$LLVM_PREFIX/bin/clang++"
if [[ -z "$LLVM_PREFIX" || ! -x "$FUZZ_CLANGXX" ]]; then
  echo "error: fuzz-parsers requires Homebrew llvm (clang++ not found)" >&2
  exit 1
fi

SDK="$(xcrun --sdk macosx --show-sdk-path)"
OUT_DIR="$PWD/build/fuzz-parsers"
CORPUS_DIR="$OUT_DIR/corpus"
HARNESS="$OUT_DIR/fuzz_parsers.cpp"
BIN="$OUT_DIR/fuzz_parsers"
export QUANTAP_FUZZ_TMP="$OUT_DIR/fuzz_input.bin"
trap 'rm -f "$QUANTAP_FUZZ_TMP" "$QUANTAP_FUZZ_TMP".{wav,aiff,flac,m4a,dsf,dff}' EXIT
mkdir -p "$OUT_DIR" "$CORPUS_DIR"

cat >"$HARNESS" <<'EOF'
#include "AudioDecoder.hpp"
#include "DSPToneCurveBridge.h"
#include "FileDecoderBridge.h"
#include "HTTPFetchBridge.h"
#include "HTTPStreamMath.h"
#include "HTTPStreamPresentationBridge.h"
#include "HTTPWireRead.hpp"
#include "ID3v2Parser.hpp"
#include "PolicyTables.h"
#include "RendererCapabilitiesBridge.h"
#include "ReplayGainParse.hpp"
#include "SSDPWireBridge.h"
#include "UPnPControlBridge.h"
#include "UPnPDMRRendererInternal.hpp"
#include "UPnPBridge.h"

#include <dispatch/dispatch.h>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <unistd.h>
#include <vector>

extern "C" int quantap_audio_hunt_egress_gated(void) { return 0; }
extern "C" void quantap_pcm_ring_sink_scratch_reserve(int) {}
extern "C" int quantap_pcm_ring_sink_scratch_arm_bytes(void) { return 4096 * 32; }
extern "C" int quantap_pcm_ring_read_sink(
    void*, void*, int, int, int, int, int, int, float*, float*) { return 0; }
extern "C" int quantap_http_packed_pipe_load(double*, int*, int*, int*) { return 0; }
extern "C" int32_t quantap_http_read_max_body_bytes(void) { return 1024 * 1024; }
extern "C" int quantap_hal_rate_matches(double have, double want) {
    return have > 0.0 && want > 0.0 && std::abs(have - want) < 1.0 ? 1 : 0;
}
extern "C" void quantap_http_live_get_clear(void) {}
extern "C" void quantap_http_tcp_connection_bind_live_get(QuantapHTTPTcpConnection*) {}
extern "C" void quantap_http_tcp_connection_cancel(QuantapHTTPTcpConnection*) {}
extern "C" void quantap_http_tcp_connection_release(QuantapHTTPTcpConnection*) {}
extern "C" void quantap_http_tcp_connection_retain(QuantapHTTPTcpConnection*) {}
extern "C" void quantap_http_tcp_connection_send(
    QuantapHTTPTcpConnection*, const uint8_t*, int32_t, QuantapHTTPTCPCompleteCallback, void*) {}
extern "C" QuantapHTTPTcpConnection* quantap_http_tcp_client_connect(
    const char*, uint16_t, dispatch_queue_t, QuantapHTTPTCPClientStateCallback, void*) {
    return nullptr;
}
extern "C" void quantap_http_tcp_connection_receive(
    QuantapHTTPTcpConnection*, int32_t, int32_t, QuantapHTTPTCPReceiveCallback, void*) {}
extern "C" void quantap_http_read_cursor_init(QuantapHTTPReadCursor* cursor) {
    if (cursor != nullptr) std::memset(cursor, 0, sizeof(*cursor));
}
extern "C" int32_t quantap_http_read_header_end_offset(
    const uint8_t*, int32_t, QuantapHTTPReadCursor*, int32_t* outOffset) {
    if (outOffset != nullptr) *outOffset = 0;
    return 0;
}
extern "C" int32_t quantap_dmr_fuzz_event(int32_t, const QuantapDMREvent*, void*) { return 0; }
extern "C" void quantap_pcmhttp_server_register_live(void*) {}
extern "C" void quantap_pcmhttp_server_unregister_live(void*) {}
extern "C" int32_t quantap_usb_pcm_rates(double* out, int32_t cap) {
    if (out == nullptr || cap <= 0) return 0;
    const int32_t wrote = cap < kPCMRateCount ? cap : static_cast<int32_t>(kPCMRateCount);
    for (int32_t i = 0; i < wrote; ++i) out[i] = kPCMRates[i];
    return wrote;
}
extern "C" double quantap_hal_stage_ema_seconds(void) { return 0.0; }
double quantap_timing_device_safety_ms(double) { return 0.0; }
extern "C" double quantap_tone_q_from_bandwidth_octaves(double bw) {
    const double w = bw > 1e-6 ? bw : 1e-6;
    return 1.0 / (2.0 * std::sinh(std::log(2.0) / 2.0 * w));
}
extern "C" double quantap_dsp_tone_band_min_hz(void) { return 10.0; }
extern "C" double quantap_dsp_tone_q_min(void) { return 0.05; }
extern "C" double quantap_dsp_tone_q_max(void) { return 40.0; }
extern "C" double quantap_dsp_tone_band_gain_min_db(void) { return -24.0; }
extern "C" double quantap_dsp_tone_band_gain_max_db(void) { return 24.0; }

namespace {

const char* kProbeExts[] = {".wav", ".aiff", ".flac", ".m4a", ".dsf", ".dff"};

QuantapSSDPBrowser* gFuzzBrowser = nullptr;
dispatch_queue_t gFuzzDMRQueue = nullptr;
QuantapDMRRenderer* gFuzzDMR = nullptr;

QuantapSSDPBrowser* fuzzBrowser() {
    if (gFuzzBrowser == nullptr) {
        gFuzzBrowser = quantap_ssdp_browser_create();
    }
    return gFuzzBrowser;
}

QuantapDMRRenderer* fuzzDMR() {
    if (gFuzzDMRQueue == nullptr) {
        gFuzzDMRQueue = dispatch_queue_create("quantap.fuzz.dmr", DISPATCH_QUEUE_SERIAL);
    }
    if (gFuzzDMR == nullptr && gFuzzDMRQueue != nullptr) {
        gFuzzDMR = quantap_dmr_renderer_create(gFuzzDMRQueue, quantap_dmr_fuzz_event, nullptr);
    }
    return gFuzzDMR;
}

struct FuzzTmpState {
    std::string path;
    FuzzTmpState() {
        if (const char* env = std::getenv("QUANTAP_FUZZ_TMP"); env != nullptr && env[0] != '\0') {
            path = env;
        } else {
            path = "/tmp/quantap_fuzz_" + std::to_string(getpid()) + ".bin";
        }
    }
    ~FuzzTmpState() {
        if (gFuzzDMR != nullptr) {
            quantap_dmr_renderer_destroy(gFuzzDMR);
            gFuzzDMR = nullptr;
        }
        if (gFuzzDMRQueue != nullptr) {
            dispatch_release(gFuzzDMRQueue);
            gFuzzDMRQueue = nullptr;
        }
        if (gFuzzBrowser != nullptr) {
            quantap_ssdp_browser_stop(gFuzzBrowser);
            quantap_ssdp_browser_destroy(gFuzzBrowser);
            gFuzzBrowser = nullptr;
        }
        (void)std::remove(path.c_str());
        for (const char* ext : kProbeExts) {
            (void)std::remove((path + ext).c_str());
        }
    }
};

std::string& fuzzTmpPath() {
    static FuzzTmpState state;
    return state.path;
}

std::string fuzzExtPath(uint8_t sel) {
    return fuzzTmpPath() + kProbeExts[sel % (sizeof(kProbeExts) / sizeof(kProbeExts[0]))];
}

void registerCleanupOnce() {
    (void)fuzzTmpPath();
}

void fuzzDecoder(const quantap::file::AudioDecoderBackend& backend, const char* path, bool dopEnabled = false) {
    auto dec = (dopEnabled && backend.openDoP != nullptr)
        ? backend.openDoP(path, true, true, true)
        : backend.open(path, true, true);
    if (!dec) {
        return;
    }
    int32_t pcm[128] = {};
    (void)dec->readFramesS32(pcm, 64);
    (void)dec->seekToFrame(0);
    (void)dec->readFramesS32(pcm, 16);
    const uint64_t total = dec->info().totalFrames;
    if (total > 1) {
        (void)dec->seekToFrame(total / 2);
        (void)dec->readFramesS32(pcm, 16);
        (void)dec->seekToFrame(total - 1);
        (void)dec->readFramesS32(pcm, 16);
        (void)dec->seekToFrame(total);
        (void)dec->readFramesS32(pcm, 16);
    }
}

} // namespace

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
    if (!data || size == 0) {
        return 0;
    }
    registerCleanupOnce();

    // Exercise UPnP/SSDP target parser on NUL-terminated untrusted input.
    std::string raw(reinterpret_cast<const char*>(data), size);
    char otherOut[256] = {};
    (void)quantap_ssdp_target_parse(raw.c_str(), otherOut, static_cast<int>(sizeof(otherOut)));

    if (QuantapSSDPBrowser* browser = fuzzBrowser(); browser != nullptr) {
        quantap_ssdp_browser_ingest(browser, data, static_cast<int>(size), "192.168.1.5");
        // Drain the serial queue so async ingest completes before stop clears state.
        (void)quantap_ssdp_browser_notify_listening(browser);
        quantap_ssdp_browser_stop(browser);
    }

    // Exercise HTTP stream / route / WAV header parsers.
    int consumed = 0;
    int hasFmt = 0;
    int channels = 0;
    uint32_t rate = 0;
    int depth = 0;
    (void)quantap_wav_consume_header(
        data, static_cast<int>(size), &consumed, &hasFmt, &channels, &rate, &depth);
    int bps = 0;
    double lpcmRate = 0.0;
    int lpcmCh = 0;
    (void)quantap_http_lpcm_content_type_parse(raw.c_str(), &bps, &lpcmRate, &lpcmCh);
    (void)quantap_http_status_code_parse(raw.c_str());
    (void)quantap_upnp_http_route_parse(raw.c_str());
    (void)quantap_soap_action_parse(raw.c_str());
    char dmrStateOut[128] = {};
    (void)quantap_dmr_transport_state_is_idle_stopped(static_cast<int>(data[0] % 6u), raw.c_str());
    (void)quantap_dmr_transport_state_soap(
        static_cast<int>(data[0] % 6u), raw.c_str(), dmrStateOut, static_cast<int>(sizeof(dmrStateOut)));
    (void)quantap_dmr_stream_uri_allows(
        raw.c_str(), raw.c_str(), (data[0] & 1u) != 0 ? 1 : 0,
        static_cast<int>(data[0]) * 257, "192.168.1.5", 8080);
    char uriPathOut[256] = {};
    (void)quantap_dmr_stream_uri_request_path(
        raw.c_str(), raw.c_str(), uriPathOut, static_cast<int>(sizeof(uriPathOut)));
    // Exercise Equalizer APO / REW PEQ line importer.
    (void)quantap_tone_import_filter_line(raw.c_str());

    if (QuantapDMRRenderer* renderer = fuzzDMR(); renderer != nullptr) {
        static QuantapHTTPTcpConnection* const kFakeConn =
            reinterpret_cast<QuantapHTTPTcpConnection*>(static_cast<uintptr_t>(1));
        const int methodKind = static_cast<int>(data[0] % 4u);
        quantap_dmr_renderer_handle(
            renderer, methodKind, raw.c_str(), raw.c_str(),
            data, static_cast<int32_t>(size),
            "192.168.1.5", "http://192.168.1.5:8080", "uuid:fuzz", kFakeConn);
    }

    char didlOut[2048] = {};
    (void)quantap_http_stream_body_didl_lite(
        quantapHTTPStreamBodyWAV, raw.c_str(), raw.c_str(), raw.c_str(), raw.c_str(),
        didlOut, static_cast<int>(sizeof(didlOut)));
    (void)quantap_http_stream_body_didl_lite(
        quantapHTTPStreamBodyLPCM, raw.c_str(), raw.c_str(), raw.c_str(), raw.c_str(),
        didlOut, static_cast<int>(sizeof(didlOut)));

    // Exercise renderer sink protocol info and DMR URI parsers.
    double rates[8] = {};
    int depths[8] = {};
    QuantapStreamMode modes[8] = {};
    int rateCount = 0;
    int depthCount = 0;
    int modeCount = 0;
    int sinkCh = 0;
    int pcmRateOpen = 0;
    (void)quantap_renderer_parse_sink_protocol_info(
        raw.c_str(), rates, 8, &rateCount, depths, 8, &depthCount, modes, 8, &modeCount,
        &sinkCh, &pcmRateOpen);
    quantap_dmr::URIParts uriParts{};
    (void)quantap_dmr::splitURI(raw, &uriParts);
    (void)quantap_dmr::firstHeaderLine(raw);
    (void)quantap_dmr::headerHasChunkedTransferEncoding(raw);
    (void)quantap_dmr::headerContentLength(raw);
    {
        quantap_dmr::ChunkDecoder chunk{};
        std::vector<uint8_t> decoded;
        (void)quantap_dmr::decodeChunkedBytes(&chunk, data, size, &decoded);
    }
    if (size >= 2) {
        const size_t mid = size / 2;
        quantap_dmr::ChunkDecoder splitChunk{};
        std::vector<uint8_t> decoded;
        if (quantap_dmr::decodeChunkedBytes(&splitChunk, data, mid, &decoded)) {
            (void)quantap_dmr::decodeChunkedBytes(&splitChunk, data + mid, size - mid, &decoded);
        }
    }
    {
        char redirectOut[256] = {};
        (void)quantap_http_fetch_redirect_target_allowed("https://example.com/start", raw.c_str());
        (void)quantap_http_fetch_redirect_url(
            "https://example.com/start", raw.c_str(), redirectOut, static_cast<int32_t>(sizeof(redirectOut)));
    }

    // Exercise UPnP XML parsers and device description / URL resolution.
    const char* xml = reinterpret_cast<const char*>(data);
    const int xmlLen = static_cast<int>(size);
    char xmlOut[256] = {};
    (void)quantap_upnp_xml_element(xml, xmlLen, "CurrentTransportState", xmlOut, static_cast<int>(sizeof(xmlOut)));
    (void)quantap_upnp_xml_tag_prefix(xml, xmlLen, "u:", xmlOut, static_cast<int>(sizeof(xmlOut)));
    (void)quantap_upnp_xml_unescape(xml, xmlLen, xmlOut, static_cast<int>(sizeof(xmlOut)));
    (void)quantap_upnp_xml_escape(xml, xmlLen, xmlOut, static_cast<int>(sizeof(xmlOut)));
    (void)quantap_upnp_soap_body_is_fault(xml, xmlLen);
    (void)quantap_upnp_soap_fault_error_code(xml, xmlLen);
    (void)quantap_dmr_instance_id_error(xml, xmlLen);
    (void)quantap_dmr_connection_id_error(xml, xmlLen);
    char devName[256] = {};
    char devCtrl[256] = {};
    char devCM[256] = {};
    char devRC[256] = {};
    char devUDN[256] = {};
    (void)quantap_upnp_device_resolve_url(
        raw.c_str(), "http://192.168.1.5:8080/desc.xml", devCtrl, static_cast<int>(sizeof(devCtrl)));
    (void)quantap_upnp_device_renderer(
        xml, xmlLen, "http://192.168.1.5:8080/desc.xml", "uuid:own",
        devName, devCtrl, devCM, devRC, devUDN, static_cast<int>(sizeof(devName)));

    // Exercise HTTP wire header parser (whole + 2-way split cursor loop).
    quantap::httpWire::read::Cursor cur{};
    quantap::httpWire::read::cursorInit(&cur);
    const auto v = quantap::httpWire::read::verdict(
        data, static_cast<int32_t>(size), &cur);
    if (v.mKind == quantap::httpWire::read::VerdictKind::kRequest && !v.mHead.mHeaders.empty()) {
        std::vector<char> packed(size + 16);
        quantap::httpWire::read::packHeaderPairs(
            v.mHead.mHeaders, packed.data(), static_cast<int32_t>(packed.size()));
    }
    if (size >= 2) {
        const size_t split = (data[0] % (size - 1)) + 1;
        quantap::httpWire::read::Cursor splitCur{};
        quantap::httpWire::read::cursorInit(&splitCur);
        (void)quantap::httpWire::read::verdict(data, static_cast<int32_t>(split), &splitCur);
        (void)quantap::httpWire::read::verdict(data, static_cast<int32_t>(size), &splitCur);
    }

    // Exercise ID3v2 and MP4 ReplayGain parsers directly.
    quantap::file::AudioFileMetadata meta{};
    quantap::file::parseID3v2(data, size, true, meta);
    quantap::file::parseMP4ReplayGainBoxes(data, size, meta);

    // Exercise WAV, AIFF, FLAC, ALAC decoders and metadata probe via reusable temp files.
    const std::string& tmpPath = fuzzTmpPath();
    if (FILE* fp = std::fopen(tmpPath.c_str(), "wb")) {
        (void)std::fwrite(data, 1, size, fp);
        std::fclose(fp);
        fuzzDecoder(quantap::file::wavBackend(), tmpPath.c_str());
        fuzzDecoder(quantap::file::aiffBackend(), tmpPath.c_str());
        fuzzDecoder(quantap::file::flacBackend(), tmpPath.c_str());
        fuzzDecoder(quantap::file::alacBackend(), tmpPath.c_str());
        fuzzDecoder(quantap::file::dsdBackend(), tmpPath.c_str(), false);
        fuzzDecoder(quantap::file::dsdBackend(), tmpPath.c_str(), true);
    }
    const std::string probePath = fuzzExtPath(data[0]);
    if (FILE* fp = std::fopen(probePath.c_str(), "wb")) {
        (void)std::fwrite(data, 1, size, fp);
        std::fclose(fp);
        QuantapAudioFileInfo infoOut{};
        QuantapAudioFileMetadata metaOut{};
        uint8_t coverBuf[256] = {};
        (void)quantap_file_probe_metadata(
            probePath.c_str(), &infoOut, &metaOut, coverBuf, static_cast<uint32_t>(sizeof(coverBuf)), 1);
    }
    return 0;
}
EOF

NATIVE_INC_FLAGS=()
while IFS= read -r _inc; do
  [[ -n "$_inc" ]] && NATIVE_INC_FLAGS+=("$_inc")
done < <(python3 "$PWD/scripts/native-build-manifest.py" include_flags)

"$FUZZ_CLANGXX" \
  -std=c++23 -O1 -g -fno-omit-frame-pointer \
  -DQUANTAP_FUZZ_SKIP_DNS=1 \
  -fsanitize=fuzzer,address,undefined -fno-sanitize-recover=all \
  -isysroot "$SDK" \
  "${NATIVE_INC_FLAGS[@]}" \
  -framework AudioToolbox \
  -framework Accelerate \
  -framework CoreAudio \
  -framework CoreFoundation \
  -framework Foundation \
  -framework SystemConfiguration \
  "$HARNESS" \
  -x objective-c++ -fobjc-arc "$PWD/Quantap/Audio/Native/Network/HTTPFetchBridgeWait.cpp" -x c++ \
  "$PWD/Quantap/Audio/Native/DSP/DSPToneImportBridge.cpp" \
  "$PWD/Quantap/Audio/Native/File/WAVDecoder.cpp" \
  "$PWD/Quantap/Audio/Native/File/AIFFDecoder.cpp" \
  "$PWD/Quantap/Audio/Native/File/FLACDecoder.cpp" \
  "$PWD/Quantap/Audio/Native/File/ALACDecoder.cpp" \
  "$PWD/Quantap/Audio/Native/File/DSDContainerParse.cpp" \
  "$PWD/Quantap/Audio/Native/File/DSDDecimatorTable.cpp" \
  "$PWD/Quantap/Audio/Native/File/DSDDecoder.cpp" \
  "$PWD/Quantap/Audio/Native/File/AudioDecoderRegistry.cpp" \
  "$PWD/Quantap/Audio/Native/File/FileDecoderBridge.cpp" \
  "$PWD/Quantap/Audio/Native/Host/HostDiagPresentationBridge.cpp" \
  "$PWD/Quantap/Audio/Native/Network/HTTPStreamMath.cpp" \
  "$PWD/Quantap/Audio/Native/Network/HTTPWireRead.cpp" \
  "$PWD/Quantap/Audio/Native/Network/HTTPServeBridgeFormat.cpp" \
  "$PWD/Quantap/Audio/Native/Network/HTTPServeBridgeHandle.cpp" \
  "$PWD/Quantap/Audio/Native/Network/HTTPServeBridgePump.cpp" \
  "$PWD/Quantap/Audio/Native/Network/RendererCapabilitiesBridge.cpp" \
  "$PWD/Quantap/Audio/Native/Network/RendererCapabilitiesBridgeProtocol.cpp" \
  "$PWD/Quantap/Audio/Native/Network/SSDPWireBridge.cpp" \
  "$PWD/Quantap/Audio/Native/Network/SSDPWireBridgeBrowse.cpp" \
  "$PWD/Quantap/Audio/Native/Network/UPnPControlBridge.cpp" \
  "$PWD/Quantap/Audio/Native/Network/UPnPDMRRendererBridge.cpp" \
  "$PWD/Quantap/Audio/Native/Network/UPnPDMRRendererPull.cpp" \
  "$PWD/Quantap/Audio/Native/Network/UPnPDMRRendererURI.cpp" \
  "$PWD/Quantap/Audio/Native/Network/UPnPDMRRendererURIParse.cpp" \
  "$PWD/Quantap/Audio/Native/Network/UPnPDMRRendererVolume.cpp" \
  "$PWD/Quantap/Audio/Native/Network/UPnPBridge.cpp" \
  "$PWD/Quantap/Audio/Native/Network/UPnPBridgeDMR.cpp" \
  "$PWD/Quantap/Audio/Native/Network/UPnPBridgeXML.cpp" \
  "$PWD/Quantap/Audio/Native/Support/AudioDeadlinePolicyPCM.cpp" \
  "$PWD/Quantap/Audio/Native/Support/AudioDeadlinePolicyPacked.cpp" \
  -o "$BIN"

export ASAN_OPTIONS="${ASAN_OPTIONS:-symbolize=1:external_symbolizer_path=$LLVM_PREFIX/bin/llvm-symbolizer}"
"$BIN" "$CORPUS_DIR" "$PWD/Quantap/Audio/Native/NativeTests/FuzzSeeds" -max_total_time="$SECONDS_TO_RUN" -max_len=65536 -print_funcs=0
