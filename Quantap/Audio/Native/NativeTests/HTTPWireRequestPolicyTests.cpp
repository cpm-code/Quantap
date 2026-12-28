#include "HTTPFetchBridge.h"
#include "HTTPWireBridge.h"

#include "NativeTestAssert.hpp"

#include <cerrno>
#include <cstring>
#include <string>

namespace {

void expectReadVerdict(const std::string& raw, int32_t wantKind, int32_t wantReject, int32_t wantBody) {
    QuantapHTTPReadCursor cursor{};
    quantap_http_read_cursor_init(&cursor);
    int32_t kind = 0;
    int32_t reject = -1;
    int32_t method = 0;
    int32_t bodyLen = -1;
    uint8_t body[8] = {};
    const int32_t ok = quantap_http_read_verdict(
        reinterpret_cast<const uint8_t*>(raw.data()),
        static_cast<int32_t>(raw.size()),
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
        body,
        static_cast<int32_t>(sizeof(body)),
        &bodyLen);
    QUANTAP_NATIVE_EXPECT(ok != 0);
    QUANTAP_NATIVE_EXPECT_EQ(kind, wantKind);
    if (wantKind == quantapHTTPReadReject) {
        QUANTAP_NATIVE_EXPECT_EQ(reject, wantReject);
    } else {
        QUANTAP_NATIVE_EXPECT_EQ(bodyLen, wantBody);
    }
}

struct FetchTestCtx {
    dispatch_semaphore_t sem = nullptr;
    int32_t* seenError = nullptr;
};

void fetchTestCallback(int32_t, const uint8_t*, int32_t, int32_t error, const char*, void* ctx) {
    auto* testCtx = static_cast<FetchTestCtx*>(ctx);
    *testCtx->seenError = error;
    dispatch_semaphore_signal(testCtx->sem);
}

void testReadVerdictContentLengthBounds() {
    const std::string head = "POST /ctrl HTTP/1.1\r\nContent-Length: ";
    const std::string tail = "\r\n\r\nbody";
    expectReadVerdict(
        head + "2147483648" + tail, quantapHTTPReadReject, quantapHTTPReadRejectBodyTooLarge, 0);
    expectReadVerdict(
        head + "4294967297" + tail, quantapHTTPReadReject, quantapHTTPReadRejectBodyTooLarge, 0);
    expectReadVerdict(
        head + std::string(40, '9') + tail, quantapHTTPReadReject, quantapHTTPReadRejectMalformedHead, 0);
    expectReadVerdict(head + "12abc" + tail, quantapHTTPReadReject, quantapHTTPReadRejectMalformedHead, 0);
    expectReadVerdict(head + "-1" + tail, quantapHTTPReadReject, quantapHTTPReadRejectMalformedHead, 0);
    expectReadVerdict(
        "POST /ctrl HTTP/1.1\r\nContent-Length: 4\r\nContent-Length: 5\r\n\r\nbody!",
        quantapHTTPReadReject,
        quantapHTTPReadRejectMalformedHead,
        0);
    expectReadVerdict(
        "POST /ctrl HTTP/1.1\r\nContent-Length: 4\r\nContent-Length: 4\r\n\r\nbody",
        quantapHTTPReadRequest,
        0,
        4);
    expectReadVerdict(
        "POST /ctrl HTTP/1.1\r\nContent-Length: 0\r\n\r\n", quantapHTTPReadRequest, 0, 0);
}

void testReadVerdictRejectsSmugglingAndBadHeads() {
    constexpr int32_t kReject = quantapHTTPReadReject;
    constexpr int32_t kMalformed = quantapHTTPReadRejectMalformedHead;
    expectReadVerdict("POST /ctrl HTTP/1.1\r\nTransfer-Encoding: chunked\r\n\r\n4\r\nbody\r\n0\r\n\r\n", kReject, kMalformed, 0);
    expectReadVerdict(
        "POST /ctrl HTTP/1.1\r\nContent-Length: 4\r\ntransfer-encoding: chunked\r\n\r\nbody", kReject, kMalformed, 0);
    expectReadVerdict("POST /ctrl HTTP/1.1\r\nContent-Length: 4\r\ncontent-length: 5\r\n\r\nbody!", kReject, kMalformed, 0);
    expectReadVerdict("GET /\xC0\xAF HTTP/1.1\r\n\r\n", kReject, kMalformed, 0);
    expectReadVerdict("GET /\xED\xA0\x80 HTTP/1.1\r\n\r\n", kReject, kMalformed, 0);
    expectReadVerdict("NOSPACE\r\n\r\n", kReject, kMalformed, 0);
    expectReadVerdict("GET / HTTP/1.1\r\nX: " + std::string(70000, 'a'), kReject, quantapHTTPReadRejectHeaderTooLarge, 0);
    expectReadVerdict("GET /caf\xC3\xA9 HTTP/1.1\r\n\r\n", quantapHTTPReadRequest, 0, 0);
}

void testReadVerdictEmptyHeaderValue() {
    const char* raw =
        "GET /x HTTP/1.1\r\n"
        "X-Empty:\r\n"
        "\r\n";
    QuantapHTTPReadCursor cursor{};
    quantap_http_read_cursor_init(&cursor);
    int32_t kind = 0;
    int32_t reject = 0;
    int32_t method = 0;
    char headerPairs[256] = {};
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
        nullptr,
        0,
        headerPairs,
        static_cast<int32_t>(sizeof(headerPairs)),
        nullptr,
        0,
        &bodyLen);
    QUANTAP_NATIVE_EXPECT(ok != 0);
    QUANTAP_NATIVE_EXPECT_EQ(kind, quantapHTTPReadRequest);
    QUANTAP_NATIVE_EXPECT(std::strcmp(headerPairs, "x-empty") == 0);
    QUANTAP_NATIVE_EXPECT(headerPairs[8] == '\0');
}

