#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct QuantapAudioFileInfo {
    uint32_t sampleRate;
    uint16_t bitsPerSample;
    uint16_t channels;
    uint64_t totalFrames;
    char codec[16];
} QuantapAudioFileInfo;

typedef struct QuantapAudioFileMetadata {
    char title[256];
    char artist[256];
    char album[256];
    char albumArtist[256];
    char year[32];
    char genre[128];
    uint32_t trackNumber;
    uint32_t trackTotal;
    uint32_t discNumber;
    uint32_t coverByteCount;
    char coverMime[64];
    uint8_t hasReplayGainTrackDb;
    uint8_t hasReplayGainAlbumDb;
    uint8_t hasReplayGainTrackPeak;
    uint8_t hasReplayGainAlbumPeak;
    float replayGainTrackDb;
    float replayGainAlbumDb;
    float replayGainTrackPeak;
    float replayGainAlbumPeak;
} QuantapAudioFileMetadata;

int32_t quantap_file_supports_path(const char* _Nullable path);
#if defined(__cplusplus) || !defined(__OBJC__)
int32_t quantap_file_probe(const char* _Nullable path, QuantapAudioFileInfo* _Nullable infoOut);
#endif
int32_t quantap_file_probe_metadata(
    const char* _Nullable path,
    QuantapAudioFileInfo* _Nullable infoOut,
    QuantapAudioFileMetadata* _Nullable metaOut,
    uint8_t* _Nullable coverBuf,
    uint32_t coverCap,
    int32_t loadCover);

#ifdef __cplusplus
}
#endif
