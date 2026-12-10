#include "TrackNoteDoor.h"
#include "TextOps.hpp"

#include <cstring>
#include <string>
#include <string_view>

#include "FixedText.hpp"

using quantap::textOps::isLineWs;
using quantap::textOps::trim;

namespace {

void setFixed(char* dst, int cap, const char* src) {
    if (dst == nullptr || cap <= 0) return;
    if (src == nullptr) src = "";
    copyCStr(dst, static_cast<size_t>(cap), src);
}

std::string fieldText(const char* field) {
    return std::string(trim(field != nullptr ? std::string_view(field) : std::string_view{}, isLineWs));
}

int queriesEqual(
    int32_t hasA, const char* aArtist, const char* aTitle, const char* aAlbum,
    int32_t hasB, const char* bArtist, const char* bTitle, const char* bAlbum) {
    if (hasA == 0 || hasB == 0) return 0;
    auto same = [](const char* a, const char* b) {
        return std::strcmp(a == nullptr ? "" : a, b == nullptr ? "" : b) == 0;
    };
    return same(aArtist, bArtist) && same(aTitle, bTitle) && same(aAlbum, bAlbum) ? 1 : 0;
}

void clearState(QuantapTrackNoteFollowState* out) {
    if (out == nullptr) return;
    std::memset(out, 0, sizeof(*out));
}

void copyState(QuantapTrackNoteFollowState* out, const QuantapTrackNoteFollowState* src) {
    if (out == nullptr) return;
    if (src == nullptr) {
        clearState(out);
        return;
    }
    *out = *src;
}

void setQuery(QuantapTrackNoteFollowState* out, const char* artist, const char* title, const char* album) {
    if (out == nullptr) return;
    out->hasQuery = 1;
    setFixed(out->artist, 256, artist);
    setFixed(out->title, 256, title);
    setFixed(out->album, 256, album);
}

} // namespace

extern "C" double quantap_track_note_timeout_interval(double requested) {
    return requested >= 60.0 ? 12.0 : requested;
}

extern "C" void quantap_track_note_table_set(
    QuantapTrackNoteTable* out,
    const char* trackStory,
    const char* albumContext,
    const char* funFact,
    const char* genre,
    int32_t isWellKnown) {
    if (out == nullptr) return;
    std::memset(out, 0, sizeof(*out));
    setFixed(out->trackStory, static_cast<int>(sizeof(out->trackStory)), trackStory);
    setFixed(out->albumContext, static_cast<int>(sizeof(out->albumContext)), albumContext);
    setFixed(out->funFact, static_cast<int>(sizeof(out->funFact)), funFact);
    setFixed(out->genre, static_cast<int>(sizeof(out->genre)), genre);
    out->isWellKnown = isWellKnown != 0 ? 1 : 0;
}

extern "C" int quantap_track_note_copy_text(
    const QuantapTrackNoteTable* note,
    const char* uncertain,
    char* out,
    int cap) {
    if (out == nullptr || cap <= 0) return 0;
    out[0] = 0;
    if (note == nullptr) return 0;
    const char* fallback = uncertain == nullptr ? "" : uncertain;
    if (note->isWellKnown != 0) {
        const char* fields[4] = {
            note->trackStory, note->albumContext, note->funFact, note->genre};
        std::string joined;
        for (const char* field : fields) {
            const std::string part = fieldText(field);
            if (part.empty()) continue;
            if (!joined.empty()) joined += "\n\n";
            joined += part;
        }
        return copyCStrOrFail(out, cap, joined.c_str());
    }
    const std::string genre = fieldText(note->genre);
    if (genre.empty()) return copyCStrOrFail(out, cap, fallback);
    std::string body = fallback;
    body += "\n\n";
    body += genre;
    return copyCStrOrFail(out, cap, body.c_str());
}

extern "C" int quantap_track_note_follow_step(
    const QuantapTrackNoteFollowState* state,
    int32_t hasQuery,
    const char* artist,
    const char* title,
    const char* album,
    int32_t available,
    int32_t hasCached,
    const QuantapTrackNoteTable* cached,
    const char* uncertain,
    QuantapTrackNoteFollowState* out,
    int32_t* fetch) {
    if (fetch != nullptr) *fetch = 0;
    if (out == nullptr) return 0;
    if (hasQuery == 0) {
        clearState(out);
        return 1;
    }
    const int32_t stateHas = state != nullptr ? state->hasQuery : 0;
    const char* sArtist = state != nullptr ? state->artist : "";
    const char* sTitle = state != nullptr ? state->title : "";
    const char* sAlbum = state != nullptr ? state->album : "";
    const int32_t phase = state != nullptr ? state->phase : quantapTrackNotePhaseIdle;
    if (queriesEqual(stateHas, sArtist, sTitle, sAlbum, 1, artist, title, album)) {
        if (phase == quantapTrackNotePhaseLoading || phase == quantapTrackNotePhaseNote ||
            phase == quantapTrackNotePhaseMissed || phase == quantapTrackNotePhaseSaveFailed) {
            copyState(out, state);
            return 1;
        }
        if (phase == quantapTrackNotePhaseUnavailable && available == 0) {
            copyState(out, state);
            return 1;
        }
    }
    clearState(out);
    setQuery(out, artist, title, album);
    if (hasCached != 0 && cached != nullptr) {
        char text[2048];
        quantap_track_note_copy_text(cached, uncertain, text, 2048);
        if (text[0] == 0) {
            out->phase = quantapTrackNotePhaseMissed;
            return 1;
        }
        out->phase = quantapTrackNotePhaseNote;
        copyCStrOrFail(out->noteText, 2048, text);
        return 1;
    }
    if (available != 0) {
        out->phase = quantapTrackNotePhaseLoading;
        if (fetch != nullptr) *fetch = 1;
        return 1;
    }
    out->phase = quantapTrackNotePhaseUnavailable;
    return 1;
}

