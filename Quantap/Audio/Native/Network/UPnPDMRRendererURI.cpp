#include "UPnPDMRRendererInternal.hpp"

#include "TextOps.hpp"
#include <memory>
#include "FixedText.hpp"
#include "SerialQueueDispatch.hpp"
#include <algorithm>
#include "AudioDeadlineShared.h"
#include "HTTPStreamMath.h"
#include "HTTPStreamPaintDoor.h"
#include "HTTPStreamPump.h"
#include "HTTPWireDoor.h"
#include <cstring>

static int hexValue(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
    if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
    return -1;
}

extern "C" {

QuantapDMRRenderer* quantap_dmr_renderer_create(dispatch_queue_t queue, QuantapDMRRendererEventFn eventFn, void* ctx) {
    auto r = std::make_unique<QuantapDMRRenderer>();
    if (queue != nullptr) {
        dispatch_retain(queue);
        quantap::support::tagSerialQueue(queue);
    }
    r->state->queue = queue;
    r->state->eventFn = eventFn;
    r->state->ctx = ctx;
    return r.release();
}

void quantap_dmr_renderer_destroy(QuantapDMRRenderer* renderer) {
    if (renderer == nullptr) return;
    QuantapDMRState* s = renderer->state.get();
    s->alive.store(false, std::memory_order_release);
    {
        std::lock_guard<std::mutex> cbGuard(s->callbackLock);
        s->eventFn = nullptr;
        s->ctx = nullptr;
    }
    quantap_dmr::stopPull(s);
    if (s->queue != nullptr && s->queue != dispatch_get_main_queue()) {
        quantap::support::drainSerialQueue(s->queue);
    }
    auto owned = std::unique_ptr<QuantapDMRRenderer>(renderer);
}

void quantap_dmr_renderer_set_frame(QuantapDMRRenderer* renderer, int bytesPerFrame, int clearCarry) {
    if (renderer == nullptr) return;
    QuantapDMRState* s = renderer->state.get();
    std::lock_guard<std::mutex> guard(s->lock);
    if (bytesPerFrame > 0) s->bytesPerFrame = bytesPerFrame;
    if (clearCarry != 0) s->carry.clear();
}

void quantap_dmr_renderer_halt(QuantapDMRRenderer* renderer) {
    if (renderer == nullptr) return;
    QuantapDMRState* s = renderer->state.get();
    {
        std::lock_guard<std::mutex> guard(s->lock);
        s->generation += 1;
        s->state = quantapDMRStateStopped;
        s->publishedState.store(quantapDMRStateStopped, std::memory_order_release);
        s->headerReady = false;
        s->header.clear();
        s->carry.clear();
        s->bytesReceived = 0;
        s->publishedBytes.store(0, std::memory_order_release);
        s->streamRate = s->hintRate.load(std::memory_order_relaxed);
    }
    quantap_dmr::stopPull(s);
}

int64_t quantap_dmr_renderer_bytes_received(QuantapDMRRenderer* renderer) {
    if (renderer == nullptr) return 0;
    return renderer->state->publishedBytes.load(std::memory_order_acquire);
}

int32_t quantap_dmr_renderer_state(QuantapDMRRenderer* renderer, int blocking) {
    if (renderer == nullptr) return quantapDMRStateStopped;
    QuantapDMRState* s = renderer->state.get();
    if (blocking != 0) {
        std::lock_guard<std::mutex> guard(s->lock);
        return s->state;
    }
    return s->publishedState.load(std::memory_order_acquire);
}

int32_t quantap_dmr_renderer_uri(QuantapDMRRenderer* renderer, char* out, int32_t cap) {
    if (renderer == nullptr || out == nullptr || cap <= 0) return 0;
    QuantapDMRState* s = renderer->state.get();
    std::lock_guard<std::mutex> guard(s->lock);
    const char* raw = s->hasURI ? s->uri.c_str() : "";
    const int32_t len = s->hasURI ? static_cast<int32_t>(s->uri.size()) : 0;
    copyCStr(out, static_cast<size_t>(cap), raw);
    // Bytes written, excluding the NUL. -1 when the URI does not fit.
    if (len >= cap) return -1;
    return len;
}

void quantap_dmr_renderer_set_output_device(QuantapDMRRenderer* renderer, uint32_t deviceID) {
    if (renderer == nullptr) return;
    renderer->state->outputDeviceID.store(deviceID, std::memory_order_release);
}

uint32_t quantap_dmr_renderer_output_device(QuantapDMRRenderer* renderer) {
    if (renderer == nullptr) return 0;
    return renderer->state->outputDeviceID.load(std::memory_order_acquire);
}

void quantap_dmr_renderer_set_format_hint(
    QuantapDMRRenderer* renderer, double rate, int32_t bits, int32_t channels) {
    if (renderer == nullptr) return;
    renderer->state->hintRate.store(rate, std::memory_order_relaxed);
    renderer->state->hintBits.store(bits, std::memory_order_relaxed);
    renderer->state->hintChannels.store(channels, std::memory_order_release);
    std::lock_guard<std::mutex> guard(renderer->state->lock);
    if (bits > 0) renderer->state->streamBits = bits;
    if (channels > 0) renderer->state->streamChannels = channels;
    if (rate > 0) renderer->state->streamRate = rate;
}

void quantap_dmr_renderer_format_hint(
    QuantapDMRRenderer* renderer,
    double* outRate,
    int32_t* outBits,
    int32_t* outChannels) {
    if (renderer == nullptr) {
        *outRate = kPCMMinRate;
        *outBits = 16;
        *outChannels = 2;
        return;
    }
    *outChannels = renderer->state->hintChannels.load(std::memory_order_acquire);
    *outRate = renderer->state->hintRate.load(std::memory_order_relaxed);
    *outBits = renderer->state->hintBits.load(std::memory_order_relaxed);
}

} // extern "C"

