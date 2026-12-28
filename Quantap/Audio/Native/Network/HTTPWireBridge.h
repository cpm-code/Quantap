#pragma once

#include <dispatch/dispatch.h>
#include <stdint.h>

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

/// BSD-socket TCP wire for DLNA HTTP; one serial `queue` owns each listener/connection and its callbacks.

typedef struct QuantapHTTPTcpListener QuantapHTTPTcpListener;
typedef struct QuantapHTTPTcpConnection QuantapHTTPTcpConnection;

typedef void (*QuantapHTTPTCPAcceptCallback)(
    QuantapHTTPTcpConnection* conn,
    void* _Nullable ctx);

typedef void (*QuantapHTTPTCPCompleteCallback)(int32_t status, void* _Nullable ctx);

typedef void (*QuantapHTTPTCPReceiveCallback)(
    const uint8_t* _Nullable data,
    int32_t len,
    int32_t complete,
    int32_t error,
    void* _Nullable ctx);

/// `ready` non-zero when the client socket is connected; zero on failure.
typedef void (*QuantapHTTPTCPClientStateCallback)(int32_t ready, void* _Nullable ctx);

#if defined(__cplusplus) || !defined(__OBJC__)
/// Binds `INADDR_ANY` with `SO_REUSEADDR`; returns host-order port or 0.
uint16_t quantap_http_tcp_listener_start(
    QuantapHTTPTcpListener* _Nullable listener,
    uint16_t port_host_order,
    QuantapHTTPTCPAcceptCallback accept_cb,
    void* _Nullable ctx);

QuantapHTTPTcpConnection* _Nullable quantap_http_tcp_client_connect(
    const char* _Nonnull host,
    uint16_t port_host_order,
    dispatch_queue_t queue,
    QuantapHTTPTCPClientStateCallback state_cb,
    void* _Nullable ctx);

void quantap_http_tcp_connection_retain(QuantapHTTPTcpConnection* _Nullable conn);
#endif
void quantap_http_tcp_connection_release(QuantapHTTPTcpConnection* _Nullable conn);

#if defined(__cplusplus) || !defined(__OBJC__)
void quantap_http_tcp_connection_cancel(QuantapHTTPTcpConnection* _Nullable conn);

/// `status` 0 on success; otherwise a positive `errno` or negative internal code.
void quantap_http_tcp_connection_send(
    QuantapHTTPTcpConnection* _Nullable conn,
    const uint8_t* _Nonnull bytes,
    int32_t len,
    QuantapHTTPTCPCompleteCallback complete_cb,
    void* _Nullable ctx);

/// `data` is valid only during `recv_cb`; `complete` != 0 on EOF/cancel, `error` carries `errno`.
void quantap_http_tcp_connection_receive(
    QuantapHTTPTcpConnection* _Nullable conn,
    int32_t min_len,
    int32_t max_len,
    QuantapHTTPTCPReceiveCallback recv_cb,
    void* _Nullable ctx);
#endif

typedef struct {
    int32_t scannedCount;
    int32_t headerEndOffset;
} QuantapHTTPReadCursor;

enum {
    quantapHTTPReadNeedMore = 0,
    quantapHTTPReadRequest = 1,
    quantapHTTPReadReject = 2,
};

enum {
    quantapHTTPReadRejectHeaderTooLarge = 0,
    quantapHTTPReadRejectMalformedHead = 1,
    quantapHTTPReadRejectBodyTooLarge = 2,
    quantapHTTPReadRejectDeadline = 3,
    quantapHTTPReadRejectClosed = 4,
    quantapHTTPReadRejectTooManyPending = 5,
};

enum {
    quantapHTTPMethodGet = 0,
    quantapHTTPMethodHead = 1,
    quantapHTTPMethodPost = 2,
    quantapHTTPMethodOther = 3,
};

#if defined(__cplusplus) || !defined(__OBJC__)
int32_t quantap_http_read_max_header_bytes(void);
#endif
int32_t quantap_http_read_max_body_bytes(void);
#if defined(__cplusplus) || !defined(__OBJC__)
double quantap_http_read_header_deadline_seconds(void);
int32_t quantap_http_read_receive_chunk_bytes(void);
int32_t quantap_http_read_max_pending_connections(void);
#endif

typedef struct QuantapHTTPReadLimits {
    int32_t maxHeaderBytes;        // cppcheck-suppress uninitMemberVarNoCtor
    int32_t maxBodyBytes;          // cppcheck-suppress uninitMemberVarNoCtor
    double headerDeadlineSeconds;  // cppcheck-suppress uninitMemberVarNoCtor
    int32_t receiveChunkBytes;     // cppcheck-suppress uninitMemberVarNoCtor
    int32_t maxPendingConnections; // cppcheck-suppress uninitMemberVarNoCtor
} QuantapHTTPReadLimits;

