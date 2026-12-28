#include "HTTPServeBridge.h"
#include "FixedText.hpp"
#include "HTTPStreamMath.h"
#include "TextOps.hpp"
#include "UPnPBridge.h"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <string_view>

namespace {

int32_t append(char* out, int32_t cap, int32_t used, const char* text) {
    if (out == nullptr || text == nullptr || used < 0) return -1;
    const int32_t n = static_cast<int32_t>(std::strlen(text));
    if (n < 0 || used > cap || n > cap - used) return -1;
    std::memcpy(out + used, text, static_cast<size_t>(n));
    return used + n;
}

int32_t appendInt(char* out, int32_t cap, int32_t used, int32_t value) {
    char buf[16];
    const auto wrote = formatInto(buf, "{}", static_cast<int>(value));
    if (wrote.truncated) {
        return -1;
    }
    return append(out, cap, used, buf);
}

struct ReasonRow {
    int32_t status;
    const char* reason;
};

constexpr ReasonRow kReasonDefault[] = {
    {200, "OK"},
    {404, "Not Found"},
    {405, "Method Not Allowed"},
    {500, "Internal Server Error"},
};

const char* lookupReason(int32_t status) {
    for (const ReasonRow& row : kReasonDefault) {
        if (row.status == status) {
            return row.reason;
        }
    }
    return status >= 400 ? "Error" : "OK";
}

using quantap::textOps::isLineWs;
using quantap::textOps::trim;

int copyTrimmedLine(const char* raw, char* out, int cap) {
    if (out == nullptr || cap <= 0) return 0;
    out[0] = 0;
    if (raw == nullptr) return 0;
    const std::string_view t = trim(std::string_view(raw), isLineWs);
    return copyBytesNeed(t.data(), static_cast<int>(t.size()), out, cap);
}

const char* mimeOrEmpty(const char* dlnaMime) {
    return dlnaMime != nullptr ? dlnaMime : "";
}

int escapeXML(const char* raw, char* out, int cap) {
    if (raw == nullptr) raw = "";
    return quantap_upnp_xml_escape(raw, static_cast<int>(std::strlen(raw)), out, cap);
}

} // namespace

extern "C" const char* quantap_http_serve_reason(int32_t status) {
    return lookupReason(status);
}

extern "C" const char* quantap_http_serve_xml_content_type(void) {
    return "text/xml; charset=\"utf-8\"";
}

extern "C" const char* quantap_http_serve_text_plain_content_type(void) {
    return "text/plain";
}

extern "C" const char* quantap_http_serve_not_found_body(void) {
    return "not found";
}

extern "C" const char* quantap_http_serve_allow_header(void) {
    return "GET, HEAD, POST";
}

extern "C" int32_t quantap_http_serve_header_write(
    char* out,
    int32_t out_cap,
    int32_t status,
    const char* reason,
    const char* content_type,
    int32_t body_count,
    int32_t close,
    const char* extras) {
    if (out == nullptr || reason == nullptr || content_type == nullptr) return -1;
    if (out_cap <= 0 || body_count < 0) return -1;

    int32_t used = 0;
    used = append(out, out_cap, used, "HTTP/1.1 ");
    if (used < 0) return -1;
    used = appendInt(out, out_cap, used, status);
    if (used < 0) return -1;
    used = append(out, out_cap, used, " ");
    if (used < 0) return -1;
    used = append(out, out_cap, used, reason);
    if (used < 0) return -1;
    used = append(out, out_cap, used, "\r\nContent-Type: ");
    if (used < 0) return -1;
    used = append(out, out_cap, used, content_type);
    if (used < 0) return -1;
    used = append(out, out_cap, used, "\r\nContent-Length: ");
    if (used < 0) return -1;
    used = appendInt(out, out_cap, used, body_count);
    if (used < 0) return -1;
    used = append(out, out_cap, used, "\r\n");
    if (used < 0) return -1;
    if (close != 0) {
        used = append(out, out_cap, used, "Connection: close\r\n");
        if (used < 0) return -1;
    }
    if (extras != nullptr && extras[0] != '\0') {
        used = append(out, out_cap, used, extras);
        if (used < 0) return -1;
    }
    used = append(out, out_cap, used, "\r\n");
    return used;
}

namespace {

int32_t writeStreamPrelude(char* out, int32_t out_cap, const char* content_type, const char* tail) {
    if (out == nullptr || content_type == nullptr || out_cap <= 0) return -1;
    int32_t used = 0;
    used = append(out, out_cap, used, "HTTP/1.1 200 OK\r\nContent-Type: ");
    if (used < 0) return -1;
    used = append(out, out_cap, used, content_type);
    if (used < 0) return -1;
    used = append(out, out_cap, used, "\r\ntransferMode.dlna.org: Streaming\r\nAccept-Ranges: none\r\ncontentFeatures.dlna.org: ");
    if (used < 0) return -1;
    const int wav = std::strstr(content_type, "wav") != nullptr || std::strstr(content_type, "WAV") != nullptr;
    used = append(
        out,
        out_cap,
        used,
        wav != 0 ? "DLNA.ORG_PN=WAV;DLNA.ORG_OP=00;DLNA.ORG_CI=0;DLNA.ORG_FLAGS=01700000000000000000000000000000"
                 : "DLNA.ORG_PN=LPCM;DLNA.ORG_OP=00;DLNA.ORG_CI=0;DLNA.ORG_FLAGS=01700000000000000000000000000000");
    if (used < 0) return -1;
    return append(out, out_cap, used, tail);
}

} // namespace

