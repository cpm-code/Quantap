#pragma once

#include "UniqueHostTableDoor.h"

#include <stdint.h>

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

enum {
    quantapTrackNotePhaseIdle = 0,
    quantapTrackNotePhaseLoading = 1,
    quantapTrackNotePhaseUnavailable = 2,
    quantapTrackNotePhaseMissed = 3,
    quantapTrackNotePhaseNote = 4,
    quantapTrackNotePhaseSaveFailed = 5
};

enum { quantapTrackNoteCacheCap = 64,
       quantapTrackNoteCacheKeyCap = 256 };

typedef struct QuantapTrackNoteCacheEntry {
    char key[256];
    QuantapTrackNoteTable note;
    int32_t used;
} QuantapTrackNoteCacheEntry;

typedef struct QuantapTrackNoteCache {
    QuantapTrackNoteCacheEntry entries[64];
    char order[64][256];
    int32_t count;
} QuantapTrackNoteCache;

typedef struct QuantapTrackNoteFollowState {
    int32_t hasQuery;
    char artist[256];
    char title[256];
    char album[256];
    int32_t phase;
    char noteText[2048];
} QuantapTrackNoteFollowState;

double quantap_track_note_timeout_interval(double requested);

void quantap_track_note_table_set(
    QuantapTrackNoteTable* _Nullable out,
    const char* _Nullable trackStory,
    const char* _Nullable albumContext,
    const char* _Nullable funFact,
    const char* _Nullable genre,
    int32_t isWellKnown);

int quantap_track_note_copy_text(
    const QuantapTrackNoteTable* _Nullable note,
    const char* _Nullable uncertain,
    char* _Nullable out,
    int cap);

int quantap_track_note_follow_step(
    const QuantapTrackNoteFollowState* _Nullable state,
    int32_t hasQuery,
    const char* _Nullable artist,
    const char* _Nullable title,
    const char* _Nullable album,
    int32_t available,
    int32_t hasCached,
    const QuantapTrackNoteTable* _Nullable cached,
    const char* _Nullable uncertain,
    QuantapTrackNoteFollowState* _Nullable out,
    int32_t* _Nullable fetch);

int quantap_track_note_follow_apply(
    const QuantapTrackNoteFollowState* _Nullable state,
    const char* _Nullable artist,
    const char* _Nullable title,
    const char* _Nullable album,
    int32_t hasNote,
    const QuantapTrackNoteTable* _Nullable note,
    const char* _Nullable uncertain,
    QuantapTrackNoteFollowState* _Nullable out);

int quantap_track_note_cache_get(
    const QuantapTrackNoteCache* _Nullable cache,
    const char* _Nullable key,
    QuantapTrackNoteTable* _Nullable out);

void quantap_track_note_cache_insert(
    QuantapTrackNoteCache* _Nullable cache,
    const char* _Nullable key,
    const QuantapTrackNoteTable* _Nullable note);

int quantap_track_note_cache_order_at(
    const QuantapTrackNoteCache* _Nullable cache,
    int32_t index,
    char* _Nullable out,
    int cap);

QUANTAP_C_BRIDGE_END
