#pragma once

#include <stdint.h>

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

#if defined(__cplusplus) || !defined(__OBJC__)
int quantap_ssdp_max_description_bytes(void);
double quantap_ssdp_description_resource_seconds(void);

/// `1` when datagram byte count may become UTF-8 text (!empty && < max).
int quantap_ssdp_datagram_text_ok(int byteCount);

/// Caller owns the started-set; C decides from membership + count.
int quantap_ssdp_should_fetch_description(int alreadyStarted, int startedCount);

/// 1 if 2xx non-empty body should keep its started-set claim; errors/non-2xx/empty release for retry.
int quantap_ssdp_description_fetch_keeps_claim(int error, int httpStatus, int bodyLen);

/// `1` when the description is a renderer. Any other 200 body releases the fetch slot.
int quantap_ssdp_description_keeps_slot(int rendererAccepted);

/// LOCATION host must equal UDP peer (brackets stripped, case-insensitive).
int quantap_ssdp_hosts_match(
    const char* _Nullable urlHost, const char* _Nullable sourceHost);

/// `rawValid=0` → min; else clamp to [min, max].
int quantap_ssdp_clamp_mx(int rawValid, int rawValue);

double quantap_ssdp_reply_delay(int mx, double unit);

int quantap_ssdp_max_age_seconds(void);
int quantap_ssdp_alive_interval_seconds(void);

/// `addr` is network-byte-order IPv4 (`in_addr_t`).
int quantap_ssdp_is_lan_source(uint32_t addr);
#endif

typedef struct QuantapSSDPReplyAdmit {
    int admit;
    int nextSeen;
    int nextTotal;
    int resetWindow;
} QuantapSSDPReplyAdmit;

#if defined(__cplusplus) || !defined(__OBJC__)
/// Admit decision; the caller owns the per-source map and passes current seen/total/window.
void quantap_ssdp_reply_admit_decide(
    QuantapSSDPReplyAdmit* _Nonnull out,
    uint32_t addr,
    int seenForSource,
    int total,
    double now,
    double windowStart);
#endif

enum {
    quantapSSDPTargetAll = 0,
    quantapSSDPTargetRoot = 1,
    quantapSSDPTargetOther = 2
};

#if defined(__cplusplus) || !defined(__OBJC__)
/// Parse ST token; writes trimmed other into `otherOut` when kind is Other.
int quantap_ssdp_target_parse(
    const char* _Nullable raw, char* _Nullable otherOut, int otherCap);

int quantap_ssdp_target_matches(
    int kind,
    const char* _Nullable needle,
    const char* _Nullable usnST,
    const char* _Nullable recordUUID);
#endif

double quantap_upnp_soap_default_timeout(void);
double quantap_upnp_soap_protocol_info_timeout(void);

typedef struct QuantapAVTransport QuantapAVTransport;

QuantapAVTransport* _Nullable quantap_av_transport_create(void);
void quantap_av_transport_destroy(QuantapAVTransport* _Nullable av);

/// Control URL, stream URL, and PCM shape for the next SetURI+Play on `av`.
void quantap_av_transport_note(
    QuantapAVTransport* _Nullable av,
    const char* _Nullable controlURL,
    const char* _Nullable streamURL,
    double rate,
    int bits,
    int channels,
    int wavBody);
#if defined(__cplusplus) || !defined(__OBJC__)
/// 1 when the SOAP action got a non-error status. `play` 0 is SetAVTransportURI.
int quantap_av_transport_post(const QuantapAVTransport* _Nullable av, int play);
/// 1 when Stop got a non-error status.
int quantap_av_transport_stop(const QuantapAVTransport* _Nullable av);
int quantap_av_transport_media_shape(
    const QuantapAVTransport* _Nullable av,
    double* _Nullable rate,
    int* _Nullable bits,
    int* _Nullable channels,
    int* _Nullable wavBody);
#endif

typedef enum QuantapUPnPError : int32_t {
    quantapUPnPErrorInvalidAction __attribute__((swift_name("invalidAction"))) = 0,
    quantapUPnPErrorInvalidArgs __attribute__((swift_name("invalidArgs"))) = 1,
    quantapUPnPErrorActionFailed __attribute__((swift_name("actionFailed"))) = 2,
    quantapUPnPErrorTransitionNotAvailable __attribute__((swift_name("transitionNotAvailable"))) = 3,
    quantapUPnPErrorResourceNotFound __attribute__((swift_name("resourceNotFound"))) = 4,
    quantapUPnPErrorInvalidInstanceID __attribute__((swift_name("invalidInstanceID"))) = 5,
    quantapUPnPErrorNoSuchObject __attribute__((swift_name("noSuchObject"))) = 6
} __attribute__((enum_extensibility(open))) QuantapUPnPError;

