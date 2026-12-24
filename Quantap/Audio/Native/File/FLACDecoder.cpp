#include "AudioDecoder.hpp"
#include "ID3v2Parser.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <string>

#if defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Weverything"
#endif
#define DR_FLAC_IMPLEMENTATION
#define DR_FLAC_NO_OGG
#include "../ThirdParty/dr_flac.h"
#if defined(__clang__)
#pragma clang diagnostic pop
#endif

namespace quantap::file {
namespace {

std::string toUpperAscii(const char* data, uint32_t len) {
    std::string out(data, len);
    std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) {
        return static_cast<char>(std::toupper(c));
    });
    return out;
}

uint32_t parseLeadingUint(const std::string& value) {
    if (value.empty()) {
        return 0;
    }
    char* end = nullptr;
    const unsigned long parsed = std::strtoul(value.c_str(), &end, 10);
    if (end == value.c_str()) {
        return 0;
    }
    return static_cast<uint32_t>(parsed);
}

void parseVorbisComments(const drflac_metadata* pMetadata, AudioFileMetadata& meta) {
    drflac_vorbis_comment_iterator iter;
    drflac_init_vorbis_comment_iterator(
        &iter,
        pMetadata->data.vorbis_comment.commentCount,
        pMetadata->data.vorbis_comment.pComments);
    uint32_t length = 0;
    const char* comment = nullptr;
    while ((comment = drflac_next_vorbis_comment(&iter, &length)) != nullptr) {
        const char* eq = static_cast<const char*>(std::memchr(comment, '=', length));
        if (eq == nullptr) {
            continue;
        }
        const auto keyLen = static_cast<uint32_t>(eq - comment);
        const std::string key = toUpperAscii(comment, keyLen);
        const std::string val(eq + 1, length - keyLen - 1);
        if (key == "TITLE" && meta.title.empty()) {
            meta.title = val;
        } else if (key == "ARTIST" && meta.artist.empty()) {
            meta.artist = val;
        } else if (key == "ALBUM" && meta.album.empty()) {
            meta.album = val;
        } else if (key == "ALBUMARTIST" && meta.albumArtist.empty()) {
            meta.albumArtist = val;
        } else if ((key == "DATE" || key == "YEAR") && meta.year.empty()) {
            meta.year = val;
        } else if (key == "GENRE" && meta.genre.empty()) {
            meta.genre = val;
        } else if (key == "TRACKNUMBER" && meta.trackNumber == 0) {
            meta.trackNumber = parseLeadingUint(val);
            if (const auto slash = val.find('/'); slash != std::string::npos && meta.trackTotal == 0) {
                meta.trackTotal = parseLeadingUint(val.substr(slash + 1));
            }
        } else if ((key == "TRACKTOTAL" || key == "TOTALTRACKS") && meta.trackTotal == 0) {
            meta.trackTotal = parseLeadingUint(val);
        } else if (key == "DISCNUMBER" && meta.discNumber == 0) {
            meta.discNumber = parseLeadingUint(val);
        }
    }
}

struct MetadataCollector {
    AudioFileMetadata meta;
    bool loadCover = false;
    bool hasFrontCover = false;
};

