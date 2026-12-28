#include "QuantapNow.h"
#include "HTTPServeBridgeInternal.hpp"
#include "QuantapPCMWord.hpp"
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
#include "HTTPServeBridge.h"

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

void dropLiveOnQueue(QuantapPCMHTTPServer* server);

QuantapPCMHTTPServer* liveJobServer(const QuantapPCMHTTPPumpJob* job) {
    if (job == nullptr || !job->alive || !job->alive->load(std::memory_order_acquire)) {
        return nullptr;
    }
    return job->server;
}

template <void (*OnQueue)(void*)>
void dispatchJobToServerQueue(std::unique_ptr<QuantapPCMHTTPPumpJob> job) {
    if (!job) return;
    dispatch_queue_t queue = job->serverQueue;
    if (queue == nullptr || quantap::support::isOnSerialQueue(queue)) {
        OnQueue(job.release());
        return;
    }
    // `job` retains `serverQueue` until `OnQueue` destroys it.
    dispatch_async_f(queue, job.release(), OnQueue);
}

void pcmHTTPOnSendOnQueue(void* context) {
    auto job = std::unique_ptr<QuantapPCMHTTPPumpJob>(static_cast<QuantapPCMHTTPPumpJob*>(context));
    QuantapPCMHTTPServer* server = liveJobServer(job.get());
    if (server == nullptr) return;
    quantap_serve::assertServerQueue(server);
    if (job->callbackStatus != 0) {
        if (job->generation == server->generation && server->live == job->conn) {
            dropLiveOnQueue(server);
        }
        return;
    }
    if (job->generation != server->generation || server->live != job->conn) return;
    QuantapHTTPTcpConnection* conn = job->conn;
    schedulePump(server, conn, 0, std::move(job));
}

void pcmHTTPOnSend(int32_t status, void* context) {
    auto job = std::unique_ptr<QuantapPCMHTTPPumpJob>(static_cast<QuantapPCMHTTPPumpJob*>(context));
    if (!job) return;
    job->callbackStatus = status;
    dispatchJobToServerQueue<pcmHTTPOnSendOnQueue>(std::move(job));
}

void pcmHTTPPump(void* context) {
    auto job = std::unique_ptr<QuantapPCMHTTPPumpJob>(static_cast<QuantapPCMHTTPPumpJob*>(context));
    QuantapPCMHTTPServer* server = liveJobServer(job.get());
    if (server == nullptr) return;
    quantap_serve::assertServerQueue(server);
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
        quantap::pcm::swapSampleEndianness(payload, static_cast<size_t>(sendN), bps);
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
    job->setServerQueue(server->queue);
    job->conn = conn;
    job->generation = server->generation;
    job->bytes = 0;
    job->callbackStatus = 0;
    if (delay <= 0.0) {
        dispatch_async_f(server->queue, job.release(), pcmHTTPPump);
        return;
    }
    const dispatch_time_t when =
        dispatch_time(DISPATCH_TIME_NOW, static_cast<int64_t>(delay * 1e9));
    dispatch_after_f(when, server->queue, job.release(), pcmHTTPPump);
}

void pcmHTTPOnPreludeOnQueue(void* context) {
    auto job = std::unique_ptr<QuantapPCMHTTPPumpJob>(static_cast<QuantapPCMHTTPPumpJob*>(context));
    QuantapPCMHTTPServer* server = liveJobServer(job.get());
    if (server == nullptr) return;
    quantap_serve::assertServerQueue(server);
    const bool ok = job->callbackStatus == 0;
    if (ok && job->bytes > 0) server->bytesSent.fetch_add(job->bytes, std::memory_order_acq_rel);
    if (!ok || job->generation != server->generation || server->live != job->conn) {
        if (!ok && server->live == job->conn && job->generation == server->generation) {
            dropLiveOnQueue(server);
        }
        return;
    }
    QuantapHTTPTcpConnection* conn = job->conn;
    schedulePump(server, conn, 0, std::move(job));
}