void testGETKeepsIdentityHeadersAndRedirectDropsSecrets() {
    char value[160] = {};
    const char* block = "User-Agent: Quantap/1\r\nAuthorization: Discogs token=abc\r\n";
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_fetch_get_header_value(block, "User-Agent", value, sizeof(value)), 1);
    QUANTAP_NATIVE_EXPECT(std::strcmp(value, "Quantap/1") == 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_fetch_get_header_value(block, "Authorization", value, sizeof(value)), 1);
    QUANTAP_NATIVE_EXPECT(std::strcmp(value, "Discogs token=abc") == 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_fetch_get_header_value("", "User-Agent", value, sizeof(value)), 0);
    const char* from = "https://api.discogs.com/database/search?q=a";
    const char* away = "https://cdn.example/img?api_key=secret&size=1";
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_fetch_redirect_keeps_header(from, away, "Authorization"), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_fetch_redirect_keeps_header(from, away, "Cookie"), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_fetch_redirect_keeps_header(from, away, "User-Agent"), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_fetch_redirect_keeps_header(from, from, "Authorization"), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_fetch_redirect_url(from, away, value, sizeof(value)), 1);
    QUANTAP_NATIVE_EXPECT(std::strstr(value, "api_key") == nullptr);
    QUANTAP_NATIVE_EXPECT(std::strstr(value, "size=1") != nullptr);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_fetch_redirect_url(from, from, value, sizeof(value)), 1);
    QUANTAP_NATIVE_EXPECT(std::strcmp(value, from) == 0);

    const char* downgrade = "http://api.discogs.com/database/search?api_key=secret&q=a";
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_fetch_redirect_keeps_header(from, downgrade, "Authorization"), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_fetch_redirect_keeps_header(from, downgrade, "Cookie"), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_fetch_redirect_keeps_header(from, downgrade, "Proxy-Authorization"), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_fetch_redirect_url(from, downgrade, value, sizeof(value)), 1);
    QUANTAP_NATIVE_EXPECT(std::strstr(value, "api_key") == nullptr);

    const char* crossPort = "https://api.discogs.com:8443/database/search?api_key=secret&q=a";
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_fetch_redirect_keeps_header(from, crossPort, "Authorization"), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_fetch_redirect_url(from, crossPort, value, sizeof(value)), 1);
    QUANTAP_NATIVE_EXPECT(std::strstr(value, "api_key") == nullptr);

    const char* bareCR = "User-Agent: Quantap/1\r\nX-Injected: a\rb\r\nAuthorization: ok\r\n";
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_fetch_get_header_value(bareCR, "X-Injected", value, sizeof(value)), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_fetch_get_header_value(bareCR, "Authorization", value, sizeof(value)), 1);

    const char* allSecrets =
        "https://cdn.example/f?key=1&secret=2&auth=3&sig=4&signature=5&session=6&token=7&access_token=8&apikey=9&keep=ok";
    char big[256] = {};
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_fetch_redirect_url(from, allSecrets, big, sizeof(big)), 1);
    for (const char* s : {"key=", "secret=", "auth=", "sig=", "signature=", "session=", "token=", "access_token=", "apikey="}) {
        QUANTAP_NATIVE_EXPECT(std::strstr(big, s) == nullptr);
    }
    QUANTAP_NATIVE_EXPECT(std::strstr(big, "keep=ok") != nullptr);

    // A->B->A hop: previous hop B differs from target A so auth headers must strip.
    const char* hopB = "https://other.example/bounce";
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_fetch_redirect_keeps_header(hopB, from, "Authorization"), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_fetch_redirect_keeps_header(hopB, from, "Cookie"), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_fetch_redirect_keeps_header(hopB, from, "Proxy-Authorization"), 0);
}

