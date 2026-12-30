#include "HostTablePresentationBridge.h"

#include "FixedText.hpp"
#include "AudioDeadlinePolicy.h"
#include "PresentationTable.hpp"
#include "QuantapPCMWord.hpp"
#include "TextOps.hpp"

#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ranges>
#include <span>
#include <string_view>

using quantap::textOps::isAsciiWs;
using quantap::textOps::trim;

namespace {

constexpr std::string_view kChooseTag = "choose";
constexpr std::string_view kApplePrefix = "com.apple.";
constexpr std::string_view kMusicName = "Music";

struct LabelRow {
    int32_t code{};
    const char* persist{};
    const char* menu{};
    void paint(char* persistDst, int persistCap, char* menuDst, int menuCap) const {
        if (persistCap > 0) presentationCopy(persistDst, static_cast<std::size_t>(persistCap), persist);
        if (menuCap > 0) presentationCopy(menuDst, static_cast<std::size_t>(menuCap), menu);
    }
    void persistInto(char* dst, int cap) const {
        if (cap > 0) presentationCopy(dst, static_cast<std::size_t>(cap), persist);
    }
};

struct FlagRow {
    int32_t code{};
    int32_t flag{};
};

struct PlayerKindRow {
    int32_t code{};
    int32_t playing{};
    int32_t recognized{};
};

struct PlayerStateRow {
    std::string_view needle;
    bool contains;
    int32_t kind{};
    bool matches(std::string_view folded) const {
        return contains ? folded.find(needle) != std::string_view::npos : folded == needle;
    }
};

constexpr auto kCaptureKind = std::to_array<LabelRow>({
    {quantapCaptureKindProcessTap, "processTap", "Apple Music only"},
    {quantapCaptureKindLoopback, "loopback", "All Mac audio (loopback)"},
});
constexpr auto kAppleMusicBundle = std::to_array<LabelRow>({
    {0, "com.apple.Music", nullptr},
    {1, "com.apple.Music.Mac", nullptr},
    {2, "com.apple.iTunes", nullptr},
});
constexpr auto kBannerUrgent = std::to_array<FlagRow>({
    {quantapBitExactMusicBannerDoNotStart, 0},
    {quantapBitExactMusicBannerPauseBeforePlay, 1},
    {quantapBitExactMusicBannerPauseBeforeStop, 1},
    {quantapBitExactMusicBannerStartIngestFirst, 1},
});
constexpr auto kPlayerKind = std::to_array<PlayerKindRow>({
    {quantapMusicPlayerStatePlaying, 1, 1},
    {quantapMusicPlayerStatePaused, 0, 1},
    {quantapMusicPlayerStateStopped, 0, 1},
    {quantapMusicPlayerStateFastForwarding, 1, 1},
    {quantapMusicPlayerStateRewinding, 1, 1},
    {quantapMusicPlayerStateBoolTrue, 1, 0},
    {quantapMusicPlayerStateBoolFalse, 0, 0},
    {quantapMusicPlayerStateOther, 0, 0},
});
constexpr auto kPlayerState = std::to_array<PlayerStateRow>({
    {"pause", true, quantapMusicPlayerStatePaused},
    {"stop", true, quantapMusicPlayerStateStopped},
    {"true", false, quantapMusicPlayerStateBoolTrue},
    {"yes", false, quantapMusicPlayerStateBoolTrue},
    {"1", false, quantapMusicPlayerStateBoolTrue},
    {"false", false, quantapMusicPlayerStateBoolFalse},
    {"no", false, quantapMusicPlayerStateBoolFalse},
    {"0", false, quantapMusicPlayerStateBoolFalse},
    {"playing", false, quantapMusicPlayerStatePlaying},
    {"play", false, quantapMusicPlayerStatePlaying},
    {"playing", true, quantapMusicPlayerStatePlaying},
    {"fast", true, quantapMusicPlayerStateFastForwarding},
    {"rewind", true, quantapMusicPlayerStateRewinding},
});

std::string_view cstr(const char* raw) { return raw != nullptr ? std::string_view{raw} : std::string_view{}; }

void lowerInto(char* dst, int cap, std::string_view src) {
    if (dst == nullptr || cap <= 0) return;
    const int limit = cap - 1;
    int i = 0;
    for (const unsigned char ch : src) {
        if (i >= limit) break;
        dst[i++] = static_cast<char>(std::tolower(ch));
    }
    dst[i] = '\0';
}

template <typename Row, std::size_t Extent, int32_t Row::* Field>
int32_t rowField(std::span<const Row, Extent> rows, int32_t code) {
    const Row* row = presentationFindByCode(rows, code);
    return row != nullptr ? row->*Field : 0;
}

template <typename Menu, typename Body>
int32_t parseMenuTag(const char* tag, Menu* out, Body&& body) {
    if (out == nullptr) return 0;
    presentationClear(out);
    if (tag == nullptr) return 0;
    if (cstr(tag) == kChooseTag) {
        out->isChoose = 1;
        return 1;
    }
    return body(tag, out) ? 1 : 0;
}

void pcmMenuTag(int32_t isChoose, int32_t number, char* out, int cap) {
    if (isChoose != 0) {
        if (cap > 0) presentationCopy(out, static_cast<std::size_t>(cap), kChooseTag.data());
        return;
    }
    if (out != nullptr && cap > 0) {
        (void)formatInto(std::span<char>(out, static_cast<std::size_t>(cap)), "{}", static_cast<int>(number));
    }
}

int32_t parsePlayerKind(std::string_view folded) {
    const auto hit = std::ranges::find_if(kPlayerState, [&](const PlayerStateRow& row) { return row.matches(folded); });
    return hit != kPlayerState.end() ? hit->kind : quantapMusicPlayerStateOther;
}

} // namespace