void pcmHTTPOnPrelude(int32_t status, void* context) {
    auto job = std::unique_ptr<QuantapPCMHTTPPumpJob>(static_cast<QuantapPCMHTTPPumpJob*>(context));
    if (!job) return;
    job->callbackStatus = status;
    dispatchJobToServerQueue<pcmHTTPOnPreludeOnQueue>(std::move(job));
}

void pcmHTTPOnHeadOnQueue(void* context) {
    auto job = std::unique_ptr<QuantapPCMHTTPPumpJob>(static_cast<QuantapPCMHTTPPumpJob*>(context));
    if (!job) return;
    const bool ok = job->callbackStatus == 0;
    if (QuantapPCMHTTPServer* server = liveJobServer(job.get()); server != nullptr) {
        quantap_serve::assertServerQueue(server);
        if (ok && job->bytes > 0) server->bytesSent.fetch_add(job->bytes, std::memory_order_acq_rel);
    }
    if (job->conn != nullptr) quantap_http_tcp_connection_cancel(job->conn);
}

void pcmHTTPOnHead(int32_t status, void* context) {
    auto job = std::unique_ptr<QuantapPCMHTTPPumpJob>(static_cast<QuantapPCMHTTPPumpJob*>(context));
    if (!job) return;
    job->callbackStatus = status;
    dispatchJobToServerQueue<pcmHTTPOnHeadOnQueue>(std::move(job));
}

void dropLiveOnQueue(QuantapPCMHTTPServer* server) {
    if (server == nullptr) return;
    quantap_serve::assertServerQueue(server);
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
    quantap::support::runSyncOnSerialQueue(server->queue, [&]() {
        dropLiveOnQueue(server);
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
        auto job = std::make_unique<QuantapPCMHTTPPumpJob>(
            server, server->alive, server->queue, server->live, server->generation, static_cast<int32_t>(head.size()));
        if (head.empty()) {
            schedulePump(server, server->live, 0, std::move(job));
            return;
        }
        quantap_http_tcp_connection_send(
            server->live, head.data(), static_cast<int>(head.size()), pcmHTTPOnPrelude, job.release());
    });
}

void quantap_pcmhttp_server_send_stream_head(QuantapPCMHTTPServer* server, QuantapHTTPTcpConnection* conn) {
    if (server == nullptr || conn == nullptr) return;
    quantap::support::runSyncOnSerialQueue(server->queue, [&]() {
        std::vector<uint8_t> head;
        writePrelude(server, head, 0);
        if (head.empty()) {
            quantap_http_tcp_connection_cancel(conn);
            return;
        }
        quantap_http_tcp_connection_retain(conn);
        auto job = std::make_unique<QuantapPCMHTTPPumpJob>(
            server, server->alive, server->queue, conn, server->generation, static_cast<int32_t>(head.size()));
        job->ownsConn = true;
        quantap_http_tcp_connection_send(
            conn, head.data(), static_cast<int>(head.size()), pcmHTTPOnHead, job.release());
    });
}

} // extern "C"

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
    quantap::support::runSyncOnSerialQueue(server->queue, [&]() {
        quantap_pcmhttp_server_set_format(server, rate, bits, channels, content_bpf, ring_bpf, is_float);
        quantap_pcmhttp_server_set_stream_body(server, stream_body);
        quantap_pcmhttp_server_set_wav_unknown(server, wav_unknown);
        quantap_pcmhttp_server_set_preroll(server, preroll);
        quantap_pcmhttp_server_set_didl(server, title, artist);
        quantap_pcmhttp_server_set_source_protocol(server, protocol_info);
        quantap_pcmhttp_server_set_identity(server, uuid, friendly_name, manufacturer);
        quantap_pcmhttp_server_set_port(server, port);
    });
}