#if defined(__cplusplus) || !defined(__OBJC__)
void quantap_http_read_limits(QuantapHTTPReadLimits* _Nullable out);
int32_t quantap_http_read_admits_pending(int32_t pending);
#endif

void quantap_http_read_cursor_init(QuantapHTTPReadCursor* _Nonnull cursor);

#if defined(__cplusplus) || !defined(__OBJC__)
/// Returns 1 when the head terminator is found; `out_offset` is the start index.
int32_t quantap_http_read_header_end_offset(
    const uint8_t* _Nullable data,
    int32_t len,
    QuantapHTTPReadCursor* _Nonnull cursor,
    int32_t* _Nonnull out_offset);
#endif

/// `header_pairs` is optional `\0`-delimited key/value pairs (double `\0` end).
int32_t quantap_http_read_verdict(
    const uint8_t* _Nullable data,
    int32_t len,
    QuantapHTTPReadCursor* _Nonnull cursor,
    int32_t* _Nonnull out_verdict_kind,
    int32_t* _Nonnull out_reject_reason,
    int32_t* _Nonnull out_method_kind,
    char* _Nullable out_method_other,
    int32_t method_other_cap,
    char* _Nullable out_path,
    int32_t path_cap,
    char* _Nullable header_pairs,
    int32_t header_pairs_cap,
    uint8_t* _Nullable body_out,
    int32_t body_out_cap,
    int32_t* _Nonnull body_len_out);

typedef struct QuantapHTTPTcpServer QuantapHTTPTcpServer;

typedef void (*QuantapHTTPTCPRequestCallback)(
    QuantapHTTPTcpConnection* _Nonnull conn,
    int32_t method_kind,
    const char* _Nullable method_other,
    const char* _Nonnull path,
    const char* _Nullable header_pairs,
    const uint8_t* _Nullable body,
    int32_t body_len,
    void* _Nullable ctx);

typedef void (*QuantapHTTPTCPRejectCallback)(int32_t reject_reason, void* _Nullable ctx);

/// Value of `key` in callback `header_pairs` (last one wins), or null.
const char* _Nullable quantap_http_header_pairs_find(
    const char* _Nullable header_pairs, const char* _Nonnull key);

#if defined(__cplusplus) || !defined(__OBJC__)
QuantapHTTPTcpServer* _Nullable quantap_http_tcp_server_create(dispatch_queue_t queue);
#endif

void quantap_http_tcp_server_destroy(QuantapHTTPTcpServer* _Nullable server);

#if defined(__cplusplus) || !defined(__OBJC__)
uint16_t quantap_http_tcp_server_start(
    QuantapHTTPTcpServer* _Nullable server,
    uint16_t port_host_order,
    QuantapHTTPTCPRequestCallback request_cb,
    QuantapHTTPTCPRejectCallback _Nullable reject_cb,
    void* _Nullable ctx);
#endif

void quantap_http_tcp_server_stop(QuantapHTTPTcpServer* _Nullable server);

/// Sets the IPv4 bind address for subsequent `start`/`ensure` calls (null/empty resets to `INADDR_ANY`).
int32_t quantap_http_tcp_server_set_bind_address(
    QuantapHTTPTcpServer* _Nullable server, const char* _Nullable ipv4);

uint16_t quantap_http_tcp_server_port(QuantapHTTPTcpServer* _Nullable server);

QuantapHTTPTcpServer* _Nullable quantap_http_listener_create(
    dispatch_queue_t _Nullable queue,
    QuantapHTTPTCPRequestCallback _Nullable request_cb,
    QuantapHTTPTCPRejectCallback _Nullable reject_cb,
    void* _Nullable ctx);
/// Stop when `restart` is set, then bind if the port is down. Returns the port.
uint16_t quantap_http_tcp_server_ensure(QuantapHTTPTcpServer* _Nullable server, int32_t restart);

/// Packed-pipe HTTP metadata. The next GET header reads this, and the live GET is cancelled.
void quantap_http_packed_pipe_note(double rate, int bits, int channels, int ringBytesPerFrame);
#if defined(__cplusplus) || !defined(__OBJC__)
int quantap_http_packed_pipe_load(
    double* _Nullable rate, int* _Nullable bits, int* _Nullable channels, int* _Nullable ringBytesPerFrame);
/// The stream GET currently pumping. `note` cancels it.
void quantap_http_tcp_connection_bind_live_get(QuantapHTTPTcpConnection* _Nullable connection);
void quantap_http_live_get_clear(void);
#endif

QUANTAP_C_BRIDGE_END