extern "C" int32_t quantap_http_serve_stream_prelude_write(
    char* out,
    int32_t out_cap,
    const char* content_type) {
    return writeStreamPrelude(
        out, out_cap, content_type, "\r\nConnection: close\r\nCache-Control: no-cache\r\n\r\n");
}

extern "C" int32_t quantap_http_serve_stream_prelude_write_chunked(
    char* out,
    int32_t out_cap,
    const char* content_type) {
    return writeStreamPrelude(
        out, out_cap, content_type, "\r\nTransfer-Encoding: chunked\r\nConnection: close\r\nCache-Control: no-cache\r\n\r\n");
}

extern "C" int32_t quantap_http_chunk_header_write(
    char* out,
    int32_t out_cap,
    int32_t chunk_len) {
    if (out == nullptr || out_cap <= 0 || chunk_len < 0) return -1;
    if (chunk_len == 0) {
        return append(out, out_cap, 0, "0\r\n\r\n");
    }
    char buf[32];
    const int n = snprintf(buf, sizeof(buf), "%x\r\n", static_cast<unsigned int>(chunk_len));
    if (n <= 0 || n >= static_cast<int>(sizeof(buf))) return -1;
    return append(out, out_cap, 0, buf);
}

extern "C" int quantap_http_stream_body_sends_wav_header(int body) {
    return body == quantapHTTPStreamBodyWAV ? 1 : 0;
}

extern "C" int quantap_http_stream_body_stream_path(int body, char* out, int cap) {
    return copyCStrOrFail(out, cap, body == quantapHTTPStreamBodyLPCM ? "stream.lpcm" : "stream.wav");
}

extern "C" int quantap_http_stream_body_content_type(int body, const char* dlnaMime, char* out, int cap) {
    if (body == quantapHTTPStreamBodyLPCM) return copyCStrOrFail(out, cap, mimeOrEmpty(dlnaMime));
    return copyCStrOrFail(out, cap, "audio/wav");
}

extern "C" int quantap_http_stream_body_protocol_info(int body, const char* dlnaMime, char* out, int cap) {
    if (body == quantapHTTPStreamBodyLPCM) {
        char buf[256];
        (void)formatInto(buf, "http-get:*:{}:DLNA.ORG_PN=LPCM;DLNA.ORG_OP=00", mimeOrEmpty(dlnaMime));
        return copyCStrOrFail(out, cap, buf);
    }
    return copyCStrOrFail(out, cap, "http-get:*:audio/wav:DLNA.ORG_PN=WAV;DLNA.ORG_OP=00");
}

extern "C" int quantap_http_stream_body_didl_lite(
    int body,
    const char* streamURL,
    const char* dlnaMime,
    const char* title,
    const char* artist,
    char* out,
    int cap) {
    char proto[256];
    if (quantap_http_stream_body_protocol_info(body, dlnaMime, proto, static_cast<int>(sizeof proto)) <= 0) {
        return copyCStrOrFail(out, cap, "");
    }
    char titleTrim[256];
    copyTrimmedLine(title, titleTrim, static_cast<int>(sizeof titleTrim));
    if (titleTrim[0] == 0) copyCStr(titleTrim, sizeof titleTrim, "Quantap");
    char artistTrim[256];
    copyTrimmedLine(artist, artistTrim, static_cast<int>(sizeof artistTrim));
    char titleEsc[512];
    char artistEsc[512];
    titleEsc[0] = 0;
    artistEsc[0] = 0;
    const int titleNeed = escapeXML(titleTrim, titleEsc, static_cast<int>(sizeof titleEsc));
    if (titleNeed <= 0 || titleNeed > static_cast<int>(sizeof titleEsc)) {
        copyCStr(titleEsc, sizeof titleEsc, "Quantap");
    }
    if (artistTrim[0] != 0) {
        const int artistNeed = escapeXML(artistTrim, artistEsc, static_cast<int>(sizeof artistEsc));
        if (artistNeed <= 0 || artistNeed > static_cast<int>(sizeof artistEsc)) artistEsc[0] = 0;
    }
    const char* url = streamURL != nullptr ? streamURL : "";
    char urlEsc[2048];
    const int urlNeed = escapeXML(url, urlEsc, static_cast<int>(sizeof urlEsc));
    if (urlNeed <= 0 || urlNeed > static_cast<int>(sizeof urlEsc)) return 0;
    std::string artistXML;
    if (artistEsc[0] != 0) {
        artistXML = "\n            <dc:creator>";
        artistXML += artistEsc;
        artistXML += "</dc:creator>\n            <upnp:artist>";
        artistXML += artistEsc;
        artistXML += "</upnp:artist>";
    }
    std::string didl;
    didl.reserve(1024);
    didl += "<DIDL-Lite xmlns=\"urn:schemas-upnp-org:metadata-1-0/DIDL-Lite/\" "
            "xmlns:dc=\"http://purl.org/dc/elements/1.1/\" "
            "xmlns:upnp=\"urn:schemas-upnp-org:metadata-1-0/upnp/\">\n"
            "  <item id=\"1\" parentID=\"0\" restricted=\"1\">\n"
            "    <dc:title>";
    didl += titleEsc;
    didl += "</dc:title>";
    didl += artistXML;
    didl += "\n    <upnp:class>object.item.audioItem.audioBroadcast</upnp:class>\n"
            "    <res protocolInfo=\"";
    didl += proto;
    didl += "\">";
    didl += urlEsc;
    didl += "</res>\n"
            "  </item>\n"
            "</DIDL-Lite>";
    return copyCStrOrFail(out, cap, didl.c_str());
}