void onFlacMetadata(void* pUserData, drflac_metadata* pMetadata) {
    if (pUserData == nullptr || pMetadata == nullptr) {
        return;
    }
    auto* collector = static_cast<MetadataCollector*>(pUserData);
    if (pMetadata->type == DRFLAC_METADATA_BLOCK_TYPE_VORBIS_COMMENT) {
        parseVorbisComments(pMetadata, collector->meta);
    } else if (pMetadata->type == DRFLAC_METADATA_BLOCK_TYPE_PICTURE) {
        if (!collector->loadCover) {
            return;
        }
        const auto& pic = pMetadata->data.picture;
        if (pic.pPictureData == nullptr || pic.pictureDataSize == 0 ||
            pic.pictureDataSize > kMaxEmbeddedCoverBytes) {
            return;
        }
        const bool isFront = pic.type == DRFLAC_PICTURE_TYPE_COVER_FRONT;
        if (collector->hasFrontCover && !isFront) {
            return;
        }
        if (collector->meta.coverBytes.empty() || isFront) {
            collector->meta.coverBytes.assign(
                pic.pPictureData,
                pic.pPictureData + pic.pictureDataSize);
            if (pic.mime != nullptr && pic.mimeLength > 0) {
                const size_t mimeLen = std::min<size_t>(pic.mimeLength, 128);
                collector->meta.coverMime.assign(pic.mime, mimeLen);
            } else {
                collector->meta.coverMime.clear();
            }
            if (isFront) {
                collector->hasFrontCover = true;
            }
        }
    }
}

class FLACDecoder final : public AudioDecoder {
  public:
    FLACDecoder(drflac* flac, AudioFileInfo info, AudioFileMetadata meta)
        : mFlac(flac), mInfo(info), mMeta(std::move(meta)) {}

    ~FLACDecoder() override {
        if (mFlac != nullptr) {
            drflac_close(mFlac);
            mFlac = nullptr;
        }
    }

    const AudioFileInfo& info() const override { return mInfo; }
    const AudioFileMetadata& metadata() const override { return mMeta; }

    uint64_t readFramesS32(int32_t* outInterleaved, uint64_t frames) override {
        if (mFlac == nullptr || outInterleaved == nullptr || frames == 0) {
            return 0;
        }
        const drflac_uint64 read = drflac_read_pcm_frames_s32(mFlac, frames, outInterleaved);
        mFrame += read;
        return read;
    }

    bool seekToFrame(uint64_t frame) override {
        if (mFlac == nullptr) {
            return false;
        }
        const uint64_t clamped = mInfo.totalFrames > 0 ? std::min(frame, mInfo.totalFrames) : frame;
        if (drflac_seek_to_pcm_frame(mFlac, clamped) == DRFLAC_FALSE) {
            return false;
        }
        mFrame = clamped;
        return true;
    }

    uint64_t currentFrame() const override { return mFrame; }

  private:
    drflac* mFlac = nullptr;
    AudioFileInfo mInfo{};
    AudioFileMetadata mMeta{};
    uint64_t mFrame = 0;
};

bool supportsFlacExtension(const char* ext) {
    return ext != nullptr && std::strcmp(ext, "flac") == 0;
}

std::unique_ptr<AudioDecoder> openFlacFile(const char* path, bool loadMetadata, bool loadCover) {
    if (path == nullptr || path[0] == '\0') {
        return nullptr;
    }
    MetadataCollector collector;
    collector.loadCover = loadCover;
    drflac* flac = loadMetadata
                       ? drflac_open_file_with_metadata(path, onFlacMetadata, &collector, nullptr)
                       : drflac_open_file(path, nullptr);
    if (flac == nullptr) {
        return nullptr;
    }
    AudioFileInfo info{};
    info.sampleRate = flac->sampleRate;
    info.bitsPerSample = flac->bitsPerSample;
    info.channels = flac->channels;
    info.totalFrames = flac->totalPCMFrameCount;
    std::strncpy(info.codec, "FLAC", sizeof(info.codec) - 1);
    if (!info.isValid()) {
        drflac_close(flac);
        return nullptr;
    }
    // dr_flac invokes onFlacMetadata synchronously during open and does not retain pUserData.
    // NOLINTNEXTLINE(clang-analyzer-core.StackAddressEscape)
    return std::make_unique<FLACDecoder>(flac, info, std::move(collector.meta));
}

} // namespace

const AudioDecoderBackend& flacBackend() {
    static const AudioDecoderBackend kBackend{
        .name = "dr_flac",
        .supportsExtension = supportsFlacExtension,
        .open = openFlacFile,
    };
    return kBackend;
}

} // namespace quantap::file
