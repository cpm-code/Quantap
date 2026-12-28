#include "HTTPFetchBridge.h"
#include "HTTPWireBridge.h"
#include "SSDPWireBridge.h"

#include "NativeTestAssert.hpp"

#include <arpa/inet.h>
#include <cerrno>
#include <cstring>
#include <string>
#include <vector>

namespace {
void testListenerNullStart() {
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_http_tcp_listener_start(
            nullptr,
            0,
            [](QuantapHTTPTcpConnection*, void*) {},
            nullptr),
        0);
}

void testConnectionSendRejects() {
    int32_t status = -1;
    quantap_http_tcp_connection_send(
        nullptr,
        reinterpret_cast<const uint8_t*>("a"),
        1,
        [](int32_t err, void* ctx) {
            *static_cast<int32_t*>(ctx) = err;
        },
        &status);
    QUANTAP_NATIVE_EXPECT_EQ(status, EINVAL);
}

void testReadLimitsMatchSwiftBelt() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_read_max_header_bytes(), 65536);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_read_max_body_bytes(), 512000);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_read_receive_chunk_bytes(), 65536);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_read_max_pending_connections(), 32);
    QUANTAP_NATIVE_EXPECT(quantap_http_read_header_deadline_seconds() >= 2.0);
    QUANTAP_NATIVE_EXPECT(quantap_http_read_admits_pending(0) != 0);
    QUANTAP_NATIVE_EXPECT(quantap_http_read_admits_pending(31) != 0);
    QUANTAP_NATIVE_EXPECT(quantap_http_read_admits_pending(32) == 0);
    quantap_http_read_limits(nullptr);
    QuantapHTTPReadLimits limits{};
    quantap_http_read_limits(&limits);
    QUANTAP_NATIVE_EXPECT_EQ(limits.maxHeaderBytes, quantap_http_read_max_header_bytes());
    QUANTAP_NATIVE_EXPECT_EQ(limits.maxBodyBytes, quantap_http_read_max_body_bytes());
    QUANTAP_NATIVE_EXPECT_EQ(limits.receiveChunkBytes, quantap_http_read_receive_chunk_bytes());
    QUANTAP_NATIVE_EXPECT_EQ(limits.maxPendingConnections, quantap_http_read_max_pending_connections());
    QUANTAP_NATIVE_EXPECT(limits.headerDeadlineSeconds == quantap_http_read_header_deadline_seconds());
}

void testReadVerdictPostWithBody() {
    const char* raw =
        "POST /AVTransport/control HTTP/1.1\r\n"
        "Host: 127.0.0.1\r\n"
        "Content-Length: 4\r\n"
        "\r\n"
        "body";
    QuantapHTTPReadCursor cursor{};
    quantap_http_read_cursor_init(&cursor);
    int32_t kind = 0;
    int32_t reject = 0;
    int32_t method = -1;
    char path[256] = {};
    char methodOther[64] = {};
    int32_t bodyLen = 0;
    uint8_t body[16] = {};
    const int32_t ok = quantap_http_read_verdict(
        reinterpret_cast<const uint8_t*>(raw),
        static_cast<int32_t>(std::strlen(raw)),
        &cursor,
        &kind,
        &reject,
        &method,
        methodOther,
        static_cast<int32_t>(sizeof(methodOther)),
        path,
        static_cast<int32_t>(sizeof(path)),
        nullptr,
        0,
        body,
        static_cast<int32_t>(sizeof(body)),
        &bodyLen);
    QUANTAP_NATIVE_EXPECT(ok != 0);
    QUANTAP_NATIVE_EXPECT_EQ(kind, quantapHTTPReadRequest);
    QUANTAP_NATIVE_EXPECT_EQ(method, quantapHTTPMethodPost);
    QUANTAP_NATIVE_EXPECT(std::strcmp(path, "/AVTransport/control") == 0);
    QUANTAP_NATIVE_EXPECT_EQ(bodyLen, 4);
    QUANTAP_NATIVE_EXPECT(std::memcmp(body, "body", 4) == 0);
}

