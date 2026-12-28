#pragma once

#include <stdint.h>

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

/// UDP socket wire for SSDP (239.255.255.250:1900). Host order in API where noted.

typedef struct QuantapSSDPWireSockaddrIn {
    uint8_t len;
    uint8_t family;
    uint16_t port; /* network byte order */
    uint32_t addr; /* network byte order (in_addr.s_addr) */
} QuantapSSDPWireSockaddrIn;

#if defined(__cplusplus) || !defined(__OBJC__)
QuantapSSDPWireSockaddrIn quantap_ssdp_wire_multicast_sockaddr(void);

/// `interface` is IPv4 in network byte order (`in_addr_t`).
int32_t quantap_ssdp_wire_set_multicast_interface(int32_t fd, uint32_t interface);

int32_t quantap_ssdp_wire_join_group(int32_t fd, uint32_t interface);

int32_t quantap_ssdp_wire_send(
    int32_t fd,
    const uint8_t* _Nonnull bytes,
    int32_t len,
    QuantapSSDPWireSockaddrIn addr);

/// Binds UDP to `port_host_order` on `INADDR_ANY`. Returns fd or -1.
int32_t quantap_ssdp_wire_create_bound_udp(uint16_t port_host_order);

int32_t quantap_ssdp_wire_set_reuse_addr(int32_t fd);

int32_t quantap_ssdp_wire_set_multicast_ttl(int32_t fd, int32_t ttl);

/// Receives one datagram (length, 0 on EWOULDBLOCK, or -1 on error).
int32_t quantap_ssdp_wire_recvfrom_datagram(
    int32_t fd,
    uint8_t* _Nonnull buf,
    int32_t buf_cap,
    QuantapSSDPWireSockaddrIn* _Nullable out_from,
    uint32_t* _Nullable out_from_len);

void quantap_ssdp_wire_close_fd(int32_t fd);
#endif

typedef struct QuantapLANIPv4 {
    char name[16];
    char ip[64];
    uint32_t inAddr;
} QuantapLANIPv4;

int quantap_lan_multicast_ipv4_interfaces(QuantapLANIPv4* _Nullable out, int cap);
void quantap_lan_ipv4(const char* _Nullable prefer, char* _Nullable out, int cap);
/// SystemConfiguration display name and interface type for a BSD name; 0 if missing.
int quantap_lan_interface_info(const char* _Nullable bsd, char* _Nullable name, char* _Nullable type, int cap);

typedef void (*QuantapSSDPDatagramFn)(
    const uint8_t* _Nonnull data, int len, const char* _Nonnull source_host, void* _Nullable ctx);

typedef struct QuantapSSDPAdvertiser QuantapSSDPAdvertiser;

QuantapSSDPAdvertiser* _Nonnull quantap_ssdp_advertiser_create(void);
void quantap_ssdp_advertiser_destroy(QuantapSSDPAdvertiser* _Nullable advertiser);
void quantap_ssdp_advertiser_start(
    QuantapSSDPAdvertiser* _Nonnull advertiser, const char* _Nullable prefer_bsd);
void quantap_ssdp_advertiser_refresh(
    QuantapSSDPAdvertiser* _Nonnull advertiser, const char* _Nullable prefer_bsd);
void quantap_ssdp_advertiser_stop(QuantapSSDPAdvertiser* _Nonnull advertiser);
void quantap_ssdp_advertiser_set_on_datagram(
    QuantapSSDPAdvertiser* _Nonnull advertiser,
    QuantapSSDPDatagramFn _Nullable fn,
    void* _Nullable ctx);
#if defined(__cplusplus) || !defined(__OBJC__)
void quantap_ssdp_advertiser_set_record(
    QuantapSSDPAdvertiser* _Nonnull advertiser,
    const char* _Nonnull uuid,
    const char* _Nonnull device_type,
    const char* _Nullable location,
    const char* _Nonnull const* _Nullable services,
    int service_count);
#endif
void quantap_ssdp_advertiser_set_role(
    QuantapSSDPAdvertiser* _Nonnull advertiser,
    int renderer,
    const char* _Nonnull uuid,
    const char* _Nullable location);

typedef void (*QuantapSSDPTextFn)(const char* _Nonnull text, void* _Nullable ctx);
/// A described MediaRenderer: absolute control URL, ConnectionManager URL or "".
typedef void (*QuantapSSDPRendererFn)(
    const char* _Nonnull name,
    const char* _Nonnull location,
    const char* _Nonnull control,
    const char* _Nonnull connection_manager,
    const char* _Nonnull rendering_control,
    const char* _Nonnull udn,
    void* _Nullable ctx);

typedef struct QuantapSSDPBrowser QuantapSSDPBrowser;

QuantapSSDPBrowser* _Nonnull quantap_ssdp_browser_create(void);
void quantap_ssdp_browser_destroy(QuantapSSDPBrowser* _Nullable browser);
void quantap_ssdp_browser_set_on_search(
    QuantapSSDPBrowser* _Nonnull browser, QuantapSSDPTextFn _Nullable fn, void* _Nullable ctx);
/// Fetches each new LOCATION (bounded size/time/count) and reports renderers, filtering `own_uuid`.
void quantap_ssdp_browser_set_on_renderer(
    QuantapSSDPBrowser* _Nonnull browser,
    const char* _Nullable own_uuid,
    QuantapSSDPRendererFn _Nullable fn,
    void* _Nullable ctx);
void quantap_ssdp_browser_set_on_byebye(
    QuantapSSDPBrowser* _Nonnull browser, QuantapSSDPTextFn _Nullable fn, void* _Nullable ctx);
void quantap_ssdp_browser_search(
    QuantapSSDPBrowser* _Nonnull browser, const char* _Nullable prefer_bsd);
void quantap_ssdp_browser_stop(QuantapSSDPBrowser* _Nullable browser);
#if defined(__cplusplus) || !defined(__OBJC__)
int quantap_ssdp_browser_notify_listening(QuantapSSDPBrowser* _Nullable browser);
/// Description UDN, or the SSDP USN UUID when the description omitted UDN.
void quantap_ssdp_copy_udn_or_usn(
    const char* _Nullable udn, const char* _Nullable usn, char* _Nullable out, int cap);
#endif
void quantap_ssdp_browser_ingest(
    QuantapSSDPBrowser* _Nonnull browser,
    const uint8_t* _Nonnull data,
    int len,
    const char* _Nullable source_host);

QUANTAP_C_BRIDGE_END
