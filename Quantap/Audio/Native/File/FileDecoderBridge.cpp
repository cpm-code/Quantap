#include "FileDecoderBridge.h"

#include "AudioDecoder.hpp"

#include <cstring>

namespace {

void copyInfo(const quantap::file::AudioFileInfo& src, QuantapAudioFileInfo* dst) {
    if (dst == nullptr) {
        return;
    }
    *dst = QuantapAudioFileInfo{};
    dst->sampleRate = src.sampleRate;
    dst->bitsPerSample = src.bitsPerSample;
    dst->channels = src.channels;
    dst->totalFrames = src.totalFrames;
    std::strncpy(dst->codec, src.codec, sizeof(dst->codec) - 1);
}

void copyStringField(const std::string& src, char* dst, size_t cap) {
    if (dst == nullptr || cap == 0) {
        return;
    }
    const size_t n = src.size() < cap - 1 ? src.size() : cap - 1;
    if (n > 0) {
        std::memcpy(dst, src.data(), n);
    }
    dst[n] = '\0';
}

void copyMetadata(
    const quantap::file::AudioFileMetadata& src,
    QuantapAudioFileMetadata* dst,
    uint8_t* coverBuf,
    uint32_t coverCap) {
    if (dst != nullptr) {
        *dst = QuantapAudioFileMetadata{};
        copyStringField(src.title, dst->title, sizeof(dst->title));
        copyStringField(src.artist, dst->artist, sizeof(dst->artist));
        copyStringField(src.album, dst->album, sizeof(dst->album));
        copyStringField(src.albumArtist, dst->albumArtist, sizeof(dst->albumArtist));
        copyStringField(src.year, dst->year, sizeof(dst->year));
        copyStringField(src.genre, dst->genre, sizeof(dst->genre));
        dst->trackNumber = src.trackNumber;
        dst->trackTotal = src.trackTotal;
        dst->discNumber = src.discNumber;
        dst->coverByteCount = static_cast<uint32_t>(src.coverBytes.size());
        copyStringField(src.coverMime, dst->coverMime, sizeof(dst->coverMime));
        dst->hasReplayGainTrackDb = src.hasReplayGainTrackDb ? 1u : 0u;
        dst->hasReplayGainAlbumDb = src.hasReplayGainAlbumDb ? 1u : 0u;
        dst->hasReplayGainTrackPeak = src.hasReplayGainTrackPeak ? 1u : 0u;
        dst->hasReplayGainAlbumPeak = src.hasReplayGainAlbumPeak ? 1u : 0u;
        dst->replayGainTrackDb = src.replayGainTrackDb;
        dst->replayGainAlbumDb = src.replayGainAlbumDb;
        dst->replayGainTrackPeak = src.replayGainTrackPeak;
        dst->replayGainAlbumPeak = src.replayGainAlbumPeak;
    }
    if (coverBuf != nullptr && coverCap > 0 && !src.coverBytes.empty()) {
        const size_t toCopy = src.coverBytes.size() < coverCap ? src.coverBytes.size() : coverCap;
        std::memcpy(coverBuf, src.coverBytes.data(), toCopy);
    }
}

} // namespace

extern "C" {

int32_t quantap_file_supports_path(const char* path) {
    return quantap::file::AudioDecoderRegistry::supportsPath(path) ? 1 : 0;
}

int32_t quantap_file_probe(const char* path, QuantapAudioFileInfo* infoOut) {
    quantap::file::AudioFileInfo info{};
    if (!quantap::file::AudioDecoderRegistry::probeFile(path, &info, nullptr)) {
        return 0;
    }
    copyInfo(info, infoOut);
    return 1;
}

int32_t quantap_file_probe_metadata(
    const char* path,
    QuantapAudioFileInfo* infoOut,
    QuantapAudioFileMetadata* metaOut,
    uint8_t* coverBuf,
    uint32_t coverCap,
    int32_t loadCover) {
    if (path == nullptr || path[0] == '\0') {
        return 0;
    }
    const bool wantCover = (loadCover != 0) || (coverBuf != nullptr && coverCap > 0);
    auto decoder = quantap::file::AudioDecoderRegistry::openFile(path, true, wantCover);
    if (!decoder) {
        return 0;
    }
    copyInfo(decoder->info(), infoOut);
    copyMetadata(decoder->metadata(), metaOut, coverBuf, coverCap);
    return 1;
}

} // extern "C"
