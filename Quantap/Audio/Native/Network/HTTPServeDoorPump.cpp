#include "QuantapNow.h"
#include "HTTPServeDoorInternal.hpp"
#include <memory>
#include "HTTPIdleRearm.h"
#include "AudioDeadlinePolicy.h"
#include "FixedText.hpp"
#include "HTTPStreamMath.h"
#include "HTTPStreamPump.h"
#include "PCMFanoutRT.h"
#include "SerialQueueDispatch.hpp"
#include <dispatch/dispatch.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <algorithm>
#include <cmath>
#include <vector>
#include "HTTPServeDoor.h"
#include "TextOps.hpp"
#include "UPnPDoor.h"
#include <cstring>
#include <string>
#include <string_view>

namespace {

void liveFormat(const QuantapPCMHTTPServer* server, double* rate, int* bits, int* channels, int* contentBpf, int* ringBpf) {
    double loadedRate = 0;
    int loadedBits = 0, loadedCh = 0, loadedRing = 0;
    if (quantap_http_packed_pipe_load(&loadedRate, &loadedBits, &loadedCh, &loadedRing) != 0 &&
        loadedRate >= quantap_pcm_min_rate()) {
        *rate = loadedRate;
        *bits = loadedBits > 0 ? loadedBits : server->bits;
        *channels = loadedCh > 0 ? loadedCh : server->channels;
        const int useBits = *bits > 0 ? *bits : 16;
        const int useCh = *channels > 0 ? *channels : 2;
        *ringBpf = loadedRing > 0 ? loadedRing : quantap_stream_bytes_per_frame(useCh, useBits);
        *contentBpf = quantap_stream_bytes_per_frame(useCh, useBits);
        return;
    }
    *rate = server->rate;
    *bits = server->bits;
    *channels = server->channels;
    *contentBpf = std::max(server->contentBpf, 1);
    *ringBpf = std::max(server->ringBpf, 1);
}

void writePrelude(QuantapPCMHTTPServer* server, std::vector<uint8_t>& head, int includeWAV) {
    head.reserve(256 + 44);
    double rate = 0;
    int bits = 0, channels = 0, contentBpf = 0, ringBpf = 0;
    liveFormat(server, &rate, &bits, &channels, &contentBpf, &ringBpf);
    (void)ringBpf;
    char mime[128];
    quantap_stream_dlna_mime(bits, quantap_stream_frames_per_second(rate), channels, mime, 128);
    char ctype[128];
    quantap_http_stream_body_content_type(server->streamBody, mime, ctype, 128);
    char prelude[512];
    const int n = server->chunked != 0
                      ? quantap_http_serve_stream_prelude_write_chunked(prelude, 512, ctype)
                      : quantap_http_serve_stream_prelude_write(prelude, 512, ctype);
    if (n > 0) {
        const auto* u = reinterpret_cast<const uint8_t*>(prelude);
        head.insert(head.end(), u, u + n);
    }
    if (!includeWAV || quantap_http_stream_body_sends_wav_header(server->streamBody) == 0) return;
    uint8_t wav[44];
    const int fps = quantap_stream_frames_per_second(rate);
    const int w = server->isFloat != 0
                      ? quantap_wav_header_write_ieee_float(
                            wav, 44, channels, fps, contentBpf, bits, server->wavUnknown)
                      : quantap_wav_header_write(
                            wav, 44, channels, fps, contentBpf, bits, server->wavUnknown);
    if (w > 0) {
        if (server->chunked != 0) {
            char chdr[32];
            const int cn = quantap_http_chunk_header_write(chdr, sizeof(chdr), w);
            if (cn > 0) {
                for (int i = 0; i < cn; ++i) head.push_back(static_cast<uint8_t>(chdr[i]));
            }
            head.insert(head.end(), wav, wav + w);
            head.push_back('\r');
            head.push_back('\n');
        } else {
            head.insert(head.end(), wav, wav + w);
        }
    }
}

void armScratch(QuantapPCMHTTPServer* server, int contentBpf) {
    const int n = std::max(quantap_http_pump_scratch_arm_bytes(std::max(contentBpf, 1)), 64);
    if (static_cast<int>(server->scratch.size()) < n) server->scratch.resize(static_cast<size_t>(n));
}

void schedulePump(
    QuantapPCMHTTPServer* server,
    QuantapHTTPTcpConnection* conn,
    double delay,
    std::unique_ptr<QuantapPCMHTTPPumpJob> job);

QuantapPCMHTTPServer* liveJobServer(const QuantapPCMHTTPPumpJob* job) {
    if (job == nullptr || !job->alive || !job->alive->load(std::memory_order_acquire)) {
        return nullptr;
    }
    return job->server;
}

void pcmHTTPOnSend(int32_t status, void* context) {
    const bool ok = status == 0;
    auto job = std::unique_ptr<QuantapPCMHTTPPumpJob>(static_cast<QuantapPCMHTTPPumpJob*>(context));
    QuantapPCMHTTPServer* server = liveJobServer(job.get());
    if (server == nullptr) return;
    if (!ok) {
        if (server->live == job->conn) quantap_pcmhttp_server_drop_live(server);
        return;
    }
    if (job->generation != server->generation || server->live != job->conn) return;
    QuantapHTTPTcpConnection* conn = job->conn;
    schedulePump(server, conn, 0, std::move(job));
}

void pcmHTTPPump(void* context) {
    auto job = std::unique_ptr<QuantapPCMHTTPPumpJob>(static_cast<QuantapPCMHTTPPumpJob*>(context));
    QuantapPCMHTTPServer* server = liveJobServer(job.get());
    if (server == nullptr) return;
    QuantapHTTPTcpConnection* conn = job->conn;
    if (job->generation != server->generation || server->live != conn || conn == nullptr) return;
    // TLS is per pump thread; stream-arm on the control path cannot pre-size it.
    quantap_pcm_ring_sink_scratch_reserve(quantap_pcm_ring_sink_scratch_arm_bytes());
    const double now = quantap_now_sec();
    server->lastPumpAt.store(now, std::memory_order_release);
    double rate = 0;
    int bits = 0, channels = 0, contentBpf = 0, ringBpf = 0;
    liveFormat(server, &rate, &bits, &channels, &contentBpf, &ringBpf);
    (void)bits;
    (void)channels;
    double buffered = 0, liveTarget = 0;
    if (server->ring.secondsFn != nullptr) {
        buffered = server->ring.secondsFn(0, server->ring.ctx);
        liveTarget = server->ring.secondsFn(1, server->ring.ctx);
    }
    QuantapHTTPPumpDecision decision{};
    quantap_http_pump_decide(
        &decision,
        now - server->sendBudgetAt.load(std::memory_order_acquire),
        contentBpf,
        quantap_stream_frames_per_second(rate),
        server->sendBudgetBytes,
        server->preroll,
        buffered,
        liveTarget);
    if (decision.phase == quantapHTTPPumpPhaseWait) {
        schedulePump(server, conn, decision.delaySeconds, std::move(job));
        return;
    }
    if (decision.phase == quantapHTTPPumpPhaseDropWait) {
        if (server->ring.dropFn != nullptr) server->ring.dropFn(0, 0, server->ring.ctx);
        schedulePump(server, conn, decision.delaySeconds, std::move(job));
        return;
    }
    constexpr size_t kChunkHeadroom = 32;
    const int want = decision.wantBytes;
    const int armed = quantap_http_pump_scratch_arm_bytes(contentBpf);
    const int need = armed > 0 && want > armed ? armed : want;
    const int curPayload = static_cast<int>(server->scratch.size() > kChunkHeadroom + 2
                                                ? server->scratch.size() - kChunkHeadroom - 2
                                                : 0);
    const int cap = quantap_http_pump_scratch_cap(curPayload, need);
    if (cap > curPayload) server->scratch.resize(kChunkHeadroom + static_cast<size_t>(cap) + 2);
    uint8_t* payload = server->scratch.data() + kChunkHeadroom;
    int got = 0;
    if (server->ring.readFn != nullptr && need > 0) {
        got = server->ring.readFn(payload, need, contentBpf, ringBpf, server->ring.ctx);
    }
    if (got <= 0) {
        schedulePump(server, conn, quantap_http_pump_idle_delay_seconds(now - server->lastChunkAt.load(std::memory_order_acquire)), std::move(job));
        return;
    }
    server->lastChunkAt.store(now, std::memory_order_release);
    const int sendN = quantap_http_pump_scratch_send_bytes(cap, got);
    // DLNA/RFC 2586 audio/L16 and audio/L24 require big-endian (network byte order) PCM.
    if (server->streamBody == quantapHTTPStreamBodyLPCM && sendN > 0) {
        const int bps = (channels > 0 && contentBpf > 0) ? (contentBpf / channels) : (bits / 8);
        if (bps == 2) {
            for (int off = 0; off + 1 < sendN; off += 2) {
                std::swap(payload[off], payload[off + 1]);
            }
        } else if (bps == 3) {
            for (int off = 0; off + 2 < sendN; off += 3) {
                std::swap(payload[off], payload[off + 2]);
            }
        } else if (bps == 4) {
            for (int off = 0; off + 3 < sendN; off += 4) {
                std::swap(payload[off], payload[off + 3]);
                std::swap(payload[off + 1], payload[off + 2]);
            }
        }
    }
    server->sendBudgetBytes += sendN;
    server->bytesSent.store(quantap_http_stream_advance_bytes_sent(server->bytesSent.load(std::memory_order_acquire), sendN), std::memory_order_release);
    if (server->chunked != 0 && sendN > 0) {
        char chdr[32];
        const int cn = quantap_http_chunk_header_write(chdr, sizeof(chdr), sendN);
        if (cn > 0 && static_cast<size_t>(cn) <= kChunkHeadroom) {
            uint8_t* start = payload - cn;
            std::memcpy(start, chdr, static_cast<size_t>(cn));
            payload[sendN] = '\r';
            payload[sendN + 1] = '\n';
            quantap_http_tcp_connection_send(conn, start, cn + sendN + 2, pcmHTTPOnSend, job.release());
            return;
        }
    }
    quantap_http_tcp_connection_send(conn, payload, sendN, pcmHTTPOnSend, job.release());
}

void schedulePump(
    QuantapPCMHTTPServer* server,
    QuantapHTTPTcpConnection* conn,
    double delay,
    std::unique_ptr<QuantapPCMHTTPPumpJob> job) {
    if (server == nullptr || conn == nullptr || server->live != conn) return;
    if (!job) job = std::make_unique<QuantapPCMHTTPPumpJob>();
    job->server = server;
    job->alive = server->alive;
    job->conn = conn;
    job->generation = server->generation;
    job->bytes = 0;
    if (delay <= 0.0) {
        dispatch_async_f(server->queue, job.release(), pcmHTTPPump);
        return;
    }
    const dispatch_time_t when =
        dispatch_time(DISPATCH_TIME_NOW, static_cast<int64_t>(delay * 1e9));
    dispatch_after_f(when, server->queue, job.release(), pcmHTTPPump);
}

void pcmHTTPOnPrelude(int32_t status, void* context) {
    const bool ok = status == 0;
    auto job = std::unique_ptr<QuantapPCMHTTPPumpJob>(static_cast<QuantapPCMHTTPPumpJob*>(context));
    QuantapPCMHTTPServer* server = liveJobServer(job.get());
    if (server == nullptr) return;
    if (ok && job->bytes > 0) server->bytesSent.fetch_add(job->bytes, std::memory_order_acq_rel);
    if (!ok || job->generation != server->generation || server->live != job->conn) {
        if (!ok && server->live == job->conn && job->generation == server->generation) {
            quantap_pcmhttp_server_drop_live(server);
        }
        return;
    }
    QuantapHTTPTcpConnection* conn = job->conn;
    schedulePump(server, conn, 0, std::move(job));
}

void pcmHTTPOnHead(int32_t status, void* context) {
    const bool ok = status == 0;
    auto job = std::unique_ptr<QuantapPCMHTTPPumpJob>(static_cast<QuantapPCMHTTPPumpJob*>(context));
    if (!job) return;
    if (QuantapPCMHTTPServer* server = liveJobServer(job.get()); ok && job->bytes > 0 && server != nullptr) {
        server->bytesSent.fetch_add(job->bytes, std::memory_order_acq_rel);
    }
    if (job->conn != nullptr) quantap_http_tcp_connection_cancel(job->conn);
}

void dropLiveOnQueue(QuantapPCMHTTPServer* server) {
    if (server == nullptr) return;
    server->generation += 1;
    if (server->live != nullptr) {
        quantap_http_tcp_connection_cancel(server->live);
        quantap_http_tcp_connection_release(server->live);
        server->live = nullptr;
    }
    server->hasLive.store(0, std::memory_order_release);
    quantap_http_live_get_clear();
    server->clients.store(0, std::memory_order_release);
}

} // namespace

