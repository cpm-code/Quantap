#include "GridHuntListen.h"
#include "HTTPServeBridge.h"
#include "HTTPServeBridgeInternal.hpp"
#include "HTTPStreamMath.h"
#include "HTTPWireBridge.h"
#include "HTTPWireInternal.hpp"
#include "UPnPBridge.h"

#include "NativeTestAssert.hpp"
#include "QuantapPCMWord.hpp"

#include <algorithm>
#include <cstring>
#include <string>
#include <thread>
#include "HTTPServeBridgePolicyTestsSupport.hpp"

namespace {
using namespace HTTPServeBridgePolicyTestsSupport;

void testConstants() {
    QUANTAP_NATIVE_EXPECT(std::strcmp(quantap_http_serve_reason(200), "OK") == 0);
    QUANTAP_NATIVE_EXPECT(std::strcmp(quantap_http_serve_reason(404), "Not Found") == 0);
    QUANTAP_NATIVE_EXPECT(std::strcmp(quantap_http_serve_reason(405), "Method Not Allowed") == 0);
    QUANTAP_NATIVE_EXPECT(
        std::strcmp(quantap_http_serve_reason(500), "Internal Server Error") == 0);
    QUANTAP_NATIVE_EXPECT(std::strcmp(quantap_http_serve_reason(418), "Error") == 0);
    QUANTAP_NATIVE_EXPECT(std::strcmp(quantap_http_serve_reason(201), "OK") == 0);
    QUANTAP_NATIVE_EXPECT(
        std::strcmp(quantap_http_serve_xml_content_type(), "text/xml; charset=\"utf-8\"") == 0);
    QUANTAP_NATIVE_EXPECT(
        std::strcmp(quantap_http_serve_text_plain_content_type(), "text/plain") == 0);
    QUANTAP_NATIVE_EXPECT(std::strcmp(quantap_http_serve_not_found_body(), "not found") == 0);
    QUANTAP_NATIVE_EXPECT(std::strcmp(quantap_http_serve_allow_header(), "GET, HEAD, POST") == 0);
}

void testHeaderWrite() {
    char buf[512];
    const int32_t n = quantap_http_serve_header_write(
        buf,
        512,
        200,
        "OK",
        "text/plain",
        9,
        1,
        nullptr);
    QUANTAP_NATIVE_EXPECT(n > 0);
    const std::string s(buf, static_cast<size_t>(n));
    QUANTAP_NATIVE_EXPECT(s ==
                          "HTTP/1.1 200 OK\r\n"
                          "Content-Type: text/plain\r\n"
                          "Content-Length: 9\r\n"
                          "Connection: close\r\n"
                          "\r\n");

    const int32_t n2 = quantap_http_serve_header_write(
        buf,
        512,
        405,
        "Method Not Allowed",
        "text/plain",
        0,
        1,
        "Allow: GET, HEAD, POST\r\n");
    QUANTAP_NATIVE_EXPECT(n2 > 0);
    const std::string s2(buf, static_cast<size_t>(n2));
    QUANTAP_NATIVE_EXPECT(s2 ==
                          "HTTP/1.1 405 Method Not Allowed\r\n"
                          "Content-Type: text/plain\r\n"
                          "Content-Length: 0\r\n"
                          "Connection: close\r\n"
                          "Allow: GET, HEAD, POST\r\n"
                          "\r\n");
}

void testHeaderRejects() {
    char buf[32];
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wnonnull"
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_serve_header_write(nullptr, 512, 200, "OK", "text/plain", 0, 0, nullptr), -1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_serve_header_write(buf, 512, 200, nullptr, "text/plain", 0, 0, nullptr), -1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_serve_header_write(buf, 512, 200, "OK", nullptr, 0, 0, nullptr), -1);
#pragma clang diagnostic pop
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_serve_header_write(buf, 8, 200, "OK", "text/plain", 0, 0, nullptr), -1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_serve_header_write(buf, 512, 200, "OK", "text/plain", -1, 0, nullptr), -1);
}

