#include "UPnPDoor.h"
#include "TextOps.hpp"

#include <cctype>
#include <cstdlib>
#include <cstring>
#include <net/if.h>
#include <string_view>
#include <unistd.h>

#include "FixedText.hpp"

namespace {

using quantap::textOps::asciiIeq;
using quantap::textOps::foldLower;
using quantap::textOps::isAsciiWs;
using quantap::textOps::trim;
using quantap::textOps::trimCopyCStr;
using quantap::textOps::upper;

bool containsCRLF(const char* s) {
    if (s == nullptr) return false;
    for (const char* p = s; *p; ++p) {
        if (*p == '\r' || *p == '\n') return true;
    }
    return false;
}

bool isLoopbackHost(const char* host) {
    const std::string_view h = host != nullptr ? std::string_view(host) : std::string_view{};
    return asciiIeq(h, "127.0.0.1") || asciiIeq(h, "localhost") || asciiIeq(h, "::1") || asciiIeq(h, "[::1]");
}

std::string_view stripLocalSuffix(std::string_view host) {
    constexpr std::string_view kLocal = ".local";
    if (host.size() > kLocal.size()) {
        const std::string_view tail = host.substr(host.size() - kLocal.size());
        if (asciiIeq(tail, kLocal)) return host.substr(0, host.size() - kLocal.size());
    }
    return host;
}

bool isThisMachineHost(const char* host) {
    if (host == nullptr || host[0] == '\0') return false;
    char local[256];
    if (gethostname(local, sizeof(local)) != 0 || local[0] == '\0') return false;
    local[sizeof(local) - 1] = '\0';
    return asciiIeq(stripLocalSuffix(host), stripLocalSuffix(local));
}

bool encodedHasCRLF(const char* encodedLower) {
    if (encodedLower == nullptr) return false;
    for (const char* p = encodedLower; *p; ++p) {
        if (p[0] == '%' && p[1] && p[2]) {
            const char a = static_cast<char>(foldLower(static_cast<unsigned char>(p[1])));
            const char b = static_cast<char>(foldLower(static_cast<unsigned char>(p[2])));
            if (a == '0' && (b == 'd' || b == 'a')) return true;
        }
    }
    return false;
}

constexpr const char* kExcludedPrefixes[] = {
    "lo", "utun", "ipsec", "ppp", "gif", "stf", "awdl", "llw"};
constexpr int kExcludedPrefixCount =
    static_cast<int>(sizeof(kExcludedPrefixes) / sizeof(kExcludedPrefixes[0]));

bool prefixExcluded(const char* lowerName) {
    if (lowerName == nullptr) return true;
    for (int i = 0; i < kExcludedPrefixCount; ++i) {
        const char* prefix = kExcludedPrefixes[i];
        const char* s = lowerName;
        const char* p = prefix;
        while (*p && *s && *s == *p) {
            ++s;
            ++p;
        }
        if (*p != '\0') continue;
        // Rest is empty or all digits.
        if (*s == '\0') return true;
        bool allDigits = true;
        for (const char* r = s; *r; ++r) {
            if (!std::isdigit(static_cast<unsigned char>(*r))) {
                allDigits = false;
                break;
            }
        }
        if (allDigits) return true;
    }
    return false;
}

struct DMRWireRow {
    int kind;
    const char* wire;
};

constexpr DMRWireRow kDMRTransportWires[] = {
    {quantapDMRStateStopped, "STOPPED"},
    {quantapDMRStatePlaying, "PLAYING"},
    {quantapDMRStatePausedPlayback, "PAUSED_PLAYBACK"},
    {quantapDMRStateTransitioning, "TRANSITIONING"},
    {quantapDMRStateNoMediaPresent, "NO_MEDIA_PRESENT"},
};

const char* soapToken(int stateKind) {
    for (const DMRWireRow& row : kDMRTransportWires) {
        if (row.kind == stateKind) {
            return row.wire;
        }
    }
    return nullptr;
}

struct DLNALabelRow {
    int kind;
    const char* label;
};

constexpr DLNALabelRow kDLNALabels[] = {
    {quantapDLNATransportIdle, "Idle"},
    {quantapDLNATransportSearching, "Searching"},
    {quantapDLNATransportSelected, "Renderer selected"},
    {quantapDLNATransportServerOnly, "HTTP up, no renderer"},
    {quantapDLNATransportSettingURI, "SetAVTransportURI"},
    {quantapDLNATransportPlaying, "Playing"},
    {quantapDLNATransportStopped, "Stopped"},
    {quantapDLNATransportSwitching, "Rebuilding session"},
    {quantapDLNATransportNoControlURL, "No AVTransport URL"},
};

} // namespace