extern "C" {

QuantapPCMHTTPServer* quantap_pcmhttp_server_create(dispatch_queue_t queue) {
    auto serverOwned = std::make_unique<QuantapPCMHTTPServer>();
    QuantapPCMHTTPServer* server = serverOwned.get();
    server->queue = queue;
    if (queue != nullptr) {
        quantap::support::tagSerialQueue(queue);
        dispatch_retain(queue);
    }
    quantap_pcmhttp_server_register_live(server);
    return serverOwned.release();
}

void quantap_pcmhttp_server_destroy(QuantapPCMHTTPServer* server) {
    if (server == nullptr) return;
    server->alive->store(false, std::memory_order_release);
    dispatch_queue_t queue = server->queue;
    quantap::support::runSyncOnSerialQueue(queue, [&]() {
        server->ring = QuantapPCMHTTPRingOps{};
        dropLiveOnQueue(server);
    });
    server->queue = nullptr;
    quantap_pcmhttp_server_unregister_live(server);
    {
        auto owned = std::unique_ptr<QuantapPCMHTTPServer>(server);
    }
    if (queue != nullptr) dispatch_release(queue);
}

void quantap_pcmhttp_server_drop_live(QuantapPCMHTTPServer* server) {
    if (server == nullptr) return;
    quantap::support::runSyncOnSerialQueue(server->queue, [&]() { dropLiveOnQueue(server); });
}

void quantap_pcmhttp_server_serve_stream(QuantapPCMHTTPServer* server, QuantapHTTPTcpConnection* conn) {
    if (server == nullptr || conn == nullptr) return;
    quantap_pcmhttp_server_drop_live(server);
    const double lead =
        quantap_http_pace_loopback_lead_seconds() + quantap_http_pump_loopback_lead_slack_seconds();
    if (server->ring.dropFn != nullptr) {
        if (server->preroll > lead)
            server->ring.dropFn(2, server->preroll, server->ring.ctx);
        else
            server->ring.dropFn(1, 0, server->ring.ctx);
    }
    quantap_http_tcp_connection_retain(conn);
    server->live = conn;
    server->hasLive.store(1, std::memory_order_release);
    quantap_http_tcp_connection_bind_live_get(server->live);
    server->clients.store(1, std::memory_order_release);
    const double now = quantap_now_sec();
    server->sendBudgetAt.store(now, std::memory_order_release);
    server->sendBudgetBytes = 0;
    server->lastChunkAt.store(-1e15, std::memory_order_release);
    server->lastPumpAt.store(now, std::memory_order_release);
    [[maybe_unused]] double rate = 0;
    [[maybe_unused]] int bits = 0, channels = 0, contentBpf = 0, ringBpf = 0;
    liveFormat(server, &rate, &bits, &channels, &contentBpf, &ringBpf);
    armScratch(server, contentBpf);
    std::vector<uint8_t> head;
    writePrelude(server, head, 1);
    auto job = std::make_unique<QuantapPCMHTTPPumpJob>(QuantapPCMHTTPPumpJob{
        server, server->alive, server->live, server->generation, static_cast<int32_t>(head.size())});
    if (head.empty()) {
        schedulePump(server, server->live, 0, std::move(job));
        return;
    }
    quantap_http_tcp_connection_send(
        server->live, head.data(), static_cast<int>(head.size()), pcmHTTPOnPrelude, job.release());
}

void quantap_pcmhttp_server_send_stream_head(QuantapPCMHTTPServer* server, QuantapHTTPTcpConnection* conn) {
    if (server == nullptr || conn == nullptr) return;
    std::vector<uint8_t> head;
    writePrelude(server, head, 0);
    if (head.empty()) {
        quantap_http_tcp_connection_cancel(conn);
        return;
    }
    auto job = std::make_unique<QuantapPCMHTTPPumpJob>(QuantapPCMHTTPPumpJob{
        server, server->alive, conn, server->generation, static_cast<int32_t>(head.size())});
    quantap_http_tcp_connection_send(
        conn, head.data(), static_cast<int>(head.size()), pcmHTTPOnHead, job.release());
}

} // extern "C"

