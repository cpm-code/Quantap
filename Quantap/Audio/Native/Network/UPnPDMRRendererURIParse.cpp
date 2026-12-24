#include "UPnPDMRRendererInternal.hpp"

#include "TextOps.hpp"

#include <algorithm>
#include <arpa/inet.h>
#include <cctype>
#include <cstdint>
#include <limits>
#include <string>
#include <string_view>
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

bool isLoopbackAlias(std::string_view host) {
    return quantap::textOps::asciiIeq(host, "localhost") ||
           quantap::textOps::asciiIeq(host, "::1") ||
           quantap::textOps::asciiIeq(host, "[::1]");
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
    if (isLoopbackAlias(parts->host)) {
        parts->host = "127.0.0.1";
    }
    in_addr ipv4{};
    if (inet_pton(AF_INET, parts->host.c_str(), &ipv4) != 1) {
        return 1;
    }
    std::vector<char> buf(std::max<size_t>(parts->path.size(), 16) + 16, '\0');
    if (quantap_dmr_stream_uri_request_path(
            parts->path.c_str(), parts->encodedLower.c_str(), buf.data(), static_cast<int>(buf.size())) == 0)
        return 2;
    *path = buf.data();
    if (!portOK) return 3;
    *port = outPort;
    return 0;
}

std::string firstHeaderLine(const std::string& head) {
    size_t start = 0;
    while (start < head.size() && (head[start] == '\r' || head[start] == '\n')) ++start;
    size_t end = start;
    while (end < head.size() && head[end] != '\r' && head[end] != '\n') ++end;
    return end > start ? head.substr(start, end - start) : head;
}

bool headerHasChunkedTransferEncoding(const std::string& head) {
    const std::string lower = quantap::textOps::lower(head);
    size_t pos = 0;
    while (pos < lower.size()) {
        size_t nl = lower.find('\n', pos);
        const std::string line = nl == std::string::npos ? lower.substr(pos) : lower.substr(pos, nl - pos);
        if (line.rfind("transfer-encoding:", 0) == 0 && line.find("chunked") != std::string::npos) {
            return true;
        }
        if (nl == std::string::npos) break;
        pos = nl + 1;
    }
    return false;
}

int64_t headerContentLength(const std::string& head) {
    const std::string lower = quantap::textOps::lower(head);
    size_t pos = 0;
    int64_t found = -1;
    while (pos < lower.size()) {
        size_t nl = lower.find('\n', pos);
        std::string line = nl == std::string::npos ? lower.substr(pos) : lower.substr(pos, nl - pos);
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.rfind("content-length:", 0) == 0) {
            std::string value = line.substr(15);
            size_t start = 0;
            while (start < value.size() && (value[start] == ' ' || value[start] == '\t')) ++start;
            size_t end = value.size();
            while (end > start && (value[end - 1] == ' ' || value[end - 1] == '\t')) --end;
            value = value.substr(start, end - start);
            if (value.empty()) return -2;
            int64_t parsed = 0;
            for (char c : value) {
                if (c < '0' || c > '9') return -2;
                if (parsed > (std::numeric_limits<int64_t>::max() - (c - '0')) / 10) return -2;
                parsed = parsed * 10 + (c - '0');
            }
            if (found >= 0 && found != parsed) return -2;
            found = parsed;
        }
        if (nl == std::string::npos) break;
        pos = nl + 1;
    }
    return found;
}

} // namespace quantap_dmr
