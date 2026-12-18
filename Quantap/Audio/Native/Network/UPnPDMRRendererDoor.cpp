#include "UPnPDMRRendererInternal.hpp"

#include "HTTPServeDoorInternal.hpp"
#include "HTTPStreamPaintDoor.h"
#include "TextOps.hpp"
#include "UPnPXMLInternal.hpp"

#include <cctype>
#include <cstdio>
#include <cstring>

using namespace quantap_serve;

namespace {

constexpr const char* const kAVT = "urn:schemas-upnp-org:service:AVTransport:1";
constexpr const char* const kRCS = "urn:schemas-upnp-org:service:RenderingControl:1";
constexpr const char* const kCMS = "urn:schemas-upnp-org:service:ConnectionManager:1";

void sendFaultKind(QuantapHTTPTcpConnection* conn, int kind) {
    const std::string fault = xmlSized(writeFault, &kind);
    sendXML(conn, fault.c_str(), quantap_upnp_error_http_status(), 0);
}

void sendNotFound(QuantapHTTPTcpConnection* conn, int headOnly) {
    const char* missing = quantap_http_serve_not_found_body();
    sendPayload(
        conn,
        404,
        "Not Found",
        quantap_http_serve_text_plain_content_type(),
        nullptr,
        missing,
        static_cast<int>(strlen(missing)),
        headOnly);
}

std::string escaped(const std::string& raw) {
    return quantap::textOps::escapeXML(std::string_view(raw));
}

/// `CurrentURI`: -1 missing; 0 empty (clear); 1 admitted into `uri`.
int currentURI(QuantapDMRState* r, const std::string& xml, const char* lan, std::string* uri) {
    bool found = false;
    const std::string trimmed = quantap::upnp::xmlElementUnescapedTrimmed(xml, "CurrentURI", &found);
    if (!found) return -1;
    if (trimmed.empty()) return 0;
    quantap_dmr::URIParts parts;
    std::string path;
    int port = 0;
    if (quantap_dmr::uriCheck(r, trimmed, lan, &parts, &path, &port) != 0) return -2;
    *uri = trimmed;
    return 1;
}

void handleAVTransportSetURI(
    QuantapDMRState* r, int action, const std::string& xml, const char* lan, QuantapHTTPTcpConnection* conn) {
    std::string uri;
    const int got = currentURI(r, xml, lan, &uri);
    if (got == -1) {
        sendFaultKind(conn, quantapUPnPErrorInvalidArgs);
        return;
    }
    if (got == -2) {
        sendFaultKind(conn, quantapUPnPErrorResourceNotFound);
        return;
    }
    {
        std::lock_guard<std::mutex> guard(r->lock);
        r->hasURI = got == 1;
        r->uri = uri;
        r->state = quantapDMRStateStopped;
        r->publishedState.store(quantapDMRStateStopped, std::memory_order_release);
    }
    quantap_dmr::stopPull(r);
    sendSOAP(conn, kAVT, action, "");
}

void handleAVTransportPlay(
    QuantapDMRRenderer* renderer, QuantapDMRState* r, int action, const char* lan, QuantapHTTPTcpConnection* conn) {
    std::string uri;
    {
        std::lock_guard<std::mutex> guard(r->lock);
        if (r->hasURI) uri = r->uri;
    }
    if (uri.empty()) {
        sendFaultKind(conn, quantapUPnPErrorTransitionNotAvailable);
        return;
    }
    const int armed = quantap_dmr::startPull(renderer->state, uri, lan) == 0 ? 1 : 0;
    const int next = quantap_dmr_play_state(armed);
    {
        std::lock_guard<std::mutex> guard(r->lock);
        r->state = next;
        r->publishedState.store(next, std::memory_order_release);
    }
    if (armed == 0) {
        sendFaultKind(conn, quantapUPnPErrorActionFailed);
        return;
    }
    sendSOAP(conn, kAVT, action, "");
}

void handleAVTransport(
    QuantapDMRRenderer* renderer, int action, const std::string& xml, const char* lan, QuantapHTTPTcpConnection* conn) {
    QuantapDMRState* r = renderer->state.get();
    const int arg = quantap_dmr_instance_id_error(xml.c_str(), static_cast<int>(xml.size()));
    if (arg != quantapDMRArgOk) {
        sendFaultKind(conn, arg);
        return;
    }
    switch (action) {
    case quantapSOAPActionSetAVTransportURI:
        handleAVTransportSetURI(r, action, xml, lan, conn);
        return;
    case quantapSOAPActionPlay:
        handleAVTransportPlay(renderer, r, action, lan, conn);
        return;
    case quantapSOAPActionPause: {
        {
            std::lock_guard<std::mutex> guard(r->lock);
            if (r->state == quantapDMRStatePlaying) {
                r->state = quantapDMRStatePausedPlayback;
                r->publishedState.store(quantapDMRStatePausedPlayback, std::memory_order_release);
            }
        }
        QuantapDMREvent ev{};
        ev.flag = 0;
        quantap_dmr::emit(r, quantapDMREventEgress, ev);
        sendSOAP(conn, kAVT, action, "");
        return;
    }
    case quantapSOAPActionStop: {
        sendSOAP(conn, kAVT, action, "");
        quantap_dmr::emit(r, quantapDMREventStop, QuantapDMREvent{});
        return;
    }
    case quantapSOAPActionGetTransportInfo: {
        const int state = quantap_dmr_renderer_state(renderer, 1);
        char wire[160];
        quantap_dmr_transport_state_soap_wire(state, nullptr, wire, static_cast<int>(sizeof wire));
        const std::string inner = std::string("<CurrentTransportState>") + wire +
                                  "</CurrentTransportState><CurrentTransportStatus>OK</CurrentTransportStatus><CurrentSpeed>1</CurrentSpeed>";
        sendSOAP(conn, kAVT, action, inner.c_str());
        return;
    }
    case quantapSOAPActionGetPositionInfo: {
        std::string uri;
        {
            std::lock_guard<std::mutex> guard(r->lock);
            if (r->hasURI) uri = r->uri;
        }
        const std::string inner =
            "<Track>1</Track><TrackDuration>00:00:00</TrackDuration><TrackMetaData></TrackMetaData><TrackURI>" +
            escaped(uri) +
            "</TrackURI><RelTime>00:00:00</RelTime><AbsTime>NOT_IMPLEMENTED</AbsTime><RelCount>2147483647</"
            "RelCount><AbsCount>2147483647</AbsCount>";
        sendSOAP(conn, kAVT, action, inner.c_str());
        return;
    }
    case quantapSOAPActionGetDeviceCapabilities:
    case quantapSOAPActionGetTransportSettings:
    case quantapSOAPActionGetMediaInfo:
    case quantapSOAPActionSeek:
    case quantapSOAPActionNext:
    case quantapSOAPActionPrevious:
        sendSOAP(conn, kAVT, action, "");
        return;
    default:
        sendFaultFor(conn, action);
    }
}

void handleRenderingControl(int action, const std::string& xml, QuantapHTTPTcpConnection* conn) {
    const int arg = quantap_dmr_instance_id_error(xml.c_str(), static_cast<int>(xml.size()));
    if (arg != quantapDMRArgOk) {
        sendFaultKind(conn, arg);
        return;
    }
    switch (action) {
    case quantapSOAPActionSetVolume:
    case quantapSOAPActionSetMute:
        sendSOAP(conn, kRCS, action, "");
        return;
    case quantapSOAPActionGetVolume:
        sendSOAP(conn, kRCS, action, "<CurrentVolume>100</CurrentVolume>");
        return;
    case quantapSOAPActionGetMute:
        sendSOAP(conn, kRCS, action, "<CurrentMute>0</CurrentMute>");
        return;
    default:
        sendFaultFor(conn, action);
    }
}

void handleConnectionManager(QuantapDMRRenderer* r, int action, QuantapHTTPTcpConnection* conn) {
    switch (action) {
    case quantapSOAPActionGetProtocolInfo: {
        char sink[2048] = {};
        QuantapDMREvent ev{};
        ev.out = sink;
        ev.cap = static_cast<int32_t>(sizeof sink);
        quantap_dmr::emit(r->state.get(), quantapDMREventSinkProtocol, ev);
        const std::string inner = "<Source></Source><Sink>" + escaped(sink) + "</Sink>";
        sendSOAP(conn, kCMS, action, inner.c_str());
        return;
    }
    case quantapSOAPActionGetCurrentConnectionIDs:
        sendSOAP(conn, kCMS, action, "<ConnectionIDs>0</ConnectionIDs>");
        return;
    case quantapSOAPActionGetCurrentConnectionInfo: {
        char inner[512];
        if (quantap_upnp_connection_info_soap(1, inner, static_cast<int>(sizeof inner)) <= 0) {
            sendFaultKind(conn, quantapUPnPErrorActionFailed);
            return;
        }
        sendSOAP(conn, kCMS, action, inner);
        return;
    }
    default:
        sendFaultFor(conn, action);
    }
}

void sendDescription(const char* base, const char* uuid, QuantapHTTPTcpConnection* conn, int headOnly) {
    std::vector<char> packed;
    const char* fields[] = {
        kAVT,
        "AVTransport",
        "/AVTransport.xml",
        "/AVTransport/control",
        kRCS,
        "RenderingControl",
        "/RenderingControl.xml",
        "/RenderingControl/control",
        kCMS,
        "ConnectionManager",
        "/ConnectionManager.xml",
        "/ConnectionManager/control",
    };
    packPairs(packed, fields, 12);
    DescWrite args{
        "urn:schemas-upnp-org:device:MediaRenderer:1",
        "Quantap Test",
        uuid != nullptr ? uuid : "",
        base != nullptr ? base : "",
        "Quantap",
        packed.data(),
        static_cast<int>(packed.size())};
    const std::string xml = xmlSized(writeDesc, &args);
    sendXML(conn, xml.c_str(), 200, headOnly);
}

void serveGET(const char* path, const char* base, const char* uuid, QuantapHTTPTcpConnection* conn, int headOnly) {
    switch (quantap_upnp_http_route_parse(path)) {
    case quantapUPnPHTTPRouteDescription:
        sendDescription(base, uuid, conn, headOnly);
        return;
    case quantapUPnPHTTPRouteAVTransportSCPD: {
        const int actions[] = {
            quantapSOAPActionSetAVTransportURI,
            quantapSOAPActionPlay,
            quantapSOAPActionPause,
            quantapSOAPActionStop,
            quantapSOAPActionGetTransportInfo,
            quantapSOAPActionGetPositionInfo,
            quantapSOAPActionGetMediaInfo,
            quantapSOAPActionGetDeviceCapabilities,
            quantapSOAPActionGetTransportSettings,
            quantapSOAPActionSeek,
            quantapSOAPActionNext,
            quantapSOAPActionPrevious};
        const char* state[] = {
            "TransportState",
            "string",
            "TransportStatus",
            "string",
            "PlaybackStorageMedium",
            "string",
            "RecordStorageMedium",
            "string",
            "CurrentPlayMode",
            "string",
            "TransportPlaySpeed",
            "string",
            "AVTransportURI",
            "string"};
        sendSCPD(conn, actions, 12, state, 14, headOnly);
        return;
    }
    case quantapUPnPHTTPRouteRenderingControlSCPD: {
        const int actions[] = {
            quantapSOAPActionSetVolume, quantapSOAPActionGetVolume, quantapSOAPActionSetMute, quantapSOAPActionGetMute};
        const char* state[] = {"Volume", "ui2", "Mute", "boolean"};
        sendSCPD(conn, actions, 4, state, 4, headOnly);
        return;
    }
    case quantapUPnPHTTPRouteConnectionManagerSCPD: {
        const int actions[] = {
            quantapSOAPActionGetProtocolInfo,
            quantapSOAPActionGetCurrentConnectionIDs,
            quantapSOAPActionGetCurrentConnectionInfo};
        const char* state[] = {"SourceProtocolInfo", "string", "SinkProtocolInfo", "string"};
        sendSCPD(conn, actions, 3, state, 4, headOnly);
        return;
    }
    default:
        sendNotFound(conn, headOnly);
    }
}

} // namespace

