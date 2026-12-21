#include "UPnPDMRRendererInternal.hpp"

#include "HTTPServeDoorInternal.hpp"
#include "HTTPStreamPaintDoor.h"
#include "TextOps.hpp"
#include "UPnPXMLInternal.hpp"

#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>

using namespace quantap_serve;

namespace {

constexpr const char* const kAVT = "urn:schemas-upnp-org:service:AVTransport:1";
constexpr const char* const kRCS = "urn:schemas-upnp-org:service:RenderingControl:1";
constexpr const char* const kCMS = "urn:schemas-upnp-org:service:ConnectionManager:1";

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

std::string relTimeHMS(int64_t bytes, double rate, int bytesPerFrame) {
    int64_t seconds = 0;
    if (bytes > 0 && rate > 0.0 && bytesPerFrame > 0) {
        seconds = static_cast<int64_t>(static_cast<double>(bytes) / (rate * static_cast<double>(bytesPerFrame)));
    }
    const int64_t hours = seconds / 3600;
    const int64_t minutes = (seconds / 60) % 60;
    const int64_t secs = seconds % 60;
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%02lld:%02lld:%02lld", static_cast<long long>(hours),
                  static_cast<long long>(minutes), static_cast<long long>(secs));
    return buf;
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
    QuantapDMRRenderer* renderer,
    QuantapDMRState* r,
    int action,
    const std::string& xml,
    const char* lan,
    QuantapHTTPTcpConnection* conn) {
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
    int wasLive = 0;
    {
        std::lock_guard<std::mutex> guard(r->lock);
        wasLive = (r->state == quantapDMRStatePlaying || r->state == quantapDMRStatePausedPlayback || r->state == quantapDMRStateTransitioning)
                      ? 1
                      : 0;
    }
    quantap_dmr_renderer_halt(renderer);
    {
        std::lock_guard<std::mutex> guard(r->lock);
        r->hasURI = got == 1;
        r->uri = uri;
    }
    if (wasLive != 0) {
        quantap_dmr::emit(r, quantapDMREventStop, QuantapDMREvent{});
    }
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
    int resumePaused = 0;
    int alreadyLive = 0;
    {
        std::lock_guard<std::mutex> guard(r->lock);
        if ((r->state == quantapDMRStatePlaying || r->state == quantapDMRStateTransitioning) &&
            r->pull != nullptr) {
            alreadyLive = 1;
        } else if (r->state == quantapDMRStatePausedPlayback && r->pull != nullptr) {
            r->state = quantapDMRStatePlaying;
            r->publishedState.store(quantapDMRStatePlaying, std::memory_order_release);
            r->transportOk.store(1, std::memory_order_release);
            resumePaused = 1;
        }
    }
    if (alreadyLive != 0) {
        sendSOAP(conn, kAVT, action, "");
        return;
    }
    if (resumePaused != 0) {
        QuantapDMREvent ev{};
        ev.flag = 1;
        quantap_dmr::emit(r, quantapDMREventEgress, ev);
        quantap_dmr::resumePausedPull(r);
        sendSOAP(conn, kAVT, action, "");
        return;
    }
    const int armed = quantap_dmr::startPull(renderer->state, uri, lan) == 0 ? 1 : 0;
    if (armed == 0) {
        std::lock_guard<std::mutex> guard(r->lock);
        r->state = quantapDMRStateStopped;
        r->publishedState.store(quantapDMRStateStopped, std::memory_order_release);
        r->transportOk.store(0, std::memory_order_release);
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
        handleAVTransportSetURI(renderer, r, action, xml, lan, conn);
        return;
    case quantapSOAPActionPlay:
        handleAVTransportPlay(renderer, r, action, lan, conn);
        return;
    case quantapSOAPActionPause: {
        int allowed = 0;
        {
            std::lock_guard<std::mutex> guard(r->lock);
            if (r->state == quantapDMRStatePlaying || r->state == quantapDMRStateTransitioning) {
                r->state = quantapDMRStatePausedPlayback;
                r->publishedState.store(quantapDMRStatePausedPlayback, std::memory_order_release);
                allowed = 1;
            } else if (r->state == quantapDMRStatePausedPlayback) {
                allowed = 1;
            }
        }
        if (allowed == 0) {
            sendFaultKind(conn, quantapUPnPErrorTransitionNotAvailable);
            return;
        }
        QuantapDMREvent ev{};
        ev.flag = 0;
        quantap_dmr::emit(r, quantapDMREventEgress, ev);
        sendSOAP(conn, kAVT, action, "");
        return;
    }
    case quantapSOAPActionStop: {
        quantap_dmr_renderer_halt(renderer);
        sendSOAP(conn, kAVT, action, "");
        quantap_dmr::emit(r, quantapDMREventStop, QuantapDMREvent{});
        return;
    }
    case quantapSOAPActionGetTransportInfo: {
        const int state = quantap_dmr_renderer_state(renderer, 1);
        char wire[160];
        quantap_dmr_transport_state_soap_wire(state, nullptr, wire, static_cast<int>(sizeof wire));
        const char* status =
            r->transportOk.load(std::memory_order_acquire) != 0 ? "OK" : "ERROR_OCCURRED";
        const std::string inner = std::string("<CurrentTransportState>") + wire +
                                  "</CurrentTransportState><CurrentTransportStatus>" + status +
                                  "</CurrentTransportStatus><CurrentSpeed>1</CurrentSpeed>";
        sendSOAP(conn, kAVT, action, inner.c_str());
        return;
    }
    case quantapSOAPActionGetPositionInfo: {
        std::string uri;
        int64_t bytes = 0;
        double rate = 0;
        int bpf = 4;
        {
            std::lock_guard<std::mutex> guard(r->lock);
            if (r->hasURI) uri = r->uri;
            bytes = r->publishedBytes.load(std::memory_order_acquire);
            rate = r->streamRate > 0.0 ? r->streamRate : r->hintRate.load(std::memory_order_relaxed);
            bpf = r->bytesPerFrame;
        }
        const std::string rel = relTimeHMS(bytes, rate, bpf);
        const std::string inner =
            std::string("<Track>") + (uri.empty() ? "0" : "1") +
            "</Track><TrackDuration>00:00:00</TrackDuration><TrackMetaData></TrackMetaData><TrackURI>" +
            escaped(uri) + "</TrackURI><RelTime>" + rel +
            "</RelTime><AbsTime>NOT_IMPLEMENTED</AbsTime><RelCount>2147483647</"
            "RelCount><AbsCount>2147483647</AbsCount>";
        sendSOAP(conn, kAVT, action, inner.c_str());
        return;
    }
    case quantapSOAPActionGetMediaInfo: {
        std::string uri;
        {
            std::lock_guard<std::mutex> guard(r->lock);
            if (r->hasURI) uri = r->uri;
        }
        const std::string inner =
            std::string("<NrTracks>") + (uri.empty() ? "0" : "1") +
            "</NrTracks><MediaDuration>00:00:00</MediaDuration><CurrentURI>" + escaped(uri) +
            "</CurrentURI><CurrentURIMetaData></CurrentURIMetaData><NextURI></NextURI><NextURIMetaData></"
            "NextURIMetaData><PlayMedium>NETWORK</PlayMedium><RecordMedium>NOT_IMPLEMENTED</"
            "RecordMedium><WriteStatus>NOT_IMPLEMENTED</WriteStatus>";
        sendSOAP(conn, kAVT, action, inner.c_str());
        return;
    }
    case quantapSOAPActionSeek:
        sendFaultKind(conn, quantapUPnPErrorTransitionNotAvailable);
        return;
    case quantapSOAPActionGetDeviceCapabilities:
        sendSOAP(
            conn,
            kAVT,
            action,
            "<PlayMedia>NETWORK</PlayMedia><RecMedia>NOT_IMPLEMENTED</RecMedia>"
            "<RecQualityModes>NOT_IMPLEMENTED</RecQualityModes>");
        return;
    case quantapSOAPActionGetTransportSettings:
        sendSOAP(
            conn,
            kAVT,
            action,
            "<PlayMode>NORMAL</PlayMode><RecQualityMode>NOT_IMPLEMENTED</RecQualityMode>");
        return;
    case quantapSOAPActionGetCurrentTransportActions: {
        const int state = quantap_dmr_renderer_state(renderer, 1);
        const char* actions = "Play,Stop";
        if (state == quantapDMRStatePlaying || state == quantapDMRStateTransitioning) {
            actions = "Pause,Stop";
        } else if (state == quantapDMRStatePausedPlayback) {
            actions = "Play,Stop";
        }
        const std::string inner = std::string("<Actions>") + actions + "</Actions>";
        sendSOAP(conn, kAVT, action, inner.c_str());
        return;
    }
    case quantapSOAPActionNext:
    case quantapSOAPActionPrevious:
        sendFaultKind(conn, quantapUPnPErrorTransitionNotAvailable);
        return;
    default:
        sendFaultFor(conn, action);
    }
}