namespace {

int32_t append(char* out, int32_t cap, int32_t used, const char* text) {
    if (out == nullptr || text == nullptr || used < 0) return -1;
    const int32_t n = static_cast<int32_t>(std::strlen(text));
    if (n < 0 || used > cap || n > cap - used) return -1;
    std::memcpy(out + used, text, static_cast<size_t>(n));
    return used + n;
}

int32_t appendInt(char* out, int32_t cap, int32_t used, int32_t value) {
    char buf[16];
    const auto wrote = formatInto(buf, "{}", static_cast<int>(value));
    if (wrote.truncated) {
        return -1;
    }
    return append(out, cap, used, buf);
}

struct ReasonRow {
    int32_t status;
    const char* reason;
};

constexpr ReasonRow kReasonDefault[] = {
    {200, "OK"},
    {404, "Not Found"},
    {405, "Method Not Allowed"},
    {500, "Internal Server Error"},
};

const char* lookupReason(int32_t status) {
    for (const ReasonRow& row : kReasonDefault) {
        if (row.status == status) {
            return row.reason;
        }
    }
    return status >= 400 ? "Error" : "OK";
}

using quantap::textOps::isLineWs;
using quantap::textOps::trim;

int copyTrimmedLine(const char* raw, char* out, int cap) {
    if (out == nullptr || cap <= 0) return 0;
    out[0] = 0;
    if (raw == nullptr) return 0;
    const std::string_view t = trim(std::string_view(raw), isLineWs);
    return copyBytesNeed(t.data(), static_cast<int>(t.size()), out, cap);
}

const char* mimeOrEmpty(const char* dlnaMime) {
    return dlnaMime != nullptr ? dlnaMime : "";
}

int escapeXML(const char* raw, char* out, int cap) {
    if (raw == nullptr) raw = "";
    return quantap_upnp_xml_escape(raw, static_cast<int>(std::strlen(raw)), out, cap);
}

} // namespace