void testReadVerdictRejectsOversizeBodyDecl() {
    std::string head = "POST /ctrl HTTP/1.1\r\nContent-Length: ";
    head += std::to_string(quantap_http_read_max_body_bytes() + 1);
    head += "\r\n\r\n";
    QuantapHTTPReadCursor cursor{};
    quantap_http_read_cursor_init(&cursor);
    int32_t kind = 0;
    int32_t reject = 0;
    int32_t method = 0;
    int32_t bodyLen = 0;
    const int32_t ok = quantap_http_read_verdict(
        reinterpret_cast<const uint8_t*>(head.data()),
        static_cast<int32_t>(head.size()),
        &cursor,
        &kind,
        &reject,
        &method,
        nullptr,
        0,
        nullptr,
        0,
        nullptr,
        0,
        nullptr,
        0,
        &bodyLen);
    QUANTAP_NATIVE_EXPECT(ok != 0);
    QUANTAP_NATIVE_EXPECT_EQ(kind, quantapHTTPReadReject);
    QUANTAP_NATIVE_EXPECT_EQ(reject, quantapHTTPReadRejectBodyTooLarge);
}

void testReadHeaderEndIncremental() {
    const char* full =
        "GET /stream.wav HTTP/1.1\r\n"
        "Host: x\r\n"
        "\r\n";
    QuantapHTTPReadCursor cursor{};
    quantap_http_read_cursor_init(&cursor);
    int32_t offset = -1;
    QUANTAP_NATIVE_EXPECT(
        quantap_http_read_header_end_offset(
            reinterpret_cast<const uint8_t*>(full),
            static_cast<int32_t>(std::strlen(full)),
            &cursor,
            &offset) != 0);
    QUANTAP_NATIVE_EXPECT(offset > 0);
}

void testReadVerdictMinimalGetAndTwoTokenPost() {
    const char* getRoot = "GET / HTTP/1.1\r\n\r\n";
    const char* getQuery = "get /stream.wav?x=1&y=2 HTTP/1.1\r\n\r\n";
    const char* twoToken = "POST /AVTransport/control\r\n\r\n";
    auto checkPath = [](const char* raw, const char* wantPath) {
        QuantapHTTPReadCursor cursor{};
        quantap_http_read_cursor_init(&cursor);
        int32_t kind = 0;
        int32_t reject = 0;
        int32_t method = -1;
        char path[256] = {};
        int32_t bodyLen = 0;
        const int32_t ok = quantap_http_read_verdict(
            reinterpret_cast<const uint8_t*>(raw),
            static_cast<int32_t>(std::strlen(raw)),
            &cursor,
            &kind,
            &reject,
            &method,
            nullptr,
            0,
            path,
            static_cast<int32_t>(sizeof(path)),
            nullptr,
            0,
            nullptr,
            0,
            &bodyLen);
        QUANTAP_NATIVE_EXPECT(ok != 0);
        QUANTAP_NATIVE_EXPECT_EQ(kind, quantapHTTPReadRequest);
        QUANTAP_NATIVE_EXPECT(std::strcmp(path, wantPath) == 0);
    };
    checkPath(getRoot, "/");
    checkPath(getQuery, "/stream.wav");
    checkPath(twoToken, "/AVTransport/control");
    checkPath("GET /stream.wav? HTTP/1.1\r\n\r\n", "/stream.wav");
}

} // namespace

int runHTTPWireRequestPolicyTests();
int runHTTPWireSocketPolicyTests();

QUANTAP_NATIVE_TEST(HTTPWireBridgePolicyTests) {
    const int start = quantap::native_test::failureCount();
    testListenerNullStart();
    testConnectionSendRejects();
    testReadLimitsMatchSwiftBelt();
    testReadVerdictPostWithBody();
    testReadVerdictRejectsOversizeBodyDecl();
    testReadHeaderEndIncremental();
    testReadVerdictMinimalGetAndTwoTokenPost();
    if (runHTTPWireRequestPolicyTests() != 0) return 1;
    if (runHTTPWireSocketPolicyTests() != 0) return 1;
    return quantap::native_test::failureCount() - start;
}
