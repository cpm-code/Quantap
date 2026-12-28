#pragma once

#include "HTTPFetchBridge.h"
#include "HTTPWireBridge.h"

#include <dispatch/dispatch.h>
#include <stdint.h>

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

#if defined(__cplusplus) || !defined(__OBJC__)
/// `out->body` is malloc memory the caller frees.
void quantap_upnp_soap_invoke(
    const char* controlURL,
    const char* service,
    const char* actionWire,
    const char* _Nullable body,
    double timeoutSeconds,
    QuantapHTTPFetchResult* out);
#endif

/// `streamURL` and `didl` are read only for SetAVTransportURI.
void quantap_upnp_av_invoke(
    const char* controlURL,
    int action,
    const char* _Nullable streamURL,
    const char* _Nullable didl,
    double timeoutSeconds,
    QuantapHTTPFetchResult* out);

#if defined(__cplusplus) || !defined(__OBJC__)
/// Parse MediaRenderer description; returns 0 if not a renderer, own UUID, or missing AVTransport control URL.
int quantap_upnp_device_parse_renderer(
    const char* xml,
    int xmlLen,
    const char* _Nullable ownUUID,
    char* name,
    char* control,
    char* connectionManager,
    char* renderingControl,
    char* udn,
    int cap);
#endif

/// Resolve description-relative URL to http(s) on the same host (0 if scheme/host mismatch).
int quantap_upnp_device_resolve_url(const char* raw, const char* location, char* out, int cap);

/// Parse renderer description with resolved absolute URLs (0 when unusable).
int quantap_upnp_device_renderer(
    const char* xml,
    int xmlLen,
    const char* location,
    const char* _Nullable ownUUID,
    char* name,
    char* control,
    char* connectionManager,
    char* renderingControl,
    char* udn,
    int cap);

typedef struct QuantapDMRRenderer QuantapDMRRenderer;

enum {
    quantapDMREventWrite = 0,
    quantapDMREventReset = 1,
    quantapDMREventSink = 2,
    quantapDMREventEgress = 3,
    quantapDMREventStop = 4,
    quantapDMREventError = 5,
    quantapDMREventState = 6,
    quantapDMREventSinkProtocol = 7,
    quantapDMREventStreamPort = 8
};

typedef struct QuantapDMREvent {
    double rate;
    int32_t bits;
    int32_t channels;
    int32_t fromHint;
    int32_t flag;
    const uint8_t* _Nullable bytes;
    int32_t len;
    const char* _Nullable text;
    char* _Nullable out;
    int32_t cap;
} QuantapDMREvent;

/// Write/Reset/Sink/Egress/Stop act on ring and Local DAC; SinkProtocol fills `out`; StreamPort returns port.
typedef int32_t (*QuantapDMRRendererEventFn)(int32_t kind, const QuantapDMREvent* ev, void* _Nullable ctx);

QuantapDMRRenderer* quantap_dmr_renderer_create(dispatch_queue_t queue, QuantapDMRRendererEventFn eventFn, void* _Nullable ctx);
void quantap_dmr_renderer_destroy(QuantapDMRRenderer* _Nullable renderer);

/// Pull frame stride. `clearCarry` drops a split-frame remnant.
void quantap_dmr_renderer_set_frame(QuantapDMRRenderer* renderer, int bytesPerFrame, int clearCarry);

/// Stop the pull: next generation, transport Stopped, header / carry / count cleared.
void quantap_dmr_renderer_halt(QuantapDMRRenderer* renderer);

/// Chrome reads: try-lock, last value when the pull holds the lock.
int64_t quantap_dmr_renderer_bytes_received(QuantapDMRRenderer* renderer);
int32_t quantap_dmr_renderer_state(QuantapDMRRenderer* renderer, int blocking);
/// Bytes written, excluding the NUL. `-1` when the URI does not fit in `cap`.
int32_t quantap_dmr_renderer_uri(QuantapDMRRenderer* renderer, char* out, int32_t cap);

/// Atomic output device and format hint shared by Egress and HTTP pull events.
void quantap_dmr_renderer_set_output_device(QuantapDMRRenderer* _Nullable renderer, uint32_t deviceID);
uint32_t quantap_dmr_renderer_output_device(QuantapDMRRenderer* _Nullable renderer);
void quantap_dmr_renderer_set_format_hint(
    QuantapDMRRenderer* _Nullable renderer, double rate, int32_t bits, int32_t channels);
void quantap_dmr_renderer_format_hint(
    QuantapDMRRenderer* _Nullable renderer,
    double* _Nonnull outRate,
    int32_t* _Nonnull outBits,
    int32_t* _Nonnull outChannels);

void quantap_dmr_renderer_handle(
    QuantapDMRRenderer* renderer,
    int methodKind,
    const char* path,
    const char* _Nullable soapAction,
    const uint8_t* _Nullable body,
    int32_t bodyLen,
    const char* lanIPv4,
    const char* urlBase,
    const char* rendererUUID,
    QuantapHTTPTcpConnection* _Nullable conn);

QUANTAP_C_BRIDGE_END
