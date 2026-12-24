#include "AudioDecoder.hpp"

#include <AudioToolbox/AudioToolbox.h>
#include <CoreFoundation/CoreFoundation.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>

namespace quantap::file {
namespace {

constexpr size_t kMaxArtworkBytes = 16 * 1024 * 1024;
constexpr uint32_t kReadChunkFrames = 16384;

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

void parseSlashPair(const std::string& raw, uint32_t& primary, uint32_t& total) {
    if (raw.empty()) {
        return;
    }
    const size_t slash = raw.find('/');
    const unsigned long first = std::strtoul(raw.substr(0, slash).c_str(), nullptr, 10);
    if (first > 0 && first <= 65535) {
        primary = static_cast<uint32_t>(first);
    }
    if (slash != std::string::npos && slash + 1 < raw.size()) {
        const unsigned long second = std::strtoul(raw.substr(slash + 1).c_str(), nullptr, 10);
        if (second > 0 && second <= 65535) {
            total = static_cast<uint32_t>(second);
        }
    }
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
            CFRelease(dict);
        }
    }
    if (loadCover) {
        CFDataRef artData = nullptr;
        UInt32 artSize = sizeof(CFDataRef);
        if (AudioFileGetProperty(audioFile, kAudioFilePropertyAlbumArtwork, &artSize, &artData) == noErr &&
            artData != nullptr) {
            const CFIndex len = CFDataGetLength(artData);
            if (len > 0 && static_cast<size_t>(len) <= kMaxArtworkBytes) {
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

std::unique_ptr<AudioDecoder> openALAC(const char* path, bool loadMetadata, bool loadCover) {
    if (path == nullptr || path[0] == '\0') {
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
