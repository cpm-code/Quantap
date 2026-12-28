#include "AudioDecoder.hpp"
#include "AudioDecoderPCM.hpp"
#include "ReplayGainParse.hpp"

#include <AudioToolbox/AudioToolbox.h>
#include <CoreFoundation/CoreFoundation.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <memory>
#include <string>
#include <vector>

namespace quantap::file {
namespace {

constexpr uint32_t kReadChunkFrames = 16384;
constexpr uint64_t kMaxMP4MetaBytes = 4u * 1024u * 1024u;

bool readFileMP4BoxHeader(
    FILE* fp,
    uint64_t offset,
    uint64_t endOffset,
    uint64_t* outPayloadOffset,
    uint64_t* outPayloadSize,
    uint64_t* outNextOffset,
    char outType[4]) {
    if (offset >= endOffset || endOffset - offset < 8 ||
        offset > static_cast<uint64_t>(std::numeric_limits<off_t>::max())) {
        return false;
    }
    if (fseeko(fp, static_cast<off_t>(offset), SEEK_SET) != 0) {
        return false;
    }
    uint8_t hdr[8]{};
    if (std::fread(hdr, 1, sizeof(hdr), fp) != sizeof(hdr)) {
        return false;
    }
    const uint32_t size32 = readBE32(hdr);
    std::memcpy(outType, hdr + 4, 4);
    uint64_t headerSize = 8;
    uint64_t boxSize = size32;
    if (size32 == 1) {
        if (endOffset - offset < 16) {
            return false;
        }
        uint8_t ext[8]{};
        if (std::fread(ext, 1, sizeof(ext), fp) != sizeof(ext)) {
            return false;
        }
        headerSize = 16;
        boxSize = readBE64(ext);
        if (boxSize < headerSize) {
            return false;
        }
    } else if (size32 == 0) {
        boxSize = endOffset - offset;
    } else if (boxSize < headerSize) {
        return false;
    }
    if (boxSize > endOffset - offset) {
        return false;
    }
    *outPayloadOffset = offset + headerSize;
    *outPayloadSize = boxSize - headerSize;
    *outNextOffset = offset + boxSize;
    return true;
}

void readALACReplayGainFromMP4Boxes(const char* path, AudioFileMetadata& out) {
    FILE* fp = std::fopen(path, "rb");
    if (fp == nullptr) {
        return;
    }
    if (fseeko(fp, 0, SEEK_END) != 0) {
        std::fclose(fp);
        return;
    }
    const off_t fileLenSigned = ftello(fp);
    if (fileLenSigned < 8) {
        std::fclose(fp);
        return;
    }
    const auto fileSize = static_cast<uint64_t>(fileLenSigned);
    uint64_t moovOff = 0;
    while (moovOff < fileSize) {
        uint64_t moovPayload = 0;
        uint64_t moovSize = 0;
        uint64_t moovNext = 0;
        char moovType[4]{};
        if (!readFileMP4BoxHeader(fp, moovOff, fileSize, &moovPayload, &moovSize, &moovNext, moovType)) {
            break;
        }
        if (detail::mp4TypeEqualsRG(moovType, "moov")) {
            uint64_t udtaOff = moovPayload;
            const uint64_t moovEnd = moovPayload + moovSize;
            while (udtaOff < moovEnd) {
                uint64_t udtaPayload = 0;
                uint64_t udtaSize = 0;
                uint64_t udtaNext = 0;
                char udtaType[4]{};
                if (!readFileMP4BoxHeader(fp, udtaOff, moovEnd, &udtaPayload, &udtaSize, &udtaNext, udtaType)) {
                    break;
                }
                if (detail::mp4TypeEqualsRG(udtaType, "udta")) {
                    uint64_t metaOff = udtaPayload;
                    const uint64_t udtaEnd = udtaPayload + udtaSize;
                    while (metaOff < udtaEnd) {
                        uint64_t metaPayload = 0;
                        uint64_t metaSize = 0;
                        uint64_t metaNext = 0;
                        char metaType[4]{};
                        if (!readFileMP4BoxHeader(fp, metaOff, udtaEnd, &metaPayload, &metaSize, &metaNext, metaType)) {
                            break;
                        }
                        if (detail::mp4TypeEqualsRG(metaType, "meta") && metaSize >= 8 && metaSize <= kMaxMP4MetaBytes) {
                            std::vector<uint8_t> buf(static_cast<size_t>(metaSize));
                            if (fseeko(fp, static_cast<off_t>(metaPayload), SEEK_SET) == 0 &&
                                std::fread(buf.data(), 1, buf.size(), fp) == buf.size()) {
                                parseMP4MetaReplayGain(buf.data(), buf.size(), out);
                            }
                        }
                        metaOff = metaNext;
                    }
                }
                udtaOff = udtaNext;
            }
        }
        moovOff = moovNext;
    }
    std::fclose(fp);
}

std::string cfStringToStdString(CFStringRef str) {
    if (str == nullptr) {
        return {};
    }
    const char* cstr = CFStringGetCStringPtr(str, kCFStringEncodingUTF8);
    if (cstr != nullptr) {
        return std::string(cstr);
    }
    const CFIndex len = CFStringGetLength(str);
    const CFIndex maxSize = CFStringGetMaximumSizeForEncoding(len, kCFStringEncodingUTF8) + 1;
    if (maxSize <= 1) {
        return {};
    }
    std::string out(static_cast<size_t>(maxSize), '\0');
    if (!CFStringGetCString(str, out.data(), maxSize, kCFStringEncodingUTF8)) {
        return {};
    }
    out.resize(std::strlen(out.c_str()));
    return out;
}

std::string dictStringValue(CFDictionaryRef dict, const char* key) {
    if (dict == nullptr || key == nullptr) {
        return {};
    }
    CFStringRef cfKey = CFStringCreateWithCString(kCFAllocatorDefault, key, kCFStringEncodingUTF8);
    if (cfKey == nullptr) {
        return {};
    }
    const void* rawVal = CFDictionaryGetValue(dict, cfKey);
    CFRelease(cfKey);
    if (rawVal == nullptr || CFGetTypeID(rawVal) != CFStringGetTypeID()) {
        return {};
    }
    return cfStringToStdString(static_cast<CFStringRef>(rawVal));
}

uint16_t alacBitsPerSample(UInt32 formatFlags) {
    switch (formatFlags) {
    case kAppleLosslessFormatFlag_16BitSourceData:
        return 16;
    case kAppleLosslessFormatFlag_20BitSourceData:
    case kAppleLosslessFormatFlag_24BitSourceData:
        return 24;
    case kAppleLosslessFormatFlag_32BitSourceData:
        return 32;
    default:
        return 0;
    }
}

std::string detectImageMime(const uint8_t* data, size_t size) {
    if (size >= 8 && data[0] == 0x89 && data[1] == 0x50 && data[2] == 0x4E && data[3] == 0x47) {
        return "image/png";
    }
    if (size >= 3 && data[0] == 0xFF && data[1] == 0xD8 && data[2] == 0xFF) {
        return "image/jpeg";
    }
    return {};
}

class ALACDecoder final : public AudioDecoder {
  public:
    ALACDecoder(ExtAudioFileRef extFile, const AudioFileInfo& info, AudioFileMetadata metadata)
        : mExtFile(extFile), mInfo(info), mMetadata(std::move(metadata)) {}