extern "C" const char* quantap_http_serve_reason(int32_t status) {
    return lookupReason(status);
}

extern "C" const char* quantap_http_serve_xml_content_type(void) {
    return "text/xml; charset=\"utf-8\"";
}

extern "C" const char* quantap_http_serve_text_plain_content_type(void) {
    return "text/plain";
}

extern "C" const char* quantap_http_serve_not_found_body(void) {
    return "not found";
}

extern "C" const char* quantap_http_serve_allow_header(void) {
    return "GET, HEAD, POST";
}

extern "C" int32_t quantap_http_serve_header_write(
    char* out,
    int32_t out_cap,
    int32_t status,
    const char* reason,
    const char* content_type,
    int32_t body_count,
    int32_t close,
    const char* extras) {
    if (out == nullptr || reason == nullptr || content_type == nullptr) return -1;
    if (out_cap <= 0 || body_count < 0) return -1;

    int32_t used = 0;
    used = append(out, out_cap, used, "HTTP/1.1 ");
    if (used < 0) return -1;
    used = appendInt(out, out_cap, used, status);
    if (used < 0) return -1;
    used = append(out, out_cap, used, " ");
    if (used < 0) return -1;
    used = append(out, out_cap, used, reason);
    if (used < 0) return -1;
    used = append(out, out_cap, used, "\r\nContent-Type: ");
    if (used < 0) return -1;
    used = append(out, out_cap, used, content_type);
    if (used < 0) return -1;
    used = append(out, out_cap, used, "\r\nContent-Length: ");
    if (used < 0) return -1;
    used = appendInt(out, out_cap, used, body_count);
    if (used < 0) return -1;
    used = append(out, out_cap, used, "\r\n");
    if (used < 0) return -1;
    if (close != 0) {
        used = append(out, out_cap, used, "Connection: close\r\n");
        if (used < 0) return -1;
    }
    if (extras != nullptr && extras[0] != '\0') {
        used = append(out, out_cap, used, extras);
        if (used < 0) return -1;
    }
    used = append(out, out_cap, used, "\r\n");
    return used;
}