namespace {

constexpr size_t kMaxHeaderBytes = 512000;

struct PullJob {
    std::shared_ptr<QuantapDMRState> state;
    uint64_t token = 0;
    QuantapHTTPTcpConnection* conn = nullptr;
    std::string host;
    int port = 0;
    std::string path;
    std::vector<uint8_t> pending;
    QuantapHTTPReadCursor cursor{};
    bool headersDone = false;
    bool chunked = false;
    enum class ChunkState { kSizeLine,
                            kData,
                            kDataCR,
                            kDataLF,
                            kTrailerLine,
                            kDone } chunkState = ChunkState::kSizeLine;
    size_t chunkRemaining = 0;
    std::string chunkLine;

    PullJob() = default;
    PullJob(const PullJob&) = delete;
    PullJob& operator=(const PullJob&) = delete;
    ~PullJob() { quantap_http_tcp_connection_release(conn); }
};

struct SendJob {
    std::shared_ptr<QuantapDMRState> state;
    uint64_t token = 0;
    std::string request;
};

bool live(const PullJob* job) {
    if (job == nullptr || !job->state || !job->state->alive.load(std::memory_order_acquire)) {
        return false;
    }
    std::lock_guard<std::mutex> guard(job->state->lock);
    return job->token == job->state->generation;
}

void holdPausedBody(QuantapDMRState* r, const uint8_t* data, size_t len);
int pullPaused(QuantapDMRState* r);
void stashPausedJob(QuantapDMRState* r, std::unique_ptr<PullJob> job);
void dropPausedPull(QuantapDMRState* r);
void resumePausedPullLocked(QuantapDMRState* r);

void appendCarryBytes(void* ctx, const void* bytes, int length) {
    if (length <= 0 || bytes == nullptr) return;
    auto* out = static_cast<std::vector<uint8_t>*>(ctx);
    const auto* src = static_cast<const uint8_t*>(bytes);
    out->insert(out->end(), src, src + length);
}

/// Frame-align into the play ring. A TCP read can end mid-frame; only the
/// sub-frame tail is carried so the ring stride never shifts.

int parseLPCMBigEndianBps(const std::string& head) {
    const std::string lower = quantap::textOps::lower(head);
    const size_t ct = lower.find("content-type:");
    if (ct == std::string::npos) return 0;
    const size_t lineEnd = lower.find('\n', ct);
    const std::string line = lower.substr(ct, lineEnd == std::string::npos ? std::string::npos : lineEnd - ct);
    if (line.find("audio/l16") != std::string::npos) return 2;
    if (line.find("audio/l24") != std::string::npos) return 3;
    if (line.find("audio/l32") != std::string::npos) return 4;
    return 0;
}

void writeAligned(QuantapDMRState* r, const uint8_t* data, size_t len, uint64_t generation) {
    uint8_t bridge[64];
    size_t bridgeLen = 0;
    std::vector<uint8_t> aligned;
    const uint8_t* emitPtr = nullptr;
    size_t emitLen = 0;
    int beBps = 0;
    int bits = 16;
    int channels = 2;
    int bpfNow = 4;
    {
        std::lock_guard<std::mutex> guard(r->lock);
        if (generation != r->generation) return;
        if (r->state != quantapDMRStatePlaying) return;
        beBps = r->lpcmBigEndianBps;
        bits = r->streamBits;
        channels = r->streamChannels;
        bpfNow = r->bytesPerFrame;
        const size_t bpf = static_cast<size_t>(std::max(r->bytesPerFrame, 1));
        if (r->carry.empty()) {
            const size_t whole = (len / bpf) * bpf;
            const size_t tail = len - whole;
            if (tail > 0) {
                r->carry.assign(data + whole, data + len);
            }
            r->bytesReceived += static_cast<int64_t>(whole);
            r->publishedBytes.store(r->bytesReceived, std::memory_order_release);
            emitPtr = data;
            emitLen = whole;
        } else if (bpf <= sizeof(bridge) && r->carry.size() < bpf) {
            const size_t carryLen = r->carry.size();
            const size_t need = bpf - carryLen;
            if (len < need) {
                r->carry.insert(r->carry.end(), data, data + len);
                return;
            }
            std::memcpy(bridge, r->carry.data(), carryLen);
            std::memcpy(bridge + carryLen, data, need);
            bridgeLen = bpf;
            const uint8_t* rest = data + need;
            const size_t restLen = len - need;
            const size_t whole = (restLen / bpf) * bpf;
            const size_t tail = restLen - whole;
            if (tail > 0) {
                r->carry.assign(rest + whole, rest + restLen);
            } else {
                r->carry.clear();
            }
            r->bytesReceived += static_cast<int64_t>(bpf + whole);
            r->publishedBytes.store(r->bytesReceived, std::memory_order_release);
            emitPtr = rest;
            emitLen = whole;
        } else {
            const size_t cap = std::max(r->carry.size(), bpf);
            if (r->carryScratch.size() < cap) r->carryScratch.resize(cap, 0);
            std::memcpy(r->carryScratch.data(), r->carry.data(), r->carry.size());
            int carryLen = static_cast<int>(r->carry.size());
            aligned.reserve(len + bpf);
            const int written = quantap_http_pcm_frame_carry_write(
                data, static_cast<int>(len), static_cast<int>(bpf), r->carryScratch.data(), &carryLen, static_cast<int>(cap), appendCarryBytes, &aligned);
            if (r->carry.capacity() < cap) r->carry.reserve(cap);
            r->carry.assign(r->carryScratch.begin(), r->carryScratch.begin() + std::max(carryLen, 0));
            r->bytesReceived += std::max(written, 0);
            r->publishedBytes.store(r->bytesReceived, std::memory_order_release);
            emitPtr = aligned.data();
            emitLen = aligned.size();
        }
    }
    const int32_t volume = r->volume.load(std::memory_order_acquire);
    const int32_t muted = r->muted.load(std::memory_order_acquire);
    if (bridgeLen > 0) {
        std::vector<uint8_t> prepared;
        const uint8_t* ready = bridge;
        quantap_dmr::preparePCMEmit(
            bridge, bridgeLen, beBps, bits, bpfNow, channels, volume, muted, &prepared, &ready);
        QuantapDMREvent ev{};
        ev.bytes = ready;
        ev.len = static_cast<int32_t>(bridgeLen);
        quantap_dmr::emit(r, quantapDMREventWrite, ev);
    }
    if (emitLen > 0 && emitPtr != nullptr) {
        std::vector<uint8_t> prepared;
        const uint8_t* ready = emitPtr;
        quantap_dmr::preparePCMEmit(
            emitPtr, emitLen, beBps, bits, bpfNow, channels, volume, muted, &prepared, &ready);
        QuantapDMREvent ev{};
        ev.bytes = ready;
        ev.len = static_cast<int32_t>(emitLen);
        quantap_dmr::emit(r, quantapDMREventWrite, ev);
    }
}

void ingest(QuantapDMRState* r, const uint8_t* data, size_t len, uint64_t generation) {
    std::unique_lock<std::mutex> guard(r->lock);
    if (generation != r->generation) return;
    if (r->state != quantapDMRStatePlaying && r->state != quantapDMRStatePausedPlayback) return;
    if (r->state == quantapDMRStatePausedPlayback && r->headerReady) {
        guard.unlock();
        holdPausedBody(r, data, len);
        return;
    }
    if (r->headerReady) {
        guard.unlock();
        writeAligned(r, data, len, generation);
        return;
    }
    r->header.insert(r->header.end(), data, data + len);
    if (r->header.size() > kMaxHeaderBytes) {
        guard.unlock();
        quantap_dmr::note(r, 1, "DMR WAV header too large");
        quantap_dmr::failPull(r, nullptr);
        return;
    }
    int consumed = 0, hasFmt = 0, channels = 0, depth = 0;
    uint32_t rate = 0;
    const int ready = quantap_wav_consume_header(
        r->header.data(), static_cast<int>(r->header.size()), &consumed, &hasFmt, &channels, &rate, &depth);
    if (ready == 0) return;
    r->headerReady = true;
    std::vector<uint8_t> leftover(r->header.begin() + std::clamp(consumed, 0, static_cast<int>(r->header.size())), r->header.end());
    r->header.clear();
    r->header.shrink_to_fit();
    r->carry.clear();
    if (hasFmt != 0) {
        if (depth > 0) r->streamBits = depth;
        if (channels > 0) r->streamChannels = channels;
        if (rate > 0) r->streamRate = static_cast<double>(rate);
    } else {
        r->streamBits = r->hintBits.load(std::memory_order_relaxed);
        r->streamChannels = r->hintChannels.load(std::memory_order_acquire);
        r->streamRate = r->hintRate.load(std::memory_order_relaxed);
    }
    if (r->lpcmBigEndianBps != 0) {
        r->streamBits = r->lpcmBigEndianBps * 8;
    }
    QuantapDMREvent ev{};
    ev.fromHint = hasFmt != 0 ? 0 : 1;
    ev.rate = static_cast<double>(rate);
    ev.bits = hasFmt != 0 ? depth : r->streamBits;
    ev.channels = hasFmt != 0 ? channels : r->streamChannels;
    guard.unlock();
    // A new WAV header always resets the play ring so bpf matches the stream.
    const int bpf = std::max(quantap_dmr::emit(r, quantapDMREventReset, ev), 1);
    {
        std::lock_guard<std::mutex> bpfGuard(r->lock);
        if (generation == r->generation) r->bytesPerFrame = bpf;
    }
    quantap_dmr::emit(r, quantapDMREventSink, ev);
    if (!leftover.empty()) {
        int paused = 0;
        {
            std::lock_guard<std::mutex> pauseGuard(r->lock);
            paused = r->state == quantapDMRStatePausedPlayback ? 1 : 0;
        }
        if (paused != 0) {
            holdPausedBody(r, leftover.data(), leftover.size());
        } else {
            writeAligned(r, leftover.data(), leftover.size(), generation);
        }
    }
}

std::string firstLine(const std::string& head) {
    size_t start = 0;
    while (start < head.size() && (head[start] == '\r' || head[start] == '\n')) ++start;
    size_t end = start;
    while (end < head.size() && head[end] != '\r' && head[end] != '\n') ++end;
    return end > start ? head.substr(start, end - start) : head;
}

bool hasChunkedTransferEncoding(const std::string& head) {
    const std::string lower = quantap::textOps::lower(head);
    size_t pos = 0;
    while (pos < lower.size()) {
        size_t nl = lower.find('\n', pos);
        const std::string line = nl == std::string::npos ? lower.substr(pos) : lower.substr(pos, nl - pos);
        if (line.rfind("transfer-encoding:", 0) == 0 && line.find("chunked") != std::string::npos) {
            return true;
        }
        if (nl == std::string::npos) break;
        pos = nl + 1;
    }
    return false;
}

bool decodeChunkedAndIngest(PullJob* job, QuantapDMRState* r, const uint8_t* data, size_t len) {
    std::vector<uint8_t> decoded;
    decoded.reserve(len);
    size_t i = 0;
    while (i < len) {
        using S = PullJob::ChunkState;
        if (job->chunkState == S::kDone) break;
        if (job->chunkState == S::kData) {
            const size_t take = std::min(len - i, job->chunkRemaining);
            decoded.insert(decoded.end(), data + i, data + i + take);
            i += take;
            job->chunkRemaining -= take;
            if (job->chunkRemaining == 0) job->chunkState = S::kDataCR;
            continue;
        }
        const uint8_t b = data[i++];
        if (job->chunkState == S::kDataCR) {
            if (b == '\r') {
                job->chunkState = S::kDataLF;
            } else if (b == '\n') {
                job->chunkState = S::kSizeLine;
            } else {
                return false;
            }
        } else if (job->chunkState == S::kDataLF) {
            if (b != '\n') return false;
            job->chunkState = S::kSizeLine;
        } else if (job->chunkState == S::kSizeLine) {
            if (b == '\n') {
                size_t end = job->chunkLine.find(';');
                std::string hex = job->chunkLine.substr(0, end);
                while (!hex.empty() && (hex.back() == '\r' || hex.back() == ' ' || hex.back() == '\t')) hex.pop_back();
                size_t start = 0;
                while (start < hex.size() && (hex[start] == ' ' || hex[start] == '\t')) ++start;
                hex = hex.substr(start);
                job->chunkLine.clear();
                if (hex.empty()) return false;
                size_t val = 0;
                for (char c : hex) {
                    const int digit = hexValue(c);
                    if (digit < 0) return false;
                    if (val > (std::numeric_limits<size_t>::max() - static_cast<size_t>(digit)) / 16) return false;
                    val = val * 16 + static_cast<size_t>(digit);
                }
                if (val == 0) {
                    job->chunkState = S::kTrailerLine;
                } else {
                    job->chunkRemaining = val;
                    job->chunkState = S::kData;
                }
            } else if (job->chunkLine.size() < 256) {
                job->chunkLine.push_back(static_cast<char>(b));
            } else {
                return false;
            }
        } else if (job->chunkState == S::kTrailerLine) {
            if (b == '\n') {
                if (job->chunkLine.empty() || job->chunkLine == "\r") {
                    job->chunkLine.clear();
                    job->chunkState = S::kDone;
                } else {
                    job->chunkLine.clear();
                }
            } else if (job->chunkLine.size() < 4096) {
                job->chunkLine.push_back(static_cast<char>(b));
            } else {
                return false;
            }
        }
    }
    if (!decoded.empty()) ingest(r, decoded.data(), decoded.size(), job->token);
    return true;
}

void onReceive(const uint8_t* data, int32_t len, int32_t complete, int32_t error, void* ctx);

void receiveNext(std::unique_ptr<PullJob> job) {
    QuantapHTTPTcpConnection* conn = job->conn;
    quantap_http_tcp_connection_receive(conn, 1, 65536, onReceive, job.release());
}

bool ingestBody(PullJob* job, QuantapDMRState* r, const uint8_t* data, size_t len) {
    if (job->chunked) {
        if (!decodeChunkedAndIngest(job, r, data, len)) {
            quantap_dmr::note(r, 1, "DMR GET invalid chunk framing");
            quantap_dmr::failPull(r, nullptr);
            return false;
        }
    } else if (pullPaused(r) != 0) {
        holdPausedBody(r, data, len);
    } else {
        ingest(r, data, len, job->token);
    }
    return true;
}

int pullPaused(QuantapDMRState* r) {
    std::lock_guard<std::mutex> guard(r->lock);
    return r->state == quantapDMRStatePausedPlayback ? 1 : 0;
}

void holdPausedBody(QuantapDMRState* r, const uint8_t* data, size_t len) {
    if (r == nullptr || data == nullptr || len == 0) return;
    std::lock_guard<std::mutex> guard(r->lock);
    r->pauseHold.insert(r->pauseHold.end(), data, data + len);
}

void stashPausedJob(QuantapDMRState* r, std::unique_ptr<PullJob> job) {
    std::lock_guard<std::mutex> guard(r->lock);
    delete static_cast<PullJob*>(r->pausedPull);
    r->pausedPull = job.release();
}

void dropPausedPull(QuantapDMRState* r) {
    PullJob* paused = nullptr;
    {
        std::lock_guard<std::mutex> guard(r->lock);
        paused = static_cast<PullJob*>(r->pausedPull);
        r->pausedPull = nullptr;
        r->pauseHold.clear();
    }
    delete paused;
}

void resumePausedPullLocked(QuantapDMRState* r) {
    std::unique_ptr<PullJob> job;
    std::vector<uint8_t> held;
    uint64_t generation = 0;
    {
        std::lock_guard<std::mutex> guard(r->lock);
        job.reset(static_cast<PullJob*>(r->pausedPull));
        r->pausedPull = nullptr;
        held.swap(r->pauseHold);
        generation = r->generation;
    }
    if (!held.empty()) {
        ingest(r, held.data(), held.size(), generation);
    }
    if (job != nullptr && live(job.get())) {
        receiveNext(std::move(job));
    }
}

void onReceive(const uint8_t* data, int32_t len, int32_t complete, int32_t error, void* ctx) {
    auto job = std::unique_ptr<PullJob>(static_cast<PullJob*>(ctx));
    if (!live(job.get())) return;
    QuantapDMRState* r = job->state.get();
    if (error != 0) {
        quantap_dmr::note(r, 1, "DMR GET read failed (errno " + std::to_string(error) + ")");
        quantap_dmr::failPull(r, nullptr);
        return;
    }
    if (data != nullptr && len > 0) {
        if (job->headersDone) {
            if (!ingestBody(job.get(), r, data, static_cast<size_t>(len))) return;
        } else {
            job->pending.insert(job->pending.end(), data, data + len);
            if (job->pending.size() > kMaxHeaderBytes) {
                quantap_dmr::note(r, 1, "DMR GET headers too large");
                quantap_dmr::failPull(r, nullptr);
                return;
            }
            int32_t offset = 0;
            if (quantap_http_read_header_end_offset(
                    job->pending.data(), static_cast<int32_t>(job->pending.size()), &job->cursor, &offset) != 0 &&
                offset >= 0) {
                const std::string head(job->pending.begin(), job->pending.begin() + offset);
                if (quantap_http_status_code_parse(head.c_str()) != 200) {
                    quantap_dmr::note(r, 1, "DMR GET " + firstLine(head));
                    quantap_dmr::failPull(r, nullptr);
                    return;
                }
                {
                    std::lock_guard<std::mutex> guard(r->lock);
                    if (job->token == r->generation) {
                        r->lpcmBigEndianBps = parseLPCMBigEndianBps(head);
                        if (r->lpcmBigEndianBps != 0) {
                            r->streamBits = r->lpcmBigEndianBps * 8;
                            r->streamChannels = r->hintChannels.load(std::memory_order_acquire);
                            r->streamRate = r->hintRate.load(std::memory_order_relaxed);
                        }
                    }
                }
                job->chunked = hasChunkedTransferEncoding(head);
                const size_t bodyAt = std::min(job->pending.size(), static_cast<size_t>(offset) + 4);
                std::vector<uint8_t> body(job->pending.begin() + static_cast<long>(bodyAt), job->pending.end());
                job->headersDone = true;
                job->pending.clear();
                if (!body.empty() && !ingestBody(job.get(), r, body.data(), body.size())) return;
            }
        }
    }
    if (complete != 0) {
        quantap_dmr::failPull(r, nullptr);
        return;
    }
    if (pullPaused(r) != 0) {
        stashPausedJob(r, std::move(job));
        return;
    }
    receiveNext(std::move(job));
}

void onSent(int32_t status, void* ctx) {
    auto send = std::unique_ptr<SendJob>(static_cast<SendJob*>(ctx));
    if (!send || status == 0 || !send->state || !send->state->alive.load(std::memory_order_acquire)) {
        return;
    }
    {
        std::lock_guard<std::mutex> guard(send->state->lock);
        if (send->token != send->state->generation) {
            return;
        }
    }
    quantap_dmr::note(send->state.get(), 1, "DMR GET send failed (errno " + std::to_string(status) + ")");
    quantap_dmr::failPull(send->state.get(), nullptr);
}

void onConnect(int32_t ready, void* ctx) {
    auto job = std::unique_ptr<PullJob>(static_cast<PullJob*>(ctx));
    if (!live(job.get())) return;
    QuantapDMRState* r = job->state.get();
    if (ready == 0 || job->conn == nullptr) {
        quantap_dmr::note(r, 1, "DMR GET failed: connect");
        quantap_dmr::failPull(r, job->conn);
        return;
    }
    {
        std::lock_guard<std::mutex> guard(r->lock);
        quantap_http_tcp_connection_release(r->pull);
        quantap_http_tcp_connection_retain(job->conn);
        r->pull = job->conn;
    }
    auto send = std::make_unique<SendJob>();
    send->state = job->state;
    send->token = job->token;
    send->request = "GET " + job->path + " HTTP/1.1\r\nHost: " + job->host + ":" + std::to_string(job->port) +
                    "\r\nConnection: close\r\nUser-Agent: Quantap-Test/0.1\r\n\r\n";
    const auto* reqBytes = reinterpret_cast<const uint8_t*>(send->request.data());
    const auto reqLen = static_cast<int32_t>(send->request.size());
    quantap_http_tcp_connection_send(job->conn, reqBytes, reqLen, onSent, send.release());
    quantap_http_read_cursor_init(&job->cursor);
    receiveNext(std::move(job));
}

} // namespace

