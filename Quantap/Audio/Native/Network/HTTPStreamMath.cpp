#include "HTTPStreamMath.h"
#include "HTTPStreamPump.h"
#include "QuantapPCMWord.hpp"
#include "QuantapWAVHeader.hpp"
#include "GridHuntListen.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include "FixedText.hpp"
#include "HTTPStreamPresentationBridge.h"
#include "PresentationTable.hpp"
#include "TextOps.hpp"
#include <array>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <span>
#include <string>
#include <string_view>

namespace {

constexpr uint32_t kFiniteDataSize = 0x7FFF'FFF0u;
constexpr uint32_t kUnknownSize = 0xFFFF'FFFFu;
constexpr uint32_t kRiffHeaderOverhead = 36u;

using quantap::pcm::kFourCCData;
using quantap::pcm::kFourCCFmt;
using quantap::pcm::kFourCCRiff;
using quantap::pcm::kFourCCWave;

constexpr double kMinLiveSeconds = 0.05;
constexpr double kPollDelay = 0.008;
constexpr double kIdleDryDelay = 0.08;
constexpr double kDryThreshold = 0.4;
constexpr double kLoopbackLeadSlack = 0.05;
constexpr double kLiveMargin = 0.005;
constexpr double kBufferMargin = 0.002;
constexpr int kLANFrameChunk = 4096;
constexpr int kLoopbackFrameChunk = 1024;

int clampPositive(int value, int floor) {
    return std::max(value, floor);
}

int writeWAVHeader(
    uint8_t* out,
    int outCap,
    int channels,
    int framesPerSecond,
    int bytesPerFrame,
    int bitDepth,
    int unknownLength,
    uint16_t formatTag) {
    if (out == nullptr || outCap < quantapWAVHeaderBytes) {
        return 0;
    }
    return quantap::wav::storePCMHeader(
        out,
        outCap,
        channels,
        framesPerSecond,
        bytesPerFrame,
        bitDepth,
        quantap_wav_data_size(unknownLength),
        quantap_wav_riff_size(unknownLength),
        formatTag);
}

std::string loweredContentTypeLine(const char* head) {
    if (head == nullptr) return {};
    const std::string lower = quantap::textOps::lower(head);
    const size_t ct = lower.find("content-type:");
    if (ct == std::string::npos) return {};
    const size_t lineEnd = lower.find('\n', ct);
    return lower.substr(ct, lineEnd == std::string::npos ? std::string::npos : lineEnd - ct);
}

} // namespace

uint32_t quantap_wav_finite_data_size(void) {
    return kFiniteDataSize;
}

uint32_t quantap_wav_data_size(int unknownLength) {
    return unknownLength ? kUnknownSize : kFiniteDataSize;
}

uint32_t quantap_wav_riff_size(int unknownLength) {
    if (unknownLength) {
        return kUnknownSize;
    }
    return kRiffHeaderOverhead + kFiniteDataSize;
}

int64_t quantap_http_stream_advance_bytes_sent(int64_t currentSent, int32_t chunkBytes) {
    const int64_t base = currentSent > 0 ? currentSent : 0;
    const int64_t delta = chunkBytes > 0 ? static_cast<int64_t>(chunkBytes) : 0;
    if (base > INT64_MAX - delta) return INT64_MAX;
    return base + delta;
}

int quantap_wav_header_write(
    uint8_t* out,
    int outCap,
    int channels,
    int framesPerSecond,
    int bytesPerFrame,
    int bitDepth,
    int unknownLength) {
    return writeWAVHeader(
        out, outCap, channels, framesPerSecond, bytesPerFrame, bitDepth, unknownLength, quantap::wav::kPCMFormat);
}

int quantap_wav_header_write_ieee_float(
    uint8_t* out,
    int outCap,
    int channels,
    int framesPerSecond,
    int bytesPerFrame,
    int bitDepth,
    int unknownLength) {
    return writeWAVHeader(
        out,
        outCap,
        channels,
        framesPerSecond,
        bytesPerFrame,
        bitDepth,
        unknownLength,
        quantap::wav::kIEEEFloatFormat);
}

double quantap_http_pace_loopback_lead_seconds(void) { return 0.16; }
double quantap_http_pace_lan_lead_seconds(void) { return 2.0; }

