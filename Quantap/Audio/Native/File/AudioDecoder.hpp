#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace quantap::file {

inline constexpr uint32_t kMinFileSampleRate = 44100;
inline constexpr uint32_t kMaxFileSampleRate = 768000;

struct AudioFileInfo {
    uint32_t sampleRate = 0;
    uint16_t bitsPerSample = 0;
    uint16_t channels = 0;
    uint64_t totalFrames = 0;
    char codec[16]{};
    bool isDoP = false;

    bool sameFormat(const AudioFileInfo& other) const {
        return sampleRate == other.sampleRate &&
               bitsPerSample == other.bitsPerSample &&
               channels == other.channels &&
               isDoP == other.isDoP;
    }

    bool isValid() const {
        return sampleRate >= kMinFileSampleRate &&
               sampleRate <= kMaxFileSampleRate &&
               (bitsPerSample == 16 || bitsPerSample == 24 || bitsPerSample == 32) &&
               (channels == 1 || channels == 2);
    }
};

struct AudioFileMetadata {
    std::string title;
    std::string artist;
    std::string album;
    std::string albumArtist;
    std::string year;
    std::string genre;
    uint32_t trackNumber = 0;
    uint32_t trackTotal = 0;
    uint32_t discNumber = 0;
    std::vector<uint8_t> coverBytes;
    std::string coverMime;
    bool hasReplayGainTrackDb = false;
    bool hasReplayGainAlbumDb = false;
    bool hasReplayGainTrackPeak = false;
    bool hasReplayGainAlbumPeak = false;
    float replayGainTrackDb = 0.0f;
    float replayGainAlbumDb = 0.0f;
    float replayGainTrackPeak = 0.0f;
    float replayGainAlbumPeak = 0.0f;
};

class AudioDecoder {
  public:
    virtual ~AudioDecoder() = default;

    virtual const AudioFileInfo& info() const = 0;
    virtual const AudioFileMetadata& metadata() const = 0;

    /// Reads up to `frames` interleaved samples as left-justified signed 32-bit integers.
    /// Zero float round-trip for 16-, 24-, and 32-bit integer sources.
    virtual uint64_t readFramesS32(int32_t* outInterleaved, uint64_t frames) = 0;

    virtual bool seekToFrame(uint64_t frame) = 0;
    virtual uint64_t currentFrame() const = 0;
    virtual bool nextDoPMarkerToggle() const { return false; }
    virtual void setDoPMarkerToggle(bool) {}
};

struct AudioDecoderBackend {
    const char* name = "";
    bool (*supportsExtension)(const char* lowercaseExt) = nullptr;
    std::unique_ptr<AudioDecoder> (*open)(const char* path, bool loadMetadata, bool loadCover) = nullptr;
    std::unique_ptr<AudioDecoder> (*openDoP)(const char* path, bool loadMetadata, bool loadCover, bool dopEnabled) = nullptr;
};

const AudioDecoderBackend& flacBackend();
const AudioDecoderBackend& wavBackend();
const AudioDecoderBackend& aiffBackend();
const AudioDecoderBackend& alacBackend();
const AudioDecoderBackend& dsdBackend();

void setDSDPCMConfig(int32_t lowPassHz, int32_t gainDb);
int32_t dsdPCMLowPassHz();
int32_t dsdPCMGainDb();

class AudioDecoderRegistry {
  public:
    static void registerBackend(const AudioDecoderBackend& backend);
    static void resetToDefaults();
    static bool supportsPath(const char* path);
    static std::unique_ptr<AudioDecoder> openFile(
        const char* path,
        bool loadMetadata = true,
        bool loadCover = false,
        bool dopEnabled = false);
    static bool probeFile(
        const char* path,
        AudioFileInfo* infoOut,
        AudioFileMetadata* metaOut = nullptr,
        bool loadCover = false);
};

} // namespace quantap::file
