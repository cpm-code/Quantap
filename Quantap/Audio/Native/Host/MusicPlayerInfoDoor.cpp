#include "MusicPlayerInfoDoor.h"
#include "HostTablePaintDoor.h"
#include "TextOps.hpp"

#include <cmath>
#include <cstdlib>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

using quantap::textOps::isLineWs;
using quantap::textOps::trim;

namespace {

struct Pair {
    const char* key;
    const char* value;
};

struct PairList {
    static constexpr int kInlineCap = 64;
    Pair inlinePairs[kInlineCap]{};
    int inlineCount = 0;
    std::vector<Pair> overflow;

    void clear() {
        inlineCount = 0;
        overflow.clear();
    }

    void push(Pair pair) {
        if (inlineCount < kInlineCap) {
            inlinePairs[inlineCount++] = pair;
            return;
        }
        if (overflow.empty()) {
            overflow.reserve(kInlineCap * 2);
            overflow.assign(inlinePairs, inlinePairs + inlineCount);
        }
        overflow.push_back(pair);
    }

    const Pair* data() const {
        return overflow.empty() ? inlinePairs : overflow.data();
    }

    int size() const {
        return overflow.empty() ? inlineCount : static_cast<int>(overflow.size());
    }
};

void collectPairs(const char* packed, int bytes, PairList* out) {
    out->clear();
    if (packed == nullptr || bytes <= 0) return;
    const char* p = packed;
    const char* end = packed + bytes;
    while (p < end) {
        const char* k = p;
        while (p < end && *p) ++p;
        if (p >= end) return;
        ++p;
        if (p > end) return;
        const char* v = p;
        while (p < end && *p) ++p;
        out->push(Pair{k, v});
        if (p < end && *p == 0) ++p;
    }
}

const char* findFirst(const PairList& pairs, const char* const* keys, int nkeys) {
    const Pair* list = pairs.data();
    const int n = pairs.size();
    for (int i = 0; i < nkeys; ++i) {
        for (int j = 0; j < n; ++j) {
            if (std::strcmp(list[j].key, keys[i]) == 0) return list[j].value;
        }
    }
    return nullptr;
}

int trackKeyFromPairs(const PairList& pairs, char* out, int cap) {
    if (out == nullptr || cap <= 0) return 0;
    out[0] = 0;
    static const char* nameKeys[] = {"Name", "name", "Display Name"};
    static const char* artistKeys[] = {"Artist", "artist"};
    const char* name = findFirst(pairs, nameKeys, 3);
    if (name == nullptr || name[0] == 0) return 0;
    const char* artist = findFirst(pairs, artistKeys, 2);
    return quantap_music_player_make_track_key(artist != nullptr ? artist : "", name, out, cap);
}

int albumFromPairs(const PairList& pairs, char* out, int cap) {
    if (out == nullptr || cap <= 0) return 0;
    out[0] = 0;
    static const char* keys[] = {"Album", "album"};
    static const std::string_view kEmDash = "\xE2\x80\x94";
    const char* raw = findFirst(pairs, keys, 2);
    if (raw == nullptr) return 0;
    const std::string_view trimmed = trim(std::string_view(raw), isLineWs);
    if (trimmed.empty() || trimmed == kEmDash) return 0;
    if (static_cast<int>(trimmed.size()) + 1 > cap) return 0;
    std::memcpy(out, trimmed.data(), trimmed.size());
    out[trimmed.size()] = 0;
    return static_cast<int>(trimmed.size());
}

int persistentIDFromPairs(const PairList& pairs, char* out, int cap) {
    if (out == nullptr || cap <= 0) return 0;
    out[0] = 0;
    static const char* keys[] = {"PersistentID", "persistentID", "Persistent ID", "Track Persistent ID"};
    const char* raw = findFirst(pairs, keys, 4);
    if (raw == nullptr) return 0;
    const std::string_view trimmed = trim(std::string_view(raw), isLineWs);
    if (trimmed.empty() || static_cast<int>(trimmed.size()) + 1 > cap) return 0;
    std::memcpy(out, trimmed.data(), trimmed.size());
    out[trimmed.size()] = 0;
    return static_cast<int>(trimmed.size());
}

int playingFromPairs(const PairList& pairs) {
    static const char* keys[] = {"Player State", "PlayerState", "player state", "playerState"};
    const char* state = findFirst(pairs, keys, 4);
    if (state != nullptr && state[0] != 0) {
        QuantapMusicPlayerState parsed{};
        quantap_music_player_state_parse(state, &parsed);
        return quantap_music_player_state_is_playing(parsed.kind) != 0 ? 1 : 0;
    }
    const Pair* list = pairs.data();
    const int n = pairs.size();
    for (int i = 0; i < n; ++i) {
        if (list[i].value == nullptr || list[i].value[0] == 0) continue;
        QuantapMusicPlayerState parsed{};
        quantap_music_player_state_parse(list[i].value, &parsed);
        if (quantap_music_player_state_is_recognized(parsed.kind) != 0) {
            return quantap_music_player_state_is_playing(parsed.kind) != 0 ? 1 : 0;
        }
    }
    return -1;
}

int totalTimeMsFromPairs(const PairList& pairs, int64_t* outMs) {
    if (outMs != nullptr) *outMs = 0;
    static const char* keys[] = {"Total Time", "totalTime", "TotalTime"};
    const char* raw = findFirst(pairs, keys, 3);
    if (raw == nullptr || raw[0] == 0) return 0;
    char* end = nullptr;
    const double value = std::strtod(raw, &end);
    if (end == raw || !std::isfinite(value) || value <= 0.0 || value >= 86400000.0) return 0;
    if (outMs != nullptr) *outMs = static_cast<int64_t>(std::llround(value));
    return 1;
}

} // namespace