int64_t quantap_http_pace_allowed_bytes(
    double elapsed,
    double bytesPerSecond,
    int64_t alreadySent,
    double leadSeconds) {
    const double rate = std::isfinite(bytesPerSecond)
                            ? std::max(bytesPerSecond, 1.0)
                            : 1.0;
    const double elapsedSafe = std::isfinite(elapsed) ? std::max(0.0, elapsed) : 0.0;
    const double leadSafe = std::isfinite(leadSeconds) ? std::max(0.0, leadSeconds) : 0.0;
    const double product = rate * (elapsedSafe + leadSafe);
    if (!std::isfinite(product)) {
        return 0;
    }
    const double floored = std::floor(product);
    if (floored <= 0.0 || floored >= static_cast<double>(INT64_MAX)) {
        return 0;
    }
    const int64_t allowed = static_cast<int64_t>(floored);
    const int64_t sent = alreadySent > 0 ? alreadySent : 0;
    if (allowed < sent) {
        return 0;
    }
    return allowed - sent;
}

int quantap_wav_consume_header(
    const uint8_t* bytes,
    int count,
    int* consumedBytes,
    int* outHasFmt,
    int* outChannels,
    uint32_t* outRate,
    int* outDepth) {
    if (consumedBytes) *consumedBytes = 0;
    if (outHasFmt) *outHasFmt = 0;
    if (outChannels) *outChannels = 0;
    if (outRate) *outRate = 0;
    if (outDepth) *outDepth = 0;
    if (!bytes || count < 12) {
        return 0;
    }
    if (quantap::pcm::loadU32(bytes) != kFourCCRiff || quantap::pcm::loadU32(bytes + 8) != kFourCCWave) {
        return 1;
    }
    int64_t cursor = 12;
    while (cursor + 8 <= count) {
        const uint32_t id = quantap::pcm::loadU32(bytes + cursor);
        const int64_t size = static_cast<int64_t>(quantap::pcm::loadU32(bytes + cursor + 4));
        cursor += 8;
        if (id == kFourCCFmt) {
            if (cursor + 16 > count) {
                return 0;
            }
            if (outChannels) *outChannels = static_cast<int>(quantap::pcm::loadU16(bytes + cursor + 2));
            if (outRate) *outRate = quantap::pcm::loadU32(bytes + cursor + 4);
            if (outDepth) *outDepth = static_cast<int>(quantap::pcm::loadU16(bytes + cursor + 14));
            if (outHasFmt) *outHasFmt = 1;
        } else if (id == kFourCCData) {
            if (consumedBytes) *consumedBytes = static_cast<int>(cursor);
            return 1;
        } else if (cursor + size > count) {
            return 0;
        }
        cursor += size;
        if ((size & 1) != 0) {
            cursor += 1;
        }
    }
    return 0;
}

double quantap_http_pump_min_live_seconds(void) { return kMinLiveSeconds; }
double quantap_http_pump_poll_delay_seconds(void) { return kPollDelay; }

double quantap_http_pump_idle_delay_seconds(double drySeconds) {
    const double dry = std::isfinite(drySeconds) ? drySeconds : 0.0;
    return dry > kDryThreshold ? kIdleDryDelay : kPollDelay;
}

void quantap_http_pump_decide(
    QuantapHTTPPumpDecision* out,
    double elapsedSeconds,
    int bytesPerFrame,
    int framesPerSecond,
    int64_t alreadySentBytes,
    double prerollSeconds,
    double bufferedSeconds,
    double liveTargetSeconds) {
    if (out == nullptr) return;
    out->phase = quantapHTTPPumpPhaseWait;
    out->delaySeconds = kPollDelay;
    out->wantBytes = 0;
    const int bpf = clampPositive(bytesPerFrame, 1);
    const int fps = clampPositive(framesPerSecond, 1);
    const double realtime = static_cast<double>(fps) * static_cast<double>(bpf);
    const double elapsed = std::isfinite(elapsedSeconds) ? std::max(0.0, elapsedSeconds) : 0.0;
    const double preroll = std::isfinite(prerollSeconds) ? prerollSeconds : 0.0;
    const int64_t room = quantap_http_pace_allowed_bytes(elapsed, realtime, alreadySentBytes, preroll);
    if (room < bpf) return;
    if (quantap_audio_hunt_egress_gated() != 0) {
        out->phase = quantapHTTPPumpPhaseDropWait;
        return;
    }
    const double loopLead = quantap_http_pace_loopback_lead_seconds();
    const double buffered = std::isfinite(bufferedSeconds) ? bufferedSeconds : 0.0;
    const double liveTarget = std::isfinite(liveTargetSeconds) ? liveTargetSeconds : 0.0;
    if (preroll <= loopLead + kLoopbackLeadSlack && liveTarget > kMinLiveSeconds + kLiveMargin &&
        buffered + kBufferMargin < liveTarget) {
        return;
    }
    const int frames = preroll > loopLead + kLoopbackLeadSlack ? kLANFrameChunk : kLoopbackFrameChunk;
    const int64_t chunk = static_cast<int64_t>(bpf) * static_cast<int64_t>(frames);
    const int64_t want = std::min(chunk, room);
    if (want <= 0) return;
    out->wantBytes = want > static_cast<int64_t>(quantap::pcm::kInt32Max) ? quantap::pcm::kInt32Max : static_cast<int>(want);
    out->phase = quantapHTTPPumpPhaseRead;
    out->delaySeconds = 0.0;
}

