#include "UPnPControlDoor.h"

#include "FixedText.hpp"
#include "TextOps.hpp"
#include "UPnPDoor.h"
#include "UPnPXMLInternal.hpp"

#include <arpa/inet.h>

#include <cstring>
#include <string>
#include <string_view>

namespace {

constexpr const char* const kAVTransport = "urn:schemas-upnp-org:service:AVTransport:1";

using quantap::textOps::escapeXML;

/// Element text, or empty. `found` reports presence.
std::string element(std::string_view xml, const char* name, bool* found) {
    return quantap::upnp::xmlElementUnescapedTrimmed(std::string(xml), name, found);
}

size_t findI(std::string_view hay, std::string_view needle, size_t from) {
    if (needle.empty() || hay.size() < needle.size()) return std::string_view::npos;
    for (size_t i = from; i + needle.size() <= hay.size(); ++i) {
        if (quantap::textOps::asciiIeq(hay.substr(i, needle.size()), needle)) return i;
    }
    return std::string_view::npos;
}

/// First `<service>` block naming `token` → its controlURL.
bool serviceControl(std::string_view xml, const char* token, std::string* out) {
    size_t search = 0;
    while (true) {
        const size_t start = findI(xml, "<service", search);
        if (start == std::string_view::npos) return false;
        const size_t end = findI(xml, "</service>", start);
        if (end == std::string_view::npos) return false;
        const size_t stop = end + std::strlen("</service>");
        const std::string_view block = xml.substr(start, stop - start);
        search = stop;
        if (!quantap::textOps::asciiIcontains(block, token)) continue;
        bool found = false;
        std::string path = element(block, "controlURL", &found);
        if (found) {
            *out = path;
            return true;
        }
    }
}

void fill(char* dst, int cap, const std::string& src) {
    if (dst == nullptr || cap <= 0) return;
    copyCStr(dst, static_cast<size_t>(cap), src.c_str());
}

struct URLParts {
    std::string scheme;
    std::string authority;
    std::string host;
    std::string path;
};

bool splitURL(std::string_view url, URLParts* out) {
    const size_t sep = url.find("://");
    if (sep == std::string_view::npos || sep == 0) return false;
    out->scheme = quantap::textOps::lower(url.substr(0, sep));
    const std::string_view rest = url.substr(sep + 3);
    const size_t slash = rest.find_first_of("/?#");
    out->authority = std::string(rest.substr(0, slash));
    out->path = slash == std::string_view::npos ? "/" : std::string(rest.substr(slash));
    std::string_view auth = out->authority;
    if (auth.find('@') != std::string_view::npos) return false;
    size_t colon = auth.find(':');
    if (!auth.empty() && auth[0] == '[') {
        const size_t close = auth.find(']');
        colon = close == std::string_view::npos ? std::string_view::npos : close + 1;
    }
    out->host = quantap::textOps::lower(auth.substr(0, colon));
    return !out->host.empty();
}

int pinAbsoluteURLToLocationHost(const char* raw, const char* location, char* out, int cap) {
    fill(out, cap, {});
    URLParts base;
    if (raw == nullptr || location == nullptr || !splitURL(location, &base)) return 0;
    std::string_view ref(raw);
    while (!ref.empty() && (ref.front() == ' ' || ref.front() == '\t')) ref.remove_prefix(1);
    while (!ref.empty() && (ref.back() == ' ' || ref.back() == '\t')) ref.remove_suffix(1);
    if (ref.find("://") == std::string_view::npos) return 0;
    URLParts got;
    if (!splitURL(ref, &got) || (got.scheme != "http" && got.scheme != "https")) return 0;
    std::string port;
    if (got.authority.size() > got.host.size() && got.authority[got.host.size()] == ':') {
        port = got.authority.substr(got.host.size());
    }
    const std::string pinned = got.scheme + "://" + base.host + port + got.path;
    URLParts pinnedParts;
    if (!splitURL(pinned, &pinnedParts) || pinnedParts.host != base.host) return 0;
    fill(out, cap, pinned);
    return 1;
}

bool hostIsIPLiteral(const std::string& host) {
    std::string text = host;
    if (text.size() >= 2 && text.front() == '[' && text.back() == ']') {
        text = text.substr(1, text.size() - 2);
    }
    in_addr v4{};
    in6_addr v6{};
    return inet_pton(AF_INET, text.c_str(), &v4) == 1 || inet_pton(AF_INET6, text.c_str(), &v6) == 1;
}

int pinHostnameURLToLocationHost(const char* raw, const char* location, char* out, int cap) {
    fill(out, cap, {});
    if (raw == nullptr) return 0;
    std::string_view ref(raw);
    while (!ref.empty() && (ref.front() == ' ' || ref.front() == '\t')) ref.remove_prefix(1);
    while (!ref.empty() && (ref.back() == ' ' || ref.back() == '\t')) ref.remove_suffix(1);
    URLParts got;
    if (!splitURL(ref, &got) || hostIsIPLiteral(got.host)) return 0;
    return pinAbsoluteURLToLocationHost(raw, location, out, cap);
}

} // namespace