void testStreamPrelude() {
    char buf[512];
    const int32_t n = quantap_http_serve_stream_prelude_write(buf, 512, "audio/wav");
    QUANTAP_NATIVE_EXPECT(n > 0);
    const std::string s(buf, static_cast<size_t>(n));
    QUANTAP_NATIVE_EXPECT(s.find("HTTP/1.1 200 OK\r\n") != std::string::npos);
    QUANTAP_NATIVE_EXPECT(s.find("Content-Type: audio/wav\r\n") != std::string::npos);
    QUANTAP_NATIVE_EXPECT(s.find("transferMode.dlna.org: Streaming\r\n") != std::string::npos);
    QUANTAP_NATIVE_EXPECT(s.find("Accept-Ranges: none\r\n") != std::string::npos);
    QUANTAP_NATIVE_EXPECT(s.find("contentFeatures.dlna.org: DLNA.ORG_PN=WAV;") != std::string::npos);
    QUANTAP_NATIVE_EXPECT(s.find("Connection: close\r\n") != std::string::npos);
    QUANTAP_NATIVE_EXPECT(s.find("Cache-Control: no-cache\r\n") != std::string::npos);
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wnonnull"
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_http_serve_stream_prelude_write(nullptr, 512, "audio/wav"), -1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_serve_stream_prelude_write(buf, 512, nullptr), -1);
#pragma clang diagnostic pop
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_serve_stream_prelude_write(buf, 4, "audio/wav"), -1);
}

void testHTTPPackedPipeAndLiveGetConcurrentLifecycle() {
    quantap_http_live_get_clear();
    quantap_http_packed_pipe_note(0.0, 0, 0, 0);
    double rate = -1.0;
    int bits = -1, ch = -1, bpf = -1;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_packed_pipe_load(&rate, &bits, &ch, &bpf), 0);

    dispatch_queue_t q = dispatch_queue_create("quantap.test.http-live-get", DISPATCH_QUEUE_SERIAL);
    LoopbackPair pair = openLoopbackPair(q);
    quantap_http_tcp_connection_bind_live_get(pair.accepted);
    quantap_http_tcp_connection_release(pair.accepted);
    pair.accepted = nullptr;

    std::thread writer([&]() {
        for (int i = 0; i < 64; ++i) {
            quantap_http_packed_pipe_note(i % 2 == 0 ? kPCMRate96000 : kPCMRate44100, 24, 2, 8);
        }
    });
    std::thread reader([&]() {
        for (int i = 0; i < 64; ++i) {
            double r = 0;
            int b = 0, c = 0, stride = 0;
            if (quantap_http_packed_pipe_load(&r, &b, &c, &stride) != 0) {
                QUANTAP_NATIVE_EXPECT(r == kPCMRate96000 || r == kPCMRate44100);
                QUANTAP_NATIVE_EXPECT_EQ(b, 24);
                QUANTAP_NATIVE_EXPECT_EQ(c, 2);
                QUANTAP_NATIVE_EXPECT_EQ(stride, 8);
            }
            quantap_http_live_get_clear();
        }
    });
    writer.join();
    reader.join();

    quantap_http_packed_pipe_note(0.0, 0, 0, 0);
    quantap_http_live_get_clear();
    closeLoopbackPair(pair);
    dispatch_release(q);
}

std::string receiveConnectionManagerProtocolInfo(QuantapPCMHTTPServer* server) {
    dispatch_queue_t q = dispatch_queue_create("quantap.test.http-cm-source", DISPATCH_QUEUE_SERIAL);
    LoopbackPair pair = openLoopbackPair(q);
    std::string received;
    dispatch_semaphore_t doneSem = dispatch_semaphore_create(0);
    struct RecvCtx {
        QuantapHTTPTcpConnection* client;
        std::string* out;
        dispatch_semaphore_t sem;
    } recvCtx{pair.client, &received, doneSem};
    using RecvFn = void (*)(const uint8_t*, int32_t, int32_t, int32_t, void*);
    static RecvFn sRecv = nullptr;
    sRecv = [](const uint8_t* data, int32_t len, int32_t complete, int32_t error, void* raw) {
        auto* ctx = static_cast<RecvCtx*>(raw);
        if (data != nullptr && len > 0) {
            ctx->out->append(reinterpret_cast<const char*>(data), static_cast<size_t>(len));
        }
        if (complete != 0 || error != 0) {
            dispatch_semaphore_signal(ctx->sem);
        } else {
            quantap_http_tcp_connection_receive(ctx->client, 1, 4096, sRecv, ctx);
        }
    };
    quantap_http_tcp_connection_receive(pair.client, 1, 4096, sRecv, &recvCtx);
    quantap_serve::handleConnectionManager(server, quantapSOAPActionGetProtocolInfo, "", pair.accepted);
    const long waitRc = dispatch_semaphore_wait(doneSem, dispatch_time(DISPATCH_TIME_NOW, 5 * NSEC_PER_SEC));
    QUANTAP_NATIVE_EXPECT_EQ(waitRc, 0);
    dispatch_release(doneSem);
    closeLoopbackPair(pair);
    dispatch_release(q);
    return received;
}

