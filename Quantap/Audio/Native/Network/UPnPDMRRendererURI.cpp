#include "UPnPDMRRendererInternal.hpp"

#include "TextOps.hpp"
#include <memory>
#include "FixedText.hpp"
#include "SerialQueueDispatch.hpp"
#include <algorithm>
#include <cctype>
#include <cstdlib>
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

static std::string percentDecode(const std::string& raw) {
    std::string out;
    out.reserve(raw.size());
    for (size_t i = 0; i < raw.size(); ++i) {
        if (raw[i] == '%' && i + 2 < raw.size()) {
            const int hi = hexValue(raw[i + 1]);
            const int lo = hexValue(raw[i + 2]);
            if (hi >= 0 && lo >= 0) {
                out.push_back(static_cast<char>((hi << 4) | lo));
                i += 2;
                continue;
            }
        }
        out.push_back(raw[i]);
    }
    return out;
}

// Whole-token decimal port; anything else (sign, junk, overflow) is 0, which the
// endpoint check rejects.
static long parsePort(const std::string& text) {
    if (text.empty() || text.size() > 5) return 0;
    long port = 0;
    for (const char c : text) {
        if (std::isdigit(static_cast<unsigned char>(c)) == 0) return 0;
        port = port * 10 + (c - '0');
    }
    return port;
}

namespace quantap_dmr {

bool splitURI(const std::string& uri, URIParts* out) {
    const size_t sep = uri.find("://");
    if (sep == std::string::npos || sep == 0) return false;
    out->scheme = uri.substr(0, sep);
    const size_t authStart = sep + 3;
    size_t authEnd = uri.find_first_of("/?#", authStart);
    if (authEnd == std::string::npos) authEnd = uri.size();
    std::string auth = uri.substr(authStart, authEnd - authStart);
    const size_t at = auth.rfind('@');
    if (at != std::string::npos) auth = auth.substr(at + 1);
    std::string hostPort = auth;
    out->hasPort = 0;
    out->port = 0;
    if (!auth.empty() && auth[0] == '[') {
        const size_t close = auth.find(']');
        if (close == std::string::npos) return false;
        out->host = auth.substr(1, close - 1);
        hostPort = auth.substr(close + 1);
        if (!hostPort.empty() && hostPort[0] == ':') {
            out->hasPort = 1;
            out->port = parsePort(hostPort.substr(1));
        }
    } else {
        const size_t colon = auth.rfind(':');
        out->host = colon == std::string::npos ? auth : auth.substr(0, colon);
        if (colon != std::string::npos && colon + 1 < auth.size()) {
            out->hasPort = 1;
            out->port = parsePort(auth.substr(colon + 1));
        }
    }
    size_t pathEnd = uri.find_first_of("?#", authEnd);
    if (pathEnd == std::string::npos) pathEnd = uri.size();
    const std::string rawPath = uri.substr(authEnd, pathEnd - authEnd);
    out->path = percentDecode(rawPath);
    out->encodedLower = quantap::textOps::lower(rawPath);
    return true;
}

int uriCheck(QuantapDMRState* r, const std::string& uri, const char* lanIPv4, URIParts* parts, std::string* path, int* port) {
    if (!splitURI(uri, parts) || parts->host.empty()) return 1;
    int outPort = 0;
    const bool portOK =
        quantap_dmr_stream_uri_endpoint_port(parts->hasPort, static_cast<int>(parts->port), &outPort) != 0 &&
        outPort > 0 && outPort <= 65535;
    if (quantap_dmr_stream_uri_allows(
            parts->scheme.c_str(),
            parts->host.c_str(),
            portOK ? 1 : 0,
            portOK ? outPort : 0,
            lanIPv4,
            streamPort(r)) == 0)
        return 1;
    std::vector<char> buf(std::max<size_t>(parts->path.size(), 16) + 16, '\0');
    if (quantap_dmr_stream_uri_request_path(
            parts->path.c_str(), parts->encodedLower.c_str(), buf.data(), static_cast<int>(buf.size())) == 0)
        return 2;
    *path = buf.data();
    if (!portOK) return 3;
    *port = outPort;
    return 0;
}

} // namespace quantap_dmr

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

    PullJob() = default;
    PullJob(const PullJob&) = delete;
    PullJob& operator=(const PullJob&) = delete;
    ~PullJob() { quantap_http_tcp_connection_release(conn); }
};

struct SendJob {
    std::shared_ptr<QuantapDMRState> state;
    std::string request;
};

bool live(const PullJob* job) {
    if (job == nullptr || !job->state || !job->state->alive.load(std::memory_order_acquire)) {
        return false;
    }
    std::lock_guard<std::mutex> guard(job->state->lock);
    return job->token == job->state->generation;
}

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
    {
        std::lock_guard<std::mutex> guard(r->lock);
        if (generation != r->generation) return;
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
    if (bridgeLen > 0) {
        QuantapDMREvent ev{};
        ev.bytes = bridge;
        ev.len = static_cast<int32_t>(bridgeLen);
        quantap_dmr::emit(r, quantapDMREventWrite, ev);
    }
    if (emitLen > 0 && emitPtr != nullptr) {
        QuantapDMREvent ev{};
        ev.bytes = emitPtr;
        ev.len = static_cast<int32_t>(emitLen);
        quantap_dmr::emit(r, quantapDMREventWrite, ev);
    }
}