void testTruncatedHeaderPairsNeverOverreads() {
    const char* raw = "GET / HTTP/1.1\r\nx-first: one\r\nx-second: two\r\n\r\n";
    for (int32_t cap : {1, 2, 8, 9, 13, 14, 15, 24}) {
        QuantapHTTPReadCursor cursor{};
        quantap_http_read_cursor_init(&cursor);
        std::string pairs(static_cast<size_t>(cap), '\x7f');
        int32_t kind = 0;
        int32_t reject = 0;
        int32_t method = 0;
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
            nullptr,
            0,
            pairs.data(),
            cap,
            nullptr,
            0,
            &bodyLen);
        QUANTAP_NATIVE_EXPECT(ok != 0);
        QUANTAP_NATIVE_EXPECT(quantap_http_header_pairs_find(pairs.data(), "x-missing") == nullptr);
        if (cap >= 13) {
            const char* first = quantap_http_header_pairs_find(pairs.data(), "x-first");
            QUANTAP_NATIVE_EXPECT(first != nullptr && std::strcmp(first, "one") == 0);
        }
    }
}

void testRejectNullURL() {
    dispatch_semaphore_t sem = dispatch_semaphore_create(0);
    int32_t seenError = -1;
    FetchTestCtx testCtx{sem, &seenError};
    quantap_http_fetch_get(
        nullptr,
        nullptr,
        1.0,
        1024,
        1,
        dispatch_get_global_queue(QOS_CLASS_DEFAULT, 0),
        fetchTestCallback,
        &testCtx);
    dispatch_semaphore_wait(sem, DISPATCH_TIME_FOREVER);
    dispatch_release(sem);
    QUANTAP_NATIVE_EXPECT_EQ(seenError, EINVAL);
}

void testRejectInvalidMaxBytes() {
    dispatch_semaphore_t sem = dispatch_semaphore_create(0);
    int32_t seenError = -1;
    FetchTestCtx testCtx{sem, &seenError};
    quantap_http_fetch_get(
        "http://127.0.0.1/",
        nullptr,
        1.0,
        0,
        1,
        dispatch_get_global_queue(QOS_CLASS_DEFAULT, 0),
        fetchTestCallback,
        &testCtx);
    dispatch_semaphore_wait(sem, DISPATCH_TIME_FOREVER);
    dispatch_release(sem);
    QUANTAP_NATIVE_EXPECT_EQ(seenError, EINVAL);
}

void testReadVerdictSplitHeadersUTF8AndNulHeader() {
    const char* part1 = "POST /ctl HTTP/1.1\r\nx-utf8: \xF0\x9F\x8E\xB5\r\nContent-Length: 4\r\n";
    const char* part2 = "POST /ctl HTTP/1.1\r\nx-utf8: \xF0\x9F\x8E\xB5\r\nContent-Length: 4\r\n\r\nbody";
    QuantapHTTPReadCursor cursor{};
    quantap_http_read_cursor_init(&cursor);
    char pairs[256] = {};
    int32_t kind = 0;
    int32_t reject = 0;
    int32_t method = 0;
    int32_t bodyLen = 0;
    uint8_t body[8] = {};
    const int32_t ok1 = quantap_http_read_verdict(
        reinterpret_cast<const uint8_t*>(part1),
        static_cast<int32_t>(std::strlen(part1)),
        &cursor,
        &kind,
        &reject,
        &method,
        nullptr,
        0,
        nullptr,
        0,
        pairs,
        sizeof(pairs),
        body,
        static_cast<int32_t>(sizeof(body)),
        &bodyLen);
    QUANTAP_NATIVE_EXPECT_EQ(ok1, 1);
    QUANTAP_NATIVE_EXPECT_EQ(kind, quantapHTTPReadNeedMore);

    const int32_t ok2 = quantap_http_read_verdict(
        reinterpret_cast<const uint8_t*>(part2),
        static_cast<int32_t>(std::strlen(part2)),
        &cursor,
        &kind,
        &reject,
        &method,
        nullptr,
        0,
        nullptr,
        0,
        pairs,
        sizeof(pairs),
        body,
        static_cast<int32_t>(sizeof(body)),
        &bodyLen);
    QUANTAP_NATIVE_EXPECT_EQ(ok2, 1);
    QUANTAP_NATIVE_EXPECT_EQ(kind, quantapHTTPReadRequest);
    QUANTAP_NATIVE_EXPECT_EQ(bodyLen, 4);
    const char* utf8Val = quantap_http_header_pairs_find(pairs, "x-utf8");
    QUANTAP_NATIVE_EXPECT(utf8Val != nullptr && std::strcmp(utf8Val, "\xF0\x9F\x8E\xB5") == 0);

    const uint8_t withNul[] = "GET / HTTP/1.1\r\nx-bad: a\0b\r\n\r\n";
    QuantapHTTPReadCursor nulCursor{};
    quantap_http_read_cursor_init(&nulCursor);
    const int32_t okNul = quantap_http_read_verdict(
        withNul,
        static_cast<int32_t>(sizeof(withNul) - 1),
        &nulCursor,
        &kind,
        &reject,
        &method,
        nullptr,
        0,
        nullptr,
        0,
        pairs,
        sizeof(pairs),
        body,
        static_cast<int32_t>(sizeof(body)),
        &bodyLen);
    QUANTAP_NATIVE_EXPECT_EQ(okNul, 1);
    QUANTAP_NATIVE_EXPECT(quantap_http_header_pairs_find(pairs, "x-missing") == nullptr);
}

