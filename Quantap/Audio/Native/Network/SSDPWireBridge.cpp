#include "SSDPWireBridge.h"
#include "HostDiagPresentationBridge.h"

#include <SystemConfiguration/SystemConfiguration.h>

#include <arpa/inet.h>
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

namespace {

constexpr const char* kSSDPHost = "239.255.255.250";
constexpr uint16_t kSSDPPortHost = 1900;

QuantapSSDPWireSockaddrIn wrapSockaddrIn(const sockaddr_in& in) {
    QuantapSSDPWireSockaddrIn out{};
    out.len = in.sin_len;
    out.family = static_cast<uint8_t>(in.sin_family);
    out.port = in.sin_port;
    out.addr = in.sin_addr.s_addr;
    return out;
}

sockaddr_in unwrapSockaddrIn(QuantapSSDPWireSockaddrIn in) {
    sockaddr_in out{};
    out.sin_len = in.len != 0 ? in.len : sizeof(sockaddr_in);
    out.sin_family = in.family != 0 ? in.family : AF_INET;
    out.sin_port = in.port;
    out.sin_addr.s_addr = in.addr;
    return out;
}

} // namespace

extern "C" QuantapSSDPWireSockaddrIn quantap_ssdp_wire_multicast_sockaddr(void) {
    sockaddr_in addr{};
    addr.sin_len = sizeof(addr);
    addr.sin_family = AF_INET;
    addr.sin_port = htons(kSSDPPortHost);
    inet_pton(AF_INET, kSSDPHost, &addr.sin_addr);
    return wrapSockaddrIn(addr);
}

extern "C" int32_t quantap_ssdp_wire_set_multicast_interface(int32_t fd, uint32_t interface) {
    if (fd < 0) {
        return 0;
    }
    in_addr addr{};
    addr.s_addr = interface;
    return setsockopt(fd, IPPROTO_IP, IP_MULTICAST_IF, &addr, socklen_t(sizeof(addr))) == 0 ? 1 : 0;
}

extern "C" int32_t quantap_ssdp_wire_join_group(int32_t fd, uint32_t interface) {
    if (fd < 0) {
        return 0;
    }
    in_addr group{};
    inet_pton(AF_INET, kSSDPHost, &group);
    ip_mreq mreq{};
    mreq.imr_multiaddr = group;
    mreq.imr_interface.s_addr = interface;
    return setsockopt(fd, IPPROTO_IP, IP_ADD_MEMBERSHIP, &mreq, socklen_t(sizeof(mreq))) == 0 ? 1 : 0;
}

extern "C" int32_t quantap_ssdp_wire_send(
    int32_t fd,
    const uint8_t* bytes,
    int32_t len,
    QuantapSSDPWireSockaddrIn addr) {
    if (fd < 0 || bytes == nullptr || len <= 0) {
        return 0;
    }
    auto dest = unwrapSockaddrIn(addr);
    const ssize_t sent = sendto(
        fd,
        bytes,
        static_cast<size_t>(len),
        0,
        reinterpret_cast<sockaddr*>(&dest),
        socklen_t(sizeof(dest)));
    return sent >= 0 ? 1 : 0;
}

extern "C" int32_t quantap_ssdp_wire_create_bound_udp(uint16_t port_host_order) {
    const int fd = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (fd < 0) {
        return -1;
    }
    if (quantap_ssdp_wire_set_reuse_addr(fd) == 0) {
        close(fd);
        return -1;
    }
    if (port_host_order != 0) {
        int one = 1;
        (void)setsockopt(fd, SOL_SOCKET, SO_REUSEPORT, &one, sizeof(one));
    }
    sockaddr_in addr{};
    addr.sin_len = sizeof(addr);
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port = htons(port_host_order);
    if (bind(fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0) {
        close(fd);
        return -1;
    }
    const int flags = fcntl(fd, F_GETFL, 0);
    if (flags >= 0) {
        fcntl(fd, F_SETFL, flags | O_NONBLOCK);
    }
    return fd;
}

extern "C" int32_t quantap_ssdp_wire_set_reuse_addr(int32_t fd) {
    if (fd < 0) {
        return 0;
    }
    int one = 1;
    return setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one)) == 0 ? 1 : 0;
}

extern "C" int32_t quantap_ssdp_wire_set_multicast_ttl(int32_t fd, int32_t ttl) {
    if (fd < 0 || ttl < 0 || ttl > 255) {
        return 0;
    }
    const unsigned char value = static_cast<unsigned char>(ttl);
    return setsockopt(fd, IPPROTO_IP, IP_MULTICAST_TTL, &value, sizeof(value)) == 0 ? 1 : 0;
}

