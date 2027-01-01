#pragma once

#include "AudioDecoder.hpp"

#include <cstdint>
#include <memory>

namespace quantap::file {

struct GaplessReadResult {
    uint64_t framesRead = 0;
    uint64_t gaplessBoundaryOffset = 0;
    bool gaplessTransition = false;
    bool formatSwitchPending = false;
    bool reachedEOF = false;
};

/// Owns the active file decoder and an optional pre-opened next track for
/// zero-sample gapless transitions when sample rate, bit depth, and channels match.
class GaplessFileStream {
  public:
    bool open(const char* path, bool loadMetadata = true, bool dopEnabled = false);
    bool setNext(const char* path, bool loadMetadata = true, bool dopEnabled = false);
    void clearNext();
    void close();

    bool isOpen() const { return mCurrent != nullptr; }
    bool hasNext() const { return mNext != nullptr; }
    const AudioFileInfo* currentInfo() const;
    const AudioFileInfo* nextInfo() const;

    GaplessReadResult readFramesS32(int32_t* outInterleaved, uint64_t frames);
    bool seekToFrame(uint64_t frame);
    uint64_t currentFrame() const;

    /// Promotes the pre-opened next track after a format-switch boundary.
    bool advanceAfterFormatSwitch(bool dopEnabled = false);
    /// Re-opens the pre-opened next track if its DoP mode does not match `dopEnabled`.
    bool ensureNextDoPMode(bool dopEnabled);

  private:
    std::unique_ptr<AudioDecoder> mCurrent;
    std::unique_ptr<AudioDecoder> mNext;
    std::string mNextPath;
    bool mDoPEnabled = false;
};

} // namespace quantap::file
