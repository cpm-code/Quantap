#pragma once

#include <stdint.h>

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

typedef struct QuantapInferredFormat {
    double sampleRate;
    int bitDepth;
    int channels;
} QuantapInferredFormat;

enum {
    quantapMusicLockIgnore = 0,
    quantapMusicLockBuffer = 1,
    quantapMusicLockRemember = 2
};

/// Script rates often arrive in kHz (44.1). Returns 1 + *outHz, else 0.
int quantap_music_normalize_rate(int hasRate, double rate, double* outHz);

/// File probe wins; Hi-Res 24 without 44.1 file confirmation defaults to 48 kHz.
double quantap_music_resolved_sample_rate(
    int hasFile, double fileHz,
    int hasScript, double scriptHz,
    int hasDecoder, double decoderHz,
    int hasBitDepth, int bitDepth,
    const char* _Nullable kind);

void quantap_music_inferred_format(
    const char* _Nullable kind,
    int hasSampleRate, double sampleRate,
    int hasBitRate, int bitRate,
    int hasProbedDepth, int probedDepth,
    int hasProbedRate, double probedRate,
    QuantapInferredFormat* out);

/// Rate to request on the loopback. Returns 1 + *outHz, else 0 (follow the current HAL rate).
int quantap_music_loopback_drive_rate(
    const char* _Nullable kind,
    int hasSampleRate, double sampleRate,
    int hasBitRate, int bitRate,
    int hasProbedDepth, int probedDepth,
    int hasProbedRate, double probedRate,
    double* outHz);

/// Pref gate for every seed / flush / remember into quantap.sqlite.
int quantap_music_may_use_store(int historyEnabled);

/// DB seed only when history is on, identity known, and trusted.
int quantap_music_may_seed_from_store(
    int historyEnabled, int hasIdentity, int identityTrusted);

/// Walk-rate DB seed. Returns 1 + *outHz (canonical hunt Hz, 44.1–192), else 0.
int quantap_music_trusted_walk_seed_hz(int hasHz, double hz, double* outHz);

#if defined(__cplusplus) || !defined(__OBJC__)
/// File play ladder (44.1–768 kHz); returns canonical rate or 0 if off-ladder.
double quantap_file_play_rate_hz(double hz);

/// Hunt rate or file-ladder rate worth keeping across a track change. 0 otherwise.
double quantap_play_rate_keep_hz(double hz);

/// File seed. Returns 1 + *outHz on the 44.1–768 ladder, else 0.
int quantap_music_file_play_seed_hz(int hasHz, double hz, double* outHz);
#endif

/// Notify seed (locked: content only; hunting: music-file then stored). Returns 1 + *outHz, else 0.
int quantap_music_notify_seed_hz(
    int hasStored, double storedHz,
    int hasMusicFile, double musicFileHz,
    int ownsLockRate,
    int hasContent, double contentHz,
    double* outHz);

/// Music file / Now Playing as park seed (hunt-rate filter). Returns 1 + *outHz.
int quantap_music_file_seed_hz(
    const char* _Nullable kind,
    int hasSampleRate, double sampleRate,
    int hasBitRate, int bitRate,
    int hasProbedDepth, int probedDepth,
    int hasProbedRate, double probedRate,
    double* outHz);

/// Park seed (`explicitHz` wins when store is on); returns 1 + *outHz, else 0.
int quantap_music_park_seed_hz(
    int historyEnabled,
    int hasExplicit, double explicitHz,
    int hasIdentity, int identityTrusted,
    int hasLookup, double lookupHz,
    double* outHz);

int quantap_music_lock_action(
    int historyEnabled, int hasIdentity, int identityTrusted, double rateHz, int hasMusicFile);

int quantap_music_may_write_store(int historyEnabled, int hasMusicFile);

/// Gate for quantap.sqlite writes (lock remember + bit-perfect grid + notify guards).
int quantap_music_should_write_store_rate(
    int historyEnabled,
    int hasIdentity,
    int identityTrusted,
    double rateHz,
    int hasMusicFile,
    int confirm16,
    int confirm24,
    int modified24,
    int requirePlaying,
    int sessionPlaying,
    int isNewTrack);

/// Gate for quantap.sqlite lookups (disabled for files or when history is off).
int quantap_music_should_lookup_store(int hasFile, int historyEnabled, int hasIdentity);

/// Drop→rehunt: never trust lagging previous-track id.
int quantap_music_trust_after_drop_rehunt(void);

/// Notify that binds identity may seed later parks.
int quantap_music_trust_after_notify_bind(void);

/// Soft-ride keep Leave preferred Hz (file > park > DB lookup, trusted-walk filtered).
int quantap_music_soft_ride_leave_preferred_hz(
    int hasFileHz, double fileHz,
    int hasParkHz, double parkHz,
    int historyEnabled,
    int hasIdentity,
    int hasLookupHz, double lookupHz,
    double* outHz);

/// Stash preferred Leave Hz while locked when it disagrees with `lockedHz` (file wins over notify).
int quantap_music_soft_keep_stash_park_seed_hz(
    int hasNotifySeedHz, double notifySeedHz,
    double lockedHz,
    int hasFileHz, double fileHz,
    double* outHz);

QUANTAP_C_BRIDGE_END
