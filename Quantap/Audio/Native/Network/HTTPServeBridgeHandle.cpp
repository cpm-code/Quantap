#include "HTTPServeBridgeInternal.hpp"

#include "AudioDeadlinePolicy.h"
#include "HTTPStreamMath.h"
#include "HTTPStreamPresentationBridge.h"
#include "HTTPWireBridge.h"
#include "SerialQueueDispatch.hpp"
#include "TextOps.hpp"
#include "UPnPBridge.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <cstdlib>

#include <algorithm>
#include <string>
#include <vector>

namespace quantap_serve {

struct QuantapPCMHTTPSendJob {
    std::vector<uint8_t> payload;
    QuantapHTTPTcpConnection* conn = nullptr;
    int closeAfter = 1;
};

void pcmHTTPOnPayload(int32_t, void* context) {
    auto job = std::unique_ptr<QuantapPCMHTTPSendJob>(static_cast<QuantapPCMHTTPSendJob*>(context));
    if (!job) return;
    if (job->closeAfter && job->conn != nullptr) quantap_http_tcp_connection_cancel(job->conn);
}

void sendPayload(
    QuantapHTTPTcpConnection* conn,
    int status,
    const char* reason,
    const char* content_type,
    const char* extras,
    const char* body,
    int body_len,
    int head_only) {
    if (conn == nullptr) return;
    const char* why = reason != nullptr ? reason : quantap_http_serve_reason(status);
    const char* type = content_type != nullptr ? content_type : quantap_http_serve_text_plain_content_type();
    char head[512];
    const int n = quantap_http_serve_header_write(head, 512, status, why, type, body_len, 1, extras);
    if (n <= 0) {
        quantap_http_tcp_connection_cancel(conn);
        return;
    }
    auto job = std::make_unique<QuantapPCMHTTPSendJob>();
    job->conn = conn;
    job->closeAfter = 1;
    job->payload.reserve(static_cast<size_t>(n) + static_cast<size_t>(std::max(body_len, 0)));
    job->payload.insert(job->payload.end(), head, head + n);
    if (!head_only && body != nullptr && body_len > 0) {
        const auto* u = reinterpret_cast<const uint8_t*>(body);
        job->payload.insert(job->payload.end(), u, u + body_len);
    }
    if (job->payload.empty()) {
        quantap_http_tcp_connection_cancel(conn);
        return;
    }
    const uint8_t* data = job->payload.data();
    const int len = static_cast<int>(job->payload.size());
    quantap_http_tcp_connection_send(conn, data, len, pcmHTTPOnPayload, job.release());
}

void sendXML(QuantapHTTPTcpConnection* conn, const char* body, int status, int head_only) {
    const char* xml = body != nullptr ? body : "";
    const char* reason = status >= 500 ? "Internal Server Error" : "OK";
    sendPayload(
        conn,
        status,
        reason,
        quantap_http_serve_xml_content_type(),
        nullptr,
        xml,
        static_cast<int>(strlen(xml)),
        head_only);
}

std::string xmlSized(int (*write)(char*, int, void*), void* ctx) {
    const int need = write(nullptr, 0, ctx);
    if (need <= 1) return {};
    std::string out(static_cast<size_t>(need), '\0');
    write(out.data(), need, ctx);
    out.resize(strlen(out.c_str()));
    return out;
}

struct SOAPWrite {
    const char* service;
    const char* action;
    const char* inner;
};

int writeSOAP(char* out, int cap, void* ctx) {
    auto* s = static_cast<SOAPWrite*>(ctx);
    return quantap_upnp_xml_soap_response(s->service, s->action, s->inner, out, cap);
}

int writeFault(char* out, int cap, void* ctx) {
    return quantap_upnp_xml_soap_fault(*static_cast<int*>(ctx), out, cap);
}

void sendSOAP(QuantapHTTPTcpConnection* conn, const char* service, int action, const char* inner) {
    const char* name = quantap_soap_action_wire(action);
    if (name == nullptr) {
        int kind = quantap_upnp_error_for_unknown(action == quantapSOAPActionNone ? 1 : 0);
        const std::string fault = xmlSized(writeFault, &kind);
        sendXML(conn, fault.c_str(), quantap_upnp_error_http_status(), 0);
        return;
    }
    SOAPWrite args{service, name, inner != nullptr ? inner : ""};
    const std::string body = xmlSized(writeSOAP, &args);
    sendXML(conn, body.c_str(), 200, 0);
}

void sendFaultFor(QuantapHTTPTcpConnection* conn, int action) {
    int kind = quantap_upnp_error_for_unknown(action == quantapSOAPActionNone ? 1 : 0);
    const std::string fault = xmlSized(writeFault, &kind);
    sendXML(conn, fault.c_str(), quantap_upnp_error_http_status(), 0);
}

void sendFaultKind(QuantapHTTPTcpConnection* conn, int kind) {
    const std::string fault = xmlSized(writeFault, &kind);
    sendXML(conn, fault.c_str(), quantap_upnp_error_http_status(), 0);
}

void sendMethodNotAllowed(QuantapHTTPTcpConnection* conn) {
    char extras[80];
    snprintf(extras, sizeof(extras), "Allow: %s\r\n", quantap_http_serve_allow_header());
    sendPayload(
        conn, 405, "Method Not Allowed", quantap_http_serve_text_plain_content_type(), extras, nullptr, 0, 0);
}

int xmlNamedInt(const std::string& xml, const char* name, int missing, int* out) {
    char value[64] = {};
    const int n = quantap_upnp_xml_element(
        xml.c_str(), static_cast<int>(xml.size()), name, value, static_cast<int>(sizeof value));
    if (n < 0) {
        *out = missing;
        return 1;
    }
    if (n == 0 || n >= static_cast<int>(sizeof value)) return 0;
    char* end = nullptr;
    const long v = std::strtol(value, &end, 10);
    if (end == value || (end != nullptr && *end != '\0') || v < 0 || v > 1'000'000) return 0;
    *out = static_cast<int>(v);
    return 1;
}

constexpr const char* const kCM = "urn:schemas-upnp-org:service:ConnectionManager:1";
constexpr const char* const kCD = "urn:schemas-upnp-org:service:ContentDirectory:1";

void liveDLNAMIME(const QuantapPCMHTTPServer* server, char* mime, int cap) {
    double rate = server->rate;
    int bits = server->bits;
    int channels = server->channels;
    double loadedRate = 0;
    int loadedBits = 0, loadedCh = 0, loadedRing = 0;
    if (quantap_http_packed_pipe_load(&loadedRate, &loadedBits, &loadedCh, &loadedRing) != 0 &&
        loadedRate >= quantap_pcm_min_rate()) {
        rate = loadedRate;
        if (loadedBits > 0) bits = loadedBits;
        if (loadedCh > 0) channels = loadedCh;
    }
    quantap_stream_dlna_mime(bits, quantap_stream_frames_per_second(rate), channels, mime, cap);
}

void handleConnectionManagerSOAP(
    QuantapHTTPTcpConnection* conn,
    const char* service,
    int action,
    const std::string& xml,
    const char* protocolInfo,
    int isSink) {
    switch (action) {
    case quantapSOAPActionGetProtocolInfo: {
        const std::string escaped = quantap::textOps::escapeXML(protocolInfo != nullptr ? protocolInfo : "");
        std::string inner;
        inner.reserve(escaped.size() + 32);
        if (isSink != 0) {
            inner += "<Source></Source><Sink>";
            inner += escaped;
            inner += "</Sink>";
        } else {
            inner += "<Source>";
            inner += escaped;
            inner += "</Source><Sink></Sink>";
        }
        sendSOAP(conn, service, action, inner.c_str());
        return;
    }
    case quantapSOAPActionGetCurrentConnectionIDs:
        sendSOAP(conn, service, action, "<ConnectionIDs>0</ConnectionIDs>");
        return;
    case quantapSOAPActionGetCurrentConnectionInfo: {
        const int arg = quantap_dmr_connection_id_error(xml.c_str(), static_cast<int>(xml.size()));
        if (arg != quantapDMRArgOk) {
            sendFaultKind(conn, arg);
            return;
        }
        char inner[512];
        if (quantap_upnp_connection_info_soap(isSink, inner, static_cast<int>(sizeof inner)) <= 0) {
            sendFaultKind(conn, quantapUPnPErrorActionFailed);
            return;
        }
        sendSOAP(conn, service, action, inner);
        return;
    }
    default:
        sendFaultFor(conn, action);
    }
}

void handleConnectionManager(
    QuantapPCMHTTPServer* server, int action, const std::string& xml, QuantapHTTPTcpConnection* conn) {
    const char* src = server->sourceProtocol;
    char fallback[320];
    if (action == quantapSOAPActionGetProtocolInfo && (src == nullptr || src[0] == '\0')) {
        char mime[128];
        liveDLNAMIME(server, mime, 128);
        snprintf(fallback, sizeof(fallback), "http-get:*:audio/wav:*,http-get:*:%s:*", mime);
        src = fallback;
    }
    handleConnectionManagerSOAP(conn, kCM, action, xml, src, 0);
}

void sendBrowseResult(
    QuantapHTTPTcpConnection* conn, int action, const std::string& didl, int returned, int total) {
    const std::string escaped = quantap::textOps::escapeXML(didl);
    std::string inner;
    inner.reserve(escaped.size() + 128);
    inner += "<Result>";
    inner += escaped;
    inner += "</Result><NumberReturned>";
    inner += std::to_string(returned);
    inner += "</NumberReturned><TotalMatches>";
    inner += std::to_string(total);
    inner += "</TotalMatches><UpdateID>1</UpdateID>";
    sendSOAP(conn, kCD, action, inner.c_str());
}

int liveItemDIDL(QuantapPCMHTTPServer* server, const char* lan_url, std::string* didl) {
    char mime[128];
    liveDLNAMIME(server, mime, 128);
    const int didlNeed = quantap_http_stream_body_didl_lite(
        server->streamBody, lan_url, mime, server->didlTitle, server->didlArtist, nullptr, 0);
    if (didlNeed <= 0) return 0;
    didl->assign(static_cast<size_t>(didlNeed) + 1, '\0');
    const int wrote = quantap_http_stream_body_didl_lite(
        server->streamBody,
        lan_url,
        mime,
        server->didlTitle,
        server->didlArtist,
        didl->data(),
        static_cast<int>(didl->size()));
    if (wrote <= 0) return 0;
    didl->resize(static_cast<size_t>(wrote));
    return 1;
}

std::string rootContainerDIDL(const QuantapPCMHTTPServer* server) {
    const char* title = server->friendly[0] ? server->friendly : "Quantap";
    const std::string escaped = quantap::textOps::escapeXML(title);
    std::string didl;
    didl += "<DIDL-Lite xmlns=\"urn:schemas-upnp-org:metadata-1-0/DIDL-Lite/\" "
            "xmlns:dc=\"http://purl.org/dc/elements/1.1/\" "
            "xmlns:upnp=\"urn:schemas-upnp-org:metadata-1-0/upnp/\">"
            "<container id=\"0\" parentID=\"-1\" restricted=\"1\" childCount=\"1\">"
            "<dc:title>";
    didl += escaped;
    didl += "</dc:title><upnp:class>object.container</upnp:class></container></DIDL-Lite>";
    return didl;
}

constexpr const char* kEmptyDIDL =
    "<DIDL-Lite xmlns=\"urn:schemas-upnp-org:metadata-1-0/DIDL-Lite/\" "
    "xmlns:dc=\"http://purl.org/dc/elements/1.1/\" "
    "xmlns:upnp=\"urn:schemas-upnp-org:metadata-1-0/upnp/\"></DIDL-Lite>";

void handleContentDirectory(
    QuantapPCMHTTPServer* server,
    int action,
    const std::string& xml,
    const char* lan_url,
    QuantapHTTPTcpConnection* conn) {
    switch (action) {
    case quantapSOAPActionBrowse:
    case quantapSOAPActionSearch: {
        if (lan_url == nullptr || lan_url[0] == '\0') {
            sendFaultKind(conn, quantapUPnPErrorActionFailed);
            return;
        }
        char objectID[64] = {};
        const char* idName = action == quantapSOAPActionSearch ? "ContainerID" : "ObjectID";
        const int idNeed = quantap_upnp_xml_element(
            xml.c_str(), static_cast<int>(xml.size()), idName, objectID, static_cast<int>(sizeof objectID));
        if (idNeed < 0) {
            objectID[0] = '0';
            objectID[1] = 0;
        } else if (idNeed == 0 || idNeed >= static_cast<int>(sizeof objectID)) {
            sendFaultKind(conn, quantapUPnPErrorInvalidArgs);
            return;
        }
        int start = 0;
        int requested = 0;
        if (xmlNamedInt(xml, "StartingIndex", 0, &start) == 0 ||
            xmlNamedInt(xml, "RequestedCount", 0, &requested) == 0) {
            sendFaultKind(conn, quantapUPnPErrorInvalidArgs);
            return;
        }
        (void)requested;
        char flag[64] = {};
        const int flagNeed = quantap_upnp_xml_element(
            xml.c_str(), static_cast<int>(xml.size()), "BrowseFlag", flag, static_cast<int>(sizeof flag));
        if (flagNeed >= static_cast<int>(sizeof flag)) {
            sendFaultKind(conn, quantapUPnPErrorInvalidArgs);
            return;
        }
        const int metadata = flagNeed > 0 && std::strcmp(flag, "BrowseMetadata") == 0;
        if (flagNeed > 0 && metadata == 0 && std::strcmp(flag, "BrowseDirectChildren") != 0) {
            sendFaultKind(conn, quantapUPnPErrorInvalidArgs);
            return;
        }
        if (std::strcmp(objectID, "0") == 0) {
            if (action == quantapSOAPActionBrowse && metadata != 0) {
                sendBrowseResult(conn, action, rootContainerDIDL(server), 1, 1);
                return;
            }
            if (start > 0) {
                sendBrowseResult(conn, action, kEmptyDIDL, 0, 1);
                return;
            }
            std::string didl;
            if (liveItemDIDL(server, lan_url, &didl) == 0) {
                sendFaultKind(conn, quantapUPnPErrorActionFailed);
                return;
            }
            sendBrowseResult(conn, action, didl, 1, 1);
            return;
        }
        if (std::strcmp(objectID, "1") == 0) {
            if (action == quantapSOAPActionBrowse && metadata != 0) {
                std::string didl;
                if (liveItemDIDL(server, lan_url, &didl) == 0) {
                    sendFaultKind(conn, quantapUPnPErrorActionFailed);
                    return;
                }
                sendBrowseResult(conn, action, didl, 1, 1);
                return;
            }
            sendBrowseResult(conn, action, kEmptyDIDL, 0, 0);
            return;
        }
        sendFaultKind(conn, quantapUPnPErrorNoSuchObject);
        return;
    }
    case quantapSOAPActionGetSystemUpdateID:
        sendSOAP(conn, kCD, action, "<Id>1</Id>");
        return;
    case quantapSOAPActionGetSearchCapabilities:
        sendSOAP(conn, kCD, action, "<SearchCaps></SearchCaps>");
        return;
    case quantapSOAPActionGetSortCapabilities:
        sendSOAP(conn, kCD, action, "<SortCaps></SortCaps>");
        return;
    default:
        sendFaultFor(conn, action);
    }
}

void appendPacked(std::vector<char>& blob, const char* field) {
    const char* s = field != nullptr ? field : "";
    blob.insert(blob.end(), s, s + strlen(s));
    blob.push_back('\0');
}

int writeDesc(char* out, int cap, void* ctx) {
    auto* d = static_cast<DescWrite*>(ctx);
    return quantap_upnp_xml_device_description(
        d->type, d->name, d->uuid, d->base, d->maker, d->packed, d->packedLen, out, cap);
}

struct SCPDWrite {
    const char* names;
    int namesLen;
    const char* state;
    int stateLen;
};

int writeSCPD(char* out, int cap, void* ctx) {
    auto* s = static_cast<SCPDWrite*>(ctx);
    return quantap_upnp_xml_scpd(s->names, s->namesLen, s->state, s->stateLen, out, cap);
}

void packActions(std::vector<char>& names, const int* actions, int count) {
    for (int i = 0; i < count; ++i) {
        const char* wire = quantap_soap_action_wire(actions[i]);
        if (wire != nullptr) appendPacked(names, wire);
    }
    names.push_back('\0');
}

void packPairs(std::vector<char>& blob, const char* const* fields, int count) {
    for (int i = 0; i < count; ++i) appendPacked(blob, fields[i]);
    blob.push_back('\0');
}

void sendDescription(QuantapPCMHTTPServer* server, const char* base, QuantapHTTPTcpConnection* conn, int head_only) {
    std::vector<char> packed;
    const char* fields[] = {
        kCD,
        "ContentDirectory",
        "/ContentDirectory.xml",
        "/ContentDirectory/control",
        kCM,
        "ConnectionManager",
        "/ConnectionManager.xml",
        "/ConnectionManager/control",
    };
    packPairs(packed, fields, 8);
    const char* uuid = server->serverUUID[0] ? server->serverUUID : "uuid:quantap";
    const char* name = server->friendly[0] ? server->friendly : "Quantap";
    const char* maker = server->manufacturer[0] ? server->manufacturer : "Quantap";
    const char* urlBase = base != nullptr ? base : "";
    DescWrite args{
        "urn:schemas-upnp-org:device:MediaServer:1",
        name,
        uuid,
        urlBase,
        maker,
        packed.data(),
        static_cast<int>(packed.size())};
    const std::string xml = xmlSized(writeDesc, &args);
    sendXML(conn, xml.c_str(), 200, head_only);
}

void sendSCPD(
    QuantapHTTPTcpConnection* conn,
    const int* actions,
    int actionCount,
    const char* const* state,
    int stateCount,
    int head_only) {
    std::vector<char> names;
    packActions(names, actions, actionCount);
    std::vector<char> st;
    packPairs(st, state, stateCount);
    SCPDWrite args{names.data(), static_cast<int>(names.size()), st.data(), static_cast<int>(st.size())};
    const std::string xml = xmlSized(writeSCPD, &args);
    sendXML(conn, xml.c_str(), 200, head_only);
}

} // namespace quantap_serve

