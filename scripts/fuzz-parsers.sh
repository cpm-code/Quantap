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
#include "HTTPWireRead.hpp"
#include "UPnPDoor.h"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
    if (!data || size == 0) {
        return 0;
    }

    // Exercise UPnP/SSDP target parser on NUL-terminated untrusted input.
    std::string raw(reinterpret_cast<const char*>(data), size);
    char otherOut[256] = {};
    (void)quantap_ssdp_target_parse(raw.c_str(), otherOut, static_cast<int>(sizeof(otherOut)));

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
    return 0;
}
EOF

"$FUZZ_CLANGXX" \
  -std=c++23 -O1 -g -fno-omit-frame-pointer \
  -fsanitize=fuzzer,address,undefined -fno-sanitize-recover=all \
  -isysroot "$SDK" \
  -I"$PWD/Quantap/Audio/Native" \
  -I"$PWD/Quantap/Audio/Native/Network" \
  -I"$PWD/Quantap/Audio/Native/Support" \
  "$HARNESS" \
  "$PWD/Quantap/Audio/Native/Network/HTTPWireRead.cpp" \
  "$PWD/Quantap/Audio/Native/Network/UPnPDoor.cpp" \
  -o "$BIN"

"$BIN" "$CORPUS_DIR" -max_total_time="$SECONDS_TO_RUN" -max_len=4096