#if defined(__cplusplus) || !defined(__OBJC__)
int quantap_upnp_error_http_status(void);
int quantap_upnp_error_code(int errorKind);
const char* _Nonnull quantap_upnp_error_description(int errorKind);

/// `.none` → invalidArgs; any other action → invalidAction.
int quantap_upnp_error_for_unknown(int actionIsNone);
#endif

enum {
    quantapSOAPActionNone = 0,
    quantapSOAPActionGetProtocolInfo = 1,
    quantapSOAPActionGetCurrentConnectionIDs = 2,
    quantapSOAPActionGetCurrentConnectionInfo = 3,
    quantapSOAPActionBrowse = 4,
    quantapSOAPActionSearch = 5,
    quantapSOAPActionGetSearchCapabilities = 6,
    quantapSOAPActionGetSortCapabilities = 7,
    quantapSOAPActionGetSystemUpdateID = 8,
    quantapSOAPActionSetAVTransportURI = 9,
    quantapSOAPActionPlay = 10,
    quantapSOAPActionPause = 11,
    quantapSOAPActionStop = 12,
    quantapSOAPActionGetTransportInfo = 13,
    quantapSOAPActionGetPositionInfo = 14,
    quantapSOAPActionGetDeviceCapabilities = 15,
    quantapSOAPActionGetTransportSettings = 16,
    quantapSOAPActionGetMediaInfo = 17,
    quantapSOAPActionSeek = 18,
    quantapSOAPActionNext = 19,
    quantapSOAPActionPrevious = 20,
    quantapSOAPActionSetVolume = 21,
    quantapSOAPActionGetVolume = 22,
    quantapSOAPActionSetMute = 23,
    quantapSOAPActionGetMute = 24,
    quantapSOAPActionOther = 25,
    quantapSOAPActionGetCurrentTransportActions = 26
};

int quantap_soap_action_parse(const char* _Nullable raw);

const char* _Nullable quantap_soap_action_wire(int code);

int quantap_soap_action_is_wire(int code);
int quantap_soap_action_is_content_directory_query(int code);

enum {
    quantapDMRArgOk = -1,
    quantapDMRArgInvalidArgs = quantapUPnPErrorInvalidArgs,
    quantapDMRArgInvalidInstanceID = quantapUPnPErrorInvalidInstanceID
};

#if defined(__cplusplus) || !defined(__OBJC__)
/// Missing/empty InstanceID → Ok (-1). Else error kind or Ok.
int quantap_dmr_instance_id_error(const char* _Nullable xml, int xmlLen);

/// ConnectionID must be present and 0. Else InvalidArgs.
int quantap_dmr_connection_id_error(const char* _Nullable xml, int xmlLen);

/// Bytes needed including NUL, or 0 on bad args. Writes when outCap sufficient.
int quantap_upnp_xml_escape(
    const char* _Nullable in,
    int inLen,
    char* _Nullable out,
    int outCap);
#endif

int quantap_upnp_xml_unescape(
    const char* _Nullable in,
    int inLen,
    char* _Nullable out,
    int outCap);

/// Element text by local name. -1 missing; else length (no NUL). Size-query: outCap=0.
int quantap_upnp_xml_element(
    const char* _Nullable xml,
    int xmlLen,
    const char* _Nullable localName,
    char* _Nullable out,
    int outCap);

/// First `prefix` opening-tag local name (e.g. `u:`). -1 missing.
int quantap_upnp_xml_tag_prefix(
    const char* _Nullable xml,
    int xmlLen,
    const char* _Nullable prefix,
    char* _Nullable out,
    int outCap);

#if defined(__cplusplus) || !defined(__OBJC__)
/// SOAP response envelope. Size-query: outCap=0 returns bytes including NUL.
int quantap_upnp_xml_soap_response(
    const char* _Nullable service,
    const char* _Nullable action,
    const char* _Nullable inner,
    char* _Nullable out,
    int outCap);

/// SOAP fault for a QuantapUPnPError kind. Size-query: outCap=0.
int quantap_upnp_xml_soap_fault(
    int errorKind,
    char* _Nullable out,
    int outCap);
#endif

/// 1 when the SOAP body contains a Fault element.
int quantap_upnp_soap_body_is_fault(const char* _Nullable xml, int xmlLen);

/// UPnP errorCode from a SOAP Fault body, or 0 when absent.
int quantap_upnp_soap_fault_error_code(const char* _Nullable xml, int xmlLen);

