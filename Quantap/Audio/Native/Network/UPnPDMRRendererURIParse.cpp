#include "UPnPDMRRendererInternal.hpp"

#include "TextOps.hpp"
#include "UPnPHostInternal.hpp"

#include <algorithm>
#include <arpa/inet.h>
#include <cctype>
#include <cstdint>
#include <limits>
#include <string>
#include <string_view>
#include <vector>

using quantap::textOps::hexValue;

namespace {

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
    if (isLoopbackAlias(parts->host) || quantap::upnp::isThisMachineHost(parts->host.c_str())) {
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
    size_t pos = 0;
    while (pos < head.size()) {
        const size_t nl = head.find('\n', pos);
        std::string_view line = nl == std::string::npos
                                    ? std::string_view(head).substr(pos)
                                    : std::string_view(head).substr(pos, nl - pos);
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        if (quantap::textOps::asciiIstartsWith(line, "transfer-encoding:")) {
            std::string_view value = line.substr(18);
            while (!value.empty()) {
                const size_t comma = value.find(',');
                std::string_view token = comma == std::string::npos ? value : value.substr(0, comma);
                token = quantap::textOps::trim(token, [](unsigned char c) { return c == ' ' || c == '\t'; });
                if (quantap::textOps::asciiIeq(token, "chunked")) {
                    return true;
                }
                if (comma == std::string::npos) break;
                value.remove_prefix(comma + 1);
            }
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

bool decodeChunkedBytes(
    ChunkDecoder* decoder, const uint8_t* data, size_t len, std::vector<uint8_t>* out) {
    if (decoder == nullptr || out == nullptr) return false;
    constexpr size_t kMaxChunkTrailerLines = 32;
    constexpr size_t kMaxChunkTrailerBytes = 16384;
    if (len == 0 || data == nullptr) return true;
    out->reserve(out->size() + len);
    size_t i = 0;
    while (i < len) {
        if (decoder->state == ChunkState::kDone) break;
        if (decoder->state == ChunkState::kData) {
            const size_t take = std::min(len - i, decoder->remaining);
            out->insert(out->end(), data + i, data + i + take);
            i += take;
            decoder->remaining -= take;
            if (decoder->remaining == 0) decoder->state = ChunkState::kDataCR;
            continue;
        }
        const uint8_t b = data[i++];
        if (decoder->state == ChunkState::kDataCR) {
            if (b == '\r') {
                decoder->state = ChunkState::kDataLF;
            } else if (b == '\n') {
                decoder->state = ChunkState::kSizeLine;
            } else {
                return false;
            }
        } else if (decoder->state == ChunkState::kDataLF) {
            if (b != '\n') return false;
            decoder->state = ChunkState::kSizeLine;
        } else if (decoder->state == ChunkState::kSizeLine) {
            if (b == '\n') {
                const size_t end = decoder->line.find(';');
                std::string hex = decoder->line.substr(0, end);
                while (!hex.empty() && (hex.back() == '\r' || hex.back() == ' ' || hex.back() == '\t')) hex.pop_back();
                size_t start = 0;
                while (start < hex.size() && (hex[start] == ' ' || hex[start] == '\t')) ++start;
                hex = hex.substr(start);
                decoder->line.clear();
                if (hex.empty()) return false;
                size_t val = 0;
                for (char c : hex) {
                    const int digit = hexValue(c);
                    if (digit < 0) return false;
                    if (val > (std::numeric_limits<size_t>::max() - static_cast<size_t>(digit)) / 16) return false;
                    val = val * 16 + static_cast<size_t>(digit);
                }
                if (val == 0) {
                    decoder->state = ChunkState::kTrailerLine;
                } else {
                    decoder->remaining = val;
                    decoder->state = ChunkState::kData;
                }
            } else if (decoder->line.size() < 256) {
                decoder->line.push_back(static_cast<char>(b));
            } else {
                return false;
            }
        } else if (decoder->state == ChunkState::kTrailerLine) {
            if (b == '\n') {
                if (decoder->line.empty() || decoder->line == "\r") {
                    decoder->line.clear();
                    decoder->state = ChunkState::kDone;
                } else {
                    ++decoder->trailerLines;
                    if (decoder->trailerLines > kMaxChunkTrailerLines) return false;
                    decoder->line.clear();
                }
            } else if (decoder->line.size() < 4096) {
                ++decoder->trailerBytes;
                if (decoder->trailerBytes > kMaxChunkTrailerBytes) return false;
                decoder->line.push_back(static_cast<char>(b));
            } else {
                return false;
            }
        }
    }
    return true;
}

} // namespace quantap_dmr
