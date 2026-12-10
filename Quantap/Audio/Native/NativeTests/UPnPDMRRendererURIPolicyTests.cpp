#include "NativeTestAssert.hpp"
#include "UPnPDMRRendererInternal.hpp"

#include <cstring>

namespace {

int admittedPort(const char* uri) {
    quantap_dmr::URIParts parts;
    QUANTAP_NATIVE_EXPECT(quantap_dmr::splitURI(uri, &parts));
    int port = 0;
    if (quantap_dmr_stream_uri_endpoint_port(parts.hasPort, static_cast<int>(parts.port), &port) == 0) return -1;
    return port;
}

void testRendererURIReportsWrittenBytesAndOverflow() {
    QuantapDMRRenderer* renderer = quantap_dmr_renderer_create(nullptr, nullptr, nullptr);
    QUANTAP_NATIVE_EXPECT(renderer != nullptr);
    if (renderer == nullptr) return;
    char empty[8]{};
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dmr_renderer_uri(renderer, empty, 8), 0);
    QUANTAP_NATIVE_EXPECT_EQ(empty[0], '\0');
    renderer->state->hasURI = true;
    renderer->state->uri = "http://10.0.0.8/stream.wav";
    char fit[64]{};
    const int32_t wrote = quantap_dmr_renderer_uri(renderer, fit, static_cast<int32_t>(sizeof fit));
    QUANTAP_NATIVE_EXPECT_EQ(wrote, static_cast<int32_t>(renderer->state->uri.size()));
    QUANTAP_NATIVE_EXPECT(std::strcmp(fit, renderer->state->uri.c_str()) == 0);
    char shortBuf[4]{};
    shortBuf[0] = 'x';
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dmr_renderer_uri(renderer, shortBuf, 4), -1);
    QUANTAP_NATIVE_EXPECT_EQ(shortBuf[3], '\0');
    QUANTAP_NATIVE_EXPECT(std::strncmp(shortBuf, "htt", 3) == 0);
    quantap_dmr_renderer_destroy(renderer);
}

void testPortMustBeWholeDecimalToken() {
    QUANTAP_NATIVE_EXPECT_EQ(admittedPort("http://192.168.1.5:8080/stream.wav"), 8080);
    QUANTAP_NATIVE_EXPECT_EQ(admittedPort("http://[fe80::1]:8080/stream.wav"), 8080);
    QUANTAP_NATIVE_EXPECT_EQ(admittedPort("http://u:p@10.0.0.1:65535/stream.wav"), 65535);
    QUANTAP_NATIVE_EXPECT_EQ(admittedPort("http://192.168.1.5/stream.wav"), 80);
    for (const char* uri : {
             "http://192.168.1.5:4294975488/stream.wav",
             "http://[fe80::1]:4294975488/stream.wav",
             "http://192.168.1.5:80abc/stream.wav",
             "http://192.168.1.5:-80/stream.wav",
             "http://192.168.1.5:+80/stream.wav",
             "http://192.168.1.5:65536/stream.wav",
         }) {
        QUANTAP_NATIVE_EXPECT_EQ(admittedPort(uri), -1);
    }
}

} // namespace

QUANTAP_NATIVE_BELT_VOID(UPnPDMRRendererURIPolicyTests) {
    testRendererURIReportsWrittenBytesAndOverflow();
    testPortMustBeWholeDecimalToken();
}
