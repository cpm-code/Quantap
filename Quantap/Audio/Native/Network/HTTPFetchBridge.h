#pragma once

#include <dispatch/dispatch.h>
#include <stdint.h>

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

/// Ephemeral `NSURLSession` GET/POST with bounded body and optional redirect block.

typedef void (*QuantapHTTPFetchCallback)(
    int32_t http_status,
    const uint8_t* _Nullable body,
    int32_t body_len,
    int32_t error,
    const char* _Nullable retry_after,
    void* _Nullable ctx);

#if defined(__cplusplus) || !defined(__OBJC__)
void quantap_http_fetch_get(
    const char* _Nonnull url_cstr,
    const char* _Nullable headers,
    double timeout_seconds,
    int32_t max_bytes,
    int32_t no_redirect,
    dispatch_queue_t queue,
    QuantapHTTPFetchCallback cb,
    void* _Nullable ctx);

/// Header value a GET built from `headers` would send. 1 when non-empty.
int quantap_http_fetch_get_header_value(
    const char* _Nullable headers,
    const char* _Nonnull name,
    char* _Nonnull out,
    int32_t cap);

/// 1 when a redirect to another host may still send this header.
int quantap_http_fetch_redirect_keeps_header(
    const char* _Nullable from_url,
    const char* _Nullable to_url,
    const char* _Nullable name);

/// URL to follow. Cross-host redirects drop secret query keys. 1 when `out` is set.
int quantap_http_fetch_redirect_url(
    const char* _Nullable from_url,
    const char* _Nullable to_url,
    char* _Nonnull out,
    int32_t cap);

/// 1 when following a redirect from `from_url` to `to_url` passes SSRF validation.
int quantap_http_fetch_redirect_target_allowed(
    const char* _Nullable from_url,
    const char* _Nullable to_url);

/// `headers` optional multiline "Name: value\\r\\n" block (UTF-8).
void quantap_http_fetch_post(
    const char* _Nonnull url_cstr,
    const char* _Nullable headers,
    const uint8_t* _Nullable body,
    int32_t body_len,
    double timeout_seconds,
    int32_t max_bytes,
    int32_t no_redirect,
    dispatch_queue_t queue,
    QuantapHTTPFetchCallback cb,
    void* _Nullable ctx);
#endif

typedef struct QuantapHTTPFetchResult {
    int32_t status;
    int32_t error;
    int32_t bodyLen;
    uint8_t* _Nullable body;
} QuantapHTTPFetchResult;

#if defined(__cplusplus) || !defined(__OBJC__)
/// Synchronous GET/POST. `out->body` is malloc memory; caller frees it.
void quantap_http_fetch_wait(
    int32_t is_post,
    const char* _Nonnull url,
    const char* _Nullable headers,
    const uint8_t* _Nullable body,
    int32_t body_len,
    double timeout_seconds,
    int32_t max_bytes,
    int32_t no_redirect,
    QuantapHTTPFetchResult* _Nonnull out);
#endif

/// Asynchronous GET/POST returning a positive task id for `quantap_http_fetch_cancel`, or 0 on immediate rejection.
int64_t quantap_http_fetch_start(
    int32_t is_post,
    const char* _Nonnull url,
    const char* _Nullable headers,
    const uint8_t* _Nullable body,
    int32_t body_len,
    double timeout_seconds,
    int32_t max_bytes,
    int32_t no_redirect,
    dispatch_queue_t queue,
    QuantapHTTPFetchCallback cb,
    void* _Nullable ctx);

void quantap_http_fetch_cancel(int64_t task_id);

QUANTAP_C_BRIDGE_END
