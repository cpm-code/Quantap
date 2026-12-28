#pragma once

#include <stdint.h>

#include "HTTPWireBridge.h"

#ifdef __cplusplus
extern "C" {
#endif

#ifdef __clang__
#pragma clang assume_nonnull begin
#endif

typedef enum QuantapHTTPRearmReason : int32_t {
    quantapHTTPRearmReasonIdleOutput __attribute__((swift_name("idleOutput"))) = 0,
    quantapHTTPRearmReasonReadyOutput __attribute__((swift_name("readyOutput"))) = 1,
    quantapHTTPRearmReasonAbortedReclock __attribute__((swift_name("abortedReclock"))) = 2
} __attribute__((enum_extensibility(open))) QuantapHTTPRearmReason;

void quantap_http_rearm_reason_success_line(int32_t code, char* _Nullable out, int cap);

typedef struct QuantapHTTPMethod {
    int32_t kind;
    char otherBuf[48];
} QuantapHTTPMethod;

typedef enum QuantapHTTPHeaderDuplicate : int32_t {
    quantapHTTPHeaderKeepFirst __attribute__((swift_name("keepFirst"))) = 0,
    quantapHTTPHeaderKeepLast __attribute__((swift_name("keepLast"))) = 1
} __attribute__((enum_extensibility(open))) QuantapHTTPHeaderDuplicate;

void quantap_http_method_make(int32_t kind, const char* _Nullable other, QuantapHTTPMethod* _Nullable out);
void quantap_http_method_parse(const char* _Nullable raw, QuantapHTTPMethod* _Nullable out);
#if defined(__cplusplus) || !defined(__OBJC__)
void quantap_http_method_token(int32_t kind, const char* _Nullable other, char* _Nullable out, int cap);
#endif
void quantap_http_method_token_presentation(QuantapHTTPMethod method, char* _Nullable out, int cap);
int32_t quantap_http_method_is_safe_read(int32_t kind);
#if defined(__cplusplus) || !defined(__OBJC__)
int32_t quantap_http_status_code_parse(const char* _Nullable head);
#endif

typedef enum QuantapUPnPHTTPRoute : int32_t {
    quantapUPnPHTTPRouteStream __attribute__((swift_name("stream"))) = 0,
    quantapUPnPHTTPRouteDescription __attribute__((swift_name("description"))) = 1,
    quantapUPnPHTTPRouteContentDirectorySCPD __attribute__((swift_name("contentDirectorySCPD"))) = 2,
    quantapUPnPHTTPRouteConnectionManagerSCPD __attribute__((swift_name("connectionManagerSCPD"))) = 3,
    quantapUPnPHTTPRouteAVTransportSCPD __attribute__((swift_name("avTransportSCPD"))) = 4,
    quantapUPnPHTTPRouteRenderingControlSCPD __attribute__((swift_name("renderingControlSCPD"))) = 5,
    quantapUPnPHTTPRouteContentDirectoryControl __attribute__((swift_name("contentDirectoryControl"))) = 6,
    quantapUPnPHTTPRouteConnectionManagerControl __attribute__((swift_name("connectionManagerControl"))) = 7,
    quantapUPnPHTTPRouteAVTransportControl __attribute__((swift_name("avTransportControl"))) = 8,
    quantapUPnPHTTPRouteRenderingControlControl __attribute__((swift_name("renderingControlControl"))) = 9,
    quantapUPnPHTTPRouteOther __attribute__((swift_name("other"))) = 10
} __attribute__((enum_extensibility(open))) QuantapUPnPHTTPRoute;

#if defined(__cplusplus) || !defined(__OBJC__)
int32_t quantap_upnp_http_route_parse(const char* _Nullable path);
int32_t quantap_upnp_http_route_is_content_directory_soap(int32_t code);

/// Content Directory control, ConnectionManager control, or other (404).
int32_t quantap_upnp_http_post_service(int32_t route);

/// Connection 0 state variables. `directionInput` 0 is Output (media server), 1 is Input (renderer).
/// Returns bytes written excluding the NUL, or -1 when the buffer does not fit.
int quantap_upnp_connection_info_soap(int directionInput, char* _Nullable out, int cap);
#endif

int32_t quantap_http_header_fields_should_write(int32_t duplicates, int32_t alreadyHasKey);

#ifdef __clang__
#pragma clang assume_nonnull end
#endif

#ifdef __cplusplus
}
#endif