extern "C" {

void quantap_dmr_renderer_handle(
    QuantapDMRRenderer* renderer,
    int methodKind,
    const char* path,
    const char* soapAction,
    const uint8_t* body,
    int32_t bodyLen,
    const char* lanIPv4,
    const char* urlBase,
    const char* rendererUUID,
    QuantapHTTPTcpConnection* conn) {
    if (renderer == nullptr || conn == nullptr) return;
    const char* p = path != nullptr ? path : "/";
    if (methodKind == quantapHTTPMethodGet || methodKind == quantapHTTPMethodHead) {
        serveGET(p, urlBase, rendererUUID, conn, methodKind == quantapHTTPMethodHead ? 1 : 0);
        return;
    }
    if (methodKind != quantapHTTPMethodPost) {
        char extras[80];
        snprintf(extras, sizeof(extras), "Allow: %s\r\n", quantap_http_serve_allow_header());
        sendPayload(
            conn, 405, "Method Not Allowed", quantap_http_serve_text_plain_content_type(), extras, nullptr, 0, 0);
        return;
    }
    const std::string xml = (body != nullptr && bodyLen > 0)
                                ? std::string(reinterpret_cast<const char*>(body), static_cast<size_t>(bodyLen))
                                : std::string();
    const int action = quantap_soap_action_parse(soapAction);
    switch (quantap_upnp_http_route_parse(p)) {
    case quantapUPnPHTTPRouteAVTransportControl:
    case quantapUPnPHTTPRouteAVTransportSCPD:
        handleAVTransport(renderer, action, xml, lanIPv4, conn);
        return;
    case quantapUPnPHTTPRouteRenderingControlControl:
    case quantapUPnPHTTPRouteRenderingControlSCPD:
        handleRenderingControl(action, xml, conn);
        return;
    case quantapUPnPHTTPRouteConnectionManagerControl:
    case quantapUPnPHTTPRouteConnectionManagerSCPD:
        handleConnectionManager(renderer, action, conn);
        return;
    default:
        sendNotFound(conn, 0);
    }
}

} // extern "C"
