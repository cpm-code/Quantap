#pragma once

#include "AudioDecoder.hpp"

#include <cstdio>
#include <cstdint>
#include <limits>
#include <memory>
#include <sys/types.h>

namespace quantap::file {

struct DSDFileCloser {
    void operator()(std::FILE* f) const {
        if (f != nullptr) {
            std::fclose(f);
        }
    }
};

using DSDFilePtr = std::unique_ptr<std::FILE, DSDFileCloser>;

inline bool dsdSeekAbs(std::FILE* f, uint64_t pos) {
    if (pos > static_cast<uint64_t>(std::numeric_limits<off_t>::max())) {
        return false;
    }
    return fseeko(f, static_cast<off_t>(pos), SEEK_SET) == 0;
}

struct DSDStreamParams {
    DSDFilePtr file;
    AudioFileInfo info{};
    AudioFileMetadata metadata{};
    uint32_t dsdRate = 0;
    uint32_t decimationRatio = 0;
    uint64_t dataOffset = 0;
    uint64_t dataBytes = 0;
    bool isDSF = false;
    uint32_t blockSizePerChannel = 0;
    bool lsbFirst = false;
    bool dopMode = false;
};

std::unique_ptr<AudioDecoder> makeDSDDecoder(DSDStreamParams params);

} // namespace quantap::file