void testGetProtocolInfoKeepsFullSourceProtocol(int length) {
    dispatch_queue_t q = dispatch_queue_create("quantap.test.http-cm-source-len", DISPATCH_QUEUE_SERIAL);
    QuantapPCMHTTPServer* server = quantap_pcmhttp_server_create(q);
    QUANTAP_NATIVE_EXPECT(server != nullptr);
    std::string proto(static_cast<size_t>(length), 'P');
    proto.replace(static_cast<size_t>(length - 6), 6, "ENDSRC");
    quantap_pcmhttp_server_set_source_protocol(server, proto.c_str());
    const std::string received = receiveConnectionManagerProtocolInfo(server);
    QUANTAP_NATIVE_EXPECT(received.find("200 OK") != std::string::npos);
    QUANTAP_NATIVE_EXPECT(received.find(proto) != std::string::npos);
    QUANTAP_NATIVE_EXPECT(received.find("ENDSRC") != std::string::npos);
    quantap_pcmhttp_server_destroy(server);
    dispatch_release(q);
}

void testConnectionManagerEscapesLongSourceProtocol() {
    dispatch_queue_t q = dispatch_queue_create("quantap.test.http-cm-escape", DISPATCH_QUEUE_SERIAL);
    LoopbackPair pair = openLoopbackPair(q);
    QuantapPCMHTTPServer server{};
    std::memset(server.sourceProtocol, '&', 300);
    server.sourceProtocol[300] = '\0';

    std::string received;
    dispatch_semaphore_t doneSem = dispatch_semaphore_create(0);
    struct RecvCtx {
        QuantapHTTPTcpConnection* client;
        std::string* out;
        dispatch_semaphore_t sem;
    } recvCtx{pair.client, &received, doneSem};

    // Read response chunks until EOF.
    using RecvFn = void (*)(const uint8_t*, int32_t, int32_t, int32_t, void*);
    static RecvFn sRecv = nullptr;
    sRecv = [](const uint8_t* data, int32_t len, int32_t complete, int32_t error, void* raw) {
        auto* ctx = static_cast<RecvCtx*>(raw);
        if (data != nullptr && len > 0) {
            ctx->out->append(reinterpret_cast<const char*>(data), static_cast<size_t>(len));
        }
        if (complete != 0 || error != 0) {
            dispatch_semaphore_signal(ctx->sem);
        } else {
            quantap_http_tcp_connection_receive(ctx->client, 1, 4096, sRecv, ctx);
        }
    };
    quantap_http_tcp_connection_receive(pair.client, 1, 4096, sRecv, &recvCtx);
    quantap_serve::handleConnectionManager(&server, quantapSOAPActionGetProtocolInfo, "", pair.accepted);

    const long waitRc = dispatch_semaphore_wait(doneSem, dispatch_time(DISPATCH_TIME_NOW, 5 * NSEC_PER_SEC));
    QUANTAP_NATIVE_EXPECT_EQ(waitRc, 0);
    QUANTAP_NATIVE_EXPECT(received.find("200 OK") != std::string::npos);
    size_t ampCount = 0;
    size_t pos = 0;
    while ((pos = received.find("&amp;", pos)) != std::string::npos) {
        ++ampCount;
        pos += 5;
    }
    QUANTAP_NATIVE_EXPECT_EQ(ampCount, static_cast<size_t>(300));

    dispatch_release(doneSem);
    closeLoopbackPair(pair);
    dispatch_release(q);
}

void testChunkedPreludeAndOver4GiBAccounting() {
    char prelude[512];
    const int32_t pn = quantap_http_serve_stream_prelude_write_chunked(prelude, sizeof(prelude), "audio/wav");
    QUANTAP_NATIVE_EXPECT(pn > 0);
    const std::string preludeStr(prelude, static_cast<size_t>(pn));
    QUANTAP_NATIVE_EXPECT(preludeStr.find("Transfer-Encoding: chunked\r\n") != std::string::npos);
    QUANTAP_NATIVE_EXPECT(preludeStr.find("contentFeatures.dlna.org: DLNA.ORG_PN=WAV;") != std::string::npos);

    char chunkHdr[32];
    const int32_t cn = quantap_http_chunk_header_write(chunkHdr, sizeof(chunkHdr), 4096);
    QUANTAP_NATIVE_EXPECT(cn > 0);
    QUANTAP_NATIVE_EXPECT(std::string(chunkHdr, static_cast<size_t>(cn)) == "1000\r\n");

    const int32_t endN = quantap_http_chunk_header_write(chunkHdr, sizeof(chunkHdr), 0);
    QUANTAP_NATIVE_EXPECT(endN > 0);
    QUANTAP_NATIVE_EXPECT(std::string(chunkHdr, static_cast<size_t>(endN)) == "0\r\n\r\n");

    QUANTAP_NATIVE_EXPECT_EQ(quantap_wav_data_size(1), 0xFFFF'FFFFu);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_wav_riff_size(1), 0xFFFF'FFFFu);

    const int64_t over4GiB = quantap_http_stream_advance_bytes_sent(0x1'0000'0000LL, 4096);
    QUANTAP_NATIVE_EXPECT_EQ(over4GiB, 0x1'0000'1000LL);
}