using namespace quantap_serve;

extern "C" {

void quantap_pcmhttp_server_handle(
    QuantapPCMHTTPServer* server,
    int method_kind,
    const char* path,
    const char* soap_action,
    const uint8_t* soap_body,
    int32_t soap_body_len,
    const char* lan_stream_url,
    const char* description_base,
    QuantapHTTPTcpConnection* conn) {
    if (server == nullptr || conn == nullptr) return;
    quantap::support::runSyncOnSerialQueue(server->queue, [&]() {
        const char* p = path != nullptr ? path : "/";
        const int soap = quantap_soap_action_parse(soap_action);
        const std::string xml = (soap_body != nullptr && soap_body_len > 0)
                                    ? std::string(reinterpret_cast<const char*>(soap_body), static_cast<size_t>(soap_body_len))
                                    : std::string();
        if (method_kind == quantapHTTPMethodPost) {
            const int32_t route = quantap_upnp_http_route_parse(p);
            if (route == quantapUPnPHTTPRouteContentDirectorySCPD ||
                route == quantapUPnPHTTPRouteConnectionManagerSCPD) {
                sendMethodNotAllowed(conn);
                return;
            }
            const int32_t posted = quantap_upnp_http_post_service(route);
            if (posted == quantapUPnPHTTPRouteContentDirectoryControl) {
                handleContentDirectory(server, soap, xml, lan_stream_url, conn);
                return;
            }
            if (posted == quantapUPnPHTTPRouteConnectionManagerControl) {
                handleConnectionManager(server, soap, xml, conn);
                return;
            }
            const char* missing = quantap_http_serve_not_found_body();
            sendPayload(
                conn,
                404,
                "Not Found",
                quantap_http_serve_text_plain_content_type(),
                nullptr,
                missing,
                static_cast<int>(strlen(missing)),
                0);
            return;
        }
        if (method_kind != quantapHTTPMethodGet && method_kind != quantapHTTPMethodHead) {
            sendMethodNotAllowed(conn);
            return;
        }
        const int headOnly = method_kind == quantapHTTPMethodHead ? 1 : 0;
        const int route = quantap_upnp_http_route_parse(p);
        if (route == quantapUPnPHTTPRouteStream) {
            if (headOnly)
                quantap_pcmhttp_server_send_stream_head(server, conn);
            else
                quantap_pcmhttp_server_serve_stream(server, conn);
            return;
        }
        if (route == quantapUPnPHTTPRouteDescription) {
            sendDescription(server, description_base, conn, headOnly);
            return;
        }
        if (route == quantapUPnPHTTPRouteContentDirectorySCPD) {
            const int actions[] = {
                quantapSOAPActionBrowse,
                quantapSOAPActionSearch,
                quantapSOAPActionGetSearchCapabilities,
                quantapSOAPActionGetSortCapabilities,
                quantapSOAPActionGetSystemUpdateID};
            const char* state[] = {"SystemUpdateID", "ui4", "ContainerUpdateIDs", "string"};
            sendSCPD(conn, actions, 5, state, 4, headOnly);
            return;
        }
        if (route == quantapUPnPHTTPRouteConnectionManagerSCPD) {
            const int actions[] = {
                quantapSOAPActionGetProtocolInfo,
                quantapSOAPActionGetCurrentConnectionIDs,
                quantapSOAPActionGetCurrentConnectionInfo};
            const char* state[] = {"SourceProtocolInfo", "string", "SinkProtocolInfo", "string"};
            sendSCPD(conn, actions, 3, state, 4, headOnly);
            return;
        }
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
    });
}

} // extern "C"
