#include "AudioDecoder.hpp"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <mutex>
#include <vector>

namespace quantap::file {
namespace {

std::mutex gRegistryMu;
std::vector<AudioDecoderBackend> gCustomBackends;

std::string lowercaseExtension(const char* path) {
    if (path == nullptr || path[0] == '\0') {
        return {};
    }
    const char* slash = std::strrchr(path, '/');
    const char* base = slash != nullptr ? slash + 1 : path;
    const char* dot = std::strrchr(base, '.');
    if (dot == nullptr || dot[1] == '\0') {
        return {};
    }
    std::string ext(dot + 1);
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return ext;
}

const AudioDecoderBackend* findBackendForExt(const std::string& ext) {
    if (ext.empty()) {
        return nullptr;
    }
    std::lock_guard<std::mutex> lock(gRegistryMu);
    // Custom backends override built-ins so decoders can be swapped or extended cleanly.
    for (auto it = gCustomBackends.rbegin(); it != gCustomBackends.rend(); ++it) {
        if (it->supportsExtension != nullptr && it->supportsExtension(ext.c_str())) {
            return &(*it);
        }
    }
    const auto& flac = flacBackend();
    if (flac.supportsExtension != nullptr && flac.supportsExtension(ext.c_str())) {
        return &flac;
    }
    const auto& wav = wavBackend();
    if (wav.supportsExtension != nullptr && wav.supportsExtension(ext.c_str())) {
        return &wav;
    }
    const auto& aiff = aiffBackend();
    if (aiff.supportsExtension != nullptr && aiff.supportsExtension(ext.c_str())) {
        return &aiff;
    }
    const auto& alac = alacBackend();
    if (alac.supportsExtension != nullptr && alac.supportsExtension(ext.c_str())) {
        return &alac;
    }
    return nullptr;
}

} // namespace

void AudioDecoderRegistry::registerBackend(const AudioDecoderBackend& backend) {
    std::lock_guard<std::mutex> lock(gRegistryMu);
    gCustomBackends.push_back(backend);
}

void AudioDecoderRegistry::resetToDefaults() {
    std::lock_guard<std::mutex> lock(gRegistryMu);
    gCustomBackends.clear();
}

bool AudioDecoderRegistry::supportsPath(const char* path) {
    return findBackendForExt(lowercaseExtension(path)) != nullptr;
}

std::unique_ptr<AudioDecoder> AudioDecoderRegistry::openFile(
    const char* path,
    bool loadMetadata,
    bool loadCover) {
    if (path == nullptr || path[0] == '\0') {
        return nullptr;
    }
    const auto* backend = findBackendForExt(lowercaseExtension(path));
    if (backend == nullptr || backend->open == nullptr) {
        return nullptr;
    }
    return backend->open(path, loadMetadata, loadCover);
}

bool AudioDecoderRegistry::probeFile(
    const char* path,
    AudioFileInfo* infoOut,
    AudioFileMetadata* metaOut,
    bool loadCover) {
    auto decoder = openFile(path, metaOut != nullptr, metaOut != nullptr && loadCover);
    if (!decoder) {
        return false;
    }
    if (infoOut != nullptr) {
        *infoOut = decoder->info();
    }
    if (metaOut != nullptr) {
        *metaOut = decoder->metadata();
    }
    return true;
}

} // namespace quantap::file
