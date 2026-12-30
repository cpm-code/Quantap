#pragma once

#include "HostDiagPresentationBridge.h"
#include "QuantapNow.h"
#include "QuantapPCMWord.hpp"
#include "SSDPWireBridge.h"
#include "TextOps.hpp"
#include "UPnPBridge.h"

#include <arpa/inet.h>
#include <sys/socket.h>
#include <time.h>
#include <algorithm>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace quantap::ssdp {

constexpr const char* kBanner = "Darwin/24 UPnP/1.0 Quantap/0.1";

inline int copyActiveNics(const char* prefer, QuantapLANIPv4* out, int cap) {
    QuantapLANIPv4 all[32];
    const int n = quantap_lan_multicast_ipv4_interfaces(all, 32);
    int count = 0;
    for (int i = 0; i < n; ++i) {
        if (quantap_lan_active_keep(prefer, all[i].name) == 0) continue;
        if (out != nullptr && count < cap) out[count] = all[i];
        ++count;
        if (out != nullptr && count >= cap) break;
    }
    return count;
}

inline double uptimeSeconds() {
    return quantap_now_sec();
}

struct SSDPRecord {
    std::string uuid;
    std::string deviceType;
    std::string location;
    std::vector<std::string> services;
};

struct USN {
    std::string st;
    std::string usn;
};

inline std::vector<USN> usnsFor(const SSDPRecord& r) {
    const std::string uuid = "uuid:" + r.uuid;
    std::vector<USN> list = {
        {"upnp:rootdevice", uuid + "::upnp:rootdevice"},
        {uuid, uuid},
        {r.deviceType, uuid + "::" + r.deviceType},
    };
    for (const auto& s : r.services) {
        std::string usn = uuid;
        usn.append("::").append(s);
        list.push_back({s, usn});
    }
    return list;
}

inline std::string notifyPacket(const SSDPRecord& r, const USN& u, const char* nts) {
    char buf[1024];
    std::snprintf(
        buf,
        sizeof(buf),
        "NOTIFY * HTTP/1.1\r\nHOST: 239.255.255.250:1900\r\nCACHE-CONTROL: max-age=%d\r\n"
        "LOCATION: %s\r\nNT: %s\r\nNTS: %s\r\nSERVER: %s\r\nUSN: %s\r\n\r\n",
        quantap_ssdp_max_age_seconds(),
        r.location.c_str(),
        u.st.c_str(),
        nts,
        kBanner,
        u.usn.c_str());
    return buf;
}

inline std::string replyPacket(const SSDPRecord& r, const USN& u) {
    char buf[1024];
    std::snprintf(
        buf,
        sizeof(buf),
        "HTTP/1.1 200 OK\r\nCACHE-CONTROL: max-age=%d\r\nEXT:\r\nLOCATION: %s\r\n"
        "SERVER: %s\r\nST: %s\r\nUSN: %s\r\n\r\n",
        quantap_ssdp_max_age_seconds(),
        r.location.c_str(),
        kBanner,
        u.st.c_str(),
        u.usn.c_str());
    return buf;
}

inline std::string msearchPacket() {
    char buf[512];
    std::snprintf(
        buf,
        sizeof(buf),
        "M-SEARCH * HTTP/1.1\r\nHOST: 239.255.255.250:1900\r\nMAN: \"ssdp:discover\"\r\n"
        "MX: 3\r\nST: urn:schemas-upnp-org:device:MediaRenderer:1\r\nUSER-AGENT: %s\r\n\r\n",
        kBanner);
    return buf;
}

inline void sendOnNics(int32_t fd, const std::string& packet, const char* prefer) {
    QuantapLANIPv4 nics[32];
    const int n = copyActiveNics(prefer, nics, 32);
    if (n <= 0) return;
    const auto dest = quantap_ssdp_wire_multicast_sockaddr();
    for (int i = 0; i < n; ++i) {
        quantap_ssdp_wire_set_multicast_interface(fd, nics[i].inAddr);
        quantap_ssdp_wire_send(
            fd,
            reinterpret_cast<const uint8_t*>(packet.data()),
            static_cast<int32_t>(packet.size()),
            dest);
    }
}

inline void hostFrom(QuantapSSDPWireSockaddrIn from, char* out, int cap) {
    if (out == nullptr || cap <= 0) return;
    out[0] = 0;
    inet_ntop(AF_INET, &from.addr, out, static_cast<socklen_t>(cap));
}