extern "C" {

int quantap_soap_action_is_av_noop(int) {
    return 0;
}

int quantap_soap_action_is_content_directory_query(int code) {
    return ((code == quantapSOAPActionBrowse || code == quantapSOAPActionSearch) ? 1 : 0);
}

int quantap_dmr_instance_id_error(const char* xml, int xmlLen) {
    char value[64];
    const int n = quantap_upnp_xml_element(
        xml, xmlLen, "InstanceID", value, static_cast<int>(sizeof(value)));
    if (n < 0) return quantapDMRArgOk;
    if (n == 0) return quantapDMRArgOk;
    char* end = nullptr;
    const long v = std::strtol(value, &end, 10);
    if (end == value || (end != nullptr && *end != '\0')) {
        return quantapDMRArgInvalidArgs;
    }
    return v == 0 ? quantapDMRArgOk : quantapDMRArgInvalidInstanceID;
}

int quantap_dmr_connection_id_error(const char* xml, int xmlLen) {
    char value[64] = {};
    const int n = quantap_upnp_xml_element(
        xml, xmlLen, "ConnectionID", value, static_cast<int>(sizeof(value)));
    if (n <= 0 || n >= static_cast<int>(sizeof(value))) return quantapDMRArgInvalidArgs;
    char* end = nullptr;
    const long v = std::strtol(value, &end, 10);
    if (end == value || (end != nullptr && *end != '\0')) {
        return quantapDMRArgInvalidArgs;
    }
    return v == 0 ? quantapDMRArgOk : quantapDMRArgInvalidArgs;
}

int quantap_dmr_stream_uri_allows(
    const char* scheme,
    const char* host,
    int portValid,
    int port,
    const char* lanIPv4,
    int streamPort) {
    if (scheme == nullptr || !asciiIeq(std::string_view(scheme), "http")) return 0;
    if (host == nullptr || host[0] == '\0') return 0;
    if (containsCRLF(host)) return 0;
    if (streamPort == 0 || portValid == 0 || port != streamPort) return 0;
    if (isLoopbackHost(host) || isThisMachineHost(host)) return 1;
    if (lanIPv4 == nullptr || lanIPv4[0] == '\0') return 0;
    return ((std::strcmp(host, lanIPv4) == 0) ? 1 : 0);
}

int quantap_dmr_stream_uri_request_path(
    const char* path,
    const char* pathPercentEncodedLower,
    char* out,
    int outCap) {
    if (out == nullptr || outCap <= 0) return 0;
    out[0] = '\0';
    const char* use = (path == nullptr || path[0] == '\0') ? "/stream.wav" : path;
    if (containsCRLF(use)) return 0;
    if (encodedHasCRLF(pathPercentEncodedLower)) return 0;
    const int n = static_cast<int>(std::strlen(use));
    if (n + 1 > outCap) return 0;
    std::memcpy(out, use, static_cast<size_t>(n + 1));
    return 1;
}

int quantap_dmr_stream_uri_endpoint_port(int hasPort, int rawPort, int* outPort) {
    if (outPort == nullptr) return 0;
    if (!hasPort) {
        *outPort = 80;
        return 1;
    }
    if (rawPort <= 0 || rawPort > 65535) return 0;
    *outPort = rawPort;
    return 1;
}

int quantap_lan_interface_eligible(const char* name, int32_t flags) {
    const uint32_t f = static_cast<uint32_t>(flags);
    if ((f & IFF_UP) == 0) return 0;
    if ((f & IFF_LOOPBACK) != 0) return 0;
    if ((f & IFF_MULTICAST) == 0) return 0;
    if ((f & IFF_POINTOPOINT) != 0) return 0;
    if (name == nullptr || name[0] == '\0') return 0;
    char lower[128];
    const int n = static_cast<int>(std::strlen(name));
    if (n >= static_cast<int>(sizeof(lower))) return 0;
    for (int i = 0; i < n; ++i) {
        lower[i] = static_cast<char>(foldLower(static_cast<unsigned char>(name[i])));
    }
    lower[n] = '\0';
    return ((!prefixExcluded(lower)) ? 1 : 0);
}

int quantap_dmr_transport_state_parse(const char* raw) {
    char trimmed[128];
    trimCopyCStr(raw, trimmed, static_cast<int>(sizeof(trimmed)), isAsciiWs);
    if (trimmed[0] == '\0') return quantapDMRStateStopped;
    const std::string canon = upper(std::string_view(trimmed));
    for (const DMRWireRow& row : kDMRTransportWires) {
        if (canon == row.wire) {
            return row.kind;
        }
    }
    return quantapDMRStateOther;
}

int quantap_dmr_transport_state_is_playing(int stateKind) {
    return ((stateKind == quantapDMRStatePlaying) ? 1 : 0);
}

int quantap_dmr_transport_state_is_idle_stopped(int stateKind, const char* otherRaw) {
    if (stateKind == quantapDMRStateStopped || stateKind == quantapDMRStateNoMediaPresent) {
        return 1;
    }
    if (stateKind != quantapDMRStateOther) return 0;
    char trimmed[128];
    trimCopyCStr(otherRaw, trimmed, static_cast<int>(sizeof(trimmed)), isAsciiWs);
    return ((trimmed[0] == '\0') ? 1 : 0);
}

int quantap_dmr_http_in_is_playing(double rxBytesPerSecond, int stateKind) {
    return ((rxBytesPerSecond > 500.0 || stateKind == quantapDMRStatePlaying) ? 1 : 0);
}

int quantap_dmr_transport_state_soap(
    int stateKind, const char* otherRaw, char* out, int cap) {
    if (const char* token = soapToken(stateKind)) {
        return copyCStrOrFail(out, cap, token);
    }
    return copyCStrOrFail(out, cap, otherRaw);
}

int quantap_dmr_transport_state_soap_wire(
    int stateKind, const char* otherRaw, char* out, int cap) {
    if (stateKind == quantapDMRStateOther) {
        return copyCStrOrFail(out, cap, "STOPPED");
    }
    return quantap_dmr_transport_state_soap(stateKind, otherRaw, out, cap);
}

int quantap_dmr_transport_chrome_soap_row(
    int stateKind, const char* otherRaw, char* out, int cap) {
    char soap[128];
    quantap_dmr_transport_state_soap(stateKind, otherRaw, soap, static_cast<int>(sizeof(soap)));
    char trimmed[128];
    trimCopyCStr(soap, trimmed, static_cast<int>(sizeof(trimmed)), isAsciiWs);
    if (trimmed[0] == '\0') {
        return copyCStrOrFail(out, cap, "\xE2\x80\x94");
    }
    return copyCStrOrFail(out, cap, soap);
}

int quantap_dmr_http_in_status(
    double rxBytesPerSecond,
    int clientCount,
    int stateKind,
    const char* otherRaw,
    char* soapOut,
    int soapCap) {
    if (soapOut != nullptr && soapCap > 0) soapOut[0] = '\0';
    if (quantap_dmr_http_in_is_playing(rxBytesPerSecond, stateKind) != 0) {
        return quantapDMRHTTPInPlaying;
    }
    if (clientCount > 0) return quantapDMRHTTPInWaitingPCM;
    if (quantap_dmr_transport_state_is_idle_stopped(stateKind, otherRaw) != 0) {
        return quantapDMRHTTPInIdle;
    }
    quantap_dmr_transport_state_soap(stateKind, otherRaw, soapOut, soapCap);
    return quantapDMRHTTPInFallback;
}

int quantap_dlna_transport_status_label(
    int statusKind, const char* failedMessage, char* out, int cap) {
    if (statusKind == quantapDLNATransportFailed) {
        char trimmed[256];
        trimCopyCStr(failedMessage, trimmed, static_cast<int>(sizeof(trimmed)), isAsciiWs);
        if (trimmed[0] == '\0') {
            return copyCStrOrFail(out, cap, "Play failed");
        }
        return copyCStrOrFail(out, cap, trimmed);
    }
    for (const DLNALabelRow& row : kDLNALabels) {
        if (row.kind == statusKind) {
            return copyCStrOrFail(out, cap, row.label);
        }
    }
    return copyCStrOrFail(out, cap, "");
}

} // extern "C"