namespace {

int32_t writeStreamPrelude(char* out, int32_t out_cap, const char* content_type, const char* tail) {
    if (out == nullptr || content_type == nullptr || out_cap <= 0) return -1;
    int32_t used = 0;
    used = append(out, out_cap, used, "HTTP/1.1 200 OK\r\nContent-Type: ");
    if (used < 0) return -1;
    used = append(out, out_cap, used, content_type);
    if (used < 0) return -1;
    used = append(out, out_cap, used, "\r\ntransferMode.dlna.org: Streaming\r\nAccept-Ranges: none\r\ncontentFeatures.dlna.org: ");
    if (used < 0) return -1;
    const int wav = std::strstr(content_type, "wav") != nullptr || std::strstr(content_type, "WAV") != nullptr;
    used = append(
        out,
        out_cap,
        used,
        wav != 0 ? "DLNA.ORG_PN=WAV;DLNA.ORG_OP=00;DLNA.ORG_CI=0;DLNA.ORG_FLAGS=01700000000000000000000000000000"
                 : "DLNA.ORG_PN=LPCM;DLNA.ORG_OP=00;DLNA.ORG_CI=0;DLNA.ORG_FLAGS=01700000000000000000000000000000");
    if (used < 0) return -1;
    return append(out, out_cap, used, tail);
}

} // namespace

