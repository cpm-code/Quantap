#pragma once

#include "UPnPControlBridge.h"
#include "UPnPBridge.h"
#include "QuantapDither.hpp"
#include "SerialQueueSources.hpp"

#include <dispatch/dispatch.h>

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <vector>
#include "AudioDeadlineShared.h"

struct QuantapDMRState {
    std::atomic<bool> alive{true};
    quantap::support::OwnedSerialQueue queue;
    std::mutex callbackLock;
    QuantapDMRRendererEventFn eventFn = nullptr;
    void* ctx = nullptr;
    std::mutex lock;
    int state = quantapDMRStateStopped;
    bool hasURI = false;
    std::string uri;
    std::vector<uint8_t> header;
    bool headerReady = false;
    bool httpHeadersDone = false;
    std::vector<uint8_t> carry;
    std::vector<uint8_t> carryScratch;
    std::vector<uint8_t> pauseHold;
    std::mutex emitLock;
    std::vector<uint8_t> emitScratch;
    quantap::HPTPDF emitDither{0x444D5231u};
    void* pausedPull = nullptr;
    int bytesPerFrame = 4;
    int lpcmBigEndianBps = 0;
    int streamBits = 16;
    int streamChannels = 2;
    double streamRate = kPCMMinRate;
    QuantapHTTPTcpConnection* pull = nullptr;
    uint64_t generation = 0;
    int64_t bytesReceived = 0;
    std::atomic<int64_t> publishedBytes{0};
    std::atomic<int32_t> publishedState{quantapDMRStateStopped};
    std::atomic<int32_t> transportOk{1};
    std::atomic<uint32_t> outputDeviceID{0};
    std::atomic<double> hintRate{kPCMMinRate};
    std::atomic<int32_t> hintBits{16};
    std::atomic<int32_t> hintChannels{2};
    std::atomic<int32_t> volume{100};
    std::atomic<int32_t> muted{0};
    std::atomic<int64_t> headerTimeoutNs{10LL * 1000 * 1000 * 1000};
    quantap::support::SerialOneShotTimer headerTimer;

    QuantapDMRState() = default;
    QuantapDMRState(const QuantapDMRState&) = delete;
    QuantapDMRState& operator=(const QuantapDMRState&) = delete;
    ~QuantapDMRState() = default;
};

struct QuantapDMRRenderer {
    std::shared_ptr<QuantapDMRState> state = std::make_shared<QuantapDMRState>();
};

namespace quantap_dmr {

enum class PullPhase : uint8_t {
    kReadingHeaders,
    kStreamingBody,
    kDone,
};

enum class BodyFraming : uint8_t {
    kRaw,
    kChunked,
    kContentLength,
};

enum class ChunkState : uint8_t {
    kSizeLine,
    kData,
    kDataCR,
    kDataLF,
    kTrailerLine,
    kDone,
};

struct ChunkDecoder {
    ChunkState state = ChunkState::kSizeLine;
    size_t remaining = 0;
    std::string line;
    size_t trailerLines = 0;
    size_t trailerBytes = 0;
};

bool decodeChunkedBytes(
    ChunkDecoder* decoder, const uint8_t* data, size_t len, std::vector<uint8_t>* out);

int32_t emit(QuantapDMRState* r, int32_t kind, const QuantapDMREvent& ev);
void note(QuantapDMRState* r, int isError, const std::string& text);
uint16_t streamPort(QuantapDMRState* r);

/// http://host[:port]/path split. `hasPort` 0 when the authority has none.
struct URIParts {
    std::string scheme;
    std::string host;
    int hasPort = 0;
    long port = 0;
    std::string path;
    std::string encodedLower;
};
bool splitURI(const std::string& uri, URIParts* out);
std::string firstHeaderLine(const std::string& head);
bool headerHasChunkedTransferEncoding(const std::string& head);
/// -1 absent, -2 malformed, otherwise the declared body length.
int64_t headerContentLength(const std::string& head);

/// Stream URI admit: Quantap's PCM server only (0), else 1 bad URI, 2 not a
/// stream GET path, 3 not a TCP port.
int uriCheck(QuantapDMRState* r, const std::string& uri, const char* lanIPv4, URIParts* parts, std::string* path, int* port);

void stopPull(QuantapDMRState* r);
void failPull(QuantapDMRState* r, uint64_t generation, QuantapHTTPTcpConnection* conn);
void finishPullClean(QuantapDMRState* r, uint64_t generation);
void resumePausedPull(QuantapDMRState* r);
int startPull(const std::shared_ptr<QuantapDMRState>& state, const std::string& uri, const char* lanIPv4);

int pcmBytesPerSample(int bits, int bytesPerFrame, int channels);
void applyVolume(uint8_t* data, size_t len, int bytesPerSample, int32_t volume, int32_t muted);
void applyVolume(
    uint8_t* data,
    size_t len,
    int bytesPerSample,
    int channels,
    int32_t volume,
    int32_t muted,
    quantap::HPTPDF* dither);
void preparePCMEmit(
    const uint8_t* src,
    size_t len,
    int bigEndianBps,
    int bits,
    int bytesPerFrame,
    int channels,
    int32_t volume,
    int32_t muted,
    quantap::HPTPDF* dither,
    std::vector<uint8_t>* owned,
    const uint8_t** outPtr);

} // namespace quantap_dmr
