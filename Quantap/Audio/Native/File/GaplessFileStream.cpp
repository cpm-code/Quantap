#include "GaplessFileStream.hpp"

namespace quantap::file {

bool GaplessFileStream::open(const char* path, bool loadMetadata) {
    auto decoder = AudioDecoderRegistry::openFile(path, loadMetadata);
    if (!decoder) {
        return false;
    }
    mCurrent = std::move(decoder);
    mNext.reset();
    return true;
}

bool GaplessFileStream::setNext(const char* path, bool loadMetadata) {
    if (path == nullptr || path[0] == '\0') {
        mNext.reset();
        return false;
    }
    auto decoder = AudioDecoderRegistry::openFile(path, loadMetadata);
    if (!decoder) {
        return false;
    }
    mNext = std::move(decoder);
    return true;
}

void GaplessFileStream::clearNext() {
    mNext.reset();
}

void GaplessFileStream::close() {
    mCurrent.reset();
    mNext.reset();
}

const AudioFileInfo* GaplessFileStream::currentInfo() const {
    return mCurrent != nullptr ? &mCurrent->info() : nullptr;
}

const AudioFileMetadata* GaplessFileStream::currentMetadata() const {
    return mCurrent != nullptr ? &mCurrent->metadata() : nullptr;
}

const AudioFileInfo* GaplessFileStream::nextInfo() const {
    return mNext != nullptr ? &mNext->info() : nullptr;
}

GaplessReadResult GaplessFileStream::readFramesS32(int32_t* outInterleaved, uint64_t frames) {
    GaplessReadResult result{};
    if (mCurrent == nullptr || outInterleaved == nullptr || frames == 0) {
        result.reachedEOF = (mCurrent == nullptr);
        return result;
    }
    const uint16_t channels = mCurrent->info().channels;
    uint64_t totalRead = 0;

    while (totalRead < frames && mCurrent != nullptr) {
        int32_t* dst = outInterleaved + totalRead * static_cast<uint64_t>(channels);
        const uint64_t remaining = frames - totalRead;
        const uint64_t got = mCurrent->readFramesS32(dst, remaining);
        totalRead += got;
        if (got >= remaining) {
            break;
        }
        if (mNext == nullptr) {
            result.reachedEOF = true;
            break;
        }
        if (mNext->info().sameFormat(mCurrent->info())) {
            mCurrent = std::move(mNext);
            result.gaplessTransition = true;
            continue;
        }
        result.formatSwitchPending = true;
        break;
    }

    result.framesRead = totalRead;
    return result;
}

bool GaplessFileStream::seekToFrame(uint64_t frame) {
    if (mCurrent == nullptr) {
        return false;
    }
    return mCurrent->seekToFrame(frame);
}

uint64_t GaplessFileStream::currentFrame() const {
    return mCurrent != nullptr ? mCurrent->currentFrame() : 0;
}

bool GaplessFileStream::advanceAfterFormatSwitch() {
    if (mNext == nullptr) {
        return false;
    }
    mCurrent = std::move(mNext);
    return true;
}

} // namespace quantap::file