extern "C" int32_t quantap_http_serve_stream_prelude_write(
    char* out,
    int32_t out_cap,
    const char* content_type) {
    return writeStreamPrelude(
        out, out_cap, content_type, "\r\nConnection: close\r\nCache-Control: no-cache\r\n\r\n");
}

extern "C" int32_t quantap_http_serve_stream_prelude_write_chunked(
    char* out,
    int32_t out_cap,
    const char* content_type) {
    return writeStreamPrelude(
        out, out_cap, content_type, "\r\nTransfer-Encoding: chunked\r\nConnection: close\r\nCache-Control: no-cache\r\n\r\n");
}

extern "C" int32_t quantap_http_chunk_header_write(
    char* out,
    int32_t out_cap,
    int32_t chunk_len) {
    if (out == nullptr || out_cap <= 0 || chunk_len < 0) return -1;
    if (chunk_len == 0) {
        return append(out, out_cap, 0, "0\r\n\r\n");
    }
    char buf[32];
    const int n = snprintf(buf, sizeof(buf), "%x\r\n", static_cast<unsigned int>(chunk_len));
    if (n <= 0 || n >= static_cast<int>(sizeof(buf))) return -1;
    return append(out, out_cap, 0, buf);
}

extern "C" int quantap_http_stream_body_sends_wav_header(int body) {
    return body == quantapHTTPStreamBodyWAV ? 1 : 0;
}

extern "C" int quantap_http_stream_body_stream_path(int body, char* out, int cap) {
    return copyCStrOrFail(out, cap, body == quantapHTTPStreamBodyLPCM ? "stream.lpcm" : "stream.wav");
}

extern "C" int quantap_http_stream_body_content_type(int body, const char* dlnaMime, char* out, int cap) {
    if (body == quantapHTTPStreamBodyLPCM) return copyCStrOrFail(out, cap, mimeOrEmpty(dlnaMime));
    return copyCStrOrFail(out, cap, "audio/wav");
}

extern "C" int quantap_http_stream_body_protocol_info(int body, const char* dlnaMime, char* out, int cap) {
    if (body == quantapHTTPStreamBodyLPCM) {
        char buf[256];
        (void)formatInto(buf, "http-get:*:{}:DLNA.ORG_PN=LPCM;DLNA.ORG_OP=00", mimeOrEmpty(dlnaMime));
        return copyCStrOrFail(out, cap, buf);
    }
    return copyCStrOrFail(out, cap, "http-get:*:audio/wav:DLNA.ORG_PN=WAV;DLNA.ORG_OP=00");
}