    ~ALACDecoder() override {
        if (mExtFile != nullptr) {
            ExtAudioFileDispose(mExtFile);
            mExtFile = nullptr;
        }
    }

    const AudioFileInfo& info() const override { return mInfo; }
    const AudioFileMetadata& metadata() const override { return mMetadata; }

    uint64_t readFramesS32(int32_t* outInterleaved, uint64_t frames) override {
        if (mExtFile == nullptr || outInterleaved == nullptr || frames == 0) {
            return 0;
        }
        uint64_t totalRead = 0;
        const uint32_t channels = mInfo.channels;
        while (totalRead < frames) {
            const uint64_t remaining = frames - totalRead;
            UInt32 chunk = static_cast<UInt32>(std::min<uint64_t>(remaining, kReadChunkFrames));
            AudioBufferList abl{};
            abl.mNumberBuffers = 1;
            abl.mBuffers[0].mNumberChannels = channels;
            abl.mBuffers[0].mDataByteSize = chunk * channels * static_cast<UInt32>(sizeof(int32_t));
            abl.mBuffers[0].mData = outInterleaved + (totalRead * channels);

            const OSStatus status = ExtAudioFileRead(mExtFile, &chunk, &abl);
            if (status != noErr || chunk == 0) {
                break;
            }
            totalRead += chunk;
            mCurrentFrame += chunk;
        }
        return totalRead;
    }

    bool seekToFrame(uint64_t frame) override {
        if (mExtFile == nullptr) {
            return false;
        }
        if (mInfo.totalFrames > 0 && frame > mInfo.totalFrames) {
            frame = mInfo.totalFrames;
        }
        if (frame > static_cast<uint64_t>(INT64_MAX)) {
            frame = static_cast<uint64_t>(INT64_MAX);
        }
        if (ExtAudioFileSeek(mExtFile, static_cast<SInt64>(frame)) != noErr) {
            return false;
        }
        mCurrentFrame = frame;
        return true;
    }