int quantap_http_pump_scratch_arm_bytes(int bytesPerFrame) {
    const int64_t bpf = clampPositive(bytesPerFrame, 1);
    const int64_t width = bpf > 32 ? bpf : 32;
    const int64_t prod = static_cast<int64_t>(kLANFrameChunk) * width;
    return prod > quantap::pcm::kInt32Max ? quantap::pcm::kInt32Max : static_cast<int>(prod);
}
int quantap_http_pump_scratch_cap(int currentCount, int want) {
    return want <= 0 || currentCount >= want ? currentCount : want;
}
int quantap_http_pump_scratch_send_bytes(int scratchCount, int copied) {
    return copied < 0 || copied >= scratchCount ? scratchCount : copied;
}

double quantap_http_pump_loopback_lead_slack_seconds(void) { return kLoopbackLeadSlack; }

int quantap_http_pump_stream_needs_rearm(
    int hasLiveConnection,
    double sinceBudgetSeconds,
    double sinceLastChunkSeconds,
    double sinceLastPumpSeconds,
    int pcmWaiting) {
    if (hasLiveConnection == 0) return 1;
    const double budget = std::isfinite(sinceBudgetSeconds) ? sinceBudgetSeconds : 0.0;
    if (budget < 1.0) return 0;
    const double sinceChunk = std::isfinite(sinceLastChunkSeconds) ? sinceLastChunkSeconds : 0.0;
    if (sinceChunk < 0.55) return 0;
    const double sincePump = std::isfinite(sinceLastPumpSeconds) ? sinceLastPumpSeconds : 0.0;
    if (sincePump >= 0.45) return 1;
    return pcmWaiting != 0 ? 1 : 0;
}

int quantap_http_pcm_frame_carry_write(
    const uint8_t* data,
    int dataLen,
    int bytesPerFrame,
    uint8_t* carry,
    int* carryLen,
    int carryCap,
    QuantapPCMFrameCarryWriteFn writeFn,
    void* ctx) {
    if (carry == nullptr || carryLen == nullptr || writeFn == nullptr) return -1;
    const int bpf = std::max(bytesPerFrame, 1);
    int cLen = *carryLen < 0 ? 0 : *carryLen;
    if (cLen > carryCap) return -1;
    int written = 0;
    if (cLen >= bpf) {
        const int whole = (cLen / bpf) * bpf;
        if (whole > 0) {
            writeFn(ctx, carry, whole);
            written += whole;
        }
        if (whole < cLen) {
            const int rem = cLen - whole;
            if (rem > carryCap) return -1;
            std::memmove(carry, carry + whole, static_cast<size_t>(rem));
            cLen = rem;
        } else {
            cLen = 0;
        }
    }
    const int dLen = data == nullptr ? 0 : std::max(dataLen, 0);
    int offset = 0;
    if (cLen > 0) {
        if (dLen <= 0) {
            *carryLen = cLen;
            return written;
        }
        const int take = std::min(bpf - cLen, dLen);
        if (cLen + take > carryCap) return -1;
        if (take > 0 && data != nullptr) {
            std::memcpy(carry + cLen, data + offset, static_cast<size_t>(take));
        }
        cLen += take;
        offset = take;
        if (cLen != bpf) {
            *carryLen = cLen;
            return written;
        }
        writeFn(ctx, carry, bpf);
        written += bpf;
        cLen = 0;
    }
    const int rest = dLen - offset;
    const int aligned = (rest / bpf) * bpf;
    if (aligned > 0 && data != nullptr) {
        writeFn(ctx, data + offset, aligned);
        written += aligned;
    }
    if (aligned < rest && data != nullptr) {
        const int tail = rest - aligned;
        if (tail > carryCap) return -1;
        std::memcpy(carry, data + offset + aligned, static_cast<size_t>(tail));
        cLen = tail;
    }
    *carryLen = cLen;
    return written;
}