void testRejectNonUTF8InputsWithoutCrashing() {
    const char* bad = "http://127.0.0.1/\xFF\xFE";
    dispatch_semaphore_t sem = dispatch_semaphore_create(0);
    int32_t seenError = -1;
    FetchTestCtx testCtx{sem, &seenError};
    quantap_http_fetch_get(
        bad,
        nullptr,
        1.0,
        1024,
        1,
        dispatch_get_global_queue(QOS_CLASS_DEFAULT, 0),
        fetchTestCallback,
        &testCtx);
    dispatch_semaphore_wait(sem, DISPATCH_TIME_FOREVER);
    dispatch_release(sem);
    QUANTAP_NATIVE_EXPECT_EQ(seenError, EINVAL);

    char out[64] = {};
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_fetch_redirect_url("http://127.0.0.1/", bad, out, sizeof(out)), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_fetch_redirect_keeps_header("http://127.0.0.1/", bad, "\xFF"), 0);
}

void testRedirectSSRFValidationBlocksPrivateAndNonCanonicalTargets() {
    const char* pub = "https://example.com/start";
    const char* pubHTTP = "http://example.com/start";
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_fetch_redirect_target_allowed(pub, "https://example.com/next"), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_fetch_redirect_target_allowed(pubHTTP, "https://example.com/next"), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_fetch_redirect_target_allowed(pubHTTP, "http://1.1.1.1/ok"), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_fetch_redirect_target_allowed("http://127.0.0.1:8080/a", "http://127.0.0.1:8080/b"), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_fetch_redirect_target_allowed("http://192.168.1.10:8080/a", "http://192.168.1.10:8081/b"), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_fetch_redirect_target_allowed(pub, "http://1.1.1.1/ok"), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_fetch_redirect_target_allowed(pub, "http://example.com/downgrade"), 0);

    const char* blocked[] = {
        "http://127.0.0.1/",
        "http://10.0.0.1/",
        "http://172.16.0.1/",
        "http://192.168.1.1/",
        "http://169.254.169.254/latest/meta-data/",
        "http://100.64.0.1/",
        "http://0.0.0.0/",
        "http://224.0.0.1/",
        "http://[::1]/",
        "http://[fc00::1]/",
        "http://[fe80::1]/",
        "http://[::ffff:127.0.0.1]/",
        "http://[::ffff:100.64.0.1]/",
        "http://2130706433/",
        "http://0x7f000001/",
        "http://0177.0.0.1/",
        "http://127.1/",
        "http://localhost/",
        "http://sub.localhost/",
        "http://localhost./",
        "http://printer.local/",
        "http://nonexistent.invalid/",
        "file:///etc/passwd",
        "ftp://1.1.1.1/file",
    };
    for (const char* target : blocked) {
        QUANTAP_NATIVE_EXPECT_EQ(quantap_http_fetch_redirect_target_allowed(pub, target), 0);
    }
}

} // namespace

int runHTTPWireRequestPolicyTests() {
    const int start = quantap::native_test::failureCount();
    testReadVerdictContentLengthBounds();
    testReadVerdictRejectsSmugglingAndBadHeads();
    testReadVerdictEmptyHeaderValue();
    testTruncatedHeaderPairsNeverOverreads();
    testGETKeepsIdentityHeadersAndRedirectDropsSecrets();
    testRejectNullURL();
    testRejectInvalidMaxBytes();
    testReadVerdictSplitHeadersUTF8AndNulHeader();
    testRejectNonUTF8InputsWithoutCrashing();
    testRedirectSSRFValidationBlocksPrivateAndNonCanonicalTargets();
    return quantap::native_test::failureCount() - start;
}
