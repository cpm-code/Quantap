#include "UPnPDoor.h"
#include "AudioDeadlinePolicy.h"
#include "HTTPFetchDoor.h"
#include "TextOps.hpp"

#include <arpa/inet.h>
#include <net/if.h>
#include <cstdlib>

#include <cctype>
#include <cmath>
#include <cstring>
#include <string_view>

#include "FixedText.hpp"

namespace {

using quantap::textOps::asciiIeq;
using quantap::textOps::asciiIstartsWith;
using quantap::textOps::foldLower;
using quantap::textOps::isAsciiWs;
using quantap::textOps::trim;
using quantap::textOps::trimCopyCStr;

constexpr int kMaxDatagram = 4'096;
constexpr int kMaxDescription = 64 * 1'024;
constexpr int kMaxFetches = 32;
constexpr double kDescriptionResourceSeconds = 8.0;
constexpr int kMxMin = 1;
constexpr int kMxMax = 5;
constexpr int kMaxAge = 1'800;
constexpr double kReplyWindow = 5.0;
constexpr int kReplyPerSource = 4;
constexpr int kReplyTotal = 64;
constexpr double kSOAPDefaultTimeout = 4.0;
constexpr double kSOAPProtocolInfoTimeout = 2.0;

void stripBracketsLower(const char* host, char* out, int outCap) {
    if (out == nullptr || outCap <= 0) return;
    out[0] = '\0';
    if (host == nullptr) return;
    while (*host != '\0' && (*host == '[' || std::isspace(static_cast<unsigned char>(*host)))) {
        ++host;
    }
    int i = 0;
    for (; host[i] != '\0' && host[i] != ']' && i < outCap - 1; ++i) {
        out[i] = static_cast<char>(foldLower(static_cast<unsigned char>(host[i])));
    }
    out[i] = '\0';
}

struct WireRow {
    int code;
    const char* name;
};

constexpr WireRow kSOAPWires[] = {
    {quantapSOAPActionGetProtocolInfo, "GetProtocolInfo"},
    {quantapSOAPActionGetCurrentConnectionIDs, "GetCurrentConnectionIDs"},
    {quantapSOAPActionGetCurrentConnectionInfo, "GetCurrentConnectionInfo"},
    {quantapSOAPActionBrowse, "Browse"},
    {quantapSOAPActionSearch, "Search"},
    {quantapSOAPActionGetSearchCapabilities, "GetSearchCapabilities"},
    {quantapSOAPActionGetSortCapabilities, "GetSortCapabilities"},
    {quantapSOAPActionGetSystemUpdateID, "GetSystemUpdateID"},
    {quantapSOAPActionSetAVTransportURI, "SetAVTransportURI"},
    {quantapSOAPActionPlay, "Play"},
    {quantapSOAPActionPause, "Pause"},
    {quantapSOAPActionStop, "Stop"},
    {quantapSOAPActionGetTransportInfo, "GetTransportInfo"},
    {quantapSOAPActionGetPositionInfo, "GetPositionInfo"},
    {quantapSOAPActionGetDeviceCapabilities, "GetDeviceCapabilities"},
    {quantapSOAPActionGetTransportSettings, "GetTransportSettings"},
    {quantapSOAPActionGetMediaInfo, "GetMediaInfo"},
    {quantapSOAPActionSeek, "Seek"},
    {quantapSOAPActionNext, "Next"},
    {quantapSOAPActionPrevious, "Previous"},
    {quantapSOAPActionSetVolume, "SetVolume"},
    {quantapSOAPActionGetVolume, "GetVolume"},
    {quantapSOAPActionSetMute, "SetMute"},
    {quantapSOAPActionGetMute, "GetMute"},
};

constexpr int kSOAPWireCount = static_cast<int>(sizeof(kSOAPWires) / sizeof(kSOAPWires[0]));

struct ErrorRow {
    int kind;
    int httpCode;
    const char* desc;
};

constexpr ErrorRow kUPnPErrors[] = {
    {quantapUPnPErrorInvalidAction, 401, "Invalid Action"},
    {quantapUPnPErrorInvalidArgs, 402, "Invalid Args"},
    {quantapUPnPErrorActionFailed, 501, "Action Failed"},
    {quantapUPnPErrorTransitionNotAvailable, 701, "Transition not available"},
    {quantapUPnPErrorResourceNotFound, 716, "Resource not found"},
    {quantapUPnPErrorInvalidInstanceID, 718, "Invalid InstanceID"},
};

const ErrorRow* findError(int errorKind) {
    for (const ErrorRow& row : kUPnPErrors) {
        if (row.kind == errorKind) {
            return &row;
        }
    }
    return nullptr;
}

} // namespace

