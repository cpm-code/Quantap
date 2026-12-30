#include "UPnPDMRRendererInternal.hpp"

#include "TextOps.hpp"
#include <memory>
#include "FixedText.hpp"
#include "SerialQueueDispatch.hpp"
#include <algorithm>
#include "AudioDeadlineShared.h"
#include "HTTPStreamMath.h"
#include "HTTPStreamPresentationBridge.h"
#include "HTTPStreamPump.h"
#include "HTTPWireBridge.h"
#include <cstring>

using quantap::textOps::hexValue;

namespace {

constexpr size_t kMaxHeaderBytes = 65536;
constexpr size_t kMaxPauseHoldBytes = 256 * 1024;

struct PullJob {
    std::shared_ptr<QuantapDMRState> state;
    uint64_t token = 0;
    QuantapHTTPTcpConnection* conn = nullptr;
    std::string host;
    int port = 0;
    std::string path;
    std::vector<uint8_t> pending;
    QuantapHTTPReadCursor cursor{};
    using PullPhase = quantap_dmr::PullPhase;
    using BodyFraming = quantap_dmr::BodyFraming;
    using ChunkState = quantap_dmr::ChunkState;
    PullPhase phase = PullPhase::kReadingHeaders;
    BodyFraming framing = BodyFraming::kRaw;
    int64_t contentLength = -1;
    int64_t bodyBytes = 0;
    quantap_dmr::ChunkDecoder chunk{};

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

struct HeaderTimeoutCtx {
    std::shared_ptr<QuantapDMRState> state;
    uint64_t token = 0;
};

void onHeaderTimeout(HeaderTimeoutCtx* ctx) {
    if (ctx == nullptr || !ctx->state || !ctx->state->alive.load(std::memory_order_acquire)) {
        return;
    }
    QuantapDMRState* r = ctx->state.get();
    {
        std::lock_guard<std::mutex> guard(r->lock);
        if (ctx->token != r->generation || r->httpHeadersDone) {
            return;
        }
    }
    quantap_dmr::note(r, 1, "DMR GET header timeout");
    quantap_dmr::failPull(r, ctx->token, nullptr);
}

void armHeaderTimer(const std::shared_ptr<QuantapDMRState>& state, uint64_t token) {
    if (!state || state->queue == nullptr) return;
    const int64_t timeoutNs = state->headerTimeoutNs.load(std::memory_order_acquire);
    auto ctx = std::make_unique<HeaderTimeoutCtx>();
    ctx->state = state;
    ctx->token = token;
    (void)state->headerTimer.arm<HeaderTimeoutCtx, onHeaderTimeout>(
        state->queue, timeoutNs, 50ULL * 1000 * 1000, std::move(ctx));
}

bool live(const PullJob* job) {
    if (job == nullptr || !job->state || !job->state->alive.load(std::memory_order_acquire)) {
        return false;
    }
    std::lock_guard<std::mutex> guard(job->state->lock);
    return job->token == job->state->generation;
}

void holdPausedBody(QuantapDMRState* r, const uint8_t* data, size_t len, uint64_t generation);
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
    auto emitChunk = [&](const uint8_t* src, size_t chunkLen) {
        std::lock_guard<std::mutex> emitGuard(r->emitLock);
        {
            std::lock_guard<std::mutex> stateGuard(r->lock);
            if (generation != r->generation || r->state != quantapDMRStatePlaying) return;
        }
        const uint8_t* ready = src;
        quantap_dmr::preparePCMEmit(
            src, chunkLen, beBps, bits, bpfNow, channels, volume, muted, &r->emitDither, &r->emitScratch, &ready);
        QuantapDMREvent ev{};
        ev.bytes = ready;
        ev.len = static_cast<int32_t>(chunkLen);
        quantap_dmr::emit(r, quantapDMREventWrite, ev);
    };
    if (bridgeLen > 0) {
        emitChunk(bridge, bridgeLen);
    }
    if (emitLen > 0 && emitPtr != nullptr) {
        emitChunk(emitPtr, emitLen);
    }
}

void ingest(QuantapDMRState* r, const uint8_t* data, size_t len, uint64_t generation) {
    std::unique_lock<std::mutex> guard(r->lock);
    if (generation != r->generation) return;
    if (r->state != quantapDMRStatePlaying && r->state != quantapDMRStatePausedPlayback &&
        r->state != quantapDMRStateTransitioning) {
        return;
    }
    if (r->state == quantapDMRStatePausedPlayback && r->headerReady) {
        guard.unlock();
        holdPausedBody(r, data, len, generation);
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
        quantap_dmr::failPull(r, generation, nullptr);
        return;
    }
    int consumed = 0, hasFmt = 0, channels = 0, depth = 0;
    uint32_t rate = 0;
    const int ready = quantap_wav_consume_header(
        r->header.data(), static_cast<int>(r->header.size()), &consumed, &hasFmt, &channels, &rate, &depth);
    if (ready == 0) return;
    r->headerReady = true;
    if (r->state == quantapDMRStateTransitioning) {
        r->state = quantapDMRStatePlaying;
        r->publishedState.store(quantapDMRStatePlaying, std::memory_order_release);
    }
    std::vector<uint8_t> leftover(r->header.begin() + std::clamp(consumed, 0, static_cast<int>(r->header.size())), r->header.end());
    r->header.clear();
    r->header.shrink_to_fit();
    r->carry.clear();
    if (hasFmt != 0) {
        if (depth > 0) r->streamBits = depth;
        if (channels > 0) r->streamChannels = channels;
        if (rate > 0) r->streamRate = static_cast<double>(rate);
    } else if (r->lpcmBigEndianBps == 0) {
        r->streamBits = r->hintBits.load(std::memory_order_relaxed);
        r->streamChannels = r->hintChannels.load(std::memory_order_acquire);
        r->streamRate = r->hintRate.load(std::memory_order_relaxed);
    }
    if (r->lpcmBigEndianBps != 0) {
        r->streamBits = r->lpcmBigEndianBps * 8;
    }
    QuantapDMREvent ev{};
    ev.fromHint = hasFmt != 0 || r->lpcmBigEndianBps != 0 ? 0 : 1;
    ev.rate = hasFmt != 0 ? static_cast<double>(rate) : r->streamRate;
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
            holdPausedBody(r, leftover.data(), leftover.size(), generation);
        } else {
            writeAligned(r, leftover.data(), leftover.size(), generation);
        }
    }
}

