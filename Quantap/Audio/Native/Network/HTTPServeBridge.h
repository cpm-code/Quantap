#pragma once

#include <dispatch/dispatch.h>
#include <stdint.h>

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

/// Write status line + headers into `out` (no NUL required); `extras` are caller-sorted `"Key: Value\r\n"`.
int32_t quantap_http_serve_header_write(
    char* _Nullable out,
    int32_t out_cap,
    int32_t status,
    const char* _Nonnull reason,
    const char* _Nonnull content_type,
    int32_t body_count,
    int32_t close,
    const char* _Nullable extras);

#if defined(__cplusplus) || !defined(__OBJC__)
int32_t quantap_http_serve_stream_prelude_write(
    char* _Nullable out,
    int32_t out_cap,
    const char* _Nonnull content_type);

int32_t quantap_http_serve_stream_prelude_write_chunked(
    char* _Nullable out,
    int32_t out_cap,
    const char* _Nonnull content_type);

int32_t quantap_http_chunk_header_write(
    char* _Nullable out,
    int32_t out_cap,
    int32_t chunk_len);

const char* quantap_http_serve_reason(int32_t status);

const char* quantap_http_serve_xml_content_type(void);
const char* quantap_http_serve_text_plain_content_type(void);
const char* quantap_http_serve_not_found_body(void);
#endif
const char* quantap_http_serve_allow_header(void);

struct QuantapHTTPTcpConnection;

typedef int (*QuantapPCMHTTPReadFn)(
    void* _Nullable dest, int max_len, int content_bpf, int ring_bpf, void* _Nullable ctx);
typedef void (*QuantapPCMHTTPDropFn)(int kind, double seconds, void* _Nullable ctx);
typedef double (*QuantapPCMHTTPSecondsFn)(int kind, void* _Nullable ctx);

typedef struct QuantapPCMHTTPRingOps {
    QuantapPCMHTTPReadFn _Nullable readFn;
    QuantapPCMHTTPDropFn _Nullable dropFn;
    QuantapPCMHTTPSecondsFn _Nullable secondsFn;
    void* _Nullable ctx;
} QuantapPCMHTTPRingOps;

typedef struct QuantapPCMHTTPServer QuantapPCMHTTPServer;

QuantapPCMHTTPServer* _Nonnull quantap_pcmhttp_server_create(dispatch_queue_t _Nonnull queue);
void quantap_pcmhttp_server_destroy(QuantapPCMHTTPServer* _Nullable server);
void quantap_pcmhttp_server_set_ring_ops(QuantapPCMHTTPServer* _Nonnull server, QuantapPCMHTTPRingOps ops);
#if defined(__cplusplus) || !defined(__OBJC__)
void quantap_pcmhttp_server_set_format(
    QuantapPCMHTTPServer* _Nonnull server,
    double rate,
    int bits,
    int channels,
    int content_bpf,
    int ring_bpf,
    int is_float);
void quantap_pcmhttp_server_set_stream_body(QuantapPCMHTTPServer* _Nonnull server, int body);
void quantap_pcmhttp_server_set_wav_unknown(QuantapPCMHTTPServer* _Nonnull server, int on);
void quantap_pcmhttp_server_set_chunked(QuantapPCMHTTPServer* _Nonnull server, int on);
void quantap_pcmhttp_server_set_preroll(QuantapPCMHTTPServer* _Nonnull server, double seconds);
void quantap_pcmhttp_server_set_didl(
    QuantapPCMHTTPServer* _Nonnull server,
    const char* _Nullable title,
    const char* _Nullable artist);
void quantap_pcmhttp_server_set_source_protocol(
    QuantapPCMHTTPServer* _Nonnull server, const char* _Nullable protocol_info);
void quantap_pcmhttp_server_set_identity(
    QuantapPCMHTTPServer* _Nonnull server,
    const char* _Nullable uuid,
    const char* _Nullable friendly_name,
    const char* _Nullable manufacturer);
#endif
void quantap_pcmhttp_server_set_port(QuantapPCMHTTPServer* _Nonnull server, uint16_t port);
#if defined(__cplusplus) || !defined(__OBJC__)
int quantap_pcmhttp_server_has_live(const QuantapPCMHTTPServer* _Nonnull server);
#endif
int quantap_pcmhttp_server_needs_rearm(
    const QuantapPCMHTTPServer* _Nonnull server, double now, int pcm_waiting);
int quantap_pcmhttp_server_connected_clients(const QuantapPCMHTTPServer* _Nonnull server);
int64_t quantap_pcmhttp_server_bytes_sent(const QuantapPCMHTTPServer* _Nonnull server);
int quantap_pcmhttp_server_url(
    const QuantapPCMHTTPServer* _Nonnull server,
    const char* _Nullable host,
    int which,
    char* _Nullable out,
    int cap);
void quantap_pcmhttp_server_drop_live(QuantapPCMHTTPServer* _Nonnull server);
#if defined(__cplusplus) || !defined(__OBJC__)
void quantap_pcmhttp_server_serve_stream(
    QuantapPCMHTTPServer* _Nonnull server, struct QuantapHTTPTcpConnection* _Nullable conn);
void quantap_pcmhttp_server_send_stream_head(
    QuantapPCMHTTPServer* _Nonnull server, struct QuantapHTTPTcpConnection* _Nullable conn);
#endif
void quantap_pcmhttp_server_handle(
    QuantapPCMHTTPServer* _Nonnull server,
    int method_kind,
    const char* _Nonnull path,
    const char* _Nullable soap_action,
    const uint8_t* _Nullable soap_body,
    int32_t soap_body_len,
    const char* _Nullable lan_stream_url,
    const char* _Nullable description_base,
    struct QuantapHTTPTcpConnection* _Nullable conn);

void quantap_pcmhttp_server_push_state(
    QuantapPCMHTTPServer* _Nonnull server,
    double rate,
    int bits,
    int channels,
    int content_bpf,
    int ring_bpf,
    int is_float,
    int stream_body,
    int wav_unknown,
    double preroll,
    const char* _Nullable title,
    const char* _Nullable artist,
    const char* _Nullable protocol_info,
    const char* _Nullable uuid,
    const char* _Nullable friendly_name,
    const char* _Nullable manufacturer,
    uint16_t port);

QUANTAP_C_BRIDGE_END