namespace {

struct HTTPMethodRow {
    int32_t code{};
    const char* persist{};
};

constexpr auto kRearmLine = std::to_array<HTTPMethodRow>({
    {quantapHTTPRearmReasonIdleOutput, "HTTP GET re-armed (HTTP\u2192 was idle)"},
    {quantapHTTPRearmReasonAbortedReclock, "HTTP GET re-armed after aborted reclock"},
});

constexpr auto kMethodToken = std::to_array<HTTPMethodRow>({
    {quantapHTTPMethodGet, "GET"},
    {quantapHTTPMethodHead, "HEAD"},
    {quantapHTTPMethodPost, "POST"},
});

void trimUpper(char* dst, int cap, const char* src) {
    if (dst == nullptr || cap <= 0) return;
    dst[0] = '\0';
    if (src == nullptr) return;
    const std::string_view t = quantap::textOps::trim(std::string_view(src), quantap::textOps::isAsciiWs);
    int i = 0;
    for (unsigned char c : t) {
        if (i + 1 >= cap) break;
        dst[i++] = static_cast<char>(std::toupper(c));
    }
    dst[i] = '\0';
}

bool endsWith(const char* path, const char* suffix) {
    return std::string_view(path).ends_with(std::string_view(suffix));
}

bool contains(const char* path, const char* needle) {
    return needle[0] != '\0' && std::strstr(path, needle) != nullptr;
}

} // namespace