extern "C" {

void quantap_upnp_soap_invoke(
    const char* controlURL,
    const char* service,
    const char* actionWire,
    const char* body,
    double timeoutSeconds,
    QuantapHTTPFetchResult* out) {
    if (out == nullptr) return;
    *out = QuantapHTTPFetchResult{};
    const char* svc = service != nullptr ? service : "";
    const char* act = actionWire != nullptr ? actionWire : "";
    const std::string envelope = std::string(quantap::upnp::kSOAPEnvelopeOpen) +
                                 "    <u:" + act + " xmlns:u=\"" + svc + "\">" + (body != nullptr ? body : "") + "</u:" + act +
                                 ">\n" + quantap::upnp::kSOAPEnvelopeClose;
    const std::string headers = std::string("Content-Type: text/xml; charset=\"utf-8\"\r\nSOAPACTION: \"") + svc +
                                "#" + act + "\"\r\n";
    quantap_http_fetch_wait(
        1,
        controlURL,
        headers.c_str(),
        reinterpret_cast<const uint8_t*>(envelope.data()),
        static_cast<int32_t>(envelope.size()),
        timeoutSeconds,
        quantap_http_read_max_body_bytes(),
        1,
        out);
}

void quantap_upnp_av_invoke(
    const char* controlURL,
    int action,
    const char* streamURL,
    const char* didl,
    double timeoutSeconds,
    QuantapHTTPFetchResult* out) {
    std::string inner = "<InstanceID>0</InstanceID>";
    if (action == quantapSOAPActionPlay) inner += "<Speed>1</Speed>";
    if (action == quantapSOAPActionSetAVTransportURI) {
        inner += "<CurrentURI>" + escapeXML(streamURL) + "</CurrentURI><CurrentURIMetaData>" + escapeXML(didl) +
                 "</CurrentURIMetaData>";
    }
    const char* wire = quantap_soap_action_wire(action);
    quantap_upnp_soap_invoke(controlURL, kAVTransport, wire != nullptr ? wire : "", inner.c_str(), timeoutSeconds, out);
}

int quantap_upnp_device_parse_renderer(
    const char* xml,
    int xmlLen,
    const char* ownUUID,
    char* name,
    char* control,
    char* connectionManager,
    char* renderingControl,
    char* udn,
    int cap) {
    fill(name, cap, {});
    fill(control, cap, {});
    fill(connectionManager, cap, {});
    fill(renderingControl, cap, {});
    fill(udn, cap, {});
    if (xml == nullptr || xmlLen <= 0) return 0;
    const std::string_view doc(xml, static_cast<size_t>(xmlLen));
    if (!quantap::textOps::asciiIcontains(doc, "MediaRenderer")) return 0;
    if (ownUUID != nullptr && ownUUID[0] != '\0' && quantap::textOps::asciiIcontains(doc, ownUUID)) return 0;
    std::string avt;
    if (!serviceControl(doc, "AVTransport", &avt)) return 0;
    fill(control, cap, avt);
    fill(name, cap, element(doc, "friendlyName", nullptr));
    std::string cm;
    if (serviceControl(doc, "ConnectionManager", &cm)) fill(connectionManager, cap, cm);
    std::string rc;
    if (serviceControl(doc, "RenderingControl", &rc)) fill(renderingControl, cap, rc);
    fill(udn, cap, element(doc, "UDN", nullptr));
    return 1;
}

int quantap_upnp_device_resolve_url(const char* raw, const char* location, char* out, int cap) {
    fill(out, cap, {});
    URLParts base;
    if (raw == nullptr || location == nullptr || !splitURL(location, &base)) return 0;
    std::string_view ref(raw);
    while (!ref.empty() && (ref.front() == ' ' || ref.front() == '\t')) ref.remove_prefix(1);
    while (!ref.empty() && (ref.back() == ' ' || ref.back() == '\t')) ref.remove_suffix(1);
    std::string abs;
    if (ref.find("://") != std::string_view::npos) {
        abs = std::string(ref);
    } else if (ref.starts_with("//")) {
        abs = base.scheme + ":" + std::string(ref);
    } else if (ref.starts_with("/")) {
        abs = base.scheme + "://" + base.authority + std::string(ref);
    } else {
        abs = base.scheme + "://" + base.authority + base.path.substr(0, base.path.rfind('/') + 1) + std::string(ref);
    }
    URLParts got;
    if (!splitURL(abs, &got) || (got.scheme != "http" && got.scheme != "https") || got.host != base.host) return 0;
    fill(out, cap, abs);
    return 1;
}

int quantap_upnp_device_renderer(
    const char* xml,
    int xmlLen,
    const char* location,
    const char* ownUUID,
    char* name,
    char* control,
    char* connectionManager,
    char* renderingControl,
    char* udn,
    int cap) {
    if (cap <= 0) return 0;
    std::string rawControl(static_cast<size_t>(cap), '\0');
    std::string rawCM(static_cast<size_t>(cap), '\0');
    std::string rawRC(static_cast<size_t>(cap), '\0');
    if (quantap_upnp_device_parse_renderer(
            xml, xmlLen, ownUUID, name, rawControl.data(), rawCM.data(), rawRC.data(), udn, cap) == 0)
        return 0;
    if (quantap_upnp_device_resolve_url(rawControl.c_str(), location, control, cap) == 0 &&
        pinAbsoluteURLToLocationHost(rawControl.c_str(), location, control, cap) == 0) {
        return 0;
    }
    if (rawCM[0] == '\0' ||
        (quantap_upnp_device_resolve_url(rawCM.c_str(), location, connectionManager, cap) == 0 &&
         pinHostnameURLToLocationHost(rawCM.c_str(), location, connectionManager, cap) == 0)) {
        fill(connectionManager, cap, {});
    }
    if (rawRC[0] == '\0' ||
        (quantap_upnp_device_resolve_url(rawRC.c_str(), location, renderingControl, cap) == 0 &&
         pinHostnameURLToLocationHost(rawRC.c_str(), location, renderingControl, cap) == 0)) {
        fill(renderingControl, cap, {});
    }
    return 1;
}

} // extern "C"
