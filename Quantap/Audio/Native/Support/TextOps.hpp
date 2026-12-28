#pragma once

#include <arpa/inet.h>

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstring>
#include <ranges>
#include <string>
#include <string_view>
#include <vector>

#include "UPnPBridge.h"

namespace quantap::textOps {

constexpr unsigned char foldLower(unsigned char c) noexcept {
    return static_cast<unsigned char>(std::tolower(c));
}

constexpr bool isLineWs(unsigned char c) noexcept {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r';
}

constexpr bool isAsciiWs(unsigned char c) noexcept { return std::isspace(c) != 0; }

template <typename Pred>
constexpr std::string_view trim(std::string_view s, Pred isWs) noexcept {
    while (!s.empty() && isWs(static_cast<unsigned char>(s.front()))) {
        s.remove_prefix(1);
    }
    while (!s.empty() && isWs(static_cast<unsigned char>(s.back()))) {
        s.remove_suffix(1);
    }
    return s;
}

constexpr bool asciiIeq(std::string_view a, std::string_view b) noexcept {
    if (a.size() != b.size()) {
        return false;
    }
    const auto fold = [](char c) { return foldLower(static_cast<unsigned char>(c)); };
    return std::ranges::equal(a, b, std::equal_to<>{}, fold, fold);
}

constexpr bool asciiIstartsWith(std::string_view s, std::string_view prefix) noexcept {
    return prefix.size() <= s.size() && asciiIeq(s.substr(0, prefix.size()), prefix);
}

inline bool asciiIcontains(std::string_view hay, std::string_view needle) noexcept {
    if (needle.empty() || hay.size() < needle.size()) {
        return false;
    }
    const auto fold = [](char c) { return foldLower(static_cast<unsigned char>(c)); };
    return std::ranges::search(hay, needle, std::ranges::equal_to{}, fold, fold).begin() != hay.end();
}

inline std::string lower(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (unsigned char c : s) {
        out.push_back(static_cast<char>(foldLower(c)));
    }
    return out;
}

inline std::string upper(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (unsigned char c : s) {
        out.push_back(static_cast<char>(std::toupper(c)));
    }
    return out;
}

template <typename Pred>
inline void trimCopyCStr(const char* raw, char* out, int outCap, Pred isWs) {
    if (out == nullptr || outCap <= 0) {
        return;
    }
    out[0] = '\0';
    if (raw == nullptr) {
        return;
    }
    const std::string_view t = trim(std::string_view(raw), isWs);
    const int n = static_cast<int>(t.size());
    const int copy = n < outCap - 1 ? n : outCap - 1;
    if (copy > 0) {
        std::memcpy(out, t.data(), static_cast<size_t>(copy));
    }
    out[copy] = '\0';
}

inline std::string stripSinkCData(const char* raw) {
    if (raw == nullptr) {
        return {};
    }
    std::string_view s = trim(std::string_view(raw), isAsciiWs);
    if (s.size() >= 12 && s.starts_with("<![CDATA[") && s.ends_with("]]>")) {
        s = trim(s.substr(9, s.size() - 12), isAsciiWs);
    }
    return std::string(s);
}

inline void collectPacked(const char* packed, int packedLen, std::vector<std::string>* out) {
    if (packed == nullptr || packedLen <= 0 || out == nullptr) {
        return;
    }
    int i = 0;
    while (i < packedLen) {
        if (packed[i] == '\0') {
            break;
        }
        const char* start = packed + i;
        const int remain = packedLen - i;
        const size_t n = strnlen(start, static_cast<size_t>(remain));
        out->emplace_back(start, n);
        i += static_cast<int>(n) + 1;
        if (i >= packedLen) {
            break;
        }
    }
}

inline std::string escapeXML(std::string_view raw) {
    if (raw.empty()) {
        return {};
    }
    const int len = static_cast<int>(raw.size());
    const int need = quantap_upnp_xml_escape(raw.data(), len, nullptr, 0);
    if (need <= 1) {
        return {};
    }
    std::string out(static_cast<size_t>(need), '\0');
    quantap_upnp_xml_escape(raw.data(), len, out.data(), need);
    out.resize(std::strlen(out.c_str()));
    return out;
}

inline std::string escapeXML(const char* raw) {
    return raw != nullptr ? escapeXML(std::string_view(raw)) : std::string{};
}

/// `&#NN;` or `&#xNN;` at `in[i]`: writes the code point to `out` as UTF-8 and
/// returns the bytes consumed, or 0 when malformed or not a Unicode scalar.
/// The UTF-8 form is never longer than the reference text.
inline int decodeNumericRef(const char* in, int inLen, int i, char* out, int* written) {
    if (i + 3 >= inLen || in[i] != '&' || in[i + 1] != '#') return 0;
    const bool hex = in[i + 2] == 'x' || in[i + 2] == 'X';
    const int digitsStart = i + (hex ? 3 : 2);
    int p = digitsStart;
    uint32_t cp = 0;
    for (; p < inLen && in[p] != ';'; ++p) {
        const auto c = static_cast<unsigned char>(in[p]);
        if (std::isdigit(c) != 0) {
            cp = cp * (hex ? 16 : 10) + (c - '0');
        } else if (hex && std::isxdigit(c) != 0) {
            cp = cp * 16 + static_cast<uint32_t>(std::tolower(c) - 'a' + 10);
        } else {
            return 0;
        }
        if (cp > 0x10FFFF) return 0;
    }
    if (p >= inLen || p == digitsStart || cp == 0 ||
        (cp >= 0x01 && cp <= 0x08) || cp == 0x0B || cp == 0x0C || (cp >= 0x0E && cp <= 0x1F) ||
        (cp >= 0xD800 && cp <= 0xDFFF) || cp == 0xFFFE || cp == 0xFFFF) {
        return 0;
    }
    const int n = 1 + int(cp >= 0x80) + int(cp >= 0x800) + int(cp >= 0x10000);
    constexpr unsigned char kLead[] = {0, 0, 0xC0, 0xE0, 0xF0};
    for (int k = n - 1; k > 0; --k) {
        out[k] = static_cast<char>(0x80 | (cp & 0x3F));
        cp >>= 6;
    }
    out[0] = static_cast<char>(kLead[n] | cp);
    *written = n;
    return p + 1 - i;
}

inline int hexValue(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
    if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
    return -1;
}

inline bool hostIsIPLiteral(const char* host) {
    if (host == nullptr || host[0] == 0) return false;
    std::string text(host);
    if (text.front() == '[') {
        if (text.size() < 3 || text.back() != ']') return false;
        text = text.substr(1, text.size() - 2);
        if (text.find(']') != std::string::npos) return false;
    }
    in_addr v4{};
    in6_addr v6{};
    return inet_pton(AF_INET, text.c_str(), &v4) == 1 || inet_pton(AF_INET6, text.c_str(), &v6) == 1;
}

inline bool hostIsIPLiteral(const std::string& host) { return hostIsIPLiteral(host.c_str()); }

} // namespace quantap::textOps