extern "C" {

void quantap_http_rearm_reason_success_line(int32_t code, char* out, int cap) {
    const char* line = "";
    if (const HTTPMethodRow* row = presentationFindByCode(std::span{kRearmLine}, code)) line = row->persist;
    copyCStrSigned(out, cap, line);
}

void quantap_http_method_make(int32_t kind, const char* other, QuantapHTTPMethod* out) {
    if (out == nullptr) return;
    presentationClear(out);
    out->kind = kind;
    presentationCopy(out->otherBuf, sizeof out->otherBuf, other);
}

void quantap_http_method_parse(const char* raw, QuantapHTTPMethod* out) {
    if (out == nullptr) return;
    presentationClear(out);
    char token[48];
    trimUpper(token, int(sizeof(token)), raw);
    if (const int32_t code = presentationParse(token, std::span{kMethodToken}); code >= 0) {
        out->kind = code;
        return;
    }
    out->kind = quantapHTTPMethodOther;
    if (token[0] == '\0' && raw != nullptr) {
        presentationCopy(out->otherBuf, sizeof out->otherBuf, raw);
        return;
    }
    presentationCopy(out->otherBuf, sizeof out->otherBuf, token);
}

void quantap_http_method_token_presentation(QuantapHTTPMethod method, char* out, int cap) {
    quantap_http_method_token(method.kind, method.otherBuf, out, cap);
}

void quantap_http_method_token(int32_t kind, const char* other, char* out, int cap) {
    const char* token = other;
    if (const HTTPMethodRow* row = presentationFindByCode(std::span{kMethodToken}, kind)) token = row->persist;
    copyCStrSigned(out, cap, token);
}

int32_t quantap_http_method_is_safe_read(int32_t kind) {
    return (kind == quantapHTTPMethodGet || kind == quantapHTTPMethodHead) ? 1 : 0;
}

int32_t quantap_http_status_code_parse(const char* head) {
    if (head == nullptr) return int32_t(-1);
    const char* p = head;
    const char* end = p;
    while (*end != '\0' && *end != '\n' && *end != '\r') ++end;
    int seen = 0;
    while (p < end) {
        while (p < end && std::isspace(static_cast<unsigned char>(*p))) ++p;
        if (p >= end) break;
        const char* tok = p;
        while (p < end && !std::isspace(static_cast<unsigned char>(*p))) ++p;
        ++seen;
        if (seen > 2) break;
        if (p - tok == 3 && std::isdigit(static_cast<unsigned char>(tok[0])) && std::isdigit(static_cast<unsigned char>(tok[1])) && std::isdigit(static_cast<unsigned char>(tok[2]))) {
            const int code = (tok[0] - '0') * 100 + (tok[1] - '0') * 10 + (tok[2] - '0');
            if (code >= 100 && code <= 599) return int32_t(code);
        }
    }
    return int32_t(-1);
}

int32_t quantap_upnp_http_route_parse(const char* path) {
    if (path == nullptr) return quantapUPnPHTTPRouteOther;
    const std::string folded = quantap::textOps::lower(path);
    const char* lower = folded.c_str();
    if (endsWith(lower, "stream.wav") || endsWith(lower, "stream.lpcm") || endsWith(lower, "/stream")) {
        return quantapUPnPHTTPRouteStream;
    }
    if (std::strcmp(lower, "/") == 0 || endsWith(lower, "description.xml")) {
        return quantapUPnPHTTPRouteDescription;
    }
    if (contains(lower, "contentdirectory.xml")) return quantapUPnPHTTPRouteContentDirectorySCPD;
    if (contains(lower, "connectionmanager.xml")) return quantapUPnPHTTPRouteConnectionManagerSCPD;
    if (contains(lower, "avtransport.xml")) return quantapUPnPHTTPRouteAVTransportSCPD;
    if (contains(lower, "renderingcontrol.xml")) return quantapUPnPHTTPRouteRenderingControlSCPD;
    if (contains(lower, "contentdirectory")) return quantapUPnPHTTPRouteContentDirectoryControl;
    if (contains(lower, "connectionmanager")) return quantapUPnPHTTPRouteConnectionManagerControl;
    if (contains(lower, "avtransport")) return quantapUPnPHTTPRouteAVTransportControl;
    if (contains(lower, "renderingcontrol")) return quantapUPnPHTTPRouteRenderingControlControl;
    return quantapUPnPHTTPRouteOther;
}

int32_t quantap_upnp_http_route_is_content_directory_soap(int32_t code) {
    return code == quantapUPnPHTTPRouteContentDirectoryControl ? 1 : 0;
}

int32_t quantap_upnp_http_post_service(int32_t route) {
    if (quantap_upnp_http_route_is_content_directory_soap(route) != 0) {
        return quantapUPnPHTTPRouteContentDirectoryControl;
    }
    if (route == quantapUPnPHTTPRouteConnectionManagerControl) {
        return quantapUPnPHTTPRouteConnectionManagerControl;
    }
    return quantapUPnPHTTPRouteOther;
}

int quantap_upnp_connection_info_soap(int directionInput, char* out, int cap) {
    if (out == nullptr || cap <= 0) return -1;
    const char* direction = directionInput != 0 ? "Input" : "Output";
    const int n = std::snprintf(
        out,
        static_cast<size_t>(cap),
        "<RcsID>0</RcsID><AVTransportID>0</AVTransportID><ProtocolInfo></ProtocolInfo>"
        "<PeerConnectionManager></PeerConnectionManager><PeerConnectionID>-1</PeerConnectionID>"
        "<Direction>%s</Direction><Status>OK</Status>",
        direction);
    if (n < 0 || n >= cap) {
        out[0] = 0;
        return -1;
    }
    return n;
}

int32_t quantap_http_header_fields_should_write(int32_t duplicates, int32_t alreadyHasKey) {
    if (duplicates == quantapHTTPHeaderKeepFirst && alreadyHasKey != 0) return 0;
    return 1;
}

int quantap_http_lpcm_content_type_parse(
    const char* head, int* outBps, double* outRate, int* outChannels) {
    if (outBps != nullptr) *outBps = 0;
    if (outRate != nullptr) *outRate = 0;
    if (outChannels != nullptr) *outChannels = 0;
    if (head == nullptr) return 0;
    const std::string line = loweredContentTypeLine(head);
    if (line.empty()) return 0;
    int bps = 0;
    if (line.find("audio/l16") != std::string::npos)
        bps = 2;
    else if (line.find("audio/l24") != std::string::npos)
        bps = 3;
    else if (line.find("audio/l32") != std::string::npos)
        bps = 4;
    if (bps == 0) return 0;
    if (outBps != nullptr) *outBps = bps;
    const auto tokenAt = [&line](const char* key) -> size_t {
        size_t at = 0;
        const size_t keyLen = std::strlen(key);
        while ((at = line.find(key, at)) != std::string::npos) {
            if (at == 0) return at;
            const char prev = line[at - 1];
            if (prev == ';' || prev == ' ' || prev == ':' || prev == ',') return at;
            at += keyLen;
        }
        return std::string::npos;
    };
    const size_t rateAt = tokenAt("rate=");
    if (rateAt != std::string::npos && outRate != nullptr) {
        *outRate = std::strtod(line.c_str() + rateAt + 5, nullptr);
    }
    const size_t chAt = tokenAt("channels=");
    if (chAt != std::string::npos && outChannels != nullptr) {
        *outChannels = static_cast<int>(std::strtol(line.c_str() + chAt + 9, nullptr, 10));
    }
    return bps;
}

int quantap_http_pull_content_type_allows_audio(const char* head) {
    if (head == nullptr) return 1;
    const std::string line = loweredContentTypeLine(head);
    if (line.empty()) return 1;
    return line.find("audio/") != std::string::npos ? 1 : 0;
}

} // extern "C"