/// Drops truncated (MSG_TRUNC) or empty datagrams cleanly.
inline int32_t recvDatagram(
    int32_t fd, uint8_t* buf, int32_t cap, QuantapSSDPWireSockaddrIn* outFrom) {
    if (fd < 0 || buf == nullptr || cap <= 0) return -1;
    sockaddr_in from{};
    iovec iov{};
    iov.iov_base = buf;
    iov.iov_len = static_cast<size_t>(cap);
    msghdr msg{};
    msg.msg_name = &from;
    msg.msg_namelen = sizeof(from);
    msg.msg_iov = &iov;
    msg.msg_iovlen = 1;
    const ssize_t n = recvmsg(fd, &msg, 0);
    if (n < 0) {
        return (errno == EAGAIN || errno == EWOULDBLOCK) ? 0 : -1;
    }
    if ((msg.msg_flags & MSG_TRUNC) != 0 || n == 0) {
        return 0;
    }
    if (outFrom != nullptr) {
        outFrom->len = from.sin_len;
        outFrom->family = static_cast<uint8_t>(from.sin_family);
        outFrom->port = from.sin_port;
        outFrom->addr = from.sin_addr.s_addr;
    }
    return static_cast<int32_t>(n);
}

inline int headerValue(const char* text, const char* name, char* out, int cap) {
    if (out != nullptr && cap > 0) out[0] = 0;
    if (text == nullptr || name == nullptr || out == nullptr || cap <= 0) return 0;
    const size_t nlen = std::strlen(name);
    const char* p = text;
    while (*p != 0) {
        const char* eol = std::strpbrk(p, "\r\n");
        const size_t linelen = eol != nullptr ? static_cast<size_t>(eol - p) : std::strlen(p);
        const auto* colon = static_cast<const char*>(std::memchr(p, ':', linelen));
        if (colon != nullptr) {
            const size_t klen = static_cast<size_t>(colon - p);
            if (klen == nlen && quantap::textOps::asciiIeq(std::string_view(p, klen), std::string_view(name, nlen))) {
                const char* v = colon + 1;
                const char* end = p + linelen;
                while (v < end && (*v == ' ' || *v == '\t')) ++v;
                int n = 0;
                while (v < end && n + 1 < cap) out[n++] = *v++;
                out[n] = 0;
                return 1;
            }
        }
        if (eol == nullptr) break;
        p = eol + 1;
        if (*eol == '\r' && *p == '\n') ++p;
    }
    return 0;
}

inline int parseMSearch(const uint8_t* data, int len, int* mx, char* st, int stCap) {
    if (data == nullptr || len < 8) return 0;
    char first[16] = {};
    int n = 0;
    for (int i = 0; i < len && n < 15 && data[i] != '\r' && data[i] != '\n'; ++i) {
        const char c = static_cast<char>(data[i]);
        first[n++] = (c >= 'a' && c <= 'z') ? static_cast<char>(c - 'a' + 'A') : c;
    }
    if (std::strncmp(first, "M-SEARCH", 8) != 0) return 0;
    std::string text(reinterpret_cast<const char*>(data), static_cast<size_t>(len));
    char man[64] = {};
    if (headerValue(text.c_str(), "man", man, 64) != 0) {
        char* s = man;
        while (*s == '"') ++s;
        size_t L = std::strlen(s);
        while (L > 0 && s[L - 1] == '"') s[--L] = 0;
        for (char* q = s; *q != 0; ++q) {
            if (*q >= 'A' && *q <= 'Z') *q = static_cast<char>(*q - 'A' + 'a');
        }
        if (std::strcmp(s, "ssdp:discover") != 0) return 0;
    }
    if (st != nullptr && stCap > 0) {
        if (headerValue(text.c_str(), "st", st, stCap) == 0) {
            std::snprintf(st, stCap, "ssdp:all");
        }
    }
    char mxraw[32] = {};
    const int has = headerValue(text.c_str(), "mx", mxraw, 32);
    int64_t value = 0;
    bool digits = false;
    if (has != 0) {
        const char* p = mxraw;
        while (*p == ' ' || *p == '\t') ++p;
        if (*p != '-') {
            while (*p >= '0' && *p <= '9') {
                digits = true;
                if (value < quantap::pcm::kInt32Max) {
                    value = std::min<int64_t>(value * 10 + (*p - '0'), quantap::pcm::kInt32Max);
                }
                ++p;
            }
        }
    }
    if (mx != nullptr) {
        *mx = quantap_ssdp_clamp_mx((has != 0 && digits) ? 1 : 0, static_cast<int>(value));
    }
    return 1;
}

inline void notifyAll(
    int32_t fd, const std::vector<SSDPRecord>& records, const char* nts, const char* prefer) {
    if (fd < 0) return;
    for (const auto& r : records) {
        for (const auto& u : usnsFor(r)) sendOnNics(fd, notifyPacket(r, u, nts), prefer);
    }
}

} // namespace quantap::ssdp
