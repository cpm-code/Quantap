#include "UPnPDMRRendererInternal.hpp"

#include "TextOps.hpp"

#include <algorithm>
#include <cctype>
#include <string>
#include <vector>

namespace {

int hexValue(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
    if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
    return -1;
}

std::string percentDecode(const std::string& raw) {
    std::string out;
    out.reserve(raw.size());
    for (size_t i = 0; i < raw.size(); ++i) {
        if (raw[i] == '%' && i + 2 < raw.size()) {
            const int hi = hexValue(raw[i + 1]);
            const int lo = hexValue(raw[i + 2]);
            if (hi >= 0 && lo >= 0) {
                out.push_back(static_cast<char>((hi << 4) | lo));
                i += 2;
                continue;
            }
        }
        out.push_back(raw[i]);
    }
    return out;
}

// Whole-token decimal port; anything else (sign, junk, overflow) is 0, which the
// endpoint check rejects.
long parsePort(const std::string& text) {
    if (text.empty() || text.size() > 5) return 0;
    long port = 0;
    for (const char c : text) {
        if (std::isdigit(static_cast<unsigned char>(c)) == 0) return 0;
        port = port * 10 + (c - '0');
    }
    return port;
}

} // namespace

namespace quantap_dmr {

bool splitURI(const std::string& uri, URIParts* out) {
    const size_t sep = uri.find("://");
    if (sep == std::string::npos || sep == 0) return false;
    out->scheme = uri.substr(0, sep);
    const size_t authStart = sep + 3;
    size_t authEnd = uri.find_first_of("/?#", authStart);
    if (authEnd == std::string::npos) authEnd = uri.size();
    std::string auth = uri.substr(authStart, authEnd - authStart);
    const size_t at = auth.rfind('@');
    if (at != std::string::npos) auth = auth.substr(at + 1);
    std::string hostPort = auth;
    out->hasPort = 0;
    out->port = 0;
    if (!auth.empty() && auth[0] == '[') {
        const size_t close = auth.find(']');
        if (close == std::string::npos) return false;
        out->host = auth.substr(1, close - 1);
        hostPort = auth.substr(close + 1);
        if (!hostPort.empty() && hostPort[0] == ':') {
            out->hasPort = 1;
            out->port = parsePort(hostPort.substr(1));
        }
    } else {
        const size_t colon = auth.rfind(':');
        out->host = colon == std::string::npos ? auth : auth.substr(0, colon);
        if (colon != std::string::npos && colon + 1 < auth.size()) {
            out->hasPort = 1;
            out->port = parsePort(auth.substr(colon + 1));
        }
    }
    size_t pathEnd = uri.find_first_of("?#", authEnd);
    if (pathEnd == std::string::npos) pathEnd = uri.size();
    const std::string rawPath = uri.substr(authEnd, pathEnd - authEnd);
    out->path = percentDecode(rawPath);
    out->encodedLower = quantap::textOps::lower(rawPath);
    return true;
}

int uriCheck(QuantapDMRState* r, const std::string& uri, const char* lanIPv4, URIParts* parts, std::string* path, int* port) {
    if (!splitURI(uri, parts) || parts->host.empty()) return 1;
    int outPort = 0;
    const bool portOK =
        quantap_dmr_stream_uri_endpoint_port(parts->hasPort, static_cast<int>(parts->port), &outPort) != 0 &&
        outPort > 0 && outPort <= 65535;
    if (quantap_dmr_stream_uri_allows(
            parts->scheme.c_str(),
            parts->host.c_str(),
            portOK ? 1 : 0,
            portOK ? outPort : 0,
            lanIPv4,
            streamPort(r)) == 0)
        return 1;
    std::vector<char> buf(std::max<size_t>(parts->path.size(), 16) + 16, '\0');
    if (quantap_dmr_stream_uri_request_path(
            parts->path.c_str(), parts->encodedLower.c_str(), buf.data(), static_cast<int>(buf.size())) == 0)
        return 2;
    *path = buf.data();
    if (!portOK) return 3;
    *port = outPort;
    return 0;
}

} // namespace quantap_dmr