extern "C" int32_t quantap_ssdp_wire_recvfrom_datagram(
    int32_t fd,
    uint8_t* buf,
    int32_t buf_cap,
    QuantapSSDPWireSockaddrIn* out_from,
    uint32_t* out_from_len) {
    if (fd < 0 || buf == nullptr || buf_cap <= 0) {
        return -1;
    }
    sockaddr_in from{};
    socklen_t fromLen = sizeof(from);
    const ssize_t n = recvfrom(
        fd,
        buf,
        static_cast<size_t>(buf_cap),
        0,
        reinterpret_cast<sockaddr*>(&from),
        &fromLen);
    if (n < 0) {
        if (errno == EAGAIN || errno == EWOULDBLOCK) {
            return 0;
        }
        return -1;
    }
    if (out_from != nullptr) {
        *out_from = wrapSockaddrIn(from);
    }
    if (out_from_len != nullptr) {
        *out_from_len = static_cast<uint32_t>(fromLen);
    }
    return static_cast<int32_t>(n);
}

extern "C" void quantap_ssdp_wire_close_fd(int32_t fd) {
    if (fd >= 0) {
        close(fd);
    }
}

#include "UPnPBridge.h"

#include <ifaddrs.h>
#include <net/if.h>
#include <netdb.h>

#include <cstdio>
#include <string>
#include <unordered_map>

int quantap_lan_multicast_ipv4_interfaces(QuantapLANIPv4* out, int cap) {
    ifaddrs* head = nullptr;
    if (getifaddrs(&head) != 0 || head == nullptr) return 0;
    int count = 0;
    std::unordered_map<std::string, int> seen;
    for (ifaddrs* p = head; p != nullptr; p = p->ifa_next) {
        if (p->ifa_addr == nullptr || p->ifa_addr->sa_family != AF_INET) continue;
        const char* name = p->ifa_name != nullptr ? p->ifa_name : "";
        if (quantap_lan_interface_eligible(name, static_cast<int>(p->ifa_flags)) == 0) {
            continue;
        }
        char host[64] = {};
        const socklen_t slen = p->ifa_addr->sa_len != 0
                                   ? p->ifa_addr->sa_len
                                   : static_cast<socklen_t>(sizeof(sockaddr_in));
        if (getnameinfo(
                p->ifa_addr, slen, host, sizeof(host), nullptr, 0, NI_NUMERICHOST) != 0) {
            continue;
        }
        if (host[0] == 0 || seen[host]++ != 0) continue;
        if (out != nullptr && count < cap) {
            QuantapLANIPv4 row{};
            std::snprintf(row.name, sizeof(row.name), "%s", name);
            std::snprintf(row.ip, sizeof(row.ip), "%s", host);
            const auto* sin = reinterpret_cast<const sockaddr_in*>(p->ifa_addr);
            row.inAddr = sin->sin_addr.s_addr;
            out[count] = row;
        }
        ++count;
        if (out != nullptr && count >= cap) break;
    }
    freeifaddrs(head);
    return count;
}

extern "C" void quantap_lan_ipv4(const char* prefer, char* out, int cap) {
    QuantapLANIPv4 rows[32] = {};
    const int count = quantap_lan_multicast_ipv4_interfaces(rows, 32);
    std::string packed;
    for (int i = 0; i < count; ++i) {
        packed.append(rows[i].name);
        packed.push_back('\0');
        packed.append(rows[i].ip);
        packed.push_back('\0');
    }
    packed.push_back('\0');
    quantap_lan_pick_ipv4(prefer, packed.data(), out, cap);
}

extern "C" int quantap_lan_interface_info(const char* bsd, char* name, char* type, int cap) {
    if (bsd == nullptr || name == nullptr || type == nullptr || cap <= 0) return 0;
    name[0] = '\0';
    type[0] = '\0';
    CFArrayRef all = SCNetworkInterfaceCopyAll();
    if (all == nullptr) return 0;
    int found = 0;
    for (CFIndex i = 0; i < CFArrayGetCount(all) && found == 0; ++i) {
        auto* iface = static_cast<SCNetworkInterfaceRef>(const_cast<void*>(CFArrayGetValueAtIndex(all, i)));
        char bsdName[64] = {};
        CFStringRef bsdRef = SCNetworkInterfaceGetBSDName(iface);
        if (bsdRef == nullptr || CFStringGetCString(bsdRef, bsdName, sizeof bsdName, kCFStringEncodingUTF8) == 0 ||
            std::strcmp(bsdName, bsd) != 0) {
            continue;
        }
        found = 1;
        if (CFStringRef pretty = SCNetworkInterfaceGetLocalizedDisplayName(iface)) {
            CFStringGetCString(pretty, name, cap, kCFStringEncodingUTF8);
        }
        if (CFStringRef kind = SCNetworkInterfaceGetInterfaceType(iface)) {
            CFStringGetCString(kind, type, cap, kCFStringEncodingUTF8);
        }
    }
    CFRelease(all);
    return found;
}