extern "C" {

int quantap_ssdp_max_datagram_bytes(void) { return kMaxDatagram; }
int quantap_ssdp_max_description_bytes(void) { return kMaxDescription; }
int quantap_ssdp_max_description_fetches(void) { return kMaxFetches; }
double quantap_ssdp_description_resource_seconds(void) {
    return kDescriptionResourceSeconds;
}

int quantap_ssdp_datagram_text_ok(int byteCount) {
    return ((byteCount > 0 && byteCount < kMaxDatagram) ? 1 : 0);
}

int quantap_ssdp_description_fits(int64_t declared, int received) {
    if (declared > static_cast<int64_t>(kMaxDescription)) return 0;
    return ((received <= kMaxDescription) ? 1 : 0);
}

int quantap_ssdp_should_fetch_description(int alreadyStarted, int startedCount) {
    if (alreadyStarted != 0) return 0;
    return ((startedCount < kMaxFetches) ? 1 : 0);
}

int quantap_ssdp_description_fetch_keeps_claim(int error, int httpStatus, int bodyLen) {
    if (error != 0) return 0;
    if (httpStatus < 200 || httpStatus >= 300) return 0;
    if (bodyLen <= 0) return 0;
    return 1;
}

int quantap_ssdp_description_keeps_slot(int rendererAccepted) {
    return rendererAccepted != 0 ? 1 : 0;
}

int quantap_dmr_play_state(int pullArmed) {
    return pullArmed != 0 ? quantapDMRStatePlaying : quantapDMRStateStopped;
}

int quantap_ssdp_hosts_match(const char* urlHost, const char* sourceHost) {
    char a[256];
    char b[256];
    stripBracketsLower(urlHost, a, static_cast<int>(sizeof(a)));
    stripBracketsLower(sourceHost, b, static_cast<int>(sizeof(b)));
    if (a[0] == '\0') return 0;
    return ((std::strcmp(a, b) == 0) ? 1 : 0);
}

int quantap_ssdp_mx_min(void) { return kMxMin; }
int quantap_ssdp_mx_max(void) { return kMxMax; }

int quantap_ssdp_clamp_mx(int rawValid, int rawValue) {
    if (rawValid == 0) return kMxMin;
    if (rawValue < kMxMin) return kMxMin;
    if (rawValue > kMxMax) return kMxMax;
    return rawValue;
}

double quantap_ssdp_reply_delay(int mx, double unit) {
    int clamped = mx;
    if (clamped < kMxMin) clamped = kMxMin;
    if (clamped > kMxMax) clamped = kMxMax;
    if (!std::isfinite(unit) || unit < 0.0 || unit >= 1.0) return 0.0;
    return unit * static_cast<double>(clamped);
}

int quantap_ssdp_max_age_seconds(void) { return kMaxAge; }
int quantap_ssdp_alive_interval_seconds(void) { return kMaxAge / 2; }

double quantap_ssdp_reply_window_seconds(void) { return kReplyWindow; }
int quantap_ssdp_reply_per_source(void) { return kReplyPerSource; }

int quantap_ssdp_is_lan_source(uint32_t addr) {
    const uint32_t host = ntohl(addr);
    const uint32_t a = host >> 24;
    const uint32_t b = (host >> 16) & 0xFFu;
    switch (a) {
    case 10:
    case 127:
        return 1;
    case 172:
        return ((b >= 16 && b <= 31) ? 1 : 0);
    case 192:
        return ((b == 168) ? 1 : 0);
    case 169:
        return ((b == 254) ? 1 : 0);
    default:
        return 0;
    }
}

void quantap_ssdp_reply_admit_decide(
    QuantapSSDPReplyAdmit* out,
    uint32_t addr,
    int seenForSource,
    int total,
    double now,
    double windowStart) {
    if (out == nullptr) return;
    out->admit = 0;
    out->nextSeen = seenForSource;
    out->nextTotal = total;
    out->resetWindow = 0;
    if (quantap_ssdp_is_lan_source(addr) == 0) return;
    int seen = seenForSource;
    int tot = total;
    if (!(now - windowStart < kReplyWindow)) {
        out->resetWindow = 1;
        seen = 0;
        tot = 0;
    }
    if (seen >= kReplyPerSource || tot >= kReplyTotal) return;
    out->admit = 1;
    out->nextSeen = seen + 1;
    out->nextTotal = tot + 1;
}

int quantap_ssdp_target_parse(const char* raw, char* otherOut, int otherCap) {
    char trimmed[512];
    trimCopyCStr(raw, trimmed, static_cast<int>(sizeof(trimmed)), isAsciiWs);
    if (std::strcmp(trimmed, "ssdp:all") == 0) {
        if (otherOut != nullptr && otherCap > 0) otherOut[0] = '\0';
        return quantapSSDPTargetAll;
    }
    if (std::strcmp(trimmed, "upnp:rootdevice") == 0) {
        if (otherOut != nullptr && otherCap > 0) otherOut[0] = '\0';
        return quantapSSDPTargetRoot;
    }
    trimCopyCStr(trimmed, otherOut, otherCap, isAsciiWs);
    return quantapSSDPTargetOther;
}

int quantap_ssdp_target_matches(
    int kind, const char* needle, const char* usnST, const char* recordUUID) {
    if (kind == quantapSSDPTargetAll) return 1;
    if (usnST == nullptr) return 0;
    if (kind == quantapSSDPTargetRoot) {
        char buf[64];
        const int parsed = quantap_ssdp_target_parse(usnST, buf, static_cast<int>(sizeof(buf)));
        return ((parsed == quantapSSDPTargetRoot) ? 1 : 0);
    }
    if (needle == nullptr) return 0;
    char uuidToken[320];
    uuidToken[0] = '\0';
    if (recordUUID != nullptr) {
        (void)formatInto(uuidToken, "uuid:{}", recordUUID);
    }
    const std::string_view needleV = needle != nullptr ? std::string_view(needle) : std::string_view{};
    const std::string_view usnV = usnST != nullptr ? std::string_view(usnST) : std::string_view{};
    if (uuidToken[0] != '\0' && asciiIeq(needleV, std::string_view(uuidToken))) {
        return ((asciiIstartsWith(usnV, "uuid:")) ? 1 : 0);
    }
    return ((asciiIeq(needleV, usnV)) ? 1 : 0);
}

double quantap_upnp_soap_default_timeout(void) { return kSOAPDefaultTimeout; }
double quantap_upnp_soap_protocol_info_timeout(void) {
    return kSOAPProtocolInfoTimeout;
}

int quantap_upnp_error_http_status(void) { return 500; }

int quantap_upnp_error_code(int errorKind) {
    if (const ErrorRow* row = findError(errorKind)) {
        return row->httpCode;
    }
    return 0;
}

const char* quantap_upnp_error_description(int errorKind) {
    if (const ErrorRow* row = findError(errorKind)) {
        return row->desc;
    }
    return "";
}

int quantap_upnp_error_for_unknown(int actionIsNone) {
    return actionIsNone != 0 ? quantapUPnPErrorInvalidArgs
                             : quantapUPnPErrorInvalidAction;
}

int quantap_soap_action_parse(const char* raw) {
    char trimmed[128];
    trimCopyCStr(raw, trimmed, static_cast<int>(sizeof(trimmed)), isAsciiWs);
    if (trimmed[0] == '\0') return quantapSOAPActionNone;
    for (int i = 0; i < kSOAPWireCount; ++i) {
        if (std::strcmp(trimmed, kSOAPWires[i].name) == 0) return kSOAPWires[i].code;
    }
    return quantapSOAPActionOther;
}

const char* quantap_soap_action_wire(int code) {
    if (code == quantapSOAPActionNone || code == quantapSOAPActionOther) return nullptr;
    for (int i = 0; i < kSOAPWireCount; ++i) {
        if (kSOAPWires[i].code == code) return kSOAPWires[i].name;
    }
    return nullptr;
}

int quantap_soap_action_is_wire(int code) {
    return ((quantap_soap_action_wire(code) != nullptr) ? 1 : 0);
}

} // extern "C"