extern "C" {

int32_t quantap_track_rate_identity_make(const char* persistentID, const char* trackKey, QuantapTrackRateIdentity* out) {
    if (out == nullptr) return 0;
    presentationClear(out);
    constexpr int kIdentityCap = 240;
    auto field = [&](const char* raw, const char* prefix) -> bool {
        const std::string_view text = trim(cstr(raw), isAsciiWs);
        if (text.empty()) return false;
        const auto n = std::min(text.size(), static_cast<std::size_t>(kIdentityCap - 1));
        char trimmed[kIdentityCap];
        std::memcpy(trimmed, text.data(), n);
        trimmed[n] = '\0';
        (void)formatInto(out->storageKeyBuf, "{}{}", prefix, trimmed);
        out->valid = 1;
        return true;
    };
    if (field(persistentID, "pid:") || field(trackKey, "tk:")) return 1;
    return 0;
}

int32_t quantap_remote_renderer_pcm_rate_menu_parse(const char* tag, QuantapRemoteRendererPCMRateMenu* out) {
    return parseMenuTag(tag, out, [](const char* raw, QuantapRemoteRendererPCMRateMenu* menu) {
        char* end = nullptr;
        const long n = std::strtol(raw, &end, 10);
        if (end != raw && end != nullptr && *end == '\0' && n >= 0 && n <= quantap::pcm::kInt32Max) {
            menu->hertz = static_cast<int32_t>(n);
            return true;
        }
        const double hz = std::strtod(raw, &end);
        if (end != raw && end != nullptr && *end == '\0' && std::isfinite(hz) && hz >= 0.0 && hz <= quantap::pcm::kInt32MaxD) {
            const long long rounded = std::llround(hz);
            if (rounded >= 0 && rounded <= quantap::pcm::kInt32Max) {
                menu->hertz = static_cast<int32_t>(rounded);
                return true;
            }
        }
        return false;
    });
}

void quantap_remote_renderer_pcm_rate_menu_tag(int32_t isChoose, int32_t hertz, char* out, int cap) {
    pcmMenuTag(isChoose, hertz, out, cap);
}

int32_t quantap_remote_renderer_pcm_depth_menu_parse(const char* tag, QuantapRemoteRendererPCMDepthMenu* out) {
    return parseMenuTag(tag, out, [](const char* raw, QuantapRemoteRendererPCMDepthMenu* menu) {
        char* end = nullptr;
        const long n = std::strtol(raw, &end, 10);
        if (end == raw || end == nullptr || *end != '\0' || n < 0 || n > quantap::pcm::kInt32Max) {
            return false;
        }
        menu->bits = quantap_pcm_width(static_cast<int>(n));
        return true;
    });
}

void quantap_remote_renderer_pcm_depth_menu_tag(int32_t isChoose, int32_t bits, char* out, int cap) {
    pcmMenuTag(isChoose, bits, out, cap);
}

int32_t quantap_bit_exact_music_banner_urgent(int32_t code) {
    return rowField<FlagRow, kBannerUrgent.size(), &FlagRow::flag>(std::span{kBannerUrgent}, code);
}

void quantap_music_player_state_parse(const char* raw, QuantapMusicPlayerState* out) {
    if (out == nullptr) return;
    presentationClear(out);
    if (raw == nullptr) {
        out->kind = quantapMusicPlayerStateOther;
        return;
    }
    char folded[160];
    lowerInto(folded, static_cast<int>(sizeof(folded)), trim(cstr(raw), isAsciiWs));
    if (folded[0] == '\0') {
        out->kind = quantapMusicPlayerStateOther;
        presentationCopy(out->otherBuf, sizeof(out->otherBuf), raw);
        return;
    }
    const int32_t kind = parsePlayerKind(folded);
    out->kind = kind;
    if (kind == quantapMusicPlayerStateOther) presentationCopy(out->otherBuf, sizeof(out->otherBuf), raw);
}

int32_t quantap_music_player_state_is_playing(int32_t kind) {
    return rowField<PlayerKindRow, kPlayerKind.size(), &PlayerKindRow::playing>(std::span{kPlayerKind}, kind);
}

int32_t quantap_music_player_state_is_recognized(int32_t kind) {
    return rowField<PlayerKindRow, kPlayerKind.size(), &PlayerKindRow::recognized>(std::span{kPlayerKind}, kind);
}

void quantap_capture_kind_presentation(int32_t code, char* persist, int persistCap, char* menu, int menuCap) {
    const LabelRow* row = presentationFindByCode(std::span{kCaptureKind}, code);
    (row != nullptr ? row : &kCaptureKind.front())->paint(persist, persistCap, menu, menuCap);
}

int32_t quantap_capture_kind_parse(const char* raw) { return presentationParse(raw, std::span{kCaptureKind}); }

int32_t quantap_apple_music_bundle_parse(const char* bundleID) { return presentationParse(bundleID, std::span{kAppleMusicBundle}); }

int32_t quantap_apple_music_bundle_matches(const char* bundleID) {
    return quantap_apple_music_bundle_parse(bundleID) < 0 ? 0 : 1;
}

int32_t quantap_apple_music_bundle_matches_running(const char* bundleID, const char* localizedName) {
    if (quantap_apple_music_bundle_matches(bundleID) != 0) return 1;
    if (bundleID == nullptr || !cstr(bundleID).starts_with(kApplePrefix)) return 0;
    return localizedName != nullptr && cstr(localizedName) == kMusicName ? 1 : 0;
}

void quantap_apple_music_bundle_id(int32_t index, char* out, int cap) {
    const LabelRow* row = presentationFindByCode(std::span{kAppleMusicBundle}, index);
    if (row != nullptr)
        row->persistInto(out, cap);
    else if (cap > 0)
        presentationCopy(out, static_cast<std::size_t>(cap), "");
}

} // extern "C"