bool decodeChunkedAndIngest(PullJob* job, QuantapDMRState* r, const uint8_t* data, size_t len) {
    std::vector<uint8_t> decoded;
    if (!quantap_dmr::decodeChunkedBytes(&job->chunk, data, len, &decoded)) {
        return false;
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
    if (job->framing == PullJob::BodyFraming::kChunked) {
        if (!decodeChunkedAndIngest(job, r, data, len)) {
            quantap_dmr::note(r, 1, "DMR GET invalid chunk framing");
            quantap_dmr::failPull(r, job->token, nullptr);
            return false;
        }
    } else if (pullPaused(r) != 0) {
        holdPausedBody(r, data, len, job->token);
        job->bodyBytes += static_cast<int64_t>(len);
    } else {
        ingest(r, data, len, job->token);
        job->bodyBytes += static_cast<int64_t>(len);
    }
    return true;
}

bool pullEndedCleanly(const PullJob* job) {
    if (job->framing == PullJob::BodyFraming::kChunked) return job->chunk.state == PullJob::ChunkState::kDone;
    if (job->contentLength == -2) return false;
    return job->framing == PullJob::BodyFraming::kContentLength ? job->bodyBytes >= job->contentLength : job->bodyBytes > 0;
}

int pullPaused(QuantapDMRState* r) {
    std::lock_guard<std::mutex> guard(r->lock);
    return r->state == quantapDMRStatePausedPlayback ? 1 : 0;
}

void holdPausedBody(QuantapDMRState* r, const uint8_t* data, size_t len, uint64_t generation) {
    if (r == nullptr || data == nullptr || len == 0) return;
    int overflow = 0;
    {
        std::lock_guard<std::mutex> guard(r->lock);
        if (generation != r->generation) return;
        if (r->pauseHold.size() + len > kMaxPauseHoldBytes) {
            overflow = 1;
        } else {
            r->pauseHold.insert(r->pauseHold.end(), data, data + len);
        }
    }
    if (overflow != 0) {
        quantap_dmr::note(r, 1, "DMR pause hold exceeded");
        quantap_dmr::failPull(r, generation, nullptr);
    }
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
        quantap_dmr::failPull(r, job->token, nullptr);
        return;
    }
    if (data != nullptr && len > 0) {
        if (job->phase == PullJob::PullPhase::kStreamingBody) {
            if (!ingestBody(job.get(), r, data, static_cast<size_t>(len))) return;
        } else {
            job->pending.insert(job->pending.end(), data, data + len);
            if (job->pending.size() > kMaxHeaderBytes) {
                quantap_dmr::note(r, 1, "DMR GET headers too large");
                quantap_dmr::failPull(r, job->token, nullptr);
                return;
            }
            int32_t offset = 0;
            if (quantap_http_read_header_end_offset(
                    job->pending.data(), static_cast<int32_t>(job->pending.size()), &job->cursor, &offset) != 0 &&
                offset >= 0 && static_cast<size_t>(offset) <= job->pending.size()) {
                for (size_t i = 0; i < static_cast<size_t>(offset); ++i) {
                    const uint8_t b = job->pending[i];
                    if (b == 0x7F || (b < 0x20 && b != '\t' && b != '\r' && b != '\n')) {
                        quantap_dmr::note(r, 1, "DMR GET invalid header bytes");
                        quantap_dmr::failPull(r, job->token, nullptr);
                        return;
                    }
                }
                const std::string head(job->pending.begin(), job->pending.begin() + offset);
                if (quantap_http_status_code_parse(head.c_str()) != 200) {
                    quantap_dmr::note(r, 1, "DMR GET " + quantap_dmr::firstHeaderLine(head));
                    quantap_dmr::failPull(r, job->token, nullptr);
                    return;
                }
                if (quantap_http_pull_content_type_allows_audio(head.c_str()) == 0) {
                    quantap_dmr::note(r, 1, "DMR GET Content-Type is not audio");
                    quantap_dmr::failPull(r, job->token, nullptr);
                    return;
                }
                {
                    std::lock_guard<std::mutex> guard(r->lock);
                    if (job->token == r->generation) {
                        r->httpHeadersDone = true;
                        double lpcmRate = 0;
                        int lpcmChannels = 0;
                        r->lpcmBigEndianBps = 0;
                        (void)quantap_http_lpcm_content_type_parse(
                            head.c_str(), &r->lpcmBigEndianBps, &lpcmRate, &lpcmChannels);
                        if (r->lpcmBigEndianBps != 0) {
                            r->streamBits = r->lpcmBigEndianBps * 8;
                            r->streamChannels = lpcmChannels > 0
                                                    ? lpcmChannels
                                                    : r->hintChannels.load(std::memory_order_acquire);
                            r->streamRate = lpcmRate >= kPCMMinRate
                                                ? lpcmRate
                                                : r->hintRate.load(std::memory_order_relaxed);
                        }
                    }
                }
                r->headerTimer.cancel();
                const int64_t contentLength = quantap_dmr::headerContentLength(head);
                if (contentLength == -2) {
                    quantap_dmr::note(r, 1, "DMR GET invalid Content-Length");
                    quantap_dmr::failPull(r, job->token, nullptr);
                    return;
                }
                const bool isChunked = quantap_dmr::headerHasChunkedTransferEncoding(head);
                if (isChunked && contentLength >= 0) {
                    quantap_dmr::note(r, 1, "DMR GET ambiguous Transfer-Encoding and Content-Length");
                    quantap_dmr::failPull(r, job->token, nullptr);
                    return;
                }
                job->contentLength = contentLength;
                job->framing = isChunked
                                   ? PullJob::BodyFraming::kChunked
                                   : (job->contentLength >= 0 ? PullJob::BodyFraming::kContentLength : PullJob::BodyFraming::kRaw);
                const size_t bodyAt = std::min(job->pending.size(), static_cast<size_t>(offset) + 4);
                std::vector<uint8_t> body(job->pending.begin() + static_cast<long>(bodyAt), job->pending.end());
                job->phase = PullJob::PullPhase::kStreamingBody;
                job->pending.clear();
                if (!body.empty() && !ingestBody(job.get(), r, body.data(), body.size())) return;
            }
        }
    }
    if (complete != 0) {
        const bool finished = job->phase == PullJob::PullPhase::kStreamingBody && pullEndedCleanly(job.get());
        job->phase = PullJob::PullPhase::kDone;
        if (finished) {
            quantap_dmr::finishPullClean(r, job->token);
            return;
        }
        quantap_dmr::failPull(r, job->token, nullptr);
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
    quantap_dmr::failPull(send->state.get(), send->token, nullptr);
}

void onConnect(int32_t ready, void* ctx) {
    auto job = std::unique_ptr<PullJob>(static_cast<PullJob*>(ctx));
    if (!live(job.get())) return;
    QuantapDMRState* r = job->state.get();
    if (ready == 0 || job->conn == nullptr) {
        quantap_dmr::note(r, 1, "DMR GET failed: connect");
        quantap_dmr::failPull(r, job->token, job->conn);
        return;
    }
    {
        std::lock_guard<std::mutex> guard(r->lock);
        if (!r->alive.load(std::memory_order_acquire) || job->token != r->generation ||
            r->pull != job->conn) {
            return;
        }
    }
    auto send = std::make_unique<SendJob>();
    send->state = job->state;
    send->token = job->token;
    send->request = "GET " + job->path + " HTTP/1.1\r\nHost: " + job->host + ":" + std::to_string(job->port) +
                    "\r\nConnection: close\r\nUser-Agent: Quantap/1.0\r\n\r\n";
    const auto* reqBytes = reinterpret_cast<const uint8_t*>(send->request.data());
    const auto reqLen = static_cast<int32_t>(send->request.size());
    quantap_http_tcp_connection_send(job->conn, reqBytes, reqLen, onSent, send.release());
    armHeaderTimer(job->state, job->token);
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
    r->headerTimer.cancel();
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

void finishPullClean(QuantapDMRState* r, uint64_t generation) {
    if (r == nullptr) return;
    {
        std::lock_guard<std::mutex> guard(r->lock);
        if (generation != r->generation) return;
        r->state = quantapDMRStateStopped;
        r->publishedState.store(quantapDMRStateStopped, std::memory_order_release);
        r->transportOk.store(1, std::memory_order_release);
    }
    stopPull(r);
    emit(r, quantapDMREventStop, QuantapDMREvent{});
}

void failPull(QuantapDMRState* r, uint64_t generation, QuantapHTTPTcpConnection* conn) {
    if (r == nullptr) return;
    QuantapHTTPTcpConnection* pulled = nullptr;
    {
        std::lock_guard<std::mutex> guard(r->lock);
        if (generation != r->generation) return;
        pulled = r->pull;
        r->pull = nullptr;
        r->state = quantapDMRStateStopped;
        r->publishedState.store(quantapDMRStateStopped, std::memory_order_release);
        r->transportOk.store(0, std::memory_order_release);
        r->headerReady = false;
        r->httpHeadersDone = false;
        r->header.clear();
        r->carry.clear();
        r->bytesReceived = 0;
        r->publishedBytes.store(0, std::memory_order_release);
        r->streamRate = r->hintRate.load(std::memory_order_relaxed);
    }
    r->headerTimer.cancel();
    dropPausedPull(r);
    if (conn != nullptr && conn != pulled) {
        quantap_http_tcp_connection_cancel(conn);
    }
    if (pulled != nullptr) {
        quantap_http_tcp_connection_cancel(pulled);
        quantap_http_tcp_connection_release(pulled);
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
        r->transportOk.store(1, std::memory_order_release);
        r->headerReady = false;
        r->httpHeadersDone = false;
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
        r->state = quantapDMRStateTransitioning;
        r->publishedState.store(quantapDMRStateTransitioning, std::memory_order_release);
    }
    ev.flag = 1;
    emit(r, quantapDMREventSink, ev);
    const uint64_t pullGen = job->token;
    QuantapHTTPTcpConnection* connected = nullptr;
    quantap::support::runSyncOnSerialQueue(r->queue, [&]() {
        job->conn = quantap_http_tcp_client_connect(
            job->host.c_str(), static_cast<uint16_t>(port), r->queue, onConnect, job.get());
        connected = job->conn;
        if (connected != nullptr) {
            QuantapHTTPTcpConnection* prevPull = nullptr;
            bool shouldCancel = false;
            {
                std::lock_guard<std::mutex> guard(r->lock);
                if (r->alive.load(std::memory_order_acquire) && job->token == r->generation) {
                    prevPull = r->pull;
                    quantap_http_tcp_connection_retain(connected);
                    r->pull = connected;
                } else {
                    shouldCancel = true;
                }
            }
            if (prevPull != nullptr) {
                quantap_http_tcp_connection_cancel(prevPull);
                quantap_http_tcp_connection_release(prevPull);
            }
            if (shouldCancel) {
                quantap_http_tcp_connection_cancel(connected);
            }
            PullJob* armed = job.release();
            (void)armed;
        }
    });
    if (connected == nullptr) {
        // onConnect does not run for a refused create.
        note(r, 1, "DMR GET failed: connect");
        failPull(r, pullGen, nullptr);
        return -1;
    }
    note(r, 0, "DMR Play — GET " + uri);
    return 0;
}

} // namespace quantap_dmr