namespace quantap_dmr {

int32_t emit(QuantapDMRState* r, int32_t kind, const QuantapDMREvent& ev) {
    if (r == nullptr || !r->alive.load(std::memory_order_acquire)) return 0;
    std::lock_guard<std::mutex> cbGuard(r->callbackLock);
    if (!r->alive.load(std::memory_order_relaxed) || r->eventFn == nullptr) return 0;
    return r->eventFn(kind, &ev, r->ctx);
}

void note(QuantapDMRState* r, int isError, const std::string& text) {
    QuantapDMREvent ev{};
    ev.text = text.c_str();
    emit(r, isError != 0 ? quantapDMREventError : quantapDMREventState, ev);
}

uint16_t streamPort(QuantapDMRState* r) {
    return static_cast<uint16_t>(emit(r, quantapDMREventStreamPort, QuantapDMREvent{}));
}

void stopPull(QuantapDMRState* r) {
    dropPausedPull(r);
    QuantapHTTPTcpConnection* conn = nullptr;
    {
        std::lock_guard<std::mutex> guard(r->lock);
        conn = r->pull;
        r->pull = nullptr;
    }
    if (conn == nullptr) return;
    quantap_http_tcp_connection_cancel(conn);
    quantap_http_tcp_connection_release(conn);
}

void failPull(QuantapDMRState* r, QuantapHTTPTcpConnection* conn) {
    if (r == nullptr) return;
    if (conn != nullptr) {
        quantap_http_tcp_connection_cancel(conn);
    }
    stopPull(r);
    {
        std::lock_guard<std::mutex> guard(r->lock);
        r->state = quantapDMRStateStopped;
        r->publishedState.store(quantapDMRStateStopped, std::memory_order_release);
        r->headerReady = false;
        r->header.clear();
        r->carry.clear();
        r->bytesReceived = 0;
        r->publishedBytes.store(0, std::memory_order_release);
        r->streamRate = r->hintRate.load(std::memory_order_relaxed);
    }
    emit(r, quantapDMREventStop, QuantapDMREvent{});
}

void resumePausedPull(QuantapDMRState* r) {
    if (r == nullptr) return;
    resumePausedPullLocked(r);
}

int startPull(const std::shared_ptr<QuantapDMRState>& state, const std::string& uri, const char* lanIPv4) {
    QuantapDMRState* r = state.get();
    if (r == nullptr) return -1;
    URIParts parts;
    std::string path;
    int port = 0;
    const int check = uriCheck(r, uri, lanIPv4, &parts, &path, &port);
    if (check != 0) {
        note(r, 1, check == 1 ? "DMR got a bad stream URI" : check == 2 ? "DMR URI path is not a stream GET"
                                                                        : "DMR URI port is not a TCP port");
        return check;
    }
    stopPull(r);
    auto job = std::make_unique<PullJob>();
    job->state = state;
    job->host = parts.host;
    job->port = port;
    job->path = path;
    {
        std::lock_guard<std::mutex> guard(r->lock);
        r->generation += 1;
        job->token = r->generation;
        r->headerReady = false;
        r->lpcmBigEndianBps = 0;
        r->header.clear();
        r->carry.clear();
        r->bytesReceived = 0;
        r->publishedBytes.store(0, std::memory_order_release);
        r->streamRate = r->hintRate.load(std::memory_order_relaxed);
    }
    QuantapDMREvent ev{};
    ev.fromHint = 1;
    const int bpf = emit(r, quantapDMREventReset, ev);
    {
        std::lock_guard<std::mutex> guard(r->lock);
        r->bytesPerFrame = std::max(bpf, 1);
    }
    ev.flag = 1;
    emit(r, quantapDMREventSink, ev);
    QuantapHTTPTcpConnection* connected = nullptr;
    quantap::support::runSyncOnSerialQueue(r->queue, [&]() {
        job->conn = quantap_http_tcp_client_connect(
            job->host.c_str(), static_cast<uint16_t>(port), r->queue, onConnect, job.get());
        connected = job->conn;
        if (connected != nullptr) {
            PullJob* armed = job.release();
            (void)armed;
        }
    });
    if (connected == nullptr) {
        // onConnect does not run for a refused create.
        note(r, 1, "DMR GET failed: connect");
        failPull(r, nullptr);
        return -1;
    }
    note(r, 0, "DMR Play — GET " + uri);
    return 0;
}

} // namespace quantap_dmr