extern "C" int quantap_http_stream_body_didl_lite(
    int body,
    const char* streamURL,
    const char* dlnaMime,
    const char* title,
    const char* artist,
    char* out,
    int cap) {
    char proto[256];
    if (quantap_http_stream_body_protocol_info(body, dlnaMime, proto, static_cast<int>(sizeof proto)) <= 0) {
        return copyCStrOrFail(out, cap, "");
    }
    char titleTrim[256];
    copyTrimmedLine(title, titleTrim, static_cast<int>(sizeof titleTrim));
    if (titleTrim[0] == 0) copyCStr(titleTrim, sizeof titleTrim, "Quantap");
    char artistTrim[256];
    copyTrimmedLine(artist, artistTrim, static_cast<int>(sizeof artistTrim));
    char titleEsc[512];
    char artistEsc[512];
    titleEsc[0] = 0;
    artistEsc[0] = 0;
    const int titleNeed = escapeXML(titleTrim, titleEsc, static_cast<int>(sizeof titleEsc));
    if (titleNeed <= 0 || titleNeed > static_cast<int>(sizeof titleEsc)) {
        copyCStr(titleEsc, sizeof titleEsc, "Quantap");
    }
    if (artistTrim[0] != 0) {
        const int artistNeed = escapeXML(artistTrim, artistEsc, static_cast<int>(sizeof artistEsc));
        if (artistNeed <= 0 || artistNeed > static_cast<int>(sizeof artistEsc)) artistEsc[0] = 0;
    }
    const char* url = streamURL != nullptr ? streamURL : "";
    char urlEsc[2048];
    const int urlNeed = escapeXML(url, urlEsc, static_cast<int>(sizeof urlEsc));
    if (urlNeed <= 0 || urlNeed > static_cast<int>(sizeof urlEsc)) return 0;
    std::string artistXML;
    if (artistEsc[0] != 0) {
        artistXML = "\n            <dc:creator>";
        artistXML += artistEsc;
        artistXML += "</dc:creator>\n            <upnp:artist>";
        artistXML += artistEsc;
        artistXML += "</upnp:artist>";
    }
    std::string didl;
    didl.reserve(1024);
    didl += "<DIDL-Lite xmlns=\"urn:schemas-upnp-org:metadata-1-0/DIDL-Lite/\" "
            "xmlns:dc=\"http://purl.org/dc/elements/1.1/\" "
            "xmlns:upnp=\"urn:schemas-upnp-org:metadata-1-0/upnp/\">\n"
            "  <item id=\"1\" parentID=\"0\" restricted=\"1\">\n"
            "    <dc:title>";
    didl += titleEsc;
    didl += "</dc:title>";
    didl += artistXML;
    didl += "\n    <upnp:class>object.item.audioItem.audioBroadcast</upnp:class>\n"
            "    <res protocolInfo=\"";
    didl += proto;
    didl += "\">";
    didl += urlEsc;
    didl += "</res>\n"
            "  </item>\n"
            "</DIDL-Lite>";
    return copyCStrOrFail(out, cap, didl.c_str());
}

extern "C" void quantap_pcmhttp_server_push_state(
    QuantapPCMHTTPServer* server,
    double rate,
    int bits,
    int channels,
    int content_bpf,
    int ring_bpf,
    int is_float,
    int stream_body,
    int wav_unknown,
    double preroll,
    const char* title,
    const char* artist,
    const char* protocol_info,
    const char* uuid,
    const char* friendly_name,
    const char* manufacturer,
    uint16_t port) {
    if (server == nullptr) return;
    quantap_pcmhttp_server_set_format(server, rate, bits, channels, content_bpf, ring_bpf, is_float);
    quantap_pcmhttp_server_set_stream_body(server, stream_body);
    quantap_pcmhttp_server_set_wav_unknown(server, wav_unknown);
    quantap_pcmhttp_server_set_preroll(server, preroll);
    quantap_pcmhttp_server_set_didl(server, title, artist);
    quantap_pcmhttp_server_set_source_protocol(server, protocol_info);
    quantap_pcmhttp_server_set_identity(server, uuid, friendly_name, manufacturer);
    quantap_pcmhttp_server_set_port(server, port);
}

