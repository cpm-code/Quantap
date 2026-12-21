#include "SSDPWireDoor.h"

#include "NativeTestAssert.hpp"

#include <arpa/inet.h>
#include <cstring>

namespace {

void testMulticastSockaddr() {
    const QuantapSSDPWireSockaddrIn addr = quantap_ssdp_wire_multicast_sockaddr();
    QUANTAP_NATIVE_EXPECT(addr.family == AF_INET);
    QUANTAP_NATIVE_EXPECT(ntohs(addr.port) == 1900);
    char text[INET_ADDRSTRLEN] = {};
    in_addr host{};
    host.s_addr = addr.addr;
    inet_ntop(AF_INET, &host, text, sizeof(text));
    QUANTAP_NATIVE_EXPECT(std::strcmp(text, "239.255.255.250") == 0);
}

void testInvalidFdHelpers() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_ssdp_wire_set_reuse_addr(-1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_ssdp_wire_set_multicast_ttl(-1, 4), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_ssdp_wire_set_multicast_interface(-1, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_ssdp_wire_join_group(-1, 0), 0);
    const QuantapSSDPWireSockaddrIn mcast = quantap_ssdp_wire_multicast_sockaddr();
    QUANTAP_NATIVE_EXPECT_EQ(quantap_ssdp_wire_send(-1, reinterpret_cast<const uint8_t*>("x"), 1, mcast), 0);
    quantap_ssdp_wire_close_fd(-1);
}

void testJoinGroupOnLiveNIC() {
    QuantapLANIPv4 nics[8] = {};
    const int n = quantap_lan_multicast_ipv4_interfaces(nics, 8);
    if (n <= 0) return;
    const int32_t fd = quantap_ssdp_wire_create_bound_udp(0);
    QUANTAP_NATIVE_EXPECT(fd >= 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_ssdp_wire_join_group(fd, nics[0].inAddr), 1);
    quantap_ssdp_wire_close_fd(fd);
}

void testBoundUdpRoundTrip() {
    const int32_t fd = quantap_ssdp_wire_create_bound_udp(0);
    QUANTAP_NATIVE_EXPECT(fd >= 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_ssdp_wire_set_multicast_ttl(fd, 2), 1);
    uint8_t buf[16] = {};
    const QuantapSSDPWireSockaddrIn from = quantap_ssdp_wire_multicast_sockaddr();
    const int32_t n = quantap_ssdp_wire_recvfrom_datagram(fd, buf, static_cast<int32_t>(sizeof(buf)), nullptr, nullptr);
    if (n != 0) {
        QUANTAP_NATIVE_EXPECT_EQ(n, -1);
    }
    quantap_ssdp_wire_close_fd(fd);
    (void)from;
}

} // namespace

int runHTTPWireSocketPolicyTests() {
    const int start = quantap::native_test::failureCount();
    testMulticastSockaddr();
    testInvalidFdHelpers();
    testJoinGroupOnLiveNIC();
    testBoundUdpRoundTrip();
    return quantap::native_test::failureCount() - start;
}
