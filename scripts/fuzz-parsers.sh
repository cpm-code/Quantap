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
mkdir -p "$OUT_DIR" "$CORPUS_DIR"

cat >"$HARNESS" <<'EOF'
#include "AudioDecoder.hpp"
#include "HTTPWireRead.hpp"
#include "ID3v2Parser.hpp"
#include "UPnPDoor.h"

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <unistd.h>
#include <vector>

namespace {

void fuzzDecoder(const quantap::file::AudioDecoderBackend& backend, const char* path) {
    auto dec = backend.open(path, true, true);
    if (!dec) {
        return;
    }
    int32_t pcm[128] = {};
    (void)dec->readFramesS32(pcm, 64);
    (void)dec->seekToFrame(0);
    (void)dec->readFramesS32(pcm, 16);
}

} // namespace

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
    if (!data || size == 0) {
        return 0;
    }

    // Exercise UPnP/SSDP target parser on NUL-terminated untrusted input.
    std::string raw(reinterpret_cast<const char*>(data), size);
    char otherOut[256] = {};
    (void)quantap_ssdp_target_parse(raw.c_str(), otherOut, static_cast<int>(sizeof(otherOut)));

    // Exercise UPnP XML parsers.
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

    // Exercise HTTP wire header parser.
    quantap::httpWire::read::Cursor cur{};
    quantap::httpWire::read::cursorInit(&cur);
    const auto v = quantap::httpWire::read::verdict(
        data, static_cast<int32_t>(size), &cur);
    if (v.mKind == quantap::httpWire::read::VerdictKind::kRequest && !v.mHead.mHeaders.empty()) {
        std::vector<char> packed(size + 16);
        quantap::httpWire::read::packHeaderPairs(
            v.mHead.mHeaders, packed.data(), static_cast<int32_t>(packed.size()));
    }

    // Exercise ID3v2 parser directly.
    quantap::file::AudioFileMetadata meta{};
    quantap::file::parseID3v2(data, size, true, meta);

    // Exercise WAV, AIFF, and FLAC decoders via a reusable per-PID temp file.
    static const std::string tmpPath = "/tmp/quantap_fuzz_" + std::to_string(getpid()) + ".bin";
    if (FILE* fp = std::fopen(tmpPath.c_str(), "wb")) {
        (void)std::fwrite(data, 1, size, fp);
        std::fclose(fp);
        fuzzDecoder(quantap::file::wavBackend(), tmpPath.c_str());
        fuzzDecoder(quantap::file::aiffBackend(), tmpPath.c_str());
        fuzzDecoder(quantap::file::flacBackend(), tmpPath.c_str());
    }
    return 0;
}
EOF

"$FUZZ_CLANGXX" \
  -std=c++23 -O1 -g -fno-omit-frame-pointer \
  -fsanitize=fuzzer,address,undefined -fno-sanitize-recover=all \
  -isysroot "$SDK" \
  -I"$PWD/Quantap/Audio/Native" \
  -I"$PWD/Quantap/Audio/Native/File" \
  -I"$PWD/Quantap/Audio/Native/Network" \
  -I"$PWD/Quantap/Audio/Native/Support" \
  "$HARNESS" \
  "$PWD/Quantap/Audio/Native/File/WAVDecoder.cpp" \
  "$PWD/Quantap/Audio/Native/File/AIFFDecoder.cpp" \
  "$PWD/Quantap/Audio/Native/File/FLACDecoder.cpp" \
  "$PWD/Quantap/Audio/Native/Network/HTTPWireRead.cpp" \
  "$PWD/Quantap/Audio/Native/Network/UPnPDoor.cpp" \
  "$PWD/Quantap/Audio/Native/Network/UPnPDoorDMR.cpp" \
  "$PWD/Quantap/Audio/Native/Network/UPnPDoorXML.cpp" \
  -o "$BIN"

"$BIN" "$CORPUS_DIR" -max_total_time="$SECONDS_TO_RUN" -max_len=4096
