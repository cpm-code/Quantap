#include "GaplessFileStream.hpp"

#include <cstring>

namespace quantap::file {

bool GaplessFileStream::open(const char* path, bool loadMetadata, bool dopEnabled) {
    auto decoder = AudioDecoderRegistry::openFile(path, loadMetadata, false, dopEnabled);
    if (!decoder) {
        return false;
    }
    mDoPEnabled = dopEnabled;
    mCurrent = std::move(decoder);
    mNext.reset();
    mNextPath.clear();
    return true;
}

bool GaplessFileStream::setNext(const char* path, bool loadMetadata, bool dopEnabled) {
    if (path == nullptr || path[0] == '\0') {
        mNext.reset();
        mNextPath.clear();
        return false;
    }
    auto decoder = AudioDecoderRegistry::openFile(path, loadMetadata, false, dopEnabled);
    if (!decoder) {
        // Do not leave the previously armed track in place. The caller asked for this path.
        mNext.reset();
        mNextPath.clear();
        return false;
    }
    mNext = std::move(decoder);
    mNextPath = path;
    return true;
}

void GaplessFileStream::clearNext() {
    mNext.reset();
    mNextPath.clear();
}

void GaplessFileStream::close() {
    mCurrent.reset();
    mNext.reset();
    mNextPath.clear();
    mDoPEnabled = false;
}

const AudioFileInfo* GaplessFileStream::currentInfo() const {
    return mCurrent != nullptr ? &mCurrent->info() : nullptr;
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
            // Preserve alternating 0x05/0xFA DoP marker phase across odd-frame tracks.
            if (mCurrent->info().isDoP && mNext->info().isDoP) {
                mNext->setDoPMarkerToggle(mCurrent->nextDoPMarkerToggle());
            }
            mCurrent = std::move(mNext);
            mNextPath.clear();
            result.gaplessBoundaryOffset = totalRead;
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

bool GaplessFileStream::ensureNextDoPMode(bool dopEnabled) {
    if (mNext == nullptr) {
        return false;
    }
    const auto& nextInfo = mNext->info();
    if (nextInfo.isDoP == dopEnabled) {
        return true;
    }
    const bool isDSD = std::strncmp(nextInfo.codec, "DSD", 3) == 0;
    if (dopEnabled && !nextInfo.isDoP && !isDSD) {
        return true;
    }
    if (!mNextPath.empty()) {
        if (auto reopened = AudioDecoderRegistry::openFile(mNextPath.c_str(), false, false, dopEnabled)) {
            mNext = std::move(reopened);
        }
    }
    if (!dopEnabled && mNext->info().isDoP) {
        mNext.reset();
        mNextPath.clear();
        return false;
    }
    return true;
}

bool GaplessFileStream::advanceAfterFormatSwitch(bool dopEnabled) {
    if (mNext == nullptr) {
        return false;
    }
    if (!ensureNextDoPMode(dopEnabled)) {
        return false;
    }
    mCurrent = std::move(mNext);
    mNextPath.clear();
    mDoPEnabled = dopEnabled;
    return true;
}

} // namespace quantap::file