void handleRenderingControl(
    QuantapDMRRenderer* renderer, int action, const std::string& xml, QuantapHTTPTcpConnection* conn) {
    const int arg = quantap_dmr_instance_id_error(xml.c_str(), static_cast<int>(xml.size()));
    if (arg != quantapDMRArgOk) {
        sendFaultKind(conn, arg);
        return;
    }
    QuantapDMRState* r = renderer->state.get();
    {
        bool channelFound = false;
        const std::string channel = quantap::upnp::xmlElementUnescapedTrimmed(xml, "Channel", &channelFound);
        if (channelFound && channel != "Master") {
            sendFaultKind(conn, quantapUPnPErrorInvalidArgs);
            return;
        }
    }
    switch (action) {
    case quantapSOAPActionSetVolume: {
        bool found = false;
        const std::string raw = quantap::upnp::xmlElementUnescapedTrimmed(xml, "DesiredVolume", &found);
        if (!found || raw.empty()) {
            sendFaultKind(conn, quantapUPnPErrorInvalidArgs);
            return;
        }
        char* end = nullptr;
        const long value = std::strtol(raw.c_str(), &end, 10);
        if (end == raw.c_str() || (end != nullptr && *end != '\0') || value < 0 || value > 100) {
            sendFaultKind(conn, quantapUPnPErrorInvalidArgs);
            return;
        }
        r->volume.store(static_cast<int32_t>(value), std::memory_order_release);
        sendSOAP(conn, kRCS, action, "");
        return;
    }
    case quantapSOAPActionSetMute: {
        bool found = false;
        const std::string raw = quantap::upnp::xmlElementUnescapedTrimmed(xml, "DesiredMute", &found);
        if (!found || raw.empty()) {
            sendFaultKind(conn, quantapUPnPErrorInvalidArgs);
            return;
        }
        const int muted = (raw == "1" || raw == "true" || raw == "True" || raw == "TRUE") ? 1 : 0;
        if (muted == 0 && raw != "0" && raw != "false" && raw != "False" && raw != "FALSE") {
            sendFaultKind(conn, quantapUPnPErrorInvalidArgs);
            return;
        }
        r->muted.store(muted, std::memory_order_release);
        sendSOAP(conn, kRCS, action, "");
        return;
    }
    case quantapSOAPActionGetVolume: {
        char inner[48];
        snprintf(inner, sizeof(inner), "<CurrentVolume>%d</CurrentVolume>", r->volume.load(std::memory_order_acquire));
        sendSOAP(conn, kRCS, action, inner);
        return;
    }
    case quantapSOAPActionGetMute: {
        char inner[40];
        snprintf(inner, sizeof(inner), "<CurrentMute>%d</CurrentMute>", r->muted.load(std::memory_order_acquire));
        sendSOAP(conn, kRCS, action, inner);
        return;
    }
    default:
        sendFaultFor(conn, action);
    }
}