extern "C" {

void quantap_pcmhttp_server_set_ring_ops(QuantapPCMHTTPServer* server, QuantapPCMHTTPRingOps ops) {
    if (server == nullptr) return;
    quantap::support::runSyncOnSerialQueue(server->queue, [&]() { server->ring = ops; });
}

void quantap_pcmhttp_server_set_format(
    QuantapPCMHTTPServer* server, double rate, int bits, int channels, int content_bpf, int ring_bpf, int is_float) {
    if (server == nullptr) return;
    quantap::support::runSyncOnSerialQueue(server->queue, [&]() {
        server->rate = rate;
        server->bits = bits;
        server->channels = channels;
        server->contentBpf = content_bpf;
        server->ringBpf = ring_bpf;
        server->isFloat = is_float;
    });
}

void quantap_pcmhttp_server_set_stream_body(QuantapPCMHTTPServer* s, int body) {
    if (s != nullptr) quantap::support::runSyncOnSerialQueue(s->queue, [&]() { s->streamBody = body; });
}
void quantap_pcmhttp_server_set_wav_unknown(QuantapPCMHTTPServer* s, int on) {
    if (s != nullptr) quantap::support::runSyncOnSerialQueue(s->queue, [&]() { s->wavUnknown = on; });
}
void quantap_pcmhttp_server_set_chunked(QuantapPCMHTTPServer* s, int on) {
    if (s != nullptr) quantap::support::runSyncOnSerialQueue(s->queue, [&]() { s->chunked = on; });
}
void quantap_pcmhttp_server_set_preroll(QuantapPCMHTTPServer* s, double sec) {
    if (s != nullptr) quantap::support::runSyncOnSerialQueue(s->queue, [&]() { s->preroll = sec; });
}
void quantap_pcmhttp_server_set_port(QuantapPCMHTTPServer* s, uint16_t port) {
    if (s != nullptr) quantap::support::runSyncOnSerialQueue(s->queue, [&]() { s->port = port; });
}
int quantap_pcmhttp_server_has_live(const QuantapPCMHTTPServer* s) { return s != nullptr && s->hasLive.load(std::memory_order_acquire) != 0 ? 1 : 0; }
int quantap_pcmhttp_server_connected_clients(const QuantapPCMHTTPServer* s) { return s != nullptr ? s->clients.load(std::memory_order_acquire) : 0; }
int64_t quantap_pcmhttp_server_bytes_sent(const QuantapPCMHTTPServer* s) { return s != nullptr ? s->bytesSent.load(std::memory_order_acquire) : 0; }

void quantap_pcmhttp_server_set_didl(QuantapPCMHTTPServer* server, const char* title, const char* artist) {
    if (server == nullptr) return;
    quantap::support::runSyncOnSerialQueue(server->queue, [&]() {
        copyCStr(server->didlTitle, title);
        copyCStr(server->didlArtist, artist);
    });
}

void quantap_pcmhttp_server_set_source_protocol(QuantapPCMHTTPServer* server, const char* protocol_info) {
    if (server != nullptr) {
        quantap::support::runSyncOnSerialQueue(server->queue, [&]() { copyCStr(server->sourceProtocol, protocol_info); });
    }
}

void quantap_pcmhttp_server_set_identity(
    QuantapPCMHTTPServer* server, const char* uuid, const char* friendly_name, const char* manufacturer) {
    if (server == nullptr) return;
    quantap::support::runSyncOnSerialQueue(server->queue, [&]() {
        copyCStr(server->serverUUID, uuid);
        copyCStr(server->friendly, friendly_name);
        copyCStr(server->manufacturer, manufacturer);
    });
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
    int streamBody = 0;
    uint16_t port = 0;
    quantap::support::runSyncOnSerialQueue(server->queue, [&]() {
        streamBody = server->streamBody;
        port = server->port;
    });
    char path[64];
    quantap_http_stream_body_stream_path(streamBody, path, 64);
    const char* rel = path[0] == '/' ? path + 1 : (path[0] ? path : "stream.wav");
    if (which == 0) {
        return snprintf(out, static_cast<size_t>(cap), "http://127.0.0.1:%u/%s", port, rel) < cap ? 0 : -1;
    }
    const char* h = (host != nullptr && host[0] != '\0') ? host : "127.0.0.1";
    if (which == 2) {
        return snprintf(out, static_cast<size_t>(cap), "http://%s:%u/description.xml", h, port) < cap ? 0 : -1;
    }
    return snprintf(out, static_cast<size_t>(cap), "http://%s:%u/%s", h, port, rel) < cap ? 0 : -1;
}

} // extern "C"