extern "C" int quantap_track_note_follow_apply(
    const QuantapTrackNoteFollowState* state,
    const char* artist,
    const char* title,
    const char* album,
    int32_t hasNote,
    const QuantapTrackNoteTable* note,
    const char* uncertain,
    QuantapTrackNoteFollowState* out) {
    if (out == nullptr) return 0;
    copyState(out, state);
    const int32_t stateHas = state != nullptr ? state->hasQuery : 0;
    const char* sArtist = state != nullptr ? state->artist : "";
    const char* sTitle = state != nullptr ? state->title : "";
    const char* sAlbum = state != nullptr ? state->album : "";
    const int32_t phase = state != nullptr ? state->phase : quantapTrackNotePhaseIdle;
    if (!queriesEqual(stateHas, sArtist, sTitle, sAlbum, 1, artist, title, album) || phase != quantapTrackNotePhaseLoading) {
        return 1;
    }
    if (hasNote == 0 || note == nullptr) {
        out->phase = quantapTrackNotePhaseMissed;
        out->noteText[0] = 0;
        return 1;
    }
    char text[2048];
    quantap_track_note_copy_text(note, uncertain, text, 2048);
    if (text[0] == 0) {
        out->phase = quantapTrackNotePhaseMissed;
        out->noteText[0] = 0;
        return 1;
    }
    out->phase = quantapTrackNotePhaseNote;
    copyCStrOrFail(out->noteText, 2048, text);
    return 1;
}

extern "C" int quantap_track_note_cache_get(
    const QuantapTrackNoteCache* cache,
    const char* key,
    QuantapTrackNoteTable* out) {
    if (cache == nullptr || key == nullptr || out == nullptr) return 0;
    for (int i = 0; i < 64; ++i) {
        if (cache->entries[i].used == 0) continue;
        if (std::strcmp(cache->entries[i].key, key) == 0) {
            *out = cache->entries[i].note;
            return 1;
        }
    }
    return 0;
}

extern "C" void quantap_track_note_cache_insert(
    QuantapTrackNoteCache* cache,
    const char* key,
    const QuantapTrackNoteTable* note) {
    if (cache == nullptr || key == nullptr || note == nullptr) return;
    if (key[0] == 0) return;
    int found = -1;
    for (int i = 0; i < cache->count; ++i) {
        if (std::strcmp(cache->order[i], key) == 0) {
            found = i;
            break;
        }
    }
    if (found >= 0) {
        for (int i = found; i < cache->count - 1; ++i) {
            std::memcpy(cache->order[i], cache->order[i + 1], 256);
        }
        cache->count -= 1;
    } else {
        int slot = -1;
        for (int i = 0; i < 64; ++i) {
            if (cache->entries[i].used == 0) {
                slot = i;
                break;
            }
        }
        if (slot < 0 && cache->count > 0) {
            const char* drop = cache->order[0];
            for (int i = 0; i < 64; ++i) {
                if (cache->entries[i].used != 0 && std::strcmp(cache->entries[i].key, drop) == 0) {
                    cache->entries[i].used = 0;
                    break;
                }
            }
            for (int i = 0; i < cache->count - 1; ++i) {
                std::memcpy(cache->order[i], cache->order[i + 1], 256);
            }
            cache->count -= 1;
        }
    }
    int slot = -1;
    for (int i = 0; i < 64; ++i) {
        if (cache->entries[i].used != 0 && std::strcmp(cache->entries[i].key, key) == 0) {
            slot = i;
            break;
        }
    }
    if (slot < 0) {
        for (int i = 0; i < 64; ++i) {
            if (cache->entries[i].used == 0) {
                slot = i;
                break;
            }
        }
    }
    if (slot < 0 || cache->count >= 64) return;
    setFixed(cache->entries[slot].key, 256, key);
    cache->entries[slot].note = *note;
    cache->entries[slot].used = 1;
    setFixed(cache->order[cache->count], 256, key);
    cache->count += 1;
}

extern "C" int quantap_track_note_cache_order_at(
    const QuantapTrackNoteCache* cache,
    int32_t index,
    char* out,
    int cap) {
    if (cache == nullptr || out == nullptr || index < 0 || index >= cache->count) return 0;
    return copyCStrOrFail(out, cap, cache->order[index]);
}