extern "C" int quantap_music_player_make_track_key(
    const char* artist, const char* name, char* out, int cap) {
    if (out == nullptr || cap <= 0) return 0;
    const char* a = artist != nullptr ? artist : "";
    const char* n = name != nullptr ? name : "";
    const size_t la = std::strlen(a);
    const size_t ln = std::strlen(n);
    if (la + 1 + ln + 1 > static_cast<size_t>(cap)) {
        out[0] = 0;
        return 0;
    }
    std::memcpy(out, a, la);
    out[la] = '\x1e';
    std::memcpy(out + la + 1, n, ln);
    out[la + 1 + ln] = 0;
    return static_cast<int>(la + 1 + ln);
}

extern "C" int quantap_music_player_info_track_key(const char* packed, int bytes, char* out, int cap) {
    PairList pairs;
    collectPairs(packed, bytes, &pairs);
    return trackKeyFromPairs(pairs, out, cap);
}

extern "C" int quantap_music_player_info_album(const char* packed, int bytes, char* out, int cap) {
    PairList pairs;
    collectPairs(packed, bytes, &pairs);
    return albumFromPairs(pairs, out, cap);
}

extern "C" int quantap_music_player_info_persistent_id(const char* packed, int bytes, char* out, int cap) {
    PairList pairs;
    collectPairs(packed, bytes, &pairs);
    return persistentIDFromPairs(pairs, out, cap);
}

extern "C" int quantap_music_player_info_playing(const char* packed, int bytes) {
    PairList pairs;
    collectPairs(packed, bytes, &pairs);
    return playingFromPairs(pairs);
}

extern "C" int quantap_music_player_info_playback_position(
    const char* packed, int bytes, double* outSeconds) {
    if (outSeconds != nullptr) *outSeconds = 0;
    PairList pairs;
    collectPairs(packed, bytes, &pairs);
    static const char* keys[] = {
        "Playback Position", "Player Position", "playbackPosition", "playerPosition"};
    const char* raw = findFirst(pairs, keys, 4);
    if (raw == nullptr || raw[0] == 0) return 0;
    char* end = nullptr;
    const double value = std::strtod(raw, &end);
    if (end == raw) return 0;
    if (!std::isfinite(value) || value < 0) return 0;
    if (outSeconds != nullptr) *outSeconds = value;
    return 1;
}

extern "C" int quantap_music_player_info_total_time_ms(
    const char* packed, int bytes, int64_t* outMs) {
    if (outMs != nullptr) *outMs = 0;
    PairList pairs;
    collectPairs(packed, bytes, &pairs);
    return totalTimeMsFromPairs(pairs, outMs);
}

extern "C" void quantap_music_player_info_fill_from_packed(
    const char* packed, int bytes, QuantapMusicPlayerInfo* out) {
    if (out == nullptr) return;
    std::memset(out, 0, sizeof(*out));
    out->playingCode = -1;
    PairList pairs;
    collectPairs(packed, bytes, &pairs);
    out->hasTrackKey =
        trackKeyFromPairs(pairs, out->trackKeyBuf, static_cast<int>(sizeof(out->trackKeyBuf))) > 0 ? 1 : 0;
    out->hasAlbum =
        albumFromPairs(pairs, out->albumBuf, static_cast<int>(sizeof(out->albumBuf))) > 0 ? 1 : 0;
    out->hasPersistentID =
        persistentIDFromPairs(
            pairs, out->persistentIDBuf, static_cast<int>(sizeof(out->persistentIDBuf))) > 0
            ? 1
            : 0;
    out->playingCode = playingFromPairs(pairs);
    int64_t ms = 0;
    if (totalTimeMsFromPairs(pairs, &ms) != 0) {
        out->hasTotalTimeMs = 1;
        out->totalTimeMs = ms;
    }
}