void handleConnectionManager(
    QuantapDMRRenderer* r, int action, const std::string& xml, QuantapHTTPTcpConnection* conn) {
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
        const int arg = quantap_dmr_connection_id_error(xml.c_str(), static_cast<int>(xml.size()));
        if (arg != quantapDMRArgOk) {
            sendFaultKind(conn, arg);
            return;
        }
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
            quantapSOAPActionGetCurrentTransportActions,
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
        sendSCPD(conn, actions, 13, state, 14, headOnly);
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
        sendMethodNotAllowed(conn);
        return;
    }
    const std::string xml = (body != nullptr && bodyLen > 0)
                                ? std::string(reinterpret_cast<const char*>(body), static_cast<size_t>(bodyLen))
                                : std::string();
    const int action = quantap_soap_action_parse(soapAction);
    switch (quantap_upnp_http_route_parse(p)) {
    case quantapUPnPHTTPRouteAVTransportControl:
        handleAVTransport(renderer, action, xml, lanIPv4, conn);
        return;
    case quantapUPnPHTTPRouteRenderingControlControl:
        handleRenderingControl(renderer, action, xml, conn);
        return;
    case quantapUPnPHTTPRouteConnectionManagerControl:
        handleConnectionManager(renderer, action, xml, conn);
        return;
    case quantapUPnPHTTPRouteAVTransportSCPD:
    case quantapUPnPHTTPRouteRenderingControlSCPD:
    case quantapUPnPHTTPRouteConnectionManagerSCPD:
        sendMethodNotAllowed(conn);
        return;
    default:
        sendNotFound(conn, 0);
    }
}

} // extern "C"