void ingest(QuantapDMRState* r, const uint8_t* data, size_t len, uint64_t generation) {
    std::unique_lock<std::mutex> guard(r->lock);
    if (generation != r->generation) return;
    if (r->state != quantapDMRStatePlaying && r->state != quantapDMRStatePausedPlayback) return;
    if (r->headerReady) {
        guard.unlock();
        writeAligned(r, data, len, generation);
        return;
    }
    r->header.insert(r->header.end(), data, data + len);
    if (r->header.size() > kMaxHeaderBytes) {
        guard.unlock();
        quantap_dmr::note(r, 1, "DMR WAV header too large");
        quantap_dmr::stopPull(r);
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
    QuantapDMREvent ev{};
    ev.fromHint = hasFmt != 0 ? 0 : 1;
    ev.rate = static_cast<double>(rate);
    ev.bits = depth;
    ev.channels = channels;
    guard.unlock();
    // A new WAV header always resets the play ring so bpf matches the stream.
    const int bpf = std::max(quantap_dmr::emit(r, quantapDMREventReset, ev), 1);
    {
        std::lock_guard<std::mutex> bpfGuard(r->lock);
        if (generation == r->generation) r->bytesPerFrame = bpf;
    }
    quantap_dmr::emit(r, quantapDMREventSink, ev);
    if (!leftover.empty()) writeAligned(r, leftover.data(), leftover.size(), generation);
}

std::string firstLine(const std::string& head) {
    size_t start = 0;
    while (start < head.size() && (head[start] == '\r' || head[start] == '\n')) ++start;
    size_t end = start;
    while (end < head.size() && head[end] != '\r' && head[end] != '\n') ++end;
    return end > start ? head.substr(start, end - start) : head;
}

void onReceive(const uint8_t* data, int32_t len, int32_t complete, int32_t error, void* ctx);

void receiveNext(std::unique_ptr<PullJob> job) {
    QuantapHTTPTcpConnection* conn = job->conn;
    quantap_http_tcp_connection_receive(conn, 1, 65536, onReceive, job.release());
}

void onReceive(const uint8_t* data, int32_t len, int32_t complete, int32_t error, void* ctx) {
    auto job = std::unique_ptr<PullJob>(static_cast<PullJob*>(ctx));
    if (!live(job.get())) return;
    QuantapDMRState* r = job->state.get();
    if (error != 0) {
        quantap_dmr::note(r, 1, "DMR GET read failed (errno " + std::to_string(error) + ")");
        quantap_dmr::stopPull(r);
        return;
    }
    if (data != nullptr && len > 0) {
        if (job->headersDone) {
            ingest(r, data, static_cast<size_t>(len), job->token);
        } else {
            job->pending.insert(job->pending.end(), data, data + len);
            if (job->pending.size() > kMaxHeaderBytes) {
                quantap_dmr::note(r, 1, "DMR GET headers too large");
                quantap_dmr::stopPull(r);
                return;
            }
            int32_t offset = 0;
            if (quantap_http_read_header_end_offset(
                    job->pending.data(), static_cast<int32_t>(job->pending.size()), &job->cursor, &offset) != 0 &&
                offset >= 0) {
                const std::string head(job->pending.begin(), job->pending.begin() + offset);
                if (quantap_http_status_code_parse(head.c_str()) != 200) {
                    quantap_dmr::note(r, 1, "DMR GET " + firstLine(head));
                    quantap_dmr::stopPull(r);
                    return;
                }
                const size_t bodyAt = std::min(job->pending.size(), static_cast<size_t>(offset) + 4);
                std::vector<uint8_t> body(job->pending.begin() + static_cast<long>(bodyAt), job->pending.end());
                job->headersDone = true;
                job->pending.clear();
                if (!body.empty()) ingest(r, body.data(), body.size(), job->token);
            }
        }
    }
    if (complete != 0) {
        if (!job->headersDone) quantap_dmr::stopPull(r);
        return;
    }
    receiveNext(std::move(job));
}

void onSent(int32_t status, void* ctx) {
    auto send = std::unique_ptr<SendJob>(static_cast<SendJob*>(ctx));
    if (!send) return;
    if (status != 0 && send->state && send->state->alive.load(std::memory_order_acquire)) {
        quantap_dmr::note(send->state.get(), 1, "DMR GET send failed (errno " + std::to_string(status) + ")");
    }
}

void onConnect(int32_t ready, void* ctx) {
    auto job = std::unique_ptr<PullJob>(static_cast<PullJob*>(ctx));
    if (!live(job.get())) return;
    QuantapDMRState* r = job->state.get();
    if (ready == 0 || job->conn == nullptr) {
        quantap_dmr::note(r, 1, "DMR GET failed: connect");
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
        r->header.clear();
        r->carry.clear();
        r->bytesReceived = 0;
        r->publishedBytes.store(0, std::memory_order_release);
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
    job->conn =
        quantap_http_tcp_client_connect(job->host.c_str(), static_cast<uint16_t>(port), r->queue, onConnect, job.get());
    if (job->conn == nullptr) {
        // onConnect does not run for a refused create.
        note(r, 1, "DMR GET failed: connect");
        return -1;
    }
    PullJob* armed = job.release();
    (void)armed;
    note(r, 0, "DMR Play — GET " + uri);
    return 0;
}

} // namespace quantap_dmr