    uint64_t currentFrame() const override { return mCurrentFrame; }

  private:
    ExtAudioFileRef mExtFile = nullptr;
    AudioFileInfo mInfo{};
    AudioFileMetadata mMetadata{};
    uint64_t mCurrentFrame = 0;
};

void applyReplayGainFromDict(CFDictionaryRef dict, AudioFileMetadata& out) {
    if (dict == nullptr) {
        return;
    }
    CFDictionaryApplyFunction(
        dict,
        [](const void* rawKey, const void* rawVal, void* rawCtx) {
            if (rawKey == nullptr || rawVal == nullptr ||
                CFGetTypeID(rawKey) != CFStringGetTypeID() ||
                CFGetTypeID(rawVal) != CFStringGetTypeID()) {
                return;
            }
            const std::string key = cfStringToStdString(static_cast<CFStringRef>(rawKey));
            const std::string val = cfStringToStdString(static_cast<CFStringRef>(rawVal));
            if (!key.empty() && !val.empty()) {
                applyReplayGainTag(key.c_str(), val.c_str(), *static_cast<AudioFileMetadata*>(rawCtx));
            }
        },
        &out);
}

void readALACMetadata(ExtAudioFileRef extFile, bool loadMetadata, bool loadCover, AudioFileMetadata& out) {
    AudioFileID audioFile = nullptr;
    UInt32 propSize = sizeof(AudioFileID);
    if (ExtAudioFileGetProperty(extFile, kExtAudioFileProperty_AudioFile, &propSize, &audioFile) != noErr ||
        audioFile == nullptr) {
        return;
    }
    if (loadMetadata) {
        CFDictionaryRef dict = nullptr;
        UInt32 dictSize = sizeof(CFDictionaryRef);
        if (AudioFileGetProperty(audioFile, kAudioFilePropertyInfoDictionary, &dictSize, &dict) == noErr &&
            dict != nullptr) {
            out.title = dictStringValue(dict, kAFInfoDictionary_Title);
            out.artist = dictStringValue(dict, kAFInfoDictionary_Artist);
            out.album = dictStringValue(dict, kAFInfoDictionary_Album);
            out.year = dictStringValue(dict, kAFInfoDictionary_Year);
            out.genre = dictStringValue(dict, kAFInfoDictionary_Genre);
            out.albumArtist = dictStringValue(dict, "album artist");
            if (out.albumArtist.empty()) {
                out.albumArtist = dictStringValue(dict, "albumArtist");
            }
            parseSlashPair(dictStringValue(dict, kAFInfoDictionary_TrackNumber), out.trackNumber, out.trackTotal);
            uint32_t discTotal = 0;
            parseSlashPair(dictStringValue(dict, "disc number"), out.discNumber, discTotal);
            applyReplayGainFromDict(dict, out);
            CFRelease(dict);
        }
    }
    if (loadCover) {
        CFDataRef artData = nullptr;
        UInt32 artSize = sizeof(CFDataRef);
        if (AudioFileGetProperty(audioFile, kAudioFilePropertyAlbumArtwork, &artSize, &artData) == noErr &&
            artData != nullptr) {
            const CFIndex len = CFDataGetLength(artData);
            if (len > 0 && static_cast<size_t>(len) <= kMaxEmbeddedCoverBytes) {
                const uint8_t* ptr = CFDataGetBytePtr(artData);
                if (ptr != nullptr) {
                    out.coverBytes.assign(ptr, ptr + len);
                    out.coverMime = detectImageMime(ptr, static_cast<size_t>(len));
                }
            }
            CFRelease(artData);
        }
    }
}

bool supportsALACExtension(const char* ext) {
    return ext != nullptr && std::strcmp(ext, "m4a") == 0;
}

bool hasMP4BoxHeader(const char* path) {
    FILE* fp = std::fopen(path, "rb");
    if (fp == nullptr) {
        return false;
    }
    uint8_t header[8] = {};
    const size_t got = std::fread(header, 1, sizeof(header), fp);
    if (got < sizeof(header)) {
        std::fclose(fp);
        return false;
    }
    // Reject non-BMFF files (e.g. fuzzed fLaC) before AudioToolboxCore dispatches its own decoders.
    const uint32_t boxSize = readBE32(header);
    if (boxSize == 1) {
        uint8_t ext[8] = {};
        const size_t gotExt = std::fread(ext, 1, sizeof(ext), fp);
        std::fclose(fp);
        if (gotExt < sizeof(ext)) {
            return false;
        }
        if (readBE64(ext) < 16) {
            return false;
        }
    } else {
        std::fclose(fp);
        if (boxSize != 0 && boxSize < 8) {
            return false;
        }
    }
    return std::memcmp(header + 4, "ftyp", 4) == 0 ||
           std::memcmp(header + 4, "moov", 4) == 0 ||
           std::memcmp(header + 4, "wide", 4) == 0 ||
           std::memcmp(header + 4, "free", 4) == 0 ||
           std::memcmp(header + 4, "skip", 4) == 0 ||
           std::memcmp(header + 4, "mdat", 4) == 0;
}

std::unique_ptr<AudioDecoder> openALAC(const char* path, bool loadMetadata, bool loadCover) {
    if (path == nullptr || path[0] == '\0' || !hasMP4BoxHeader(path)) {
        return nullptr;
    }
    CFURLRef url = CFURLCreateFromFileSystemRepresentation(
        kCFAllocatorDefault,
        reinterpret_cast<const UInt8*>(path),
        static_cast<CFIndex>(std::strlen(path)),
        false);
    if (url == nullptr) {
        return nullptr;
    }
    ExtAudioFileRef extFile = nullptr;
    const OSStatus openStatus = ExtAudioFileOpenURL(url, &extFile);
    CFRelease(url);
    if (openStatus != noErr || extFile == nullptr) {
        return nullptr;
    }

    AudioStreamBasicDescription fileFmt{};
    UInt32 propSize = sizeof(fileFmt);
    if (ExtAudioFileGetProperty(extFile, kExtAudioFileProperty_FileDataFormat, &propSize, &fileFmt) != noErr ||
        fileFmt.mFormatID != kAudioFormatAppleLossless) {
        ExtAudioFileDispose(extFile);
        return nullptr;
    }

    const uint16_t bits = alacBitsPerSample(fileFmt.mFormatFlags);
    if (bits == 0 || !std::isfinite(fileFmt.mSampleRate) ||
        fileFmt.mSampleRate < static_cast<double>(kMinFileSampleRate) ||
        fileFmt.mSampleRate > static_cast<double>(kMaxFileSampleRate)) {
        ExtAudioFileDispose(extFile);
        return nullptr;
    }

    SInt64 lengthFrames = 0;
    propSize = sizeof(lengthFrames);
    if (ExtAudioFileGetProperty(extFile, kExtAudioFileProperty_FileLengthFrames, &propSize, &lengthFrames) != noErr ||
        lengthFrames < 0) {
        ExtAudioFileDispose(extFile);
        return nullptr;
    }

    if (fileFmt.mChannelsPerFrame != 1 && fileFmt.mChannelsPerFrame != 2) {
        ExtAudioFileDispose(extFile);
        return nullptr;
    }
    AudioFileInfo info{};
    info.sampleRate = static_cast<uint32_t>(std::llround(fileFmt.mSampleRate));
    info.bitsPerSample = bits;
    info.channels = static_cast<uint16_t>(fileFmt.mChannelsPerFrame);
    info.totalFrames = static_cast<uint64_t>(lengthFrames);
    std::strncpy(info.codec, "ALAC", sizeof(info.codec) - 1);
    if (!info.isValid()) {
        ExtAudioFileDispose(extFile);
        return nullptr;
    }

    AudioStreamBasicDescription clientFmt{};
    clientFmt.mSampleRate = fileFmt.mSampleRate;
    clientFmt.mFormatID = kAudioFormatLinearPCM;
    clientFmt.mFormatFlags = kAudioFormatFlagIsSignedInteger | kAudioFormatFlagIsPacked;
    clientFmt.mBitsPerChannel = 32;
    clientFmt.mChannelsPerFrame = fileFmt.mChannelsPerFrame;
    clientFmt.mFramesPerPacket = 1;
    clientFmt.mBytesPerFrame = static_cast<UInt32>(sizeof(int32_t)) * fileFmt.mChannelsPerFrame;
    clientFmt.mBytesPerPacket = clientFmt.mBytesPerFrame;

    if (ExtAudioFileSetProperty(extFile, kExtAudioFileProperty_ClientDataFormat, sizeof(clientFmt), &clientFmt) != noErr) {
        ExtAudioFileDispose(extFile);
        return nullptr;
    }

    AudioFileMetadata meta{};
    if (loadMetadata || loadCover) {
        readALACMetadata(extFile, loadMetadata, loadCover, meta);
    }
    if (loadMetadata) {
        readALACReplayGainFromMP4Boxes(path, meta);
    }

    return std::make_unique<ALACDecoder>(extFile, info, std::move(meta));
}

} // namespace

const AudioDecoderBackend& alacBackend() {
    static const AudioDecoderBackend kBackend{
        "ALAC",
        &supportsALACExtension,
        &openALAC,
    };
    return kBackend;
}

} // namespace quantap::file