void testChunkedLiveStreamFraming() {
    QuantapGridHunt* hunt = quantap_grid_hunt_create();
    quantap_grid_hunt_set_proven_rate(hunt, 44100.0);
    quantap_grid_hunt_open_egress(hunt);

    dispatch_queue_t q = dispatch_queue_create("quantap.test.http.chunked", DISPATCH_QUEUE_SERIAL);
    QuantapPCMHTTPServer* server = quantap_pcmhttp_server_create(q);
    struct RingCtx {
        int remaining = 16;
    } ringCtx;
    QuantapPCMHTTPRingOps ops{};
    ops.readFn = [](void* dest, int maxLen, int, int, void* ctx) -> int {
        auto* rc = static_cast<RingCtx*>(ctx);
        if (rc->remaining <= 0) return 0;
        const int n = std::min(maxLen, rc->remaining);
        std::memset(dest, 0x5A, static_cast<size_t>(n));
        rc->remaining -= n;
        return n;
    };
    ops.secondsFn = [](int, void*) -> double { return 0.5; };
    ops.ctx = &ringCtx;
    quantap_pcmhttp_server_set_ring_ops(server, ops);
    quantap_pcmhttp_server_set_format(server, 44100.0, 16, 2, 4, 4, 0);
    quantap_pcmhttp_server_set_wav_unknown(server, 1);
    quantap_pcmhttp_server_set_chunked(server, 1);
    quantap_pcmhttp_server_set_preroll(server, 0.01);

    LoopbackPair pair = openLoopbackPair(q);
    std::string received;
    dispatch_semaphore_t doneSem = dispatch_semaphore_create(0);
    struct RecvCtx {
        QuantapHTTPTcpConnection* client;
        std::string* out;
        dispatch_semaphore_t sem;
    } recvCtx{pair.client, &received, doneSem};

    using RecvFn = void (*)(const uint8_t*, int32_t, int32_t, int32_t, void*);
    static RecvFn sRecv = nullptr;
    sRecv = [](const uint8_t* data, int32_t len, int32_t complete, int32_t error, void* raw) {
        auto* ctx = static_cast<RecvCtx*>(raw);
        if (data != nullptr && len > 0) {
            ctx->out->append(reinterpret_cast<const char*>(data), static_cast<size_t>(len));
        }
        if (ctx->out->find("10\r\n" + std::string(16, '\x5A') + "\r\n") != std::string::npos || complete != 0 || error != 0) {
            dispatch_semaphore_signal(ctx->sem);
        } else {
            quantap_http_tcp_connection_receive(ctx->client, 1, 4096, sRecv, ctx);
        }
    };
    quantap_http_tcp_connection_receive(pair.client, 1, 4096, sRecv, &recvCtx);
    quantap_pcmhttp_server_serve_stream(server, pair.accepted);

    const long waitRc = dispatch_semaphore_wait(doneSem, dispatch_time(DISPATCH_TIME_NOW, 5 * NSEC_PER_SEC));
    QUANTAP_NATIVE_EXPECT_EQ(waitRc, 0);
    QUANTAP_NATIVE_EXPECT(received.find("Transfer-Encoding: chunked\r\n") != std::string::npos);
    QUANTAP_NATIVE_EXPECT(received.find("2c\r\nRIFF") != std::string::npos);
    QUANTAP_NATIVE_EXPECT(received.find("10\r\n" + std::string(16, '\x5A') + "\r\n") != std::string::npos);

    dispatch_release(doneSem);
    quantap_pcmhttp_server_destroy(server);
    closeLoopbackPair(pair);
    dispatch_release(q);
    quantap_grid_hunt_disarm(hunt);
    quantap_grid_hunt_destroy(hunt);
}