#if defined(__cplusplus) || !defined(__OBJC__)
/// Device description (`servicesPacked`: repeating type/id/scpd/control NUL fields + extra NUL). `outCap=0` queries size.
int quantap_upnp_xml_device_description(
    const char* _Nullable deviceType,
    const char* _Nullable friendlyName,
    const char* _Nullable uuid,
    const char* _Nullable urlBase,
    const char* _Nullable manufacturer,
    const char* _Nullable servicesPacked,
    int servicesPackedLen,
    char* _Nullable out,
    int outCap);

/// SCPD (`actionNames`/`statePacked`: NUL-separated + extra NUL). `outCap=0` queries size.
int quantap_upnp_xml_scpd(
    const char* _Nullable actionNames,
    int actionNamesLen,
    const char* _Nullable statePacked,
    int statePackedLen,
    char* _Nullable out,
    int outCap);

/// Require http, valid host (loopback or `lanIPv4`), no CR/LF, and `port == streamPort`.
int quantap_dmr_stream_uri_allows(
    const char* _Nullable scheme,
    const char* _Nullable host,
    int portValid,
    int port,
    const char* _Nullable lanIPv4,
    int streamPort);

/// Reject CR/LF and `%0d`/`%0a`; empty path defaults to "/stream.wav".
int quantap_dmr_stream_uri_request_path(
    const char* _Nullable path,
    const char* _Nullable pathPercentEncodedLower,
    char* _Nullable out,
    int outCap);

/// Endpoint port: missing → 80; raw must fit UInt16 and be non-zero.
int quantap_dmr_stream_uri_endpoint_port(int hasPort, int rawPort, int* _Nonnull outPort);
#endif

/// IFF gate + excluded BSD prefixes (lo/utun/ipsec/ppp/gif/stf/awdl/llw); `flags` = `ifaddrs.ifa_flags`.
int quantap_lan_interface_eligible(const char* _Nullable name, int32_t flags);

enum {
    quantapDMRStateStopped = 0,
    quantapDMRStatePlaying = 1,
    quantapDMRStatePausedPlayback = 2,
    quantapDMRStateTransitioning = 3,
    quantapDMRStateNoMediaPresent = 4,
    quantapDMRStateOther = 5
};

/// Parse SOAP transport token (case-insensitive). Empty → stopped; unknown → other.
int quantap_dmr_transport_state_parse(const char* _Nullable raw);

int quantap_dmr_transport_state_is_playing(int stateKind);
int quantap_dmr_transport_state_is_idle_stopped(int stateKind, const char* _Nullable otherRaw);

/// rxBytesPerSecond > 500 || state playing.
int quantap_dmr_http_in_is_playing(double rxBytesPerSecond, int stateKind);

typedef struct QuantapDMRTransportState {
    int32_t kind;
    char otherBuf[128];
} QuantapDMRTransportState;

int quantap_dmr_transport_state_soap(
    int stateKind,
    const char* _Nullable otherRaw,
    char* _Nullable out,
    int cap);

int quantap_dmr_transport_state_soap_wire(
    int stateKind,
    const char* _Nullable otherRaw,
    char* _Nullable out,
    int cap);

int quantap_dmr_transport_chrome_soap_row(
    int stateKind,
    const char* _Nullable otherRaw,
    char* _Nullable out,
    int cap);

enum {
    quantapDMRHTTPInPlaying = 0,
    quantapDMRHTTPInWaitingPCM = 1,
    quantapDMRHTTPInIdle = 2,
    quantapDMRHTTPInFallback = 3
};

int quantap_dmr_http_in_status(
    double rxBytesPerSecond,
    int clientCount,
    int stateKind,
    const char* _Nullable otherRaw,
    char* _Nullable soapOut,
    int soapCap);

enum {
    quantapDLNATransportIdle = 0,
    quantapDLNATransportSearching = 1,
    quantapDLNATransportSelected = 2,
    quantapDLNATransportServerOnly = 3,
    quantapDLNATransportSettingURI = 4,
    quantapDLNATransportPlaying = 5,
    quantapDLNATransportStopped = 6,
    quantapDLNATransportSwitching = 7,
    quantapDLNATransportNoControlURL = 8,
    quantapDLNATransportFailed = 9
};

typedef struct QuantapDLNATransportStatus {
    int32_t kind;
    char failedMessageBuf[256];
} QuantapDLNATransportStatus;

int quantap_dlna_transport_status_label(
    int statusKind,
    const char* _Nullable failedMessage,
    char* _Nullable out,
    int cap);

QUANTAP_C_BRIDGE_END