extern "C" {

void quantap_pcmhttp_server_set_ring_ops(QuantapPCMHTTPServer* server, QuantapPCMHTTPRingOps ops) {
    if (server == nullptr) return;
    quantap::support::runSyncOnSerialQueue(server->queue, [&]() { server->ring = ops; });
}

void quantap_pcmhttp_server_set_format(
    QuantapPCMHTTPServer* server, double rate, int bits, int channels, int content_bpf, int ring_bpf, int is_float) {
    if (server == nullptr) return;
    server->rate = rate;
    server->bits = bits;
    server->channels = channels;
    server->contentBpf = content_bpf;
    server->ringBpf = ring_bpf;
    server->isFloat = is_float;
}

void quantap_pcmhttp_server_set_stream_body(QuantapPCMHTTPServer* s, int body) {
    if (s != nullptr) s->streamBody = body;
}
void quantap_pcmhttp_server_set_wav_unknown(QuantapPCMHTTPServer* s, int on) {
    if (s != nullptr) s->wavUnknown = on;
}
void quantap_pcmhttp_server_set_chunked(QuantapPCMHTTPServer* s, int on) {
    if (s != nullptr) s->chunked = on;
}
void quantap_pcmhttp_server_set_preroll(QuantapPCMHTTPServer* s, double sec) {
    if (s != nullptr) s->preroll = sec;
}
void quantap_pcmhttp_server_set_port(QuantapPCMHTTPServer* s, uint16_t port) {
    if (s != nullptr) s->port = port;
}
int quantap_pcmhttp_server_has_live(const QuantapPCMHTTPServer* s) { return s != nullptr && s->hasLive.load(std::memory_order_acquire) != 0 ? 1 : 0; }
int quantap_pcmhttp_server_connected_clients(const QuantapPCMHTTPServer* s) { return s != nullptr ? s->clients.load(std::memory_order_acquire) : 0; }
int64_t quantap_pcmhttp_server_bytes_sent(const QuantapPCMHTTPServer* s) { return s != nullptr ? s->bytesSent.load(std::memory_order_acquire) : 0; }

void quantap_pcmhttp_server_set_didl(QuantapPCMHTTPServer* server, const char* title, const char* artist) {
    if (server == nullptr) return;
    copyCStr(server->didlTitle, title);
    copyCStr(server->didlArtist, artist);
}

void quantap_pcmhttp_server_set_source_protocol(QuantapPCMHTTPServer* server, const char* protocol_info) {
    if (server != nullptr) copyCStr(server->sourceProtocol, protocol_info);
}

void quantap_pcmhttp_server_set_identity(
    QuantapPCMHTTPServer* server, const char* uuid, const char* friendly_name, const char* manufacturer) {
    if (server == nullptr) return;
    copyCStr(server->serverUUID, uuid);
    copyCStr(server->friendly, friendly_name);
    copyCStr(server->manufacturer, manufacturer);
}

int quantap_pcmhttp_server_needs_rearm(const QuantapPCMHTTPServer* server, double now, int pcm_waiting) {
    if (server == nullptr) return 0;
    return quantap_http_pump_stream_needs_rearm(
        server->hasLive.load(std::memory_order_acquire),
        now - server->sendBudgetAt.load(std::memory_order_acquire),
        now - server->lastChunkAt.load(std::memory_order_acquire),
        now - server->lastPumpAt.load(std::memory_order_acquire),
        pcm_waiting);
}

int quantap_pcmhttp_server_url(
    const QuantapPCMHTTPServer* server, const char* host, int which, char* out, int cap) {
    if (server == nullptr || out == nullptr || cap <= 0) return -1;
    char path[64];
    quantap_http_stream_body_stream_path(server->streamBody, path, 64);
    const char* rel = path[0] == '/' ? path + 1 : (path[0] ? path : "stream.wav");
    if (which == 0) {
        return snprintf(out, static_cast<size_t>(cap), "http://127.0.0.1:%u/%s", server->port, rel) < cap ? 0 : -1;
    }
    const char* h = (host != nullptr && host[0] != '\0') ? host : "127.0.0.1";
    if (which == 2) {
        return snprintf(out, static_cast<size_t>(cap), "http://%s:%u/description.xml", h, server->port) < cap ? 0 : -1;
    }
    return snprintf(out, static_cast<size_t>(cap), "http://%s:%u/%s", h, server->port, rel) < cap ? 0 : -1;
}

} // extern "C"