void testLiveWAVHeaderFollowsFloatFormat(int isFloat, uint16_t wantTag) {
    QuantapGridHunt* hunt = quantap_grid_hunt_create();
    quantap_grid_hunt_set_proven_rate(hunt, 44100.0);
    quantap_grid_hunt_open_egress(hunt);

    dispatch_queue_t q = dispatch_queue_create("quantap.test.http.wav-float", DISPATCH_QUEUE_SERIAL);
    QuantapPCMHTTPServer* server = quantap_pcmhttp_server_create(q);
    struct RingCtx {
        int remaining = 16;
    } ringCtx;
    QuantapPCMHTTPRingOps ops{};
    ops.readFn = [](void* dest, int maxLen, int, int, void* ctx) -> int {
        auto* rc = static_cast<RingCtx*>(ctx);
        if (rc->remaining <= 0) return 0;
        const int n = std::min(maxLen, rc->remaining);
        std::memset(dest, 0x5A, static_cast<size_t>(n));
        rc->remaining -= n;
        return n;
    };
    ops.secondsFn = [](int, void*) -> double { return 0.5; };
    ops.ctx = &ringCtx;
    quantap_pcmhttp_server_set_ring_ops(server, ops);
    const int bits = isFloat != 0 ? 32 : 16;
    const int bpf = isFloat != 0 ? 8 : 4;
    quantap_pcmhttp_server_set_format(server, 44100.0, bits, 2, bpf, bpf, isFloat);
    quantap_pcmhttp_server_set_wav_unknown(server, 1);
    quantap_pcmhttp_server_set_preroll(server, 0.01);

    LoopbackPair pair = openLoopbackPair(q);
    std::string received;
    dispatch_semaphore_t doneSem = dispatch_semaphore_create(0);
    struct RecvCtx {
        QuantapHTTPTcpConnection* client;
        std::string* out;
        dispatch_semaphore_t sem;
    } recvCtx{pair.client, &received, doneSem};

    using RecvFn = void (*)(const uint8_t*, int32_t, int32_t, int32_t, void*);
    static RecvFn sRecv = nullptr;
    sRecv = [](const uint8_t* data, int32_t len, int32_t complete, int32_t error, void* raw) {
        auto* ctx = static_cast<RecvCtx*>(raw);
        if (data != nullptr && len > 0) {
            ctx->out->append(reinterpret_cast<const char*>(data), static_cast<size_t>(len));
        }
        if (ctx->out->find("RIFF") != std::string::npos && ctx->out->size() >= ctx->out->find("RIFF") + 44) {
            dispatch_semaphore_signal(ctx->sem);
        } else if (complete != 0 || error != 0) {
            dispatch_semaphore_signal(ctx->sem);
        } else {
            quantap_http_tcp_connection_receive(ctx->client, 1, 4096, sRecv, ctx);
        }
    };
    quantap_http_tcp_connection_receive(pair.client, 1, 4096, sRecv, &recvCtx);
    quantap_pcmhttp_server_serve_stream(server, pair.accepted);

    const long waitRc = dispatch_semaphore_wait(doneSem, dispatch_time(DISPATCH_TIME_NOW, 5 * NSEC_PER_SEC));
    QUANTAP_NATIVE_EXPECT_EQ(waitRc, 0);
    const size_t riff = received.find("RIFF");
    QUANTAP_NATIVE_EXPECT(riff != std::string::npos);
    QUANTAP_NATIVE_EXPECT(received.size() >= riff + 44);
    if (riff != std::string::npos && received.size() >= riff + 44) {
        const auto* wav = reinterpret_cast<const uint8_t*>(received.data() + riff);
        QUANTAP_NATIVE_EXPECT_EQ(quantap::pcm::loadU16(wav + 20), wantTag);
    }

    dispatch_release(doneSem);
    quantap_pcmhttp_server_destroy(server);
    closeLoopbackPair(pair);
    dispatch_release(q);
    quantap_grid_hunt_disarm(hunt);
    quantap_grid_hunt_destroy(hunt);
}

} // namespace

int runHTTPServeBridgeServerPolicyTests();

QUANTAP_NATIVE_TEST(HTTPServeBridgePolicyTests) {
    const int start = quantap::native_test::failureCount();
    testConstants();
    testHeaderWrite();
    testHeaderRejects();
    testStreamPrelude();
    testHTTPPackedPipeAndLiveGetConcurrentLifecycle();
    testConnectionManagerEscapesLongSourceProtocol();
    const int sourceLens[] = {64, 511, 512, 513, 600, 2048, 4095};
    for (int length : sourceLens) {
        testGetProtocolInfoKeepsFullSourceProtocol(length);
    }
    testChunkedPreludeAndOver4GiBAccounting();
    testChunkedLiveStreamFraming();
    testLiveWAVHeaderFollowsFloatFormat(0, 1u);
    testLiveWAVHeaderFollowsFloatFormat(1, 3u);
    if (runHTTPServeBridgeServerPolicyTests() != 0) return 1;
    return quantap::native_test::failureCount() - start;
}
